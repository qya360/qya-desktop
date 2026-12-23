#include "app/services/file_search_client.h"

#include <windows.h>

#include <algorithm>
#include <utility>

#include "ipc/framed_io.h"
#include "search/search_protocol.h"
#include "shell/search_task.h"

namespace app {

namespace {

std::wstring executableDirectory(const std::wstring& exePath)
{
    const std::size_t slash = exePath.find_last_of(L"\\/");
    return slash != std::wstring::npos ? exePath.substr(0, slash) : std::wstring();
}

} // namespace

FileSearchClient::FileSearchClient() = default;

FileSearchClient::~FileSearchClient()
{
    stop();
}

bool FileSearchClient::start(std::wstring& error)
{
    stop();
    helperPath_ = infra::searchServiceHelperPath();
    if (helperPath_.empty() || GetFileAttributesW(helperPath_.c_str()) == INVALID_FILE_ATTRIBUTES) {
        error = L"缺少搜索服务程序 QYaSearchSvc.exe";
        return false;
    }
    {
        std::lock_guard<std::mutex> lock(eventMutex_);
        events_.clear();
    }
    stopping_.store(false);
    connected_.store(false);
    writerThread_ = std::thread([this] { writerLoop(); });
    connectThread_ = std::thread([this] { connectLoop(); });
    return true;
}

void FileSearchClient::closePipes(void* requestPipe, void* responsePipe)
{
    {
        std::lock_guard<std::mutex> lock(handlesMutex_);
        if (requestPipe_ == requestPipe) {
            requestPipe_ = nullptr;
        }
        if (responsePipe_ == responsePipe) {
            responsePipe_ = nullptr;
        }
        if (writeHandle_ == requestPipe) {
            writeHandle_ = nullptr;
        }
        if (readHandle_ == responsePipe) {
            readHandle_ = nullptr;
        }
    }
    if (requestPipe != nullptr && requestPipe != INVALID_HANDLE_VALUE) {
        CloseHandle(static_cast<HANDLE>(requestPipe));
    }
    if (responsePipe != nullptr && responsePipe != INVALID_HANDLE_VALUE) {
        CloseHandle(static_cast<HANDLE>(responsePipe));
    }
}

void FileSearchClient::connectLoop()
{
    // 1) Try the elevated path: two unidirectional named pipes + scheduled task
    // (the helper streams the NTFS MFT using FSCTL_ENUM_USN_DATA).
    const std::wstring baseName = infra::searchServicePipeName();
    const DWORD pipeMode = PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS;
    HANDLE requestPipe =
        CreateNamedPipeW((baseName + L".req").c_str(), PIPE_ACCESS_OUTBOUND | FILE_FLAG_FIRST_PIPE_INSTANCE, pipeMode,
                         1, 1u << 20, 1u << 20, 0, nullptr);
    HANDLE responsePipe =
        CreateNamedPipeW((baseName + L".rsp").c_str(), PIPE_ACCESS_INBOUND | FILE_FLAG_FIRST_PIPE_INSTANCE, pipeMode,
                         1, 1u << 20, 1u << 20, 0, nullptr);
    const bool pipesReady = requestPipe != INVALID_HANDLE_VALUE && responsePipe != INVALID_HANDLE_VALUE;
    if (pipesReady) {
        {
            std::lock_guard<std::mutex> lock(handlesMutex_);
            requestPipe_ = requestPipe;
            responsePipe_ = responsePipe;
        }
        std::wstring taskError;
        bool elevatedReady = infra::ensureSearchServiceTask(helperPath_, taskError);
        if (elevatedReady) {
            elevatedReady = infra::startSearchServiceTask(taskError);
        }
        if (elevatedReady) {
            std::atomic<bool> connectFinished{ false };
            std::thread timeoutThread([&] {
                for (int i = 0; i < 160 && !connectFinished.load() && !stopping_.load(); ++i) {
                    Sleep(50);
                }
                if (!connectFinished.load()) {
                    CancelIoEx(requestPipe, nullptr);
                    CancelIoEx(responsePipe, nullptr);
                }
            });
            const BOOL requestOk = ConnectNamedPipe(requestPipe, nullptr);
            const DWORD requestError = requestOk != FALSE ? 0 : GetLastError();
            BOOL responseOk = FALSE;
            DWORD responseError = 0;
            if ((requestOk != FALSE || requestError == ERROR_PIPE_CONNECTED) && !stopping_.load()) {
                responseOk = ConnectNamedPipe(responsePipe, nullptr);
                responseError = responseOk != FALSE ? 0 : GetLastError();
            }
            connectFinished.store(true);
            timeoutThread.join();
            if ((requestOk != FALSE || requestError == ERROR_PIPE_CONNECTED) &&
                (responseOk != FALSE || responseError == ERROR_PIPE_CONNECTED) && !stopping_.load()) {
                {
                    std::lock_guard<std::mutex> lock(handlesMutex_);
                    readHandle_ = responsePipe;
                    writeHandle_ = requestPipe;
                }
                connected_.store(true);
                elevatedConnected_.store(true);
                queueCv_.notify_all();
                readerThread_ = std::thread([this, responsePipe] { readerLoop(responsePipe); });
                return;
            }
        }
        if (stopping_.load()) {
            closePipes(requestPipe, responsePipe);
            return;
        }
        // Elevation declined or helper failed to connect: drop the pipes and fall
        // back to a normal child process. The UI thread was never blocked.
        if (pipesReady) {
            closePipes(requestPipe, responsePipe);
        }
    } else {
        closePipes(requestPipe, responsePipe);
    }

    if (stopping_.load()) {
        return;
    }

    // 2) Fallback: ordinary child process over anonymous pipes (directory walk).
    auto process = std::make_unique<qya::comm::ipc::ChildProcess>();
    if (!process->start(L"\"" + helperPath_ + L"\"", executableDirectory(helperPath_))) {
        Event event;
        event.type = EventType::Error;
        event.message = L"无法启动搜索服务进程";
        pushEvent(std::move(event));
        return;
    }
    process_ = std::move(process);
    {
        std::lock_guard<std::mutex> lock(handlesMutex_);
        readHandle_ = process_->stdoutReadHandle();
        writeHandle_ = process_->stdinWriteHandle();
    }
    connected_.store(true);
    queueCv_.notify_all();
    readerThread_ = std::thread([this, handle = readHandle_] { readerLoop(handle); });
}

void FileSearchClient::writerLoop()
{
    for (;;) {
        OutgoingFrame frame;
        {
            std::unique_lock<std::mutex> lock(queueMutex_);
            queueCv_.wait(lock, [this] { return stopping_.load() || (connected_.load() && !outgoing_.empty()); });
            if (stopping_.load()) {
                return;
            }
            frame = std::move(outgoing_.front());
            outgoing_.pop_front();
        }
        void* handle = nullptr;
        {
            std::lock_guard<std::mutex> lock(handlesMutex_);
            handle = writeHandle_;
        }
        if (handle == nullptr) {
            return;
        }
        const auto messageType = static_cast<infra::ipc::MessageType>(frame.type);
        bool written = false;
        {
            std::lock_guard<std::mutex> lock(writeMutex_);
            written = qya::comm::ipc::writeFrame(handle, static_cast<std::uint32_t>(frame.type), frame.payload);
        }
        (void)messageType;
        if (!written) {
            // Reader loop observes EOF/broken pipe and raises Disconnected.
            return;
        }
    }
}

void FileSearchClient::stop()
{
    if (!connectThread_.joinable() && !writerThread_.joinable() && !readerThread_.joinable() &&
        requestPipe_ == nullptr && responsePipe_ == nullptr && process_ == nullptr) {
        std::lock_guard<std::mutex> lock(eventMutex_);
        events_.clear();
        return;
    }
    stopping_.store(true);
    const bool wasElevated = elevatedConnected_.exchange(false);
    {
        std::lock_guard<std::mutex> lock(handlesMutex_);
        if (requestPipe_ != nullptr) {
            CancelIoEx(static_cast<HANDLE>(requestPipe_), nullptr);
        }
        if (responsePipe_ != nullptr) {
            CancelIoEx(static_cast<HANDLE>(responsePipe_), nullptr);
        }
    }
    queueCv_.notify_all();
    if (connectThread_.joinable()) {
        connectThread_.join();
    }
    if (wasElevated) {
        // The helper runs under a scheduled task, so closing the pipe only stops
        // it after it returns from DeviceIoControl. End the task explicitly so a
        // mid-scan close releases memory promptly.
        infra::endSearchServiceTask();
    }
    if (process_ != nullptr) {
        process_->closeInput();
        if (process_->running() && !process_->waitForExit(250)) {
            process_->terminate(0);
        }
    }
    {
        std::lock_guard<std::mutex> lock(handlesMutex_);
        if (requestPipe_ != nullptr) {
            CancelIoEx(static_cast<HANDLE>(requestPipe_), nullptr);
        }
        if (responsePipe_ != nullptr) {
            CancelIoEx(static_cast<HANDLE>(responsePipe_), nullptr);
        }
    }
    if (writerThread_.joinable()) {
        writerThread_.join();
    }
    if (readerThread_.joinable()) {
        readerThread_.join();
    }
    void* requestToClose = nullptr;
    void* responseToClose = nullptr;
    {
        std::lock_guard<std::mutex> lock(handlesMutex_);
        requestToClose = requestPipe_;
        responseToClose = responsePipe_;
        requestPipe_ = nullptr;
        responsePipe_ = nullptr;
        readHandle_ = nullptr;
        writeHandle_ = nullptr;
    }
    if (requestToClose != nullptr) {
        CloseHandle(static_cast<HANDLE>(requestToClose));
    }
    if (responseToClose != nullptr) {
        CloseHandle(static_cast<HANDLE>(responseToClose));
    }
    if (process_ != nullptr) {
        process_->close();
        process_.reset();
    }
    {
        std::lock_guard<std::mutex> lock(queueMutex_);
        connected_.store(false);
        outgoing_.clear();
    }
    std::lock_guard<std::mutex> lock(eventMutex_);
    events_.clear();
}

bool FileSearchClient::requestIndex(std::uint32_t maxEntries, std::uint32_t flags,
                                    const std::wstring& databasePath)
{
    infra::ipc::BuildIndexRequest request;
    request.maxEntries = maxEntries;
    request.flags = flags;
    request.databasePath = databasePath;
    OutgoingFrame frame;
    frame.type = static_cast<std::uint16_t>(infra::ipc::MessageType::BuildIndex);
    frame.payload = infra::ipc::encodeBuildIndex(request);
    {
        std::lock_guard<std::mutex> lock(queueMutex_);
        if (stopping_.load()) {
            return false;
        }
        outgoing_.push_back(std::move(frame));
    }
    queueCv_.notify_one();
    return true;
}

bool FileSearchClient::requestSearch(std::uint32_t requestId, const std::wstring& query, std::uint32_t category,
                                     std::uint32_t maxResults, std::uint32_t offset)
{
    OutgoingFrame frame;
    frame.type = static_cast<std::uint16_t>(infra::ipc::MessageType::Search);
    frame.payload = infra::ipc::encodeSearchRequest(requestId, query, category, maxResults, offset);
    {
        std::lock_guard<std::mutex> lock(queueMutex_);
        if (stopping_.load()) {
            return false;
        }
        outgoing_.push_back(std::move(frame));
    }
    queueCv_.notify_one();
    return true;
}

void FileSearchClient::takeEvents(std::vector<Event>& out)
{
    out.clear();
    std::lock_guard<std::mutex> lock(eventMutex_);
    out.swap(events_);
}

void FileSearchClient::pushEvent(Event event)
{
    std::lock_guard<std::mutex> lock(eventMutex_);
    events_.push_back(std::move(event));
}

void FileSearchClient::readerLoop(void* readHandle)
{
    infra::ipc::MessageType type = infra::ipc::MessageType::Error;
    std::vector<std::uint8_t> payload;
    std::uint32_t rawType = 0;
    while (qya::comm::ipc::readFrame(readHandle, rawType, payload)) {
        type = static_cast<infra::ipc::MessageType>(rawType);
        switch (type) {
        case infra::ipc::MessageType::IndexProgress: {
            infra::ipc::IndexProgress progress;
            if (!infra::ipc::decodeIndexProgress(payload, progress)) {
                continue;
            }
            Event event;
            event.type = EventType::IndexProgress;
            event.scanned = progress.scanned;
            pushEvent(std::move(event));
            break;
        }
        case infra::ipc::MessageType::IndexReady: {
            infra::ipc::IndexReady ready;
            if (!infra::ipc::decodeIndexReady(payload, ready)) {
                continue;
            }
            Event event;
            event.type = EventType::IndexReady;
            event.totalEntries = ready.totalEntries;
            event.buildMs = ready.buildMs;
            pushEvent(std::move(event));
            break;
        }
        case infra::ipc::MessageType::SearchResult: {
            infra::ipc::SearchResult result;
            if (!infra::ipc::decodeSearchResult(payload, result)) {
                continue;
            }
            Event event;
            event.type = EventType::SearchResult;
            event.requestId = result.requestId;
            event.totalMatches = result.totalMatches;
            event.entries = std::move(result.entries);
            pushEvent(std::move(event));
            break;
        }
        case infra::ipc::MessageType::Error: {
            std::wstring message;
            if (!infra::ipc::decodeError(payload, message)) {
                continue;
            }
            Event event;
            event.type = EventType::Error;
            event.message = std::move(message);
            pushEvent(std::move(event));
            break;
        }
        default:
            break;
        }
    }
    if (!stopping_.load()) {
        Event event;
        event.type = EventType::Disconnected;
        pushEvent(std::move(event));
    }
}

} // namespace app
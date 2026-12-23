#include <windows.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <string>
#include <utility>
#include <vector>

#include "search/file_search_index.h"
#include "search/mft_search_index.h"
#include "fs/file_index.h"
#include "ipc/framed_io.h"
#include "search/search_protocol.h"
#include "shell/search_task.h"

namespace {

using namespace infra::ipc;

// The index stays in this helper process; only the first page of results crosses
// the pipe so a 2M+ entry index never materialises inside the UI process.
constexpr std::size_t kMaxResultEntries = 5000;

bool sendError(void* out, const std::wstring& message)
{
    return qya::comm::ipc::writeFrame(out, static_cast<std::uint32_t>(MessageType::Error), encodeError(message));
}

int runService(HANDLE in, HANDLE out)
{
    core::FileSearchIndex dirIndex;
    core::MftSearchIndex mftIndex;
    bool useMft = false;
    bool hasIndex = false;

    MessageType type = MessageType::Error;
    std::vector<std::uint8_t> payload;
    std::uint32_t rawType = 0;
    while (qya::comm::ipc::readFrame(in, rawType, payload)) {
        type = static_cast<MessageType>(rawType);
        switch (type) {
        case MessageType::BuildIndex: {
            BuildIndexRequest request;
            if (!decodeBuildIndex(payload, request)) {
                if (!sendError(out, L"索引请求格式错误")) {
                    return 0;
                }
                break;
            }
            const auto started = std::chrono::steady_clock::now();
            infra::FileIndexBuildOptions options;
            options.maxEntries = request.maxEntries;
            options.filter.excludeJunkPaths = true;
            options.filter.excludeHiddenSystem = (request.flags & 1u) != 0;
            options.databasePath = request.databasePath;
            options.onProgress = [out](std::uint64_t scanned) {
                IndexProgress progress;
                progress.scanned = scanned;
                (void)qya::comm::ipc::writeFrame(out, static_cast<std::uint32_t>(MessageType::IndexProgress), encodeIndexProgress(progress));
            };
            try {
                // Elevated helper: restore the local single-file DB and apply USN deltas
                // instead of rescanning every MFT on each window open.
                if (infra::canEnumerateNtfsVolumes()) {
                    infra::MftIndexStoreStats storeStats;
                    std::vector<core::MftVolume> volumes = infra::loadOrBuildMftIndex(options, &storeStats);
                    if (!volumes.empty()) {
                        mftIndex.build(std::move(volumes));
                        useMft = true;
                    }
                }
                if (!useMft) {
                    // Non-elevated fallback: parallel directory walk.
                    dirIndex.build(infra::buildFileIndex(options));
                }
            } catch (...) {
                if (!sendError(out, L"建立文件索引时发生异常")) {
                    return 0;
                }
                break;
            }
            const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
                                     std::chrono::steady_clock::now() - started)
                                     .count();
            hasIndex = true;
            IndexReady ready;
            const std::size_t totalEntries = useMft ? mftIndex.entryCount() : dirIndex.entryCount();
            ready.totalEntries = static_cast<std::uint32_t>(
                std::min<std::size_t>(totalEntries, 0xFFFFFFFFu));
            ready.buildMs = static_cast<std::uint32_t>(std::max<long long>(0, elapsed));
            if (!qya::comm::ipc::writeFrame(out, static_cast<std::uint32_t>(MessageType::IndexReady), encodeIndexReady(ready))) {
                return 0;
            }
            break;
        }
        case MessageType::Search: {
            std::uint32_t requestId = 0;
            std::wstring query;
            std::uint32_t category = 0;
            std::uint32_t requestedMaxResults = 5000;
            std::uint32_t offset = 0;
            if (!decodeSearchRequest(payload, requestId, query, category, requestedMaxResults, offset)) {
                if (!sendError(out, L"搜索请求格式错误")) {
                    return 0;
                }
                break;
            }
            if (!hasIndex) {
                if (!sendError(out, L"搜索服务尚未建立索引")) {
                    return 0;
                }
                break;
            }
            SearchResult result;
            result.requestId = requestId;
            try {
                const std::size_t resultLimit =
                    std::min<std::size_t>(std::max<std::uint32_t>(requestedMaxResults, 100u), 50000u);
                const std::size_t resultOffset = std::min<std::size_t>(offset, 5000000u);
                core::SearchQueryResult found;
                if (useMft) {
                    const core::SearchQuery parsed = core::parseSearchQuery(query);
                    core::FileSizeResolver resolver = [](const std::wstring& path, unsigned long long& size) {
                        WIN32_FILE_ATTRIBUTE_DATA data{};
                        if (GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &data) == FALSE) {
                            return false;
                        }
                        if ((data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0) {
                            return false;
                        }
                        size = (static_cast<unsigned long long>(data.nFileSizeHigh) << 32) |
                               static_cast<unsigned long long>(data.nFileSizeLow);
                        return true;
                    };
                    found = mftIndex.search(parsed, category, resultOffset, resultLimit,
                                            parsed.hasSizeFilter ? &resolver : nullptr);
                } else {
                    found = dirIndex.search(query, category, resultOffset, resultLimit);
                }
                result.totalMatches = found.totalMatches;
                result.entries = std::move(found.entries);
            } catch (...) {
                if (!sendError(out, L"搜索时发生异常")) {
                    return 0;
                }
                break;
            }
            if (!qya::comm::ipc::writeFrame(out, static_cast<std::uint32_t>(MessageType::SearchResult), encodeSearchResult(result))) {
                return 0;
            }
            break;
        }
        case MessageType::Quit: {
            MessageType unused = MessageType::Ack;
            std::vector<std::uint8_t> empty;
            (void)qya::comm::ipc::writeFrame(out, static_cast<std::uint32_t>(unused), empty);
            return 0;
        }
        default:
            if (!sendError(out, L"未知的请求类型")) {
                return 0;
            }
            break;
        }
    }
    return 0;
}

HANDLE connectElevatedPipe(const std::wstring& name, DWORD access)
{
    for (int attempt = 0; attempt < 200; ++attempt) {
        HANDLE pipe = CreateFileW(name.c_str(), access, 0, nullptr, OPEN_EXISTING, 0, nullptr);
        if (pipe != INVALID_HANDLE_VALUE) {
            return pipe;
        }
        Sleep(50);
    }
    return INVALID_HANDLE_VALUE;
}

} // namespace

// Standalone search service process. Owns the full file index and executes queries.
// The UI process starts it on demand and terminates it when the search window closes;
// if it crashes or is force-killed, the assistant's main panel is unaffected.
int main(int argc, char** argv)
{
    // This helper is latency-critical: keep it out of Windows background power
    // throttling (EcoQoS) when launched by the scheduler, otherwise the MFT scan
    // can take twice as long as it does in a foreground benchmark.
    PROCESS_POWER_THROTTLING_STATE throttle{};
    throttle.Version = PROCESS_POWER_THROTTLING_CURRENT_VERSION;
    throttle.ControlMask = PROCESS_POWER_THROTTLING_EXECUTION_SPEED;
    throttle.StateMask = 0;
    SetProcessInformation(GetCurrentProcess(), ProcessPowerThrottling, &throttle, sizeof(throttle));
    SetPriorityClass(GetCurrentProcess(), ABOVE_NORMAL_PRIORITY_CLASS);

    // Diagnostic entry for DB open path (load snapshot + USN incremental).
    if (argc >= 2 && std::strcmp(argv[1], "--benchmark-open") == 0) {
        const auto t0 = std::chrono::steady_clock::now();
        infra::MftIndexStoreStats stats;
        infra::FileIndexBuildOptions options;
        std::vector<core::MftVolume> volumes = infra::loadOrBuildMftIndex(options, &stats);
        const auto t1 = std::chrono::steady_clock::now();
        std::printf("OPEN entries=%zu loadedVolumes=%zu rebuiltVolumes=%zu incremental=%zu loadMs=%u "
                    "updateMs=%u saveMs=%u totalMs=%lld\n",
                    [&] {
                        std::size_t total = 0;
                        for (const core::MftVolume& volume : volumes) {
                            total += volume.entryCount();
                        }
                        return total;
                    }(),
                    stats.loadedVolumes, stats.rebuiltVolumes, stats.incrementalRecords, stats.loadMs,
                    stats.updateMs, stats.saveMs,
                    static_cast<long long>(
                        std::chrono::duration_cast<std::chrono::milliseconds>(t1 - t0).count()));
        return 0;
    }

    // Diagnostic entry used for performance validation from an elevated console.
    if (argc >= 2 && std::strcmp(argv[1], "--benchmark-usn") == 0) {
        const auto t0 = std::chrono::steady_clock::now();
        std::vector<core::MftVolume> volumes = infra::buildMftFileIndex();
        const auto t1 = std::chrono::steady_clock::now();
        for (const core::MftVolume& volume : volumes) {
            std::printf("  volume %ls entries=%zu ioMs=%u parseMs=%u finalizeMs=%u\n", volume.root.c_str(),
                        volume.entryCount(), volume.ioMs, volume.parseMs, volume.finalizeMs);
        }
        std::fflush(stdout);
        core::MftSearchIndex index;
        index.build(std::move(volumes));
        const auto t2 = std::chrono::steady_clock::now();
        core::SearchQueryResult found = index.search(L"chrome", 0, 5000);
        const auto t3 = std::chrono::steady_clock::now();
        std::printf("USN entries=%zu scanMs=%lld buildMs=%lld searchMs=%lld total=%llu returned=%zu\n",
                    index.entryCount(),
                    static_cast<long long>(std::chrono::duration_cast<std::chrono::milliseconds>(t1 - t0).count()),
                    static_cast<long long>(std::chrono::duration_cast<std::chrono::milliseconds>(t2 - t1).count()),
                    static_cast<long long>(std::chrono::duration_cast<std::chrono::milliseconds>(t3 - t2).count()),
                    static_cast<unsigned long long>(found.totalMatches), found.entries.size());
        return 0;
    }

    // Elevated mode: launched by the scheduled task and connects back to the
    // named pipe owned by the assistant UI process (same session).
    if (argc >= 2 && std::strcmp(argv[1], "--elevated") == 0) {
        const std::wstring base = infra::searchServicePipeName();
        // Two unidirectional pipes: one for requests, one for replies. Keeping
        // each handle single-direction avoids blocking reads/writes on the same
        // synchronous pipe object.
        HANDLE requestPipe = connectElevatedPipe(base + L".req", GENERIC_READ);
        if (requestPipe == INVALID_HANDLE_VALUE) {
            return 1;
        }
        HANDLE responsePipe = connectElevatedPipe(base + L".rsp", GENERIC_WRITE);
        if (responsePipe == INVALID_HANDLE_VALUE) {
            CloseHandle(requestPipe);
            return 1;
        }
        const int result = runService(requestPipe, responsePipe);
        CloseHandle(responsePipe);
        CloseHandle(requestPipe);
        return result;
    }

    HANDLE in = GetStdHandle(STD_INPUT_HANDLE);
    HANDLE out = GetStdHandle(STD_OUTPUT_HANDLE);
    if (in == nullptr || in == INVALID_HANDLE_VALUE || out == nullptr || out == INVALID_HANDLE_VALUE) {
        return 1;
    }
    return runService(in, out);
}
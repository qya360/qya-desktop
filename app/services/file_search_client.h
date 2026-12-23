#pragma once

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "search/file_entry.h"
#include "ipc/child_process.h"

namespace app {

// UI-side client of the standalone file search service process. The service is
// launched elevated through a one-time-registered scheduled task and connects
// back over a named pipe, so the helper can stream the NTFS MFT (USN); when
// elevation is declined/unavailable it falls back to a normal child process that
// walks directories in parallel. Destroying the client terminates the helper and
// releases its process memory.
class FileSearchClient {
public:
    enum class EventType {
        IndexProgress,
        IndexReady,
        SearchResult,
        Error,
        Disconnected,
    };

    struct Event {
        EventType type = EventType::Error;
        std::uint32_t requestId = 0;
        std::uint32_t totalEntries = 0;
        std::uint32_t buildMs = 0;
        std::uint64_t scanned = 0;
        std::uint64_t totalMatches = 0;
        std::wstring message;
        std::vector<core::FileEntry> entries;
    };

    FileSearchClient();
    ~FileSearchClient();

    FileSearchClient(const FileSearchClient&) = delete;
    FileSearchClient& operator=(const FileSearchClient&) = delete;

    // Starts connecting in the background; requests queue until the pipe is up.
    bool start(std::wstring& error);
    // Sends Quit, waits briefly, then terminates the helper if it did not exit.
    void stop();
    bool running() const { return connected_.load(); }

    bool requestIndex(std::uint32_t maxEntries = 0, std::uint32_t flags = 0,
                      const std::wstring& databasePath = {});
    bool requestSearch(std::uint32_t requestId, const std::wstring& query, std::uint32_t category,
                       std::uint32_t maxResults = 5000, std::uint32_t offset = 0);
    // Moves all events received since the previous call into `out`.
    void takeEvents(std::vector<Event>& out);

private:
    struct OutgoingFrame {
        std::uint16_t type = 0;
        std::vector<std::uint8_t> payload;
    };

    void connectLoop();
    void writerLoop();
    void readerLoop(void* readHandle);
    void pushEvent(Event event);
    void closePipes(void* requestPipe, void* responsePipe);

    std::wstring helperPath_;
    std::unique_ptr<qya::comm::ipc::ChildProcess> process_;

    mutable std::mutex handlesMutex_;
    void* requestPipe_ = nullptr;
    void* responsePipe_ = nullptr;
    void* readHandle_ = nullptr;
    void* writeHandle_ = nullptr;

    std::thread connectThread_;
    std::thread writerThread_;
    std::thread readerThread_;

    std::atomic<bool> stopping_{ false };
    std::atomic<bool> connected_{ false };
    std::atomic<bool> elevatedConnected_{ false };

    std::mutex writeMutex_;
    std::mutex queueMutex_;
    std::condition_variable queueCv_;
    std::deque<OutgoingFrame> outgoing_;

    mutable std::mutex eventMutex_;
    std::vector<Event> events_;
};

} // namespace app
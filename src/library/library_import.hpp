#pragma once

#include "storage/player_storage.hpp"

#include <atomic>
#include <mutex>
#include <optional>
#include <thread>

namespace xpplayer {

enum class ImportMode { Append, Replace, Restore };

struct ImportRequest {
    ImportMode mode = ImportMode::Append;
    std::vector<std::wstring> sources;
    std::filesystem::path playlistFile;
};

struct ImportProgress {
    std::size_t completed;
    std::size_t total;
    bool readingTags;
    bool cancelling;
};

struct ImportResult {
    ImportMode mode = ImportMode::Append;
    std::vector<Track> tracks;
    SessionPosition position;
    std::size_t skipped = 0;
    std::size_t unreadableTags = 0;
    std::size_t cacheErrors = 0;
    std::error_code error;
    bool cancelled = false;
};

class LibraryImport {
public:
    explicit LibraryImport(std::filesystem::path cacheDirectory);
    ~LibraryImport();
    void start(ImportRequest request);
    bool active() const noexcept { return worker_.joinable(); }
    void cancel();
    void stop();
    ImportProgress progress() const noexcept;
    std::optional<ImportResult> take();

private:
    void run(const ImportRequest& request, std::stop_token stop);

    std::filesystem::path cacheDirectory_;
    std::atomic<std::size_t> completed_{0};
    std::atomic<std::size_t> total_{0};
    std::atomic<bool> readingTags_{false};
    std::mutex resultMutex_;
    std::optional<ImportResult> result_;
    std::jthread worker_;
};

} // namespace xpplayer

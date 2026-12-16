#include "library/library_import.hpp"
#include "library/artwork.hpp"

#include <algorithm>
#include <array>
#include <cwctype>
#include <iterator>
#include <utility>

namespace xpplayer {
namespace fs = std::filesystem;
namespace {

bool supportedAudioPath(const fs::path& path) {
    auto ext = path.extension().wstring();
    std::transform(ext.begin(), ext.end(), ext.begin(), [](wchar_t ch) {
        return static_cast<wchar_t>(std::towlower(ch));
    });
    constexpr std::array<std::wstring_view, 11> extensions = {
        L".mp3", L".m4a", L".mp4", L".aac", L".wav", L".wma", L".flac",
        L".ogg", L".opus", L".aiff", L".aif"
    };
    return std::find(extensions.begin(), extensions.end(), ext) != extensions.end();
}

void collectFolder(const fs::path& root, std::vector<fs::path>& paths, std::size_t& skipped,
                   std::atomic<std::size_t>& completed, std::stop_token stop) {
    std::vector<fs::path> pending{root};
    const fs::directory_iterator end;
    while (!pending.empty() && !stop.stop_requested()) {
        auto directory = std::move(pending.back());
        pending.pop_back();
        std::error_code error;
        fs::directory_iterator entry(directory, error);
        if (error) ++skipped;
        while (entry != end && !stop.stop_requested()) {
            ++completed;
            std::error_code typeError;
            if (entry->is_directory(typeError)) {
                const auto attributes = GetFileAttributesW(entry->path().c_str());
                if (attributes == INVALID_FILE_ATTRIBUTES) ++skipped;
                // Directory junctions can point back into the tree being scanned.
                else if (!(attributes & FILE_ATTRIBUTE_REPARSE_POINT)) pending.push_back(entry->path());
            } else if (!typeError && entry->is_regular_file(typeError) && supportedAudioPath(entry->path())) {
                paths.push_back(entry->path());
            }
            if (typeError) ++skipped;
            entry.increment(error);
            if (error) {
                ++skipped;
                break;
            }
        }
    }
}

} // namespace

LibraryImport::LibraryImport(fs::path cacheDirectory) : cacheDirectory_(std::move(cacheDirectory)) {}
LibraryImport::~LibraryImport() { stop(); }

void LibraryImport::start(ImportRequest request) {
    if (active()) return;
    completed_ = total_ = 0;
    readingTags_ = false;
    worker_ = std::jthread([this, request = std::move(request)](std::stop_token stop) {
        run(request, stop);
    });
}

void LibraryImport::cancel() {
    worker_.request_stop();
}

void LibraryImport::stop() {
    if (!active()) return;
    cancel();
    worker_.join();
    std::lock_guard lock(resultMutex_);
    result_.reset();
}

ImportProgress LibraryImport::progress() const noexcept {
    const auto readingTags = readingTags_.load();
    return {completed_.load(), total_.load(), readingTags, worker_.get_stop_token().stop_requested()};
}

std::optional<ImportResult> LibraryImport::take() {
    std::optional<ImportResult> result;
    {
        std::lock_guard lock(resultMutex_);
        result = std::exchange(result_, std::nullopt);
    }
    if (result) {
        result->cancelled = result->cancelled || worker_.get_stop_token().stop_requested();
        worker_.join();
    }
    return result;
}

void LibraryImport::run(const ImportRequest& request, std::stop_token stop) {
    ImportResult result;
    result.mode = request.mode;
    try {
        PlaylistFile decoded;
        if (!request.playlistFile.empty()) {
            decoded = readPlaylist(request.playlistFile, result.error, stop);
            result.skipped = decoded.invalidLines;
        }
        std::vector<fs::path> paths;
        const auto& sources = request.playlistFile.empty() ? request.sources : decoded.paths;
        for (const auto& value : sources) {
            if (stop.stop_requested() || result.error) break;
            const fs::path path(value);
            std::error_code error;
            if (request.playlistFile.empty() && fs::is_directory(path, error)) {
                std::vector<fs::path> folder;
                collectFolder(path, folder, result.skipped, completed_, stop);
                if (stop.stop_requested()) break;
                std::sort(folder.begin(), folder.end(), [](const fs::path& a, const fs::path& b) {
                    const auto x = a.filename();
                    const auto y = b.filename();
                    return x == y ? a < b : x < y;
                });
                paths.insert(paths.end(), std::make_move_iterator(folder.begin()),
                             std::make_move_iterator(folder.end()));
            } else {
                paths.push_back(path);
                ++completed_;
            }
        }
        total_ = paths.size();
        completed_ = 0;
        readingTags_ = true;
        for (std::size_t i = 0; i < paths.size() && !stop.stop_requested(); ++i) {
            const auto& path = paths[i];
            std::error_code error;
            ++completed_;
            if (!supportedAudioPath(path) || !fs::is_regular_file(path, error)) {
                ++result.skipped;
                continue;
            }
            Track track;
            track.path = path.wstring();
            track.title = fileTitle(track.path);
            const auto size = fs::file_size(path, error);
            if (!error) track.fileSize = size;
            EmbeddedArtwork embedded;
            if (!readTrackMetadata(track, embedded)) ++result.unreadableTags;
            if (stop.stop_requested()) break;
            track.artworkPath = cacheArtwork(cacheDirectory_, embedded, error);
            if (error) ++result.cacheErrors;
            if (track.artworkPath.empty()) track.artworkPath = findFolderArtwork(track.path);
            if (request.mode == ImportMode::Restore && i == decoded.position.selected)
                result.position = {result.tracks.size(), decoded.position.seconds};
            result.tracks.push_back(std::move(track));
        }
    } catch (const std::exception&) {
        result.error = std::make_error_code(std::errc::io_error);
    }
    result.cancelled = stop.stop_requested();
    std::lock_guard lock(resultMutex_);
    result_ = std::move(result);
}

} // namespace xpplayer

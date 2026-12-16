#pragma once

#include "library/metadata_reader.hpp"

#include <windows.h>
#include <objidl.h>
#include <gdiplus.h>
#include <condition_variable>
#include <filesystem>
#include <memory>
#include <mutex>
#include <optional>
#include <thread>

namespace xpplayer {

std::wstring cacheArtwork(const std::filesystem::path& directory, const EmbeddedArtwork& artwork,
                          std::error_code& error);
std::wstring findFolderArtwork(const std::wstring& audioPath);

struct ArtworkResult {
    std::wstring path;
    std::unique_ptr<Gdiplus::Bitmap> bitmap;
    Gdiplus::Status status = Gdiplus::Ok;
    bool manual = false;
};

class ArtworkLoader {
public:
    ArtworkLoader();
    ~ArtworkLoader();
    void request(std::wstring path, std::wstring audioPath = {}, bool manual = false);
    std::optional<ArtworkResult> take();
    void stop();

private:
    struct Request {
        std::wstring path;
        std::wstring audioPath;
        bool manual;
    };
    void run(std::stop_token stop);

    std::mutex mutex_;
    std::condition_variable_any wake_;
    std::optional<Request> request_;
    std::optional<ArtworkResult> result_;
    std::size_t generation_ = 0;
    std::jthread worker_;
};

} // namespace xpplayer

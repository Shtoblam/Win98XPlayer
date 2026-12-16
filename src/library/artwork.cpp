#include "library/artwork.hpp"
#include "storage/player_storage.hpp"

#include <algorithm>
#include <array>
#include <ostream>
#include <sstream>
#include <utility>

namespace xpplayer {
namespace fs = std::filesystem;
namespace {

void decode(ArtworkResult& result) {
    if (result.path.empty()) return;
    Gdiplus::Image image(result.path.c_str());
    result.status = image.GetLastStatus();
    if (result.status != Gdiplus::Ok) return;
    const auto width = static_cast<double>(image.GetWidth());
    const auto height = static_cast<double>(image.GetHeight());
    if (width <= 0 || height <= 0) {
        result.status = Gdiplus::InvalidParameter;
        return;
    }
    const double scale = std::min(1.0, 768.0 / std::max(width, height));
    const auto w = std::max(1, static_cast<int>(width * scale));
    const auto h = std::max(1, static_cast<int>(height * scale));
    auto bitmap = std::make_unique<Gdiplus::Bitmap>(w, h, PixelFormat32bppPARGB);
    Gdiplus::Graphics graphics(bitmap.get());
    result.status = bitmap->GetLastStatus();
    if (result.status == Gdiplus::Ok) result.status = graphics.GetLastStatus();
    if (result.status == Gdiplus::Ok) result.status = graphics.SetInterpolationMode(Gdiplus::InterpolationModeNearestNeighbor);
    if (result.status == Gdiplus::Ok) result.status = graphics.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHalf);
    if (result.status == Gdiplus::Ok) result.status = graphics.Clear(Gdiplus::Color(0, 0, 0, 0));
    if (result.status == Gdiplus::Ok) result.status = graphics.DrawImage(&image, 0, 0, w, h);
    if (result.status == Gdiplus::Ok) result.bitmap = std::move(bitmap);
}

} // namespace

std::wstring cacheArtwork(const fs::path& directory, const EmbeddedArtwork& artwork,
                          std::error_code& error) {
    error.clear();
    if (artwork.data.empty()) return {};
    fs::create_directories(directory, error);
    if (error) return {};

    std::uint64_t hash = 14695981039346656037ull;
    for (const auto byte : artwork.data) hash = (hash ^ byte) * 1099511628211ull;
    std::wostringstream name;
    name << std::hex << hash << L'-' << artwork.data.size();
    if (artwork.mime == L"image/jpeg" || artwork.mime == L"image/jpg") name << L".jpg";
    else if (artwork.mime == L"image/png") name << L".png";
    else if (artwork.mime == L"image/gif") name << L".gif";
    else if (artwork.mime == L"image/bmp") name << L".bmp";
    else name << L".img";

    const auto target = directory / name.str();
    const auto size = fs::file_size(target, error);
    if (!error && size == artwork.data.size()) return target.wstring();
    error = writeFileAtomically(target, [&](std::ostream& out) {
        out.write(reinterpret_cast<const char*>(artwork.data.data()),
                  static_cast<std::streamsize>(artwork.data.size()));
    });
    return error ? std::wstring{} : target.wstring();
}

std::wstring findFolderArtwork(const std::wstring& audioPath) {
    const fs::path audio(audioPath);
    const std::array<std::wstring, 10> candidates = {
        L"cover.jpg", L"folder.jpg", L"front.jpg", L"album.jpg",
        L"cover.png", L"folder.png", L"front.png", L"album.png",
        audio.stem().wstring() + L".jpg", audio.stem().wstring() + L".png"
    };
    for (const auto& candidate : candidates) {
        const auto image = audio.parent_path() / candidate;
        std::error_code error;
        if (fs::is_regular_file(image, error)) return image.wstring();
    }
    return {};
}

ArtworkLoader::ArtworkLoader() : worker_([this](std::stop_token stop) { run(stop); }) {}
ArtworkLoader::~ArtworkLoader() { stop(); }

void ArtworkLoader::request(std::wstring path, std::wstring audioPath, bool manual) {
    {
        std::lock_guard lock(mutex_);
        ++generation_;
        result_.reset();
        request_.emplace(Request{std::move(path), std::move(audioPath), manual});
    }
    wake_.notify_one();
}

std::optional<ArtworkResult> ArtworkLoader::take() {
    std::lock_guard lock(mutex_);
    return std::exchange(result_, std::nullopt);
}

void ArtworkLoader::stop() {
    if (!worker_.joinable()) return;
    worker_.request_stop();
    worker_.join();
}

void ArtworkLoader::run(std::stop_token stop) {
    while (!stop.stop_requested()) {
        std::unique_lock lock(mutex_);
        if (!wake_.wait(lock, stop, [this] { return request_.has_value(); }) || stop.stop_requested()) return;
        auto request = std::exchange(request_, std::nullopt);
        const auto id = generation_;
        lock.unlock();
        ArtworkResult result{std::move(request->path), {}, Gdiplus::Ok, request->manual};
        try {
            decode(result);
            if (!stop.stop_requested() && !result.bitmap && !request->audioPath.empty()) {
                auto fallback = findFolderArtwork(request->audioPath);
                if (!fallback.empty() && fallback != result.path) {
                    result.path = std::move(fallback);
                    result.status = Gdiplus::Ok;
                    decode(result);
                }
            }
        } catch (const std::exception&) {
            result.status = Gdiplus::GenericError;
        }
        lock.lock();
        if (!stop.stop_requested() && id == generation_) result_ = std::move(result);
    }
}

} // namespace xpplayer

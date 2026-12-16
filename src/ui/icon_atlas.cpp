#include "ui/icon_atlas.hpp"

#include <algorithm>
#include <filesystem>
#include <vector>

#include <objidl.h>
#include <gdiplus.h>

namespace xpplayer::ui {
namespace fs = std::filesystem;

namespace {

std::wstring appDataDirectory() {
    wchar_t buffer[MAX_PATH] = {};
    const DWORD length = GetEnvironmentVariableW(L"APPDATA", buffer, MAX_PATH);
    if (length > 0 && length < MAX_PATH) return fs::path(buffer) / L"XP Mini Player";
    return {};
}

std::wstring executableDirectory() {
    wchar_t buffer[32768] = {};
    const DWORD length = GetModuleFileNameW(nullptr, buffer, static_cast<DWORD>(std::size(buffer)));
    if (length == 0 || length >= std::size(buffer)) return {};
    return fs::path(buffer).parent_path().wstring();
}

} // namespace

IconAtlas::~IconAtlas() {
    for (auto& [name, entry] : entries_)
        if (entry.bitmap) DeleteObject(entry.bitmap);
}

std::wstring IconAtlas::defaultIconDirectory() {
    return L"assets\\icons";
}

HBITMAP IconAtlas::loadImage(const std::wstring& path, int& width, int& height) {
    if (GetFileAttributesW(path.c_str()) == INVALID_FILE_ATTRIBUTES) return nullptr;
    Gdiplus::Bitmap source(path.c_str());
    if (source.GetLastStatus() != Gdiplus::Ok) return nullptr;
    const int sourceWidth = static_cast<int>(source.GetWidth());
    const int sourceHeight = static_cast<int>(source.GetHeight());
    if (sourceWidth <= 0 || sourceHeight <= 0) return nullptr;

    // Normalise every texture to a 16x16 32bpp top-down DIB so the renderer can
    // draw it through AlphaBlend at design size regardless of source size
    // (16x16 is used 1:1, 32x32 is sampled nearest-neighbour down to 16x16).
    BITMAPINFO info{};
    info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    info.bmiHeader.biWidth = 16;
    info.bmiHeader.biHeight = -16;
    info.bmiHeader.biPlanes = 1;
    info.bmiHeader.biBitCount = 32;
    info.bmiHeader.biCompression = BI_RGB;
    void* bits = nullptr;
    const HDC screen = GetDC(nullptr);
    HBITMAP dib = CreateDIBSection(screen, &info, DIB_RGB_COLORS, &bits, nullptr, 0);
    ReleaseDC(nullptr, screen);
    if (!dib || !bits) {
        if (dib) DeleteObject(dib);
        return nullptr;
    }
    const HDC memdc = CreateCompatibleDC(nullptr);
    if (!memdc) {
        DeleteObject(dib);
        return nullptr;
    }
    const HGDIOBJ old = SelectObject(memdc, dib);
    Gdiplus::Graphics graphics(memdc);
    graphics.SetCompositingMode(Gdiplus::CompositingModeSourceCopy);
    graphics.SetInterpolationMode(Gdiplus::InterpolationModeNearestNeighbor);
    graphics.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHalf);
    graphics.DrawImage(&source, Gdiplus::Rect(0, 0, 16, 16));
    graphics.Flush();
    SelectObject(memdc, old);
    DeleteDC(memdc);
    width = 16;
    height = 16;
    return dib;
}

void IconAtlas::reload() {
    for (auto& [name, entry] : entries_)
        if (entry.bitmap) DeleteObject(entry.bitmap);
    entries_.clear();
}

const wchar_t* IconAtlas::toolName(Tool which) {
    switch (which) {
        case Tool::Previous: return L"transport_previous";
        case Tool::Play: return L"transport_play";
        case Tool::Pause: return L"transport_pause";
        case Tool::Next: return L"transport_next";
        case Tool::Playlist: return L"toolbar_playlist";
        case Tool::AddTrack: return L"toolbar_add_track";
        case Tool::Artwork: return L"toolbar_artwork";
        case Tool::Info: return L"toolbar_info";
        case Tool::Repeat: return L"toolbar_repeat";
        case Tool::Speaker: return L"toolbar_speaker";
        case Tool::Muted: return L"toolbar_speaker_muted";
    }
    return L"";
}

const IconAtlas::Entry* IconAtlas::find(const std::wstring& name) {
    auto it = entries_.find(name);
    if (it != entries_.end() && it->second.bitmap) return &it->second;
    if (it != entries_.end()) return nullptr; // already tried and missing

    Entry entry;
    std::vector<fs::path> directories;
    const auto appData = appDataDirectory();
    if (!appData.empty()) directories.push_back(fs::path(appData) / L"icons");
    const auto exeDir = executableDirectory();
    if (!exeDir.empty()) directories.push_back(fs::path(exeDir) / L"assets" / L"icons");
    directories.push_back(fs::path(L"assets") / L"icons");

    const std::wstring fileName = name + L".png";
    for (const auto& directory : directories) {
        int width = 0;
        int height = 0;
        if (HBITMAP bitmap = loadImage((directory / fileName).wstring(), width, height)) {
            entry.bitmap = bitmap;
            entry.width = width;
            entry.height = height;
            break;
        }
    }
    auto [inserted, ok] = entries_.emplace(name, entry);
    return ok && inserted->second.bitmap ? &inserted->second : nullptr;
}

bool IconAtlas::drawTexture(HDC dc, const wchar_t* name, RECT dst, bool pressed, bool enabled) {
    if (!dc || !name || *name == L'\0') return false;
    const Entry* entry = find(name);
    if (!entry || !entry->bitmap) return false;
    RECT target = dst;
    if (pressed) {
        target.left += 1;
        target.top += 1;
        target.right += 1;
        target.bottom += 1;
    }
    // Centre the 16x16 texture inside the destination rectangle.
    const int cell = std::min(static_cast<int>(target.right - target.left),
                              static_cast<int>(target.bottom - target.top));
    const int w = std::max(1, cell);
    const int x = target.left + (static_cast<int>(target.right - target.left) - w) / 2;
    const int y = target.top + (static_cast<int>(target.bottom - target.top) - w) / 2;
    const HDC memdc = CreateCompatibleDC(dc);
    if (!memdc) return false;
    const HGDIOBJ old = SelectObject(memdc, entry->bitmap);
    const BLENDFUNCTION blend{AC_SRC_OVER, 0, enabled ? static_cast<BYTE>(255) : static_cast<BYTE>(110), AC_SRC_ALPHA};
    const BOOL ok = AlphaBlend(dc, x, y, w, w, memdc, 0, 0, entry->width, entry->height, blend);
    SelectObject(memdc, old);
    DeleteDC(memdc);
    return ok != FALSE;
}

bool IconAtlas::draw(HDC dc, Caption which, RECT dst, bool pressed) {
    return drawTexture(dc, which == Caption::Minimize ? L"caption_minimize" : L"caption_close", dst, pressed, true);
}

bool IconAtlas::draw(HDC dc, Tool which, RECT dst, bool pressed, bool enabled) {
    return drawTexture(dc, toolName(which), dst, pressed, enabled);
}

} // namespace xpplayer::ui

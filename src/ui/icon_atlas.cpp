#include "ui/icon_atlas.hpp"

#include <algorithm>
#include <array>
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
    if (length > 0 && length < MAX_PATH)
        return (fs::path(buffer) / L"XP Mini Player").wstring();
    return {};
}
std::wstring executableDirectory() {
    wchar_t buffer[32768] = {};
    const DWORD length = GetModuleFileNameW(nullptr, buffer, static_cast<DWORD>(std::size(buffer)));
    if (length == 0 || length >= std::size(buffer)) return {};
    return fs::path(buffer).parent_path().wstring();
}
} // namespace

IconAtlas::~IconAtlas() { reload(); }

std::wstring IconAtlas::defaultIconDirectory() { return L"assets\\icons"; }

HBITMAP IconAtlas::loadImage(const std::wstring& path, int& width, int& height) {
    if (GetFileAttributesW(path.c_str()) == INVALID_FILE_ATTRIBUTES) return nullptr;

    Gdiplus::Bitmap source(path.c_str());
    if (source.GetLastStatus() != Gdiplus::Ok ||
        source.GetWidth() == 0 || source.GetHeight() == 0) return nullptr;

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
    if (screen) ReleaseDC(nullptr, screen);
    if (!dib || !bits) {
        if (dib) DeleteObject(dib);
        return nullptr;
    }

    const HDC memory = CreateCompatibleDC(nullptr);
    if (!memory) {
        DeleteObject(dib);
        return nullptr;
    }
    const HGDIOBJ previous = SelectObject(memory, dib);
    if (!previous || previous == HGDI_ERROR) {
        DeleteDC(memory);
        DeleteObject(dib);
        return nullptr;
    }

    Gdiplus::Graphics graphics(memory);
    if (graphics.GetLastStatus() == Gdiplus::Ok) {
        graphics.SetCompositingMode(Gdiplus::CompositingModeSourceCopy);
        graphics.SetInterpolationMode(Gdiplus::InterpolationModeNearestNeighbor);
        graphics.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHalf);
        graphics.Clear(Gdiplus::Color(0, 0, 0, 0));
        graphics.DrawImage(&source, Gdiplus::Rect(0, 0, 16, 16));
        graphics.Flush();
    }

    SelectObject(memory, previous);
    DeleteDC(memory);
    width = 16;
    height = 16;
    return dib;
}

void IconAtlas::reload() {
    for (auto& [name, entry] : entries_) {
        (void)name;
        if (entry.bitmap) DeleteObject(entry.bitmap);
    }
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
    const auto cached = entries_.find(name);
    if (cached != entries_.end()) return cached->second.bitmap ? &cached->second : nullptr;

    Entry entry;
    std::vector<fs::path> directories;
    const auto appData = appDataDirectory();
    if (!appData.empty()) directories.push_back(fs::path(appData) / L"icons");

    const auto exeDir = executableDirectory();
    if (!exeDir.empty()) directories.push_back(fs::path(exeDir) / L"assets" / L"icons");
    directories.push_back(fs::path(L"assets") / L"icons");

    constexpr std::array<const wchar_t*, 2> extensions{L".png", L".bmp"};
    for (const auto& directory : directories) {
        for (const auto* extension : extensions) {
            int imageWidth = 0;
            int imageHeight = 0;
            const auto path = directory / (name + extension);
            if (HBITMAP bitmap = loadImage(path.wstring(), imageWidth, imageHeight)) {
                entry.bitmap = bitmap;
                entry.width = imageWidth;
                entry.height = imageHeight;
                break;
            }
        }
        if (entry.bitmap) break;
    }

    const auto [inserted, wasInserted] = entries_.emplace(name, entry);
    (void)wasInserted;
    return inserted->second.bitmap ? &inserted->second : nullptr;
}

bool IconAtlas::drawTexture(HDC dc, const wchar_t* name, RECT dst,
                            bool pressed, bool enabled) {
    if (!dc || !name || *name == L'\\0') return false;
    const Entry* entry = find(name);
    if (!entry || !entry->bitmap) return false;

    if (pressed) OffsetRect(&dst, 1, 1);
    const int width = static_cast<int>(dst.right - dst.left);
    const int height = static_cast<int>(dst.bottom - dst.top);
    const int size = std::max(1, std::min(width, height));
    const int x = dst.left + (width - size) / 2;
    const int y = dst.top + (height - size) / 2;

    const HDC memory = CreateCompatibleDC(dc);
    if (!memory) return false;
    const HGDIOBJ previous = SelectObject(memory, entry->bitmap);
    if (!previous || previous == HGDI_ERROR) {
        DeleteDC(memory);
        return false;
    }

    const BLENDFUNCTION blend{AC_SRC_OVER, 0,
        enabled ? static_cast<BYTE>(255) : static_cast<BYTE>(110), AC_SRC_ALPHA};
    const BOOL result = AlphaBlend(dc, x, y, size, size,
                                   memory, 0, 0, entry->width, entry->height, blend);
    SelectObject(memory, previous);
    DeleteDC(memory);
    return result != FALSE;
}

bool IconAtlas::draw(HDC dc, Caption which, RECT dst, bool pressed) {
    const auto* name = which == Caption::Minimize ? L"caption_minimize" : L"caption_close";
    return drawTexture(dc, name, dst, pressed, true);
}
bool IconAtlas::draw(HDC dc, Tool which, RECT dst, bool pressed, bool enabled) {
    return drawTexture(dc, toolName(which), dst, pressed, enabled);
}
bool IconAtlas::draw(HDC dc, Mark which, RECT dst, bool pressed) {
    (void)which;
    return drawTexture(dc, L"menu_check", dst, pressed, true);
}

} // namespace xpplayer::ui

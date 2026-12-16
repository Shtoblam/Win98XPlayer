#pragma once

// Loads optional 16x16 (or 32x32) icon textures from disk so the built-in
// pixel-art icons can be replaced without recompiling.
//
// Lookup order for icon "<name>" (case-insensitive):
//   1. %APPDATA%\XP Mini Player\icons\<name>.png / .bmp
//   2. <folder next to XP Mini Player.exe>\assets\icons\<name>.png / .bmp
//   3. <current working directory>\assets\icons\<name>.png / .bmp
//
// The first 16x16 image found wins; 32x32 files are drawn at 16x16 (the
// renderer uses nearest-neighbour scaling).  Any icon that is missing or
// fails to decode silently falls back to the built-in drawing routine.

#include <windows.h>

#include <cstdint>
#include <string>
#include <unordered_map>

namespace xpplayer::ui {

class IconAtlas {
public:
    ~IconAtlas();
    IconAtlas() = default;
    IconAtlas(const IconAtlas&) = delete;
    IconAtlas& operator=(const IconAtlas&) = delete;

    // 14x14 icons drawn inside the 15x15 caption buttons.
    enum class Caption { Minimize, Close };
    // 16x16 pixel-art icons.
    enum class Tool {
        Previous, Play, Pause, Next, Playlist, AddTrack, Artwork, Info, Repeat, Speaker, Muted
    };

    // Draws the external texture for the icon if present and returns true.
    // Otherwise returns false so the caller can run its built-in routine.
    bool draw(HDC dc, Caption which, RECT dst, bool pressed = false);
    bool draw(HDC dc, Tool which, RECT dst, bool pressed = false, bool enabled = true);

    // Drops every cached texture so edited files on disk are picked up again.
    void reload();

    // "assets\icons" relative to the executable; also documented in README.
    static std::wstring defaultIconDirectory();

private:
    struct Entry {
        HBITMAP bitmap = nullptr;
        int width = 0;
        int height = 0;
    };

    const Entry* find(const std::wstring& name);
    bool drawTexture(HDC dc, const wchar_t* name, RECT dst, bool pressed, bool enabled);
    static HBITMAP loadImage(const std::wstring& path, int& width, int& height);
    static const wchar_t* toolName(Tool which);

    std::unordered_map<std::wstring, Entry> entries_;
};

} // namespace xpplayer::ui

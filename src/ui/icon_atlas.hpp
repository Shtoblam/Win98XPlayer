#pragma once

// Replaceable Win98-style pixel-art icons. Optional PNG/BMP files override the
// built-ins; missing or invalid files fall back to the matching built-in glyph.
//
// Lookup order:
//   1. %APPDATA%\XP Mini Player\icons\<name>.png or .bmp
//   2. <folder beside XP Mini Player.exe>\assets\icons\<name>.png or .bmp
//   3. <current working directory>\assets\icons\<name>.png or .bmp

#include <windows.h>
#include <string>
#include <unordered_map>

namespace xpplayer::ui {
class IconAtlas {
public:
    ~IconAtlas();
    IconAtlas() = default;
    IconAtlas(const IconAtlas&) = delete;
    IconAtlas& operator=(const IconAtlas&) = delete;

    enum class Caption { Minimize, Close };
    enum class Tool { Previous, Play, Pause, Next, Playlist, AddTrack, Artwork, Info, Repeat, Speaker, Muted };

    // Both overloads draw an external image when available, otherwise a built-in glyph.
    bool draw(HDC dc, Caption which, RECT dst, bool pressed = false);
    bool draw(HDC dc, Tool which, RECT dst, bool pressed = false, bool enabled = true);
    void reload();
    static std::wstring defaultIconDirectory();

private:
    struct Entry { HBITMAP bitmap = nullptr; int width = 0; int height = 0; };
    const Entry* find(const std::wstring& name);
    bool drawTexture(HDC dc, const wchar_t* name, RECT dst, bool pressed, bool enabled);
    static HBITMAP loadImage(const std::wstring& path, int& width, int& height);
    static const wchar_t* toolName(Tool which);
    std::unordered_map<std::wstring,Entry> entries_;
};
} // namespace xpplayer::ui

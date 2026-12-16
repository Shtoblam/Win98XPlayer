#pragma once

// Every visible icon is a separate editable 16x16 PNG in assets\\icons.
// The C++ source contains only an image loader and atlas, not icon artwork.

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
    enum class Mark { Check };

    bool draw(HDC dc, Caption which, RECT dst, bool pressed = false);
    bool draw(HDC dc, Tool which, RECT dst, bool pressed = false, bool enabled = true);
    bool draw(HDC dc, Mark which, RECT dst, bool pressed = false);
    void reload();
    static std::wstring defaultIconDirectory();

private:
    struct Entry { HBITMAP bitmap = nullptr; int width = 0; int height = 0; };
    const Entry* find(const std::wstring& name);
    bool drawTexture(HDC dc, const wchar_t* name, RECT dst, bool pressed, bool enabled);
    static HBITMAP loadImage(const std::wstring& path, int& width, int& height);
    static const wchar_t* toolName(Tool which);
    std::unordered_map<std::wstring, Entry> entries_;
};
} // namespace xpplayer::ui

#pragma once

#include "ui/layout.hpp"
#include "ui/icon_atlas.hpp"
#include <array>
#include <cstdint>
#include <optional>
#include <string>

namespace xpplayer {
class Application;
}
namespace Gdiplus {
class Bitmap;
}

namespace xpplayer::ui {

struct Timeline {
    std::int64_t elapsed = 0;
    std::int64_t duration = 0;
    int seek = 0;
    bool operator==(const Timeline&) const = default;
};

struct ImportDisplay {
    std::wstring text;
    int percent = -1;
    bool cancelling = false;
    bool operator==(const ImportDisplay&) const = default;
};

struct View {
    bool playlistVisible = false; // floating playlist window shown
    std::size_t playlistScroll = 0;
    int openMenu = -1;
    int activeMenuRow = -1;
    Control focus = Control::None;
    Timeline timeline;
    std::optional<ImportDisplay> import;
    // Button currently held down by the left mouse button (tactile press state).
    Control pressed = Control::None;
    // Control currently under the pointer; shared by the main and playlist windows.
    Control hovered = Control::None;
    std::array<std::uint8_t, 16> visualizer{};
};

class Canvas {
public:
    ~Canvas();
    Canvas() = default;
    Canvas(const Canvas&) = delete;
    Canvas& operator=(const Canvas&) = delete;

    bool draw(HDC target, const Application& app, const View& view, IconAtlas& atlas,
              Gdiplus::Bitmap* placeholderCover);
    bool present(HDC target, RECT client, RECT viewport) const;

    // Draws the detached playlist into target at fixed width and current client height.
    bool drawPlaylist(HDC target, const Application& app, const View& view,
                      IconAtlas& atlas, int clientHeight) const;

    // Blit the last rendered buffer straight into a back-buffer DC at the given
    // viewport. Used by the double-buffered WM_PAINT/WM_SIZE paint path.
    bool blit(HDC target, RECT client, RECT viewport) const;

private:
    HDC dc_ = nullptr;
    HBITMAP bitmap_ = nullptr;
    HGDIOBJ original_ = nullptr;
};

} // namespace xpplayer::ui

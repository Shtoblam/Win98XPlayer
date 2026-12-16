#pragma once

#include <windows.h>
#include <algorithm>
#include <array>
#include <vector>

namespace xpplayer::ui {

enum Command {
    CmdOpenFiles = 100, CmdAddFolder, CmdSavePlaylist, CmdOpenPlaylist, CmdExit,
    CmdTrackInfo, CmdRemoveCurrent, CmdClearPlaylist, CmdTogglePlaylist, CmdToggleRepeat,
    CmdToggleTopmost, CmdToggleStatus, CmdOpenArtwork, CmdMinimize, CmdShortcuts,
    CmdAbout, CmdAddFiles, CmdToggleShuffle, CmdToggleRepeatTrack, CmdMoveTrackUp, CmdMoveTrackDown
};

struct MenuItem {
    const wchar_t* text;
    int command;
    bool separator = false;
};

inline constexpr std::array menuNames = {L"File", L"Edit", L"View", L"Insert", L"Window", L"Help"};
const std::vector<MenuItem>& menuItems(int index);

enum class Control : long {
    None, File, Edit, View, Insert, Window, Help, Minimize, Close, Seek,
    Previous, PlayPause, Next, Volume, OpenQueue, AddTracks, Artwork, Info,
    Repeat, Mute, CloseQueue, Row1, Row2, Row3, Row4, Row5, QueueAdd, QueueSave,
    QueueClear, CancelImport, Count
};

namespace layout {

inline constexpr int width = 369;
inline constexpr int height = 479;
inline constexpr int playlistRows = 5;
inline constexpr RECT design{0, 0, width, height};
inline constexpr RECT caption{0, 0, width, 22};
inline constexpr RECT seekTrack{26, 341, 343, 348};
inline constexpr RECT volumeTrack{27, 423, 177, 430};
inline constexpr RECT visualizerFrame{196, 400, 356, 445};
inline constexpr RECT visualizerArea{200, 404, 352, 441};
inline constexpr RECT timeline{15, 316, 354, 356};
inline constexpr RECT coverFrame{83, 54, 283, 254};
inline constexpr RECT coverImage{87, 58, 279, 250};
inline constexpr RECT statusPanel{171, 453, 313, 475};
inline constexpr RECT importPanel{19, 224, 350, 249};
inline constexpr RECT importBar{24, 242, 277, 246};

// Transport: three equal-sized buttons (34x30), centred as a group inside
// the shared sunken well. Keep the group geometry derived from the well width.
inline constexpr RECT transportWell{91, 364, 278, 397};
inline constexpr int transportButtonWidth = 34;
inline constexpr int transportButtonHeight = 30;
inline constexpr int transportInset = 3;
inline constexpr int transportGroupLeft =
    transportWell.left + ((transportWell.right - transportWell.left) -
                          transportButtonWidth * 3 + 1) / 2;
inline constexpr int transportButtonTop = 367;

// Floating playlist window. Its width is fixed; only its height changes.
// The list grows vertically while the footer remains pinned to the bottom.
inline constexpr int playlistWidth = 369;
inline constexpr int playlistHeight = 246;
inline constexpr int playlistMinHeight = 213;
inline constexpr RECT playlistCaption{0, 0, playlistWidth, 22};
inline constexpr RECT plClose{326, 3, 344, 19};
inline constexpr int plRowHeight = 30;
inline constexpr int playlistRowHeight = plRowHeight;

inline constexpr RECT playlistListBorder(int clientHeight) {
    return {5, 31, 364, std::max(32, clientHeight - 50)};
}
inline constexpr RECT playlistListArea(int clientHeight) {
    return {7, 33, 362, std::max(34, clientHeight - 52)};
}
inline constexpr RECT playlistActionButton(Control control, int clientHeight) {
    const int top = clientHeight - 39;
    const int bottom = clientHeight - 9;
    switch (control) {
        case Control::QueueAdd: return {6, top, 74, bottom};
        case Control::QueueSave: return {80, top, 148, bottom};
        case Control::QueueClear: return {154, top, 222, bottom};
        default: return {};
    }
}
inline constexpr RECT playlistStatusBounds(int clientHeight) {
    return {230, clientHeight - 38, 360, clientHeight - 10};
}
inline constexpr int playlistVisibleRows(int clientHeight) {
    const auto inner = playlistListArea(clientHeight);
    const int firstRowTop = static_cast<int>(inner.top) + 2;
    const int available = static_cast<int>(inner.bottom) - 2 - firstRowTop;
    return std::max(1, available / plRowHeight);
}
inline constexpr RECT playlistRowBounds(int slot, int clientHeight) {
    const auto inner = playlistListArea(clientHeight);
    const int top = static_cast<int>(inner.top) + 2 + slot * plRowHeight;
    return {inner.left + 2, top, inner.right - 2, top + plRowHeight};
}
static_assert(playlistVisibleRows(playlistHeight) == 5);
static_assert(playlistVisibleRows(playlistMinHeight) == 4);

inline constexpr std::array<RECT, static_cast<std::size_t>(Control::Count)> controls = {{
    {}, {5, 24, 45, 44}, {45, 24, 84, 44}, {84, 24, 130, 44},
    {130, 24, 181, 44}, {181, 24, 239, 44}, {239, 24, 282, 44},
    {330, 4, 346, 20}, {350, 4, 366, 20},
    {20, 336, 350, 354},
    {transportGroupLeft, transportButtonTop,
     transportGroupLeft + transportButtonWidth, transportButtonTop + transportButtonHeight},
    {transportGroupLeft + transportButtonWidth, transportButtonTop,
     transportGroupLeft + transportButtonWidth * 2, transportButtonTop + transportButtonHeight},
    {transportGroupLeft + transportButtonWidth * 2, transportButtonTop,
     transportGroupLeft + transportButtonWidth * 3, transportButtonTop + transportButtonHeight},
    {21, 416, 221, 438},
    {17, 454, 45, 474}, {48, 454, 76, 474}, {79, 454, 107, 474},
    {110, 454, 138, 474}, {141, 454, 169, 474}, {318, 451, 350, 477},
    {17, 293, 351, 315}, {17, 316, 351, 338}, {17, 339, 351, 361},
    {17, 362, 351, 384}, {17, 385, 351, 407},
    {225, 418, 266, 438}, {270, 418, 310, 438}, {314, 418, 351, 438},
    {281, 227, 345, 246}
}};

inline constexpr RECT bounds(Control control) {
    return controls[static_cast<std::size_t>(control)];
}

inline constexpr Control menuControl(int index) {
    return static_cast<Control>(static_cast<long>(Control::File) + index);
}

inline constexpr Control playlistRow(int index) {
    return static_cast<Control>(static_cast<long>(Control::Row1) + index);
}

inline constexpr bool contains(RECT rect, POINT p) {
    return rect.left <= p.x && p.x < rect.right && rect.top <= p.y && p.y < rect.bottom;
}

inline int menuIndex(Control control) {
    return control >= Control::File && control <= Control::Help ?
        static_cast<int>(control) - static_cast<int>(Control::File) : -1;
}

inline RECT popup(int index) {
    constexpr std::array popupWidths = {178, 190, 190, 205, 185, 205};
    const int popupWidth = popupWidths[static_cast<std::size_t>(index)];
    const int x = std::clamp(static_cast<int>(bounds(menuControl(index)).left), 2, width - popupWidth - 2);
    int h = 6;
    for (const auto& item : menuItems(index)) h += item.separator ? 7 : 22;
    return {x, 44, x + popupWidth, 44 + h};
}

inline RECT popupRow(int menu, std::size_t index) {
    const auto area = popup(menu);
    const auto& items = menuItems(menu);
    LONG top = area.top + 4;
    for (std::size_t i = 0; i < index; ++i) top += items[i].separator ? 7 : 22;
    return {area.left + 2, top, area.right - 2, top + (items[index].separator ? 7 : 22)};
}

class Viewport {
public:
    explicit Viewport(RECT client = design, int designWidth = width, int designHeight = height)
        : designWidth_(std::max(1, designWidth)), designHeight_(std::max(1, designHeight)) {
        const auto w = std::max(1L, client.right - client.left);
        const auto h = std::max(1L, client.bottom - client.top);
        const auto drawWidth = std::min(w, std::max(1L, h * designWidth_ / designHeight_));
        const auto drawHeight = std::min(h, std::max(1L, w * designHeight_ / designWidth_));
        const auto left = client.left + (w - drawWidth) / 2;
        const auto top = client.top + (h - drawHeight) / 2;
        area = {left, top, left + drawWidth, top + drawHeight};
    }

    [[nodiscard]] POINT point(POINT client) const {
        const auto x = (client.x - area.left) * designWidth_;
        const auto y = (client.y - area.top) * designHeight_;
        const auto w = area.right - area.left;
        const auto h = area.bottom - area.top;
        return {x >= 0 ? x / w : (x - w + 1) / w, y >= 0 ? y / h : (y - h + 1) / h};
    }

    [[nodiscard]] RECT pixels(RECT rect) const {
        const auto w = area.right - area.left;
        const auto h = area.bottom - area.top;
        return {area.left + rect.left * w / designWidth_, area.top + rect.top * h / designHeight_,
                area.left + (rect.right * w + designWidth_ - 1) / designWidth_,
                area.top + (rect.bottom * h + designHeight_ - 1) / designHeight_};
    }

    RECT area{};

private:
    int designWidth_;
    int designHeight_;
};

} // namespace layout
} // namespace xpplayer::ui

#include "ui/renderer.hpp"
#include "ui/icon_atlas.hpp"
#include "app/application.hpp"

#include <algorithm>
#include <cstdint>
#include <memory>

#include <windowsx.h>

namespace xpplayer::ui {

const std::vector<MenuItem>& menuItems(int index) {
    static const std::vector<MenuItem> file = {
        {L"Open track(s)...", CmdOpenFiles},
        {L"Add folder...", CmdAddFolder},
        {L"Save playlist...", CmdSavePlaylist},
        {L"Open playlist...", CmdOpenPlaylist},
        {L"", 0, true},
        {L"Exit", CmdExit}
    };
    static const std::vector<MenuItem> edit = {
        {L"Track information...", CmdTrackInfo},
        {L"Remove current track", CmdRemoveCurrent},
        {L"Move track up", CmdMoveTrackUp},
        {L"Move track down", CmdMoveTrackDown},
        {L"", 0, true},
        {L"Clear playlist", CmdClearPlaylist}
    };
    static const std::vector<MenuItem> view = {
        {L"Playlist", CmdTogglePlaylist},
        {L"Shuffle", CmdToggleShuffle},
        {L"Repeat track", CmdToggleRepeatTrack},
        {L"Repeat playlist", CmdToggleRepeat},
        {L"Always on top", CmdToggleTopmost},
        {L"Show status bar", CmdToggleStatus}
    };
    static const std::vector<MenuItem> insert = {
        {L"Add track(s)...", CmdAddFiles},
        {L"Add folder...", CmdAddFolder},
        {L"Change album artwork...", CmdOpenArtwork}
    };
    static const std::vector<MenuItem> window = {
        {L"Minimize", CmdMinimize}
    };
    static const std::vector<MenuItem> help = {
        {L"Keyboard shortcuts", CmdShortcuts},
        {L"About XP Mini Player", CmdAbout}
    };
    static const std::vector<MenuItem> empty;
    switch (index) {
        case 0: return file;
        case 1: return edit;
        case 2: return view;
        case 3: return insert;
        case 4: return window;
        case 5: return help;
        default: return empty;
    }
}

namespace {

// Windows 98 system palette.
constexpr COLORREF kFace = RGB(192, 192, 192);
constexpr COLORREF kNavy = RGB(0, 0, 128);
constexpr COLORREF kText = RGB(0, 0, 0);
constexpr COLORREF kShadow = RGB(128, 128, 128);
constexpr COLORREF kDark = RGB(0, 0, 0);
constexpr COLORREF kWhite = RGB(255, 255, 255);
constexpr COLORREF kLight = RGB(223, 223, 223);
constexpr COLORREF kTitleStart = RGB(0, 0, 128);
constexpr COLORREF kTitleEnd = RGB(16, 132, 208);
constexpr COLORREF kActiveFill = RGB(255, 255, 255);
constexpr COLORREF kActiveInk = RGB(0, 0, 0);
constexpr COLORREF kDisabledInk = RGB(128, 128, 128);
constexpr COLORREF kInsetFace = RGB(176, 176, 176);
constexpr COLORREF kHoverFace = RGB(176, 176, 176);
constexpr COLORREF kSelectedFace = RGB(160, 160, 160);
constexpr wchar_t kUiFont[] = L"Tahoma";

using GdiObject = std::unique_ptr<std::remove_pointer_t<HGDIOBJ>, decltype(&DeleteObject)>;

struct SelectedObject {
    SelectedObject(HDC dc, HGDIOBJ object) : dc(dc), previous(object ? SelectObject(dc, object) : nullptr) {
        if (!previous || previous == HGDI_ERROR) OutputDebugStringW(L"XP Mini Player: GDI selection failed.\n");
    }
    ~SelectedObject() {
        if (previous && previous != HGDI_ERROR) SelectObject(dc, previous);
    }
    SelectedObject(const SelectedObject&) = delete;
    SelectedObject& operator=(const SelectedObject&) = delete;

    HDC dc;
    HGDIOBJ previous;
};

void drawLine(HDC dc, int x1, int y1, int x2, int y2, COLORREF color) {
    const SelectedObject pen(dc, GetStockObject(DC_PEN));
    if (SetDCPenColor(dc, color) == CLR_INVALID || !MoveToEx(dc, x1, y1, nullptr) ||
        !LineTo(dc, x2, y2)) OutputDebugStringW(L"XP Mini Player: GDI line failed.\n");
}

void fillRect(HDC dc, RECT rect, COLORREF color) {
    if (SetDCBrushColor(dc, color) == CLR_INVALID ||
        !FillRect(dc, &rect, static_cast<HBRUSH>(GetStockObject(DC_BRUSH))))
        OutputDebugStringW(L"XP Mini Player: GDI fill failed.\n");
}

void fillInset(HDC dc, RECT rect, int inset, COLORREF color) {
    rect.left += inset;
    rect.top += inset;
    rect.right -= inset;
    rect.bottom -= inset;
    if (rect.right > rect.left && rect.bottom > rect.top) fillRect(dc, rect, color);
}

// 1px classic Win98 bevel: white/light top-left, shadow/black bottom-right.
// `flat` gives a 1px etched line (group boxes, separator grooves).
// `pressed` swaps the edges and darkens the face for button-down state.
void drawEdge(HDC dc, RECT r, COLORREF topLeft, COLORREF bottomRight, bool flat = false) {
    const int x1 = r.left;
    const int y1 = r.top;
    const int x2 = r.right - 1;
    const int y2 = r.bottom - 1;
    if (flat) {
        drawLine(dc, x1, y1, x2, y1, topLeft);
        drawLine(dc, x1, y1, x1, y2, topLeft);
        drawLine(dc, x1, y2, x2, y2, bottomRight);
        drawLine(dc, x2, y1, x2, y2, bottomRight);
        return;
    }
    drawLine(dc, x1, y1, x2, y1, topLeft);
    drawLine(dc, x1, y1, x1, y2, topLeft);
    drawLine(dc, x1, y2, x2, y2, bottomRight);
    drawLine(dc, x2, y1, x2, y2, bottomRight);
}

// 2px Win98 3D frame: outer highlight/shadow pair + inner light/dark pair.
void drawBevel(HDC dc, RECT r, bool pressed = false) {
    const COLORREF outerTL = pressed ? kShadow : kWhite;
    const COLORREF outerBR = pressed ? kWhite : kShadow;
    const COLORREF innerTL = pressed ? kDark : kLight;
    const COLORREF innerBR = pressed ? kLight : kDark;
    drawEdge(dc, r, outerTL, outerBR);
    RECT inner{r.left + 1, r.top + 1, r.right - 1, r.bottom - 1};
    drawEdge(dc, inner, innerTL, innerBR);
}

// 2px sunken well (text fields, status box, slider grooves, album frame).
void drawSunken(HDC dc, RECT r) {
    drawEdge(dc, r, kShadow, kWhite);
    drawEdge(dc, {r.left + 1, r.top + 1, r.right - 1, r.bottom - 1}, kDark, kLight);
}

void drawRaised(HDC dc, RECT r) {
    drawBevel(dc, r);
}

void drawText(HDC dc, const std::wstring& value, RECT rect, int height,
              bool bold = false, UINT format = DT_SINGLELINE | DT_CENTER | DT_VCENTER,
              COLORREF color = kText, const wchar_t* face = kUiFont, bool underline = false) {
    if (value.empty()) return;
    const GdiObject font(CreateFontW(height, 0, 0, 0, bold ? FW_BOLD : FW_NORMAL,
        underline ? TRUE : FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
        NONANTIALIASED_QUALITY, DEFAULT_PITCH | FF_DONTCARE, face), DeleteObject);
    const SelectedObject selected(dc, font.get());
    if (!SetBkMode(dc, TRANSPARENT) || SetTextColor(dc, color) == CLR_INVALID ||
        !DrawTextW(dc, value.c_str(), static_cast<int>(value.size()), &rect, format | DT_NOPREFIX))
        OutputDebugStringW(L"XP Mini Player: GDI text failed.\n");
}

// Smooth horizontal Win98 title-bar gradient: #000080 on the left to #1084D0
// on the right. Each pixel column gets its own interpolated colour so the
// ramp stays continuous at any title-bar width.
void drawTitleBar(HDC dc, RECT rect) {
    const int w = static_cast<int>(rect.right - rect.left);
    const int h = static_cast<int>(rect.bottom - rect.top);
    if (w <= 0 || h <= 0) return;

    // 24bpp DIB strip: 4 bytes per pixel, rows bottom-up, no padding (w*4 is aligned).
    BITMAPINFO info{};
    info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    info.bmiHeader.biWidth = w;
    info.bmiHeader.biHeight = -h;
    info.bmiHeader.biPlanes = 1;
    info.bmiHeader.biBitCount = 32;
    info.bmiHeader.biCompression = BI_RGB;
    void* bits = nullptr;
    const HDC memdc = CreateCompatibleDC(dc);
    if (!memdc) return;
    HBITMAP dib = CreateDIBSection(memdc, &info, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (!dib || !bits) {
        DeleteDC(memdc);
        if (dib) DeleteObject(dib);
        return;
    }
    const HGDIOBJ old = SelectObject(memdc, dib);
    auto* pixels = static_cast<std::uint32_t*>(bits);
    const int r0 = static_cast<int>(kTitleStart & 0xFFu), r1 = static_cast<int>(kTitleEnd & 0xFFu);
    const int g0 = static_cast<int>((kTitleStart >> 8) & 0xFFu), g1 = static_cast<int>((kTitleEnd >> 8) & 0xFFu);
    const int b0 = static_cast<int>((kTitleStart >> 16) & 0xFFu), b1 = static_cast<int>((kTitleEnd >> 16) & 0xFFu);
    const int span = std::max(1, w - 1);
    for (int i = 0; i < w; ++i) {
        const auto r = static_cast<std::uint32_t>(r0 + (r1 - r0) * i / span);
        const auto g = static_cast<std::uint32_t>(g0 + (g1 - g0) * i / span);
        const auto b = static_cast<std::uint32_t>(b0 + (b1 - b0) * i / span);
        const std::uint32_t pixel = (r << 16) | (g << 8) | b; // BI_RGB 32bpp: 0x00RRGGBB
        for (int y = 0; y < h; ++y) pixels[static_cast<std::size_t>(y) * w + i] = pixel;
    }
    GdiFlush();
    BitBlt(dc, rect.left, rect.top, w, h, memdc, 0, 0, SRCCOPY);
    SelectObject(memdc, old);
    DeleteObject(dib);
    DeleteDC(memdc);
}

void drawCaptionButton(HDC dc, IconAtlas& atlas, RECT rect, IconAtlas::Caption which,
                       bool pressed, bool hovered) {
    fillRect(dc, rect, hovered ? kHoverFace : kFace);
    drawBevel(dc, rect, pressed);
    atlas.draw(dc, which, {rect.left + 1, rect.top + 1, rect.right - 1, rect.bottom - 1}, pressed);
}
void drawTransportButton(HDC dc, IconAtlas& atlas, RECT rect, IconAtlas::Tool tool,
                         bool pressed, bool hovered) {
    fillRect(dc, rect, hovered ? kHoverFace : kFace);
    drawBevel(dc, rect, pressed);
    const int cx = (rect.left + rect.right) / 2, cy = (rect.top + rect.bottom) / 2;
    atlas.draw(dc, tool, {cx - 8, cy - 8, cx + 8, cy + 8}, pressed, true);
}
void drawSlider(HDC dc, RECT track, int value, bool volume, bool enabled) {
    // 2px sunken groove with a bright lower lip; the 4px channel is face colored.
    drawSunken(dc, track);
    fillInset(dc, track, 2, kFace);
    const int cy = track.top + (track.bottom - track.top) / 2;
    drawLine(dc, track.left + 2, cy, track.right - 3, cy, kShadow);
    drawLine(dc, track.left + 2, cy + 1, track.right - 3, cy + 1, kWhite);
    const int usable = std::max(1, static_cast<int>(track.right - track.left) - 10);
    const int t = std::clamp(value, 0, 1000);
    const int x = track.left + 5 + usable * t / 1000;
    if (!volume && t > 0) {
        fillRect(dc, {track.left + 2, cy, x, cy + 2}, kDark);
    }
    const int ty = track.top + (track.bottom - track.top - 11) / 2;
    RECT thumb{x - 5, ty, x + 6, ty + 11};
    if (thumb.left < track.left) thumb = {track.left, ty, track.left + 11, ty + 11};
    if (thumb.right > track.right) thumb = {track.right - 11, ty, track.right, ty + 11};
    fillRect(dc, thumb, kFace);
    drawRaised(dc, thumb);
    if (enabled && !volume) {
        fillRect(dc, {x, thumb.top + 3, x + 1, thumb.bottom - 3}, kShadow);
    }
}

void drawToolbarIcon(HDC dc, IconAtlas& atlas, RECT rect, IconAtlas::Tool tool,
                     bool pressed, bool enabled, bool hovered, bool active) {
    const auto face = active ? kSelectedFace : hovered ? kHoverFace : kFace;
    fillRect(dc, rect, face);
    drawBevel(dc, rect, pressed || active);
    const int cx = (rect.left + rect.right) / 2, cy = (rect.top + rect.bottom) / 2;
    atlas.draw(dc, tool, {cx - 8, cy - 8, cx + 8, cy + 8}, pressed, enabled);
    if (active)
        atlas.draw(dc, IconAtlas::Mark::Check,
                   {rect.right - 12, rect.bottom - 11, rect.right - 3, rect.bottom - 2});
}
void drawSpeaker(HDC dc, IconAtlas& atlas, RECT rect, bool muted, bool pressed, bool hovered) {
    fillRect(dc, rect, hovered ? kHoverFace : kFace);
    drawBevel(dc, rect, pressed);
    const int cx = (rect.left + rect.right) / 2, cy = (rect.top + rect.bottom) / 2;
    atlas.draw(dc, muted ? IconAtlas::Tool::Muted : IconAtlas::Tool::Speaker,
               {cx - 8, cy - 8, cx + 8, cy + 8}, pressed, true);
}
bool menuChecked(int command, const Application& app, const View& view) {
    const auto& prefs = app.preferences();
    switch (command) {
        case CmdToggleRepeat: return prefs.repeat == RepeatMode::Playlist;
        case CmdToggleRepeatTrack: return prefs.repeat == RepeatMode::Track;
        case CmdToggleShuffle: return app.playlist().shuffled();
        case CmdTogglePlaylist: return view.playlistVisible;
        case CmdToggleTopmost: return prefs.alwaysOnTop;
        case CmdToggleStatus: return prefs.showStatus;
        default: return false;
    }
}

void drawMenuBar(HDC dc, const View& view, IconAtlas& atlas) {
    // The menu strip is a raised block of its own rather than a flat row
    // separated from the player by a single etched line.
    const RECT panel{0, 22, layout::width, 46};
    fillRect(dc, panel, kFace);
    drawRaised(dc, panel);

    for (int i = 0; i < static_cast<int>(menuNames.size()); ++i) {
        const auto control = layout::menuControl(i);
        const RECT r = layout::bounds(control);
        const bool selected = i == view.openMenu;
        const bool hovered = control == view.hovered;
        if (selected || hovered) {
            fillRect(dc, r, selected ? kSelectedFace : kHoverFace);
            if (selected) drawSunken(dc, r);
            else drawBevel(dc, r);
        }
        const RECT label{r.left + 2, r.top + 1, r.right - (selected ? 9 : 2), r.bottom - 1};
        drawText(dc, menuNames[static_cast<std::size_t>(i)], label,
                 10, false, DT_SINGLELINE | DT_VCENTER | DT_CENTER, kText, kUiFont);
        if (selected)
            atlas.draw(dc, IconAtlas::Mark::Check, {r.right - 10, r.top + 6, r.right - 2, r.top + 14});
    }
}

void drawPopup(HDC dc, const Application& app, const View& view, IconAtlas& atlas) {
    const auto popup = layout::popup(view.openMenu);
    fillRect(dc, {popup.left + 2, popup.top + 2, popup.right + 3, popup.bottom + 3}, kShadow);
    fillRect(dc, popup, kFace);
    drawRaised(dc, popup);
    const auto& items = menuItems(view.openMenu);
    for (std::size_t i = 0; i < items.size(); ++i) {
        const auto row = layout::popupRow(view.openMenu, i);
        const auto& item = items[i];
        if (item.separator) {
            drawLine(dc, popup.left + 6, row.top + 3, popup.right - 6, row.top + 3, kShadow);
            drawLine(dc, popup.left + 6, row.top + 4, popup.right - 6, row.top + 4, kWhite);
            continue;
        }
        const bool active = view.activeMenuRow == static_cast<int>(i);
        if (active) {
            fillRect(dc, row, kHoverFace);
            drawBevel(dc, row, true);
        }
        const auto color = kText;
        if (menuChecked(item.command, app, view))
            atlas.draw(dc, IconAtlas::Mark::Check,
                       {popup.left + 5, row.top + 6, popup.left + 17, row.bottom - 6});
        drawText(dc, item.text, {popup.left + 22, row.top, popup.right - 5, row.bottom}, 11,
                 false, DT_SINGLELINE | DT_VCENTER | DT_LEFT, color, kUiFont);
    }
}

void drawButton(HDC dc, Control control, const wchar_t* label, int size, bool bold = false,
                bool pressed = false, bool hovered = false) {
    const auto r = layout::bounds(control);
    fillRect(dc, r, hovered ? kHoverFace : kFace);
    drawBevel(dc, r, pressed);
    drawText(dc, label, {r.left, r.top + (pressed ? 1 : 0), r.right, r.bottom + (pressed ? 1 : 0)},
             size, bold, DT_SINGLELINE | DT_CENTER | DT_VCENTER, kText, kUiFont);
}

// Floating playlist: fixed-width layout with a vertically expanding list.
struct PlaylistButton {
    Control control;
    RECT rect;
    const wchar_t* label;
};

std::array<PlaylistButton, 4> playlistControls(int height) {
    return {{
        {Control::CloseQueue, layout::plClose, L""},
        {Control::QueueAdd, layout::playlistActionButton(Control::QueueAdd, height), L"Add"},
        {Control::QueueSave, layout::playlistActionButton(Control::QueueSave, height), L"Save"},
        {Control::QueueClear, layout::playlistActionButton(Control::QueueClear, height), L"Clear"}
    }};
}

void drawPlaylistButton(HDC dc, IconAtlas& atlas, RECT r, const wchar_t* label,
                        bool pressed, bool hovered) {
    fillRect(dc, r, hovered ? kHoverFace : kFace);
    drawBevel(dc, r, pressed);
    if (*label == L'\0') {
        atlas.draw(dc, IconAtlas::Caption::Close,
                   {r.left + 1, r.top + 1, r.right - 1, r.bottom - 1}, pressed);
        return;
    }
    drawText(dc, label, {r.left, r.top + (pressed ? 1 : 0), r.right, r.bottom + (pressed ? 1 : 0)},
             10, false, DT_SINGLELINE | DT_CENTER | DT_VCENTER, kText, kUiFont);
}

void drawPlaylistWindow(HDC dc, const Playlist& list, const View& view, IconAtlas& atlas, int clientHeight) {
    const int height = std::max(layout::playlistMinHeight, clientHeight);
    const RECT area{0, 0, layout::playlistWidth, height};
    fillRect(dc, area, kFace);

    drawTitleBar(dc, layout::playlistCaption);
    drawText(dc, L"Playlist", {8, 1, 300, 21}, 11, true,
             DT_SINGLELINE | DT_VCENTER | DT_LEFT | DT_END_ELLIPSIS | DT_NOPREFIX, kWhite, kUiFont);
    drawPlaylistButton(dc, atlas, layout::plClose, L"", view.pressed == Control::CloseQueue,
                       view.hovered == Control::CloseQueue);

    const auto border = layout::playlistListBorder(height);
    drawSunken(dc, border);
    const auto inner = layout::playlistListArea(height);
    fillInset(dc, inner, 1, kFace);
    if (list.empty()) {
        drawText(dc, L"The playlist is empty.", {inner.left, inner.top, inner.right, inner.bottom},
                 11, false, DT_SINGLELINE | DT_CENTER | DT_VCENTER, kShadow, kUiFont);
    } else {
        const int rows = layout::playlistVisibleRows(height);
        for (int slot = 0; slot < rows; ++slot) {
            const auto index = view.playlistScroll + static_cast<std::size_t>(slot);
            if (index >= list.size()) break;
            const RECT row = layout::playlistRowBounds(slot, height);
            if (row.bottom > inner.bottom - 1) break;
            const auto& track = list.tracks()[index];
            const bool current = list.current() == index;
            if (current) fillRect(dc, row, kNavy);
            auto text = std::to_wstring(index + 1) + L". " + track.title;
            const auto artist = trackArtist(&track);
            if (artist != L"Unknown artist") text += L"  -  " + artist;
            if (track.durationSeconds > 0) text += L"  [" + formatTime(track.durationSeconds) + L"]";
            drawText(dc, text, {row.left + 6, row.top, row.right - 5, row.bottom}, 11, current,
                     DT_SINGLELINE | DT_VCENTER | DT_LEFT | DT_END_ELLIPSIS | DT_NOPREFIX,
                     current ? kWhite : kText, kUiFont);
        }
    }

    drawText(dc, std::to_wstring(list.size()) + (list.size() == 1 ? L" track" : L" tracks"),
             layout::playlistStatusBounds(height), 10, false,
             DT_SINGLELINE | DT_VCENTER | DT_RIGHT | DT_END_ELLIPSIS | DT_NOPREFIX, kText, kUiFont);
    for (const auto& button : playlistControls(height)) {
        if (button.control == Control::CloseQueue) continue;
        drawPlaylistButton(dc, atlas, button.rect, button.label, view.pressed == button.control,
                           view.hovered == button.control);
    }
}
void drawCover(HDC dc, Gdiplus::Bitmap* bitmap, Gdiplus::Bitmap* placeholder) {
    const auto frame = layout::coverFrame;
    const auto inner = layout::coverImage;
    fillRect(dc, frame, kFace);
    drawSunken(dc, frame);
    fillInset(dc, frame, 2, kFace);
    fillRect(dc, inner, RGB(32, 32, 32));
    drawSunken(dc, inner);
    auto* artwork = bitmap ? bitmap : placeholder;
    if (artwork) {
        const auto imageWidth = static_cast<double>(artwork->GetWidth());
        const auto imageHeight = static_cast<double>(artwork->GetHeight());
        if (imageWidth > 0 && imageHeight > 0) {
            const int width = inner.right - inner.left - 4;
            const int height = inner.bottom - inner.top - 4;
            const double scale = std::min(static_cast<double>(width) / imageWidth,
                                          static_cast<double>(height) / imageHeight);
            const int w = std::max(1, static_cast<int>(imageWidth * scale));
            const int h = std::max(1, static_cast<int>(imageHeight * scale));
            const int x = static_cast<int>(inner.left + 2 + (width - w) / 2);
            const int y = static_cast<int>(inner.top + 2 + (height - h) / 2);
            Gdiplus::Graphics graphics(dc);
            if (graphics.SetInterpolationMode(Gdiplus::InterpolationModeNearestNeighbor) == Gdiplus::Ok &&
                graphics.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHalf) == Gdiplus::Ok &&
                graphics.DrawImage(artwork, x, y, w, h) == Gdiplus::Ok) return;
            OutputDebugStringW(L"XP Mini Player: GDI+ cover render failed.\n");
        }
    }
    // Last-resort vector fallback if the bundled image is missing.
    fillRect(dc, {112, 82, 254, 226}, RGB(24, 48, 72));
    drawBevel(dc, {112, 82, 254, 226});
    fillRect(dc, {138, 108, 228, 198}, RGB(192, 192, 192));
    drawSunken(dc, {138, 108, 228, 198});
    fillRect(dc, {180, 118, 188, 176}, RGB(0, 0, 128));
    fillRect(dc, {164, 170, 180, 184}, RGB(0, 0, 128));
    fillRect(dc, {188, 128, 196, 184}, RGB(0, 0, 128));
    fillRect(dc, {196, 180, 211, 194}, RGB(0, 0, 128));
}

void drawVisualizer(HDC dc, const std::array<std::uint8_t, 16>& levels) {
    drawSunken(dc, layout::visualizerFrame);
    fillRect(dc, layout::visualizerArea, RGB(16, 24, 24));
    constexpr int barWidth = 7, barGap = 2, totalWidth = 16 * barWidth + 15 * barGap;
    const int left = layout::visualizerArea.left +
        (static_cast<int>(layout::visualizerArea.right - layout::visualizerArea.left) - totalWidth) / 2;
    const int bottom = static_cast<int>(layout::visualizerArea.bottom) - 3;
    constexpr int maxHeight = 28;
    for (int i = 0; i < 16; ++i) {
        const double position = static_cast<double>(i) / 15.0;
        const int red = position < 0.5 ? static_cast<int>(510.0 * position) : 255;
        const int green = position < 0.5 ? 220 :
            static_cast<int>(220.0 * (1.0 - (position - 0.5) * 2.0));
        const COLORREF color = RGB(std::clamp(red, 0, 255), std::clamp(green, 0, 255), 0);
        const int height = std::clamp(
            static_cast<int>(levels[static_cast<std::size_t>(i)]) * maxHeight / 30, 0, maxHeight);
        if (height <= 0) continue;
        const int x = left + i * (barWidth + barGap);
        fillRect(dc, {x, bottom - height, x + barWidth, bottom}, color);
    }
}

void drawImport(HDC dc, const ImportDisplay& progress, const View& view) {
    fillRect(dc, layout::importPanel, kFace);
    drawRaised(dc, layout::importPanel);
    drawText(dc, progress.text, {25, 227, 277, 241}, 10, false,
             DT_SINGLELINE | DT_VCENTER | DT_LEFT | DT_END_ELLIPSIS, kText, kUiFont);
    auto bar = layout::importBar;
    drawSunken(dc, bar);
    fillInset(dc, bar, 2, kFace);
    if (progress.percent > 0) {
        auto fill = bar;
        fill.right = fill.left + 2 + (fill.right - fill.left - 4) * progress.percent / 100;
        fillInset(dc, fill, 2, kNavy);
    }
    drawButton(dc, Control::CancelImport, progress.cancelling ? L"Wait..." : L"Cancel", 10, false,
               view.pressed == Control::CancelImport, view.hovered == Control::CancelImport);
}

void render(HDC dc, const Application& app, const View& view, IconAtlas& atlas,
            Gdiplus::Bitmap* placeholderCover) {
    fillRect(dc, layout::design, kFace);
    const auto pressed = [&](Control control) { return view.pressed == control; };
    const auto hovered = [&](Control control) { return view.hovered == control; };

    // Title bar: blue gradient (#000080 -> #1084D0) across the full width, behind
    // the caption and the two window buttons (Minimize, Close).  Maximize is
    // intentionally not offered.
    drawTitleBar(dc, {0, 0, layout::width, layout::caption.bottom});
    const auto* current = app.playlist().currentTrack();
    const auto captionText = current ? L"-" + current->title + L"*" : L"-Now playing*";
    drawText(dc, captionText, {20, 2, 322, layout::caption.bottom}, 11, true,
             DT_SINGLELINE | DT_VCENTER | DT_LEFT | DT_END_ELLIPSIS | DT_NOPREFIX, kWhite, kUiFont);
    drawCaptionButton(dc, atlas, layout::bounds(Control::Minimize), IconAtlas::Caption::Minimize,
                      pressed(Control::Minimize), hovered(Control::Minimize));
    drawCaptionButton(dc, atlas, layout::bounds(Control::Close), IconAtlas::Caption::Close,
                      pressed(Control::Close), hovered(Control::Close));

    drawMenuBar(dc, view, atlas);
    drawCover(dc, app.cover(), placeholderCover);

    // Original XP proportions, with non-antialiased Tahoma metrics.
    const auto titleText = current && !current->title.empty() ? current->title : L"No track loaded";
    drawText(dc, titleText, {15, 251, 354, 277}, 18, true,
             DT_SINGLELINE | DT_VCENTER | DT_CENTER | DT_END_ELLIPSIS | DT_NOPREFIX, kText, kUiFont);
    const std::wstring artist = trackArtist(current);
    drawText(dc, artist, {15, 278, 354, 295}, 11, true,
             DT_SINGLELINE | DT_VCENTER | DT_CENTER | DT_END_ELLIPSIS | DT_NOPREFIX, kText, kUiFont);
    drawText(dc, current && !current->album.empty() ? current->album : L"Unknown album",
             {15, 295, 354, 310}, 10, false,
             DT_SINGLELINE | DT_VCENTER | DT_CENTER | DT_END_ELLIPSIS | DT_NOPREFIX, kText, kUiFont, true);

    // Timeline.
    drawText(dc, formatTime(static_cast<double>(view.timeline.elapsed)), {22, 314, 90, 332}, 10, false,
             DT_SINGLELINE | DT_VCENTER | DT_LEFT, kText, kUiFont);
    drawText(dc, formatTime(static_cast<double>(view.timeline.duration)), {276, 314, 345, 332}, 10, false,
             DT_SINGLELINE | DT_VCENTER | DT_RIGHT, kText, kUiFont);
    drawSlider(dc, layout::seekTrack, view.timeline.seek, false, app.duration() > 0);

    // Transport: three equal buttons centred inside a recessed well.
    // [Previous] [Play / Pause] [Next]; the middle icon follows playback.
    {
        const RECT well = layout::transportWell;
        drawSunken(dc, well);
        fillInset(dc, well, 2, kFace);
        const bool playing = app.playbackActive() && !app.playbackPaused();
        drawTransportButton(dc, atlas, layout::bounds(Control::Previous), IconAtlas::Tool::Previous,
                            pressed(Control::Previous), hovered(Control::Previous));
        drawTransportButton(dc, atlas, layout::bounds(Control::PlayPause),
                            playing ? IconAtlas::Tool::Pause : IconAtlas::Tool::Play,
                            pressed(Control::PlayPause), hovered(Control::PlayPause));
        drawTransportButton(dc, atlas, layout::bounds(Control::Next), IconAtlas::Tool::Next,
                            pressed(Control::Next), hovered(Control::Next));
    }

    drawText(dc, L"volume", {24, 399, 90, 416}, 10, false, DT_SINGLELINE | DT_VCENTER | DT_LEFT, kText, kUiFont);
    drawSlider(dc, layout::volumeTrack, app.preferences().volume * 10, true, true);
    drawVisualizer(dc, view.visualizer);

    if (app.preferences().showStatus) {
        // Bottom toolbar: etched separator above the row.
        drawLine(dc, 0, 449, layout::width, 449, kShadow);
        drawLine(dc, 0, 450, layout::width, 450, kWhite);
        constexpr std::array toolbar = {
            std::pair{Control::OpenQueue, IconAtlas::Tool::Playlist},
            std::pair{Control::AddTracks, IconAtlas::Tool::AddTrack},
            std::pair{Control::Artwork, IconAtlas::Tool::Artwork},
            std::pair{Control::Info, IconAtlas::Tool::Info},
            std::pair{Control::Repeat, IconAtlas::Tool::Repeat}
        };
        for (const auto& [control, icon] : toolbar) {
            const bool active = control == Control::OpenQueue ? view.playlistVisible :
                control == Control::Repeat ? app.preferences().repeat == RepeatMode::Playlist : false;
            drawToolbarIcon(dc, atlas, layout::bounds(control), icon, pressed(control), true,
                            hovered(control), active);
        }
        const auto r = layout::statusPanel;
        fillRect(dc, r, kFace);
        drawSunken(dc, r);
        drawText(dc, app.status(), {r.left + 4, r.top + 1, r.right - 4, r.bottom - 1}, 10, false,
                 DT_SINGLELINE | DT_VCENTER | DT_LEFT | DT_END_ELLIPSIS | DT_NOPREFIX, kText, kUiFont);
        drawSpeaker(dc, atlas, layout::bounds(Control::Mute), app.preferences().muted,
                    pressed(Control::Mute), hovered(Control::Mute));
    }

    if (view.import) drawImport(dc, *view.import, view);
    if (view.openMenu >= 0) drawPopup(dc, app, view, atlas);
    if (view.focus != Control::None && view.openMenu < 0) {
        auto focus = layout::bounds(view.focus);
        if (InflateRect(&focus, -2, -2) && !DrawFocusRect(dc, &focus))
            OutputDebugStringW(L"XP Mini Player: focus ring render failed.\n");
    }
    // Keep the client edge flat; a full-surface bevel created the unwanted inner white frame.
}
} // namespace

Canvas::~Canvas() {
    if (dc_) {
        if (original_) SelectObject(dc_, original_);
        DeleteDC(dc_);
    }
    if (bitmap_) DeleteObject(bitmap_);
}

bool Canvas::draw(HDC target, const Application& app, const View& view, IconAtlas& atlas,
                  Gdiplus::Bitmap* placeholderCover) {
    if (!dc_) {
        dc_ = CreateCompatibleDC(target);
        if (!dc_) return false;
        bitmap_ = CreateCompatibleBitmap(target, layout::width, layout::height);
        if (bitmap_) original_ = SelectObject(dc_, bitmap_);
        if (!original_ || original_ == HGDI_ERROR) {
            DeleteDC(dc_);
            if (bitmap_) DeleteObject(bitmap_);
            dc_ = nullptr;
            bitmap_ = nullptr;
            original_ = nullptr;
            return false;
        }
    }
    const int saved = SaveDC(dc_);
    if (!saved) return false;
    fillRect(dc_, {0, 0, layout::width, layout::height}, kDark);
    fillRect(dc_, {1, 1, layout::width - 1, layout::height - 1}, kInsetFace);
    const int innerWidth = layout::width - 6;
    const int innerHeight = MulDiv(layout::height, innerWidth, layout::width);
    const int offsetY = (layout::height - innerHeight) / 2;
    const bool mapped = SetMapMode(dc_, MM_ANISOTROPIC) != 0 &&
        SetWindowExtEx(dc_, layout::width, layout::height, nullptr) != FALSE &&
        SetViewportExtEx(dc_, innerWidth, innerHeight, nullptr) != FALSE &&
        SetViewportOrgEx(dc_, 3, offsetY, nullptr) != FALSE;
    if (!mapped) {
        RestoreDC(dc_, saved);
        return false;
    }
    render(dc_, app, view, atlas, placeholderCover);
    RestoreDC(dc_, saved);
    return true;
}

// Draws the 369x479 playlist window design straight into `target`, which is a
// cached design surface owned by the playlist window.
// Draws the 369x479 playlist window design into the cached design DC owned by
// the playlist window (369x479 bitmap is already selected).
bool Canvas::drawPlaylist(HDC target, const Application& app, const View& view,
                          IconAtlas& atlas, int clientHeight) const {
    if (!target || clientHeight <= 0) return false;
    const int saved = SaveDC(target);
    if (!saved) return false;
    fillRect(target, {0, 0, layout::playlistWidth, clientHeight}, kDark);
    fillRect(target, {1, 1, layout::playlistWidth - 1, clientHeight - 1}, kInsetFace);
    const int innerWidth = layout::playlistWidth - 6;
    const int innerHeight = MulDiv(clientHeight, innerWidth, layout::playlistWidth);
    const int offsetY = (clientHeight - innerHeight) / 2;
    const bool mapped = SetMapMode(target, MM_ANISOTROPIC) != 0 &&
        SetWindowExtEx(target, layout::playlistWidth, clientHeight, nullptr) != FALSE &&
        SetViewportExtEx(target, innerWidth, innerHeight, nullptr) != FALSE &&
        SetViewportOrgEx(target, 3, offsetY, nullptr) != FALSE;
    if (!mapped) {
        RestoreDC(target, saved);
        return false;
    }
    drawPlaylistWindow(target, app.playlist(), view, atlas, clientHeight);
    RestoreDC(target, saved);
    return true;
}
bool Canvas::blit(HDC target, RECT client, RECT viewport) const {
    if (!dc_) return false;
    const int cw = static_cast<int>(client.right - client.left);
    const int ch = static_cast<int>(client.bottom - client.top);
    const int vw = static_cast<int>(viewport.right - viewport.left);
    const int vh = static_cast<int>(viewport.bottom - viewport.top);
    if (cw <= 0 || ch <= 0) return true;
    if (vw <= 0 || vh <= 0) return false;
    if (vw == layout::width && vh == layout::height && viewport.left == client.left && viewport.top == client.top) {
        return BitBlt(target, viewport.left, viewport.top, vw, vh, dc_, 0, 0, SRCCOPY) != 0;
    }
    // Enlargement: nearest-neighbour scaling keeps the 1px pixel-art icons and
    // the NONANTIALIASED text crisp (HALFTONE would blur and wash them out).
    return SetStretchBltMode(target, COLORONCOLOR) &&
        SetBrushOrgEx(target, 0, 0, nullptr) &&
        StretchBlt(target, viewport.left, viewport.top, vw, vh,
                   dc_, 0, 0, layout::width, layout::height, SRCCOPY) != 0;
}

bool Canvas::present(HDC target, RECT client, RECT viewport) const {
    // Paint the whole client with the Win98 face colour first (covers the
    // letterbox margins), then blit the design buffer centered and scaled.
    const auto brush = CreateSolidBrush(kFace);
    if (!brush) return false;
    const RECT all{client.left, client.top, client.right, client.bottom};
    const BOOL filled = FillRect(target, &all, brush);
    DeleteObject(brush);
    if (!filled) return false;
    return blit(target, client, viewport);
}

} // namespace xpplayer::ui

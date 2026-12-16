#include "ui/player_window.hpp"
#include "ui/accessibility.hpp"

#include <windowsx.h>
#include <oleacc.h>
#include <shellapi.h>
#include <dwmapi.h>

#include <cmath>
#include <filesystem>
#include <iterator>
#include <memory>
#include <utility>

namespace xpplayer::ui {
namespace {

constexpr UINT_PTR kUiTimer = 1;
constexpr wchar_t playlistClass[] = L"XPMiniPlayerPlaylistWindow";
// Magnetic docking threshold (physical pixels) between the two windows.
constexpr int kSnapDistance = 12;
// Docking edges of the playlist window relative to the player.
constexpr int kDockNone = 0;
constexpr int kDockRight = 1;
constexpr int kDockLeft = 2;
constexpr int kDockTop = 3;
constexpr int kDockBottom = 4;
constexpr wchar_t windowClass[] = L"XPMiniPlayerNativeWindow";
constexpr auto kDwmwaBorderColor = static_cast<DWMWINDOWATTRIBUTE>(34);
constexpr COLORREF kDwmColorNone = static_cast<COLORREF>(0xFFFFFFFEu);
constexpr std::array<const wchar_t*, static_cast<std::size_t>(Control::Count)> controlNames = {
    L"", L"File", L"Edit", L"View", L"Insert", L"Window", L"Help", L"Minimize",
    L"Close player", L"Playback position", L"Previous track", L"Play or pause", L"Next track",
    L"Volume", L"Toggle playlist", L"Add tracks", L"Change album artwork", L"Track information",
    L"Repeat playlist", L"Mute", L"Close playlist", L"", L"", L"", L"", L"",
    L"Add tracks", L"Save playlist", L"Clear playlist", L"Cancel import"
};

int sliderValue(LONG x, RECT track) {
    const auto distance = std::clamp(x - track.left, 0L, track.right - track.left);
    return static_cast<int>(distance * 1000 / (track.right - track.left));
}

// Re-run non-client calculation after creation. Without SWP_FRAMECHANGED,
// Windows can retain the original system frame until the window is resized.
bool refreshCustomFrame(HWND window) {
    return SetWindowPos(window, nullptr, 0, 0, 0, 0,
        SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED) != FALSE;
}

void suppressDwmBorder(HWND window) noexcept {
    if (!window) return;
    // WM_NCACTIVATE's lParam=-1 suppresses Win32 non-client painting. Windows 11
    // has a separate DWM-drawn border, so disable that decoration as well.
    (void)DwmSetWindowAttribute(window, kDwmwaBorderColor,
                                &kDwmColorNone, sizeof(kDwmColorNone));
}

std::unique_ptr<Gdiplus::Bitmap> loadDefaultCover() {
    wchar_t modulePath[32768] = {};
    const DWORD length = GetModuleFileNameW(nullptr, modulePath,
                                            static_cast<DWORD>(std::size(modulePath)));
    if (length == 0 || length >= std::size(modulePath)) return {};

    const auto path = std::filesystem::path(modulePath).parent_path() /
        L"assets" / L"artwork" / L"default-cover.png";
    auto bitmap = std::make_unique<Gdiplus::Bitmap>(path.c_str());
    if (bitmap->GetLastStatus() != Gdiplus::Ok ||
        bitmap->GetWidth() == 0 || bitmap->GetHeight() == 0) return {};
    return bitmap;
}

std::int64_t seconds(double value) {
    return static_cast<std::int64_t>(std::clamp(value, 0.0, 1.0e12));
}

struct DropHandle {
    HDROP value;
    ~DropHandle() { DragFinish(value); }
};

struct PaintHandle {
    HWND window;
    PAINTSTRUCT state{};
    HDC dc = BeginPaint(window, &state);
    ~PaintHandle() { if (dc) EndPaint(window, &state); }
};

} // namespace

PlayerWindow::PlayerWindow(Application& app) : app_(app) {}

PlayerWindow::~PlayerWindow() {
    if (hwnd_ && !DestroyWindow(hwnd_)) app_.trace(L"Destroy window at shutdown failed.");
}

int PlayerWindow::run(HINSTANCE instance, int showCommand) {
    instance_ = instance;
    // The 16x16 icon textures are loaded once here; missing files fall back to
    // the built-in pixel art.  Drop files into assets\icons\ and restart.
    icons_.reload();
    placeholderCover_ = loadDefaultCover();
    if (!placeholderCover_) app_.trace(L"Bundled no-track artwork could not be loaded.");

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.style = CS_DBLCLKS;
    wc.lpfnWndProc = windowProc;
    wc.hInstance = instance;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hIcon = LoadIconW(nullptr, IDI_APPLICATION);
    wc.hIconSm = wc.hIcon;
    wc.hbrBackground = GetSysColorBrush(COLOR_BTNFACE);
    wc.lpszClassName = windowClass;
    if (!wc.hCursor || !wc.hIcon) app_.trace(L"Could not load a stock window icon or cursor.");
    if (!RegisterClassExW(&wc)) {
        app_.report(L"COULD NOT REGISTER PLAYER WINDOW", GetLastError());
        showMessage(L"XP Mini Player", app_.status().c_str(), MB_ICONERROR);
        return 1;
    }
    // Second window class for the detachable playlist window.
    WNDCLASSEXW pc = wc;
    pc.lpfnWndProc = playlistWindowProc;
    pc.lpszClassName = playlistClass;
    if (!RegisterClassExW(&pc)) app_.trace(L"Could not register playlist window class.");

    RECT work{};
    if (!SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0)) {
        app_.trace(L"Could not query the primary monitor work area.");
        work = {0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN)};
    }
    // The window has no native frame (WM_NCCALCSIZE returns 0), so the client
    // is exactly the design size: 369x479 physical pixels, scale 1.0.  The
    // DPI factor is deliberately not applied so StretchBlt never downscales
    // the bitmap and 1px icons / text stay sharp.
    const auto width = layout::width;
    const auto height = layout::height;
    const auto x = work.left + std::max(0L, (work.right - work.left - width) / 2);
    const auto y = work.top + std::max(0L, (work.bottom - work.top - height) / 2);
    // WS_MAXIMIZEBOX is deliberately omitted: the player is not maximizable.
    const auto window = CreateWindowExW(WS_EX_APPWINDOW, windowClass, L"-Now playing*",
        WS_POPUP | WS_THICKFRAME | WS_SYSMENU | WS_MINIMIZEBOX | WS_CLIPCHILDREN,
        static_cast<int>(x), static_cast<int>(y), width, height, nullptr, nullptr, instance, this);
    if (!window) {
        app_.report(L"COULD NOT CREATE PLAYER WINDOW", GetLastError());
        showMessage(L"XP Mini Player", app_.status().c_str(), MB_ICONERROR);
        return 1;
    }
    ShowWindow(window, showCommand == SW_HIDE ? SW_SHOWNORMAL : showCommand);
    refresh();
    if (!UpdateWindow(window)) app_.trace(L"Initial window update failed.");

    MSG message{};
    for (;;) {
        const auto result = GetMessageW(&message, nullptr, 0, 0);
        if (result == 0) return static_cast<int>(message.wParam);
        if (result == -1) {
            app_.report(L"WINDOW MESSAGE LOOP FAILED", GetLastError());
            return 1;
        }
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }
}
RECT PlayerWindow::clientRect() const {
    RECT client{};
    if (!GetClientRect(hwnd_, &client)) app_.trace(L"Could not query client bounds.");
    return client;
}

void PlayerWindow::redraw() {
    dirty_ = true;
    if (hwnd_ && !IsIconic(hwnd_) && !InvalidateRect(hwnd_, nullptr, FALSE))
        app_.trace(L"Could not invalidate player window.");
}

void PlayerWindow::invalidate(RECT bounds) {
    dirty_ = true;
    const auto rect = designPixels(bounds);
    if (hwnd_ && !IsIconic(hwnd_) && !InvalidateRect(hwnd_, &rect, FALSE))
        app_.trace(L"Could not invalidate player controls.");
}

void PlayerWindow::releaseBackbuffer() {
    if (backDc_) {
        if (backOriginal_) SelectObject(backDc_, backOriginal_);
        DeleteDC(backDc_);
    }
    if (backBitmap_) DeleteObject(backBitmap_);
    backDc_ = nullptr;
    backBitmap_ = nullptr;
    backOriginal_ = nullptr;
    backWidth_ = 0;
    backHeight_ = 0;
}

bool PlayerWindow::ensureBackbuffer(HDC target) {
    const auto client = clientRect();
    const int width = std::max(1L, client.right - client.left);
    const int height = std::max(1L, client.bottom - client.top);
    if (backDc_ && backWidth_ == width && backHeight_ == height) return true;
    releaseBackbuffer();
    backDc_ = CreateCompatibleDC(target);
    if (!backDc_) return false;
    backBitmap_ = CreateCompatibleBitmap(target, width, height);
    if (backBitmap_) backOriginal_ = SelectObject(backDc_, backBitmap_);
    if (!backOriginal_ || backOriginal_ == HGDI_ERROR) {
        releaseBackbuffer();
        return false;
    }
    backWidth_ = width;
    backHeight_ = height;
    return true;
}

// Composes the full client into the back buffer (face colour everywhere, the
// scaled design viewport on top) and copies it to `target` in a single BitBlt.
// Composes the full client into the back buffer (face colour everywhere, the
// scaled design viewport on top) and copies it to `target` in a single BitBlt.
void PlayerWindow::paint(HDC target, const RECT& update, bool full) {
    const auto client = clientRect();
    if (ensureBackbuffer(target)) {
        const auto fill = CreateSolidBrush(RGB(192, 192, 192));
        const RECT all{0, 0, client.right, client.bottom};
        FillRect(backDc_, &all, fill);
        DeleteObject(fill);
        if (dirty_) dirty_ = !canvas_.draw(target, app_, view_, icons_, placeholderCover_.get());
        if (!canvas_.blit(backDc_, client, viewport_.area)) dirty_ = true;
        const RECT from = full ? all : update;
        if (BitBlt(target, from.left, from.top, from.right - from.left, from.bottom - from.top,
                   backDc_, from.left, from.top, SRCCOPY))
            return;
    }
    // Fallback: paint directly into the window DC.
    if (dirty_) dirty_ = !canvas_.draw(target, app_, view_, icons_, placeholderCover_.get());
    if (dirty_ || !canvas_.present(target, client, viewport_.area)) {
        if (!FillRect(target, &update, GetSysColorBrush(COLOR_BTNFACE)))
            app_.trace(L"Could not paint fallback window background.");
        app_.trace(L"Window buffer rendering failed.");
    }
}

// Plays the 8-frame "rebuild everything from scratch" path used after
// minimise/restore, activation changes and modal dialogs so no stale white
// border from the system frame can survive.
void PlayerWindow::forceFullRepaint() {
    if (!hwnd_ || !IsWindow(hwnd_) || IsIconic(hwnd_)) return;
    releaseBackbuffer();
    dirty_ = true;
    InvalidateRect(hwnd_, nullptr, TRUE);
    UpdateWindow(hwnd_);
    if (playlist_ && playlistVisible_) {
        playlistDirty_ = true;
        InvalidateRect(playlist_, nullptr, TRUE);
    }
}
void PlayerWindow::refresh() {
    if (closing_ || !hwnd_) return;
    if (revision_ != app_.revision()) {
        revision_ = app_.revision();
        const auto& list = app_.playlist();
        const auto* track = list.currentTrack();
        const auto index = list.current();
        const auto size = list.size();
        if (index != current_ || size != listSize_ || (track && track->path != selectedPath_)) {
            current_ = index;
            listSize_ = size;
            selectedPath_ = track ? track->path : std::wstring{};
            const auto rows = static_cast<std::size_t>(visiblePlaylistRows());
            view_.playlistScroll = std::min(view_.playlistScroll, size > rows ? size - rows : 0);
            if (index && *index < view_.playlistScroll) view_.playlistScroll = *index;
            if (index && *index >= view_.playlistScroll + rows) view_.playlistScroll = *index - rows + 1;
        }
        const auto title = track ? L"-" + track->title + L"*" : std::wstring(L"-Now playing*");
        if (title != caption_) {
            caption_ = title;
            if (!SetWindowTextW(hwnd_, caption_.c_str())) app_.trace(L"Could not set window title.");
        }
        dirty_ = true;
        redraw();
        if (playlistVisible_) {
            playlistDirty_ = true;
            invalidatePlaylist();
        }
    }

    const auto progress = app_.importProgress();
    std::optional<ImportDisplay> import;
    if (progress) {
        import.emplace();
        import->cancelling = progress->cancelling;
        if (progress->cancelling) import->text = L"Cancelling import...";
        else if (!progress->readingTags) import->text = L"Scanning files... " + std::to_wstring(progress->completed);
        else {
            const auto completed = std::min(progress->completed, progress->total);
            import->text = L"Reading tracks... " + std::to_wstring(completed) + L" / " + std::to_wstring(progress->total);
            if (progress->total)
                import->percent = static_cast<int>(100.0 * static_cast<double>(completed) / static_cast<double>(progress->total));
        }
    }
    if (import != view_.import) {
        view_.import = std::move(import);
        invalidate(layout::importPanel);
    }

    const auto total = app_.duration();
    const auto pos = drag_ == Control::Seek ? total * seekPreview_ / 1000.0 : app_.position();
    // Match the slider thumb travel in renderer.cpp: 5px inset at both ends.
    const auto length = static_cast<int>(layout::seekTrack.right - layout::seekTrack.left) - 10;
    const auto pixel = total > 0 ? static_cast<int>(std::clamp(pos / total, 0.0, 1.0) * length) : 0;
    const auto mapped = length > 0 ? (std::clamp(pixel + 5, 0, length) * 1000) / length : 0;
    const Timeline timeline{seconds(pos), seconds(total), mapped};
    if (timeline != view_.timeline) {
        view_.timeline = timeline;
        invalidate(layout::timeline);
    }
    std::array<std::uint8_t, 16> spectrum{};
    const auto rawSpectrum = app_.visualizerLevels();
    for (std::size_t i = 0; i < spectrum.size(); ++i)
        spectrum[i] = static_cast<std::uint8_t>(std::clamp(
            static_cast<int>(std::lround(rawSpectrum[i] * 30.0f)), 0, 30));
    if (spectrum != view_.visualizer) {
        view_.visualizer = spectrum;
        invalidate(layout::visualizerFrame);
    }
    if (view_.focus != Control::None && !visible(view_.focus)) changeFocus(Control::None);
}
void PlayerWindow::showMessage(const wchar_t* title, const wchar_t* message, UINT icon) {
    beginDialog();
    const auto result = MessageBoxW(hwnd_, message, title, MB_OK | icon);
    endDialog();
    if (!result) app_.trace(L"MessageBox failed.");
}

void PlayerWindow::beginDialog() {
    // Drop any pending press state before the modal dialog opens.
    cancelPress();
}

void PlayerWindow::endDialog() {
    // Native dialogs can leave focus-rect / focus-border artifacts and a stale
    // client surface behind. Reset focus, suppress UI-state cues and force a
    // full, synchronous repaint of the whole client.
    if (!hwnd_) return;
    SetFocus(hwnd_);
    // Suppress keyboard-cue / focus-rectangle UI state (UIS_CLEAR for all bits).
    SendMessageW(hwnd_, WM_CHANGEUISTATE, MAKEWPARAM(0xFFFF, 0xFFFF), 0);
    releaseBackbuffer();
    dirty_ = true;
    InvalidateRect(hwnd_, nullptr, TRUE);
    UpdateWindow(hwnd_);
}

void PlayerWindow::open(OpenKind kind, bool replace) {
    std::vector<std::wstring> paths;
    beginDialog();
    const auto hr = openPaths(hwnd_, kind, paths);
    endDialog();
    if (hr == S_FALSE) return;
    if (FAILED(hr)) {
        app_.report(L"COULD NOT OPEN FILE DIALOG", static_cast<unsigned long>(hr));
        return;
    }
    if (kind == OpenKind::Artwork) app_.changeArtwork(std::move(paths.front()));
    else if (kind == OpenKind::Playlist) app_.import({ImportMode::Replace, {}, paths.front()});
    else app_.import({replace ? ImportMode::Replace : ImportMode::Append, std::move(paths), {}});
}

void PlayerWindow::savePlaylist() {
    if (app_.playlist().empty()) {
        app_.setStatus(L"PLAYLIST IS EMPTY");
        return;
    }
    std::wstring path;
    beginDialog();
    const auto hr = savePlaylistPath(hwnd_, path);
    endDialog();
    if (FAILED(hr)) app_.report(L"COULD NOT OPEN SAVE DIALOG", static_cast<unsigned long>(hr));
    else if (hr == S_OK) app_.exportPlaylist(path);
}

void PlayerWindow::showTrackInfo() {
    const auto* track = app_.playlist().currentTrack();
    if (!track) {
        showMessage(L"Track information", L"No track is loaded.", MB_ICONINFORMATION);
        return;
    }
    const auto albumArtists = joinPeople(track->albumArtists);
    const auto duration = track->durationSeconds > 0 ? track->durationSeconds : app_.duration();
    std::wstring details = L"Title: " + track->title;
    details += L"\nArtist(s): " + trackArtist(track);
    details += L"\nAlbum artist(s): " + (albumArtists.empty() ? L"Unknown" : albumArtists);
    details += L"\nAlbum: " + (track->album.empty() ? L"Unknown" : track->album);
    details += L"\nGenre: " + (track->genre.empty() ? L"Unknown" : track->genre);
    details += L"\nYear: " + (track->year.empty() ? L"Unknown" : track->year);
    details += L"\nTrack / disc: " + (track->trackNumber > 0 ? std::to_wstring(track->trackNumber) : L"?");
    if (track->discNumber > 0) details += L" / " + std::to_wstring(track->discNumber);
    details += L"\nComment: " + (track->comment.empty() ? L"None" : track->comment);
    details += L"\n\nFile format: " + (track->codec.empty() ? L"Unknown" : track->codec);
    details += L"\nDuration: " + formatTime(duration);
    details += L"\nBitrate: " + (track->bitrateKbps > 0 ? std::to_wstring(track->bitrateKbps) + L" kb/s" : L"Unknown");
    details += L"\nSample rate: " + (track->sampleRateHz > 0 ? std::to_wstring(track->sampleRateHz) + L" Hz" : L"Unknown");
    details += L"\nChannels: " + (track->channels > 0 ? std::to_wstring(track->channels) : L"Unknown");
    details += std::wstring(L"\nArtwork: ") + (track->artworkPath.empty() && !app_.cover() ? L"Not found" : L"Available");
    details += L"\nFile size: " + (track->fileSize ? std::to_wstring(*track->fileSize / 1024) + L" KB" : L"Unknown");
    details += L"\n\nFile: " + track->path;
    showMessage(L"Track information", details.c_str(), MB_ICONINFORMATION);
}

void PlayerWindow::changeTopmost(bool enabled) {
    if (!SetWindowPos(hwnd_, enabled ? HWND_TOPMOST : HWND_NOTOPMOST, 0, 0, 0, 0,
                      SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE)) {
        app_.report(L"COULD NOT CHANGE WINDOW ORDER", GetLastError());
        return;
    }
    if (enabled != app_.preferences().alwaysOnTop) app_.setAlwaysOnTop(enabled);
    syncPlaylistZOrder();
}

void PlayerWindow::syncPlaylistZOrder() {
    if (!playlist_ || !IsWindow(playlist_) || !playlistVisible_ || !hwnd_) return;
    // A normal playlist is positioned directly above its owner. A topmost
    // player promotes the owned popup into the topmost group as well.
    const HWND insertAfter = app_.preferences().alwaysOnTop ? HWND_TOPMOST : hwnd_;
    if (!SetWindowPos(playlist_, insertAfter, 0, 0, 0, 0,
                      SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER))
        app_.trace(L"Could not synchronize playlist window order.");
}

void PlayerWindow::runCommand(int command) {
    closeMenu();
    switch (command) {
        case CmdOpenFiles: open(OpenKind::Audio, true); break;
        case CmdAddFiles: open(OpenKind::Audio); break;
        case CmdAddFolder: open(OpenKind::Folder); break;
        case CmdSavePlaylist: savePlaylist(); break;
        case CmdOpenPlaylist: open(OpenKind::Playlist, true); break;
        case CmdExit:
            if (!DestroyWindow(hwnd_)) app_.report(L"COULD NOT CLOSE PLAYER", GetLastError());
            break;
        case CmdTrackInfo: showTrackInfo(); break;
        case CmdRemoveCurrent: app_.removeCurrent(); break;
        case CmdClearPlaylist: app_.clear(); break;
        case CmdTogglePlaylist: togglePlaylist(); break;
        case CmdToggleRepeat: app_.toggleRepeat(RepeatMode::Playlist); break;
        case CmdToggleRepeatTrack: app_.toggleRepeat(RepeatMode::Track); break;
        case CmdToggleShuffle: app_.toggleShuffle(); break;
        case CmdMoveTrackUp: app_.moveCurrent(-1); break;
        case CmdMoveTrackDown: app_.moveCurrent(1); break;
        case CmdToggleTopmost: changeTopmost(!app_.preferences().alwaysOnTop); break;
        case CmdToggleStatus: app_.toggleStatusBar(); break;
        case CmdOpenArtwork: open(OpenKind::Artwork); break;
        case CmdMinimize: ShowWindow(hwnd_, SW_MINIMIZE); break;
        case CmdAbout:
            showMessage(L"About XP Mini Player",
                L"XP Mini Player 1.1\n\n"
                L"A small native Windows audio player inspired by the classic Windows XP look.\n\n"
                L"Audio: Windows Media Foundation\nMetadata: TagLib\nInterface: Win32 + GDI+\n"
                L"Local files stay on your computer.", MB_ICONINFORMATION);
            break;
        case CmdShortcuts:
            showMessage(L"Keyboard shortcuts",
                L"Ctrl + O   Open tracks (replace playlist)\nCtrl + I   Add tracks\n"
                L"Ctrl + L   Show / hide playlist\nCtrl + S   Save playlist\n"
                L"Space   Play / pause or activate a focused control\n"
                L"Left / Right   Seek -/+ 5 seconds\nUp / Down   Volume +/− 5%\n"
                L"Tab / Shift + Tab   Move focus\nEnter   Activate focused control\n"
                L"F10   Open menus (use arrow keys)\n"
                L"Delete   Remove current track\nEsc   Close menu or playlist, or cancel import",
                MB_ICONINFORMATION);
            break;
        default: break;
    }
}

void PlayerWindow::openMenu(int index, bool keyboard) {
    view_.openMenu = index;
    view_.activeMenuRow = -1;
    if (keyboard) changeMenuRow(1);
    else redraw();
}

void PlayerWindow::closeMenu() {
    if (view_.openMenu < 0) return;
    view_.openMenu = -1;
    view_.activeMenuRow = -1;
    redraw();
}

void PlayerWindow::changeMenuRow(int direction) {
    const auto& items = menuItems(view_.openMenu);
    const auto count = static_cast<int>(items.size());
    if (!count) return;
    auto row = view_.activeMenuRow;
    if (row < 0 && direction < 0) row = 0;
    do {
        row = (row + direction + count) % count;
    } while (items[static_cast<std::size_t>(row)].separator);
    view_.activeMenuRow = row;
    redraw();
}

// ---------------------------------------------------------------------------
// Detachable playlist window
// ---------------------------------------------------------------------------

void PlayerWindow::createPlaylistWindow() {
    if (playlist_) return;
    const int w = layout::playlistWidth;
    const int h = layout::playlistHeight;
    // Start docked to the right edge of the player using the compact default size.
    RECT main{};
    GetWindowRect(hwnd_, &main);
    // This is an owned popup, not an unrelated floating window. Windows then
    // keeps it above the player and propagates the owner's topmost state.
    playlist_ = CreateWindowExW(WS_EX_TOOLWINDOW, playlistClass, L"Playlist",
        WS_POPUP | WS_THICKFRAME | WS_CLIPCHILDREN,
        main.right, main.top, w, h, hwnd_, nullptr, instance_, this);
    if (!playlist_) {
        app_.report(L"COULD NOT CREATE PLAYLIST WINDOW", GetLastError());
        return;
    }
    playlistVisible_ = true;
    playlistDockDirty_ = true;
    playlistDirty_ = true;
}
void PlayerWindow::destroyPlaylistWindow() {
    playlistVisible_ = false;
    if (playlist_ && IsWindow(playlist_)) DestroyWindow(playlist_);
    playlist_ = nullptr;
    playlistDockDirty_ = false;
}

void PlayerWindow::showPlaylistWindow(bool show) {
    if (show) {
        if (!playlist_) createPlaylistWindow();
        if (!playlist_) return;
        ShowWindow(playlist_, SW_SHOWNOACTIVATE);
        playlistVisible_ = true;
        playlistDockDirty_ = true;
        updatePlaylistPlacement();
        syncPlaylistZOrder();
        playlistDirty_ = true;
    } else {
        playlistVisible_ = false;
        if (view_.hovered == Control::CloseQueue || view_.hovered == Control::QueueAdd ||
            view_.hovered == Control::QueueSave || view_.hovered == Control::QueueClear)
            view_.hovered = Control::None;
        if (playlist_) ShowWindow(playlist_, SW_HIDE);
    }
    if (playlist_) {
        InvalidateRect(playlist_, nullptr, FALSE);
    }
    redraw();
}

void PlayerWindow::togglePlaylist() {
    showPlaylistWindow(!playlistVisible_);
}

// ---------------------------------------------------------------------------
// Magnetic docking
// ---------------------------------------------------------------------------

void PlayerWindow::updatePlaylistPlacement() {
    if (!playlist_ || !playlistVisible_ || !IsWindow(playlist_)) return;
    RECT main{};
    RECT list{};
    GetWindowRect(hwnd_, &main);
    GetWindowRect(playlist_, &list);
    const int mw = main.right - main.left;
    const int mh = main.bottom - main.top;
    const int lw = list.right - list.left;
    const int lh = list.bottom - list.top;
    const int dx = list.left - main.left;   // horizontal offset from player's left edge
    const int dy = list.top - main.top;     // vertical offset from player's top edge
    const int snap = kSnapDistance;
    const bool overlapY = list.top < main.bottom && list.bottom > main.top;
    const bool overlapX = list.left < main.right && list.right > main.left;

    // Edge candidates: right, left, top, bottom.  Each is valid only when the
    // windows overlap along the shared axis; the closest edge within the snap
    // threshold wins.
    struct Candidate { int distance; int edge; };
    std::array<Candidate, 4> candidates = {{
        {std::abs(dx - mw), kDockRight},
        {std::abs(list.right - main.left), kDockLeft},
        {std::abs(dy - mh), kDockTop},
        {std::abs(list.bottom - main.top), kDockBottom}
    }};
    std::sort(candidates.begin(), candidates.end(), [](const Candidate& a, const Candidate& b) { return a.distance < b.distance; });
    int edge = kDockNone;
    for (const auto& candidate : candidates) {
        if (candidate.distance > snap) continue;
        if ((candidate.edge == kDockRight || candidate.edge == kDockLeft) && !overlapY) continue;
        if ((candidate.edge == kDockTop || candidate.edge == kDockBottom) && !overlapX) continue;
        edge = candidate.edge;
        break;
    }
    playlistDockEdge_ = edge;
    if (edge == kDockNone) return;

    // Glue edge-to-edge.  Cross-axis position: snap to the player's top/left
    // when within the threshold, otherwise keep the user's offset.
    int nx = list.left;
    int ny = list.top;
    if (edge == kDockRight) nx = main.right;
    else if (edge == kDockLeft) nx = main.left - lw;
    else if (edge == kDockTop) ny = main.bottom;
    else if (edge == kDockBottom) ny = main.top - lh;
    if (edge == kDockRight || edge == kDockLeft)
        ny = std::abs(dy) <= snap ? main.top : list.top;
    else
        nx = std::abs(dx) <= snap ? main.left : list.left;
    if (nx != list.left || ny != list.top)
        SetWindowPos(playlist_, nullptr, nx, ny, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
    playlistDockRef_ = {main.left, main.top, main.right, main.bottom};
    playlistDockOffset_ = {nx - main.left, ny - main.top};
    playlistDockDirty_ = false;
}

// Keeps a docked playlist glued to the player while the player is moved.
void PlayerWindow::syncDockedPlaylist() {
    if (!playlist_ || !playlistVisible_ || playlistDockEdge_ == kDockNone) return;
    RECT main{};
    GetWindowRect(hwnd_, &main);
    const int nx = main.left + playlistDockOffset_.first;
    const int ny = main.top + playlistDockOffset_.second;
    RECT list{};
    GetWindowRect(playlist_, &list);
    if (nx != list.left || ny != list.top)
        SetWindowPos(playlist_, nullptr, nx, ny, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
    playlistDockRef_ = {main.left, main.top, main.right, main.bottom};
}
void PlayerWindow::scrollPlaylist(int direction) {
    const auto size = app_.playlist().size();
    const auto rows = static_cast<std::size_t>(visiblePlaylistRows());
    const auto last = size > rows ? size - rows : 0;
    const auto old = view_.playlistScroll;
    if (direction > 0 && old < last) ++view_.playlistScroll;
    else if (direction < 0 && old > 0) --view_.playlistScroll;
    if (old != view_.playlistScroll) invalidatePlaylist();
}

bool PlayerWindow::visible(Control control) const {
    if (control <= Control::None || control >= Control::Count) return false;
    if (control >= Control::Seek && control <= Control::Volume) return !view_.playlistVisible;
    if (control >= Control::OpenQueue && control <= Control::Mute) return app_.preferences().showStatus;
    if (control >= Control::Row1 && control <= Control::Row5)
        return view_.playlistVisible && view_.playlistScroll +
            static_cast<std::size_t>(static_cast<long>(control) - static_cast<long>(Control::Row1)) <
            app_.playlist().size();
    if (control >= Control::CloseQueue && control <= Control::QueueClear) return view_.playlistVisible;
    if (control == Control::CancelImport) return view_.import && !view_.import->cancelling;
    return true;
}

Control PlayerWindow::controlAt(POINT design) const {
    for (long id = 1; id < static_cast<long>(Control::Count); ++id) {
        const auto control = static_cast<Control>(id);
        if (visible(control) && layout::contains(layout::bounds(control), design)) return control;
    }
    return Control::None;
}

void PlayerWindow::changeFocus(Control control) {
    if (control == view_.focus) return;
    const auto old = view_.focus;
    view_.focus = control;
    if (old != Control::None) invalidate(layout::bounds(old));
    if (control != Control::None) invalidate(layout::bounds(control));
    NotifyWinEvent(EVENT_OBJECT_FOCUS, hwnd_, OBJID_CLIENT, static_cast<LONG>(control));
}

void PlayerWindow::moveFocus(bool back) {
    const auto count = static_cast<long>(Control::Count) - 1;
    auto id = static_cast<long>(view_.focus);
    if (id == 0) id = back ? 1 : 0;
    for (long i = 0; i < count; ++i) {
        id = back ? (id + count - 2) % count + 1 : id % count + 1;
        const auto control = static_cast<Control>(id);
        if (!visible(control)) continue;
        changeFocus(control);
        break;
    }
}

bool PlayerWindow::keyDown(WPARAM key) {
    const bool ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
    const bool shift = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
    if (ctrl) {
        switch (key) {
            case 'O': runCommand(CmdOpenFiles); return true;
            case 'I': runCommand(CmdAddFiles); return true;
            case 'L': runCommand(CmdTogglePlaylist); return true;
            case 'S': runCommand(CmdSavePlaylist); return true;
            default: break;
        }
    }
    if (key == VK_F10) {
        if (view_.openMenu >= 0) closeMenu();
        else {
            changeFocus(Control::File);
            openMenu(0, true);
        }
        return true;
    }
    if (view_.openMenu >= 0) {
        const int menu = view_.openMenu;
        const int count = static_cast<int>(menuNames.size());
        switch (key) {
            case VK_ESCAPE: closeMenu(); break;
            case VK_TAB: closeMenu(); moveFocus(shift); break;
            case VK_DOWN: changeMenuRow(1); break;
            case VK_UP: changeMenuRow(-1); break;
            case VK_LEFT: case VK_RIGHT: {
                const auto target = (menu + count + (key == VK_LEFT ? -1 : 1)) % count;
                changeFocus(layout::menuControl(target));
                openMenu(target, true);
                break;
            }
            case VK_RETURN: case VK_SPACE:
                if (view_.activeMenuRow >= 0)
                    runCommand(menuItems(menu)[static_cast<std::size_t>(view_.activeMenuRow)].command);
                else changeMenuRow(1);
                break;
            default: return false;
        }
        return true;
    }
    if (key == VK_TAB) moveFocus(shift);
    else if (key == VK_ESCAPE) {
        if (drag_ != Control::None) {
            drag_ = Control::None;
            if (GetCapture() == hwnd_ && !ReleaseCapture()) app_.trace(L"Could not release slider capture.");
        } else if (pressed_ != Control::None) {
            cancelPress();
        } else if (view_.import) app_.cancelImport();
        else if (view_.playlistVisible) togglePlaylist();
        else changeFocus(Control::None);
    } else if (key == VK_DELETE) app_.removeCurrent();
    else if (key == VK_RETURN || key == VK_SPACE) {
        if (view_.focus != Control::None) activate(view_.focus);
        else if (app_.playlist().empty()) open(OpenKind::Audio, true);
        else app_.togglePlayPause();
    } else if ((key == VK_UP || key == VK_DOWN) && view_.focus >= Control::Row1 && view_.focus <= Control::Row5) {
        const auto next = static_cast<Control>(static_cast<long>(view_.focus) + (key == VK_UP ? -1 : 1));
        if (next >= Control::Row1 && next <= Control::Row5 && visible(next)) changeFocus(next);
        else scrollPlaylist(key == VK_UP ? -1 : 1);
    } else if ((key == VK_LEFT || key == VK_RIGHT) && view_.focus == Control::Volume) {
        app_.setVolume(app_.preferences().volume + (key == VK_LEFT ? -5 : 5));
    } else if (key == VK_LEFT || key == VK_RIGHT) app_.seek(app_.position() + (key == VK_LEFT ? -5 : 5));
    else if (key == VK_UP || key == VK_DOWN) app_.setVolume(app_.preferences().volume + (key == VK_UP ? 5 : -5));
    else return false;
    return true;
}

void PlayerWindow::activate(Control control) {
    if (!visible(control)) return;
    if (const auto index = layout::menuIndex(control); index >= 0) {
        openMenu(index, true);
        return;
    }
    if (control >= Control::Row1 && control <= Control::Row5) {
        app_.select(view_.playlistScroll + static_cast<std::size_t>(static_cast<long>(control) - static_cast<long>(Control::Row1)));
        return;
    }
    switch (control) {
        case Control::Minimize: runCommand(CmdMinimize); break;
        case Control::Close: runCommand(CmdExit); break;
        case Control::Previous: app_.previous(); break;
        case Control::PlayPause:
            if (app_.playlist().empty()) open(OpenKind::Audio, true);
            else app_.togglePlayPause();
            break;
        case Control::Next: app_.next(); break;
        case Control::OpenQueue: case Control::CloseQueue: togglePlaylist(); break;
        case Control::QueueAdd: case Control::AddTracks: runCommand(CmdAddFiles); break;
        case Control::QueueSave: runCommand(CmdSavePlaylist); break;
        case Control::QueueClear: runCommand(CmdClearPlaylist); break;
        case Control::Artwork: runCommand(CmdOpenArtwork); break;
        case Control::Info: runCommand(CmdTrackInfo); break;
        case Control::Repeat: app_.toggleRepeat(RepeatMode::Playlist); break;
        case Control::Mute: app_.toggleMute(); break;
        case Control::CancelImport: app_.cancelImport(); break;
        default: break;
    }
}

void PlayerWindow::click(POINT point) {
    changeFocus(Control::None);
    const auto control = controlAt(point);
    if (view_.openMenu >= 0) {
        const auto& items = menuItems(view_.openMenu);
        for (std::size_t i = 0; i < items.size(); ++i) {
            if (!layout::contains(layout::popupRow(view_.openMenu, i), point)) continue;
            if (!items[i].separator) runCommand(items[i].command);
            return;
        }
        const auto menu = layout::menuIndex(control);
        if (menu >= 0 && menu != view_.openMenu) openMenu(menu, false);
        else closeMenu();
        return;
    }
    if (const auto menu = layout::menuIndex(control); menu >= 0) {
        openMenu(menu, false);
    } else if (control == Control::Seek || control == Control::Volume) {
        if (control == Control::Seek && app_.duration() <= 0) return;
        SetCapture(hwnd_);
        if (GetCapture() != hwnd_) {
            app_.trace(L"Could not capture mouse for slider.");
            if (control == Control::Seek) app_.seek(app_.duration() * sliderValue(point.x, layout::seekTrack) / 1000.0);
            else app_.setVolume(sliderValue(point.x, layout::volumeTrack) / 10);
            return;
        }
        drag_ = control;
        updateDrag(point);
    } else if (control != Control::None) {
        // Win98 button behaviour: the button shows its pressed bevel while the
        // left mouse button is held down over it and activates on release.
        SetCapture(hwnd_);
        if (GetCapture() == hwnd_) {
            pressed_ = control;
            pressedInside_ = true;
            view_.pressed = control;
            invalidate(layout::bounds(control));
        } else {
            activate(control);
        }
    }
}

void PlayerWindow::updatePress(POINT point, bool down) {
    if (pressed_ == Control::None) return;
    const bool inside = down && controlAt(point) == pressed_;
    if (inside == pressedInside_) return;
    pressedInside_ = inside;
    view_.pressed = inside ? pressed_ : Control::None;
    invalidate(layout::bounds(pressed_));
}

void PlayerWindow::releasePress(POINT point) {
    if (pressed_ == Control::None) return;
    const auto control = pressed_;
    const bool inside = controlAt(point) == control;
    pressed_ = Control::None;
    pressedInside_ = false;
    if (view_.pressed != Control::None) {
        view_.pressed = Control::None;
        invalidate(layout::bounds(control));
    }
    if (GetCapture() == hwnd_ && !ReleaseCapture()) app_.trace(L"Could not release mouse capture.");
    if (inside) activate(control);
}

void PlayerWindow::cancelPress() {
    if (pressed_ == Control::None) return;
    const auto control = pressed_;
    pressed_ = Control::None;
    pressedInside_ = false;
    if (view_.pressed != Control::None) {
        view_.pressed = Control::None;
        invalidate(layout::bounds(control));
    }
    if (GetCapture() == hwnd_ && !ReleaseCapture()) app_.trace(L"Could not release mouse capture.");
}

// --- playlist window helpers ------------------------------------------------

void PlayerWindow::invalidatePlaylist() {
    playlistDirty_ = true;
    if (playlist_ && IsWindow(playlist_) && !IsIconic(playlist_)) {
        if (!InvalidateRect(playlist_, nullptr, FALSE)) app_.trace(L"Could not invalidate playlist window.");
    }
}

int PlayerWindow::visiblePlaylistRows() const {
    RECT client{};
    if (playlist_ && IsWindow(playlist_) && GetClientRect(playlist_, &client)) {
        return layout::playlistVisibleRows(static_cast<int>(client.bottom - client.top));
    }
    return layout::playlistVisibleRows(layout::playlistHeight);
}

// Draw the playlist at its real client height. Its list expands while the
// title and footer stay fixed, avoiding the old 3:2 letterbox scaling.
void PlayerWindow::paintPlaylist(HWND window, HDC target, const RECT& update, bool full) {
    RECT client{};
    if (!GetClientRect(window, &client)) return;
    const int cw = std::max(1L, client.right - client.left);
    const int ch = std::max(1L, client.bottom - client.top);
    const RECT all{0, 0, cw, ch};

    if (!playlistBackDc_ || playlistBackWidth_ != cw || playlistBackHeight_ != ch) {
        if (playlistBackDc_) {
            if (playlistBackOriginal_) SelectObject(playlistBackDc_, playlistBackOriginal_);
            DeleteDC(playlistBackDc_);
        }
        if (playlistBackBitmap_) DeleteObject(playlistBackBitmap_);
        playlistBackDc_ = CreateCompatibleDC(target);
        playlistBackBitmap_ = playlistBackDc_ ? CreateCompatibleBitmap(target, cw, ch) : nullptr;
        playlistBackOriginal_ = playlistBackBitmap_ ? SelectObject(playlistBackDc_, playlistBackBitmap_) : nullptr;
        if (!playlistBackDc_ || !playlistBackBitmap_ || !playlistBackOriginal_ ||
            playlistBackOriginal_ == HGDI_ERROR) {
            if (playlistBackDc_) DeleteDC(playlistBackDc_);
            if (playlistBackBitmap_) DeleteObject(playlistBackBitmap_);
            playlistBackDc_ = nullptr;
            playlistBackBitmap_ = nullptr;
            playlistBackOriginal_ = nullptr;
            playlistBackWidth_ = playlistBackHeight_ = 0;
        } else {
            playlistBackWidth_ = cw;
            playlistBackHeight_ = ch;
            playlistDirty_ = true;
        }
    }

    if (playlistBackDc_ && playlistBackBitmap_ && playlistBackOriginal_) {
        if (playlistDirty_) {
            const auto brush = CreateSolidBrush(RGB(192, 192, 192));
            if (brush) {
                FillRect(playlistBackDc_, &all, brush);
                DeleteObject(brush);
            }
            playlistDirty_ = !canvas_.drawPlaylist(playlistBackDc_, app_, view_, icons_, ch);
        }
        const RECT from = full ? all : update;
        if (BitBlt(target, from.left, from.top, from.right - from.left, from.bottom - from.top,
                   playlistBackDc_, from.left, from.top, SRCCOPY)) return;
        app_.trace(L"Playlist back-buffer copy failed; using direct rendering.");
    }

    const auto brush = CreateSolidBrush(RGB(192, 192, 192));
    if (brush) {
        FillRect(target, &all, brush);
        DeleteObject(brush);
    }
    if (!canvas_.drawPlaylist(target, app_, view_, icons_, ch))
        app_.trace(L"Playlist direct rendering failed.");
}

void PlayerWindow::updateDrag(POINT point) {
    if (drag_ == Control::Seek) seekPreview_ = sliderValue(point.x, layout::seekTrack);
    else if (drag_ == Control::Volume) app_.setVolume(sliderValue(point.x, layout::volumeTrack) / 10);
}

void PlayerWindow::finishDrag(POINT point) {
    updateDrag(point);
    if (drag_ == Control::Seek) app_.seek(app_.duration() * seekPreview_ / 1000.0);
    drag_ = Control::None;
    if (GetCapture() == hwnd_ && !ReleaseCapture()) app_.trace(L"Could not release slider capture.");
}

void PlayerWindow::handleDrop(HDROP drop) {
    const DropHandle release{drop};
    const auto count = DragQueryFileW(drop, 0xFFFFFFFF, nullptr, 0);
    std::vector<std::wstring> paths;
    paths.reserve(count);
    for (UINT i = 0; i < count; ++i) {
        const auto length = DragQueryFileW(drop, i, nullptr, 0);
        std::wstring path(static_cast<std::size_t>(length) + 1, L'\0');
        const auto copied = DragQueryFileW(drop, i, path.data(), length + 1);
        if (!copied) {
            app_.trace(L"Could not read the path of a dropped file.");
            continue;
        }
        path.resize(copied);
        paths.push_back(std::move(path));
    }
    if (!paths.empty()) app_.import({ImportMode::Append, std::move(paths), {}});
}

POINT PlayerWindow::designPoint(LPARAM point) const {
    return designPoint(POINT{GET_X_LPARAM(point), GET_Y_LPARAM(point)});
}

POINT PlayerWindow::designPoint(POINT point) const {
    point = viewport_.point(point);
    constexpr int innerWidth = layout::width - 8;
    const int innerHeight = MulDiv(layout::height, innerWidth, layout::width);
    const int offsetY = (layout::height - innerHeight) / 2;
    return {
        MulDiv(point.x - 4, layout::width, innerWidth),
        MulDiv(point.y - offsetY, layout::height, innerHeight)
    };
}

RECT PlayerWindow::designPixels(RECT bounds) const {
    const auto area = viewport_.area;
    const int viewportWidth = static_cast<int>(area.right - area.left);
    const int viewportHeight = static_cast<int>(area.bottom - area.top);
    constexpr int innerWidth = layout::width - 8;
    const int innerHeight = MulDiv(viewportHeight, innerWidth, layout::width);
    const int offsetX = (viewportWidth - innerWidth) / 2;
    const int offsetY = (viewportHeight - innerHeight) / 2;
    const auto floorScale = [](LONG value, int extent, int designExtent) {
        return static_cast<LONG>((static_cast<long long>(value) * extent) / designExtent);
    };
    const auto ceilScale = [](LONG value, int extent, int designExtent) {
        const auto product = static_cast<long long>(value) * extent;
        return static_cast<LONG>((product + designExtent - 1) / designExtent);
    };
    return {
        area.left + offsetX + floorScale(bounds.left, innerWidth, layout::width),
        area.top + offsetY + floorScale(bounds.top, innerHeight, layout::height),
        area.left + offsetX + ceilScale(bounds.right, innerWidth, layout::width),
        area.top + offsetY + ceilScale(bounds.bottom, innerHeight, layout::height)
    };
}

std::wstring PlayerWindow::controlName(Control control) const {
    if (control < Control::None || control >= Control::Count) return {};
    if (control == Control::None) return L"XP Mini Player";
    if (control >= Control::Row1 && control <= Control::Row5 && visible(control)) {
        const auto index = view_.playlistScroll + static_cast<std::size_t>(static_cast<long>(control) - static_cast<long>(Control::Row1));
        return app_.playlist().tracks()[index].title;
    }
    return controlNames[static_cast<std::size_t>(control)];
}

std::wstring PlayerWindow::controlValue(Control control) const {
    if (control == Control::None) return view_.import ? view_.import->text : app_.status();
    if (control == Control::Seek) return formatTime(app_.position());
    if (control == Control::Volume) return std::to_wstring(app_.preferences().volume) + L"%";
    return {};
}

RECT PlayerWindow::controlScreenRect(Control control) const {
    auto bounds = control == Control::None ? clientRect() : designPixels(layout::bounds(control));
    SetLastError(ERROR_SUCCESS);
    if (!MapWindowPoints(hwnd_, nullptr, reinterpret_cast<POINT*>(&bounds), 2) && GetLastError())
        app_.trace(L"Could not map a control to screen coordinates.");
    return bounds;
}

Control PlayerWindow::controlAtScreen(POINT point) const {
    if (!ScreenToClient(hwnd_, &point)) return Control::None;
    return controlAt(designPoint(point));
}

long PlayerWindow::controlState(Control control) const {
    long state = STATE_SYSTEM_FOCUSABLE;
    if (control != Control::None && !visible(control)) state |= STATE_SYSTEM_INVISIBLE;
    if (view_.focus == control && GetFocus() == hwnd_) state |= STATE_SYSTEM_FOCUSED;
    if ((control == Control::Mute && app_.preferences().muted) ||
        (control == Control::Repeat && app_.preferences().repeat == RepeatMode::Playlist) ||
        (control == Control::OpenQueue && view_.playlistVisible)) state |= STATE_SYSTEM_CHECKED;
    const auto menu = layout::menuIndex(control);
    if (menu >= 0) state |= menu == view_.openMenu ? STATE_SYSTEM_EXPANDED : STATE_SYSTEM_COLLAPSED;
    if (control >= Control::Row1 && control <= Control::Row5 && visible(control)) {
        const auto row = view_.playlistScroll + static_cast<std::size_t>(static_cast<long>(control) - static_cast<long>(Control::Row1));
        state |= STATE_SYSTEM_SELECTABLE;
        if (app_.playlist().current() == row) state |= STATE_SYSTEM_SELECTED;
    }
    return state;
}

bool PlayerWindow::selectAccessible(Control control, bool invoke) {
    if (control != Control::None && !visible(control)) return false;
    if (GetFocus() != hwnd_) SetFocus(hwnd_);
    changeFocus(control);
    if (invoke) activate(control);
    refresh();
    return true;
}

LRESULT CALLBACK PlayerWindow::windowProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam) noexcept {
    auto* self = reinterpret_cast<PlayerWindow*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (message == WM_NCCREATE) {
        const auto* create = reinterpret_cast<const CREATESTRUCTW*>(lParam);
        self = static_cast<PlayerWindow*>(create->lpCreateParams);
        SetLastError(ERROR_SUCCESS);
        if (!SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self)) && GetLastError()) return FALSE;
        self->hwnd_ = hwnd;
    }
    if (!self) return DefWindowProcW(hwnd, message, wParam, lParam);
    if (message == WM_NCDESTROY) {
        SetLastError(ERROR_SUCCESS);
        if (!SetWindowLongPtrW(hwnd, GWLP_USERDATA, 0) && GetLastError())
            self->app_.trace(L"Could not clear window context.");
        const auto result = DefWindowProcW(hwnd, message, wParam, lParam);
        self->hwnd_ = nullptr;
        return result;
    }
    try {
        return self->handle(message, wParam, lParam);
    } catch (const std::exception& error) {
        OutputDebugStringA(error.what());
        self->app_.trace(L"Exception while handling a window message.");
        if (message == WM_CREATE) return -1;
        if (message == WM_DESTROY) PostQuitMessage(1);
        return 0;
    }
}

LRESULT PlayerWindow::handle(UINT message, WPARAM wParam, LPARAM lParam) {
    switch (message) {
        case WM_CREATE:
            DragAcceptFiles(hwnd_, TRUE);
            if (!refreshCustomFrame(hwnd_)) app_.report(L"COULD NOT APPLY PLAYER FRAME", GetLastError());
            suppressDwmBorder(hwnd_);
            if (!SetTimer(hwnd_, kUiTimer, 120, nullptr)) {
                app_.report(L"COULD NOT START UI TIMER", GetLastError());
                return -1;
            }
            if (app_.preferences().alwaysOnTop) changeTopmost(true);
            app_.start(hwnd_);
            viewport_ = layout::Viewport(clientRect());
            // Request a clean, standard 1:1 scaling of the design buffer.
            if (HDC dc = GetDC(hwnd_)) {
                SetStretchBltMode(dc, COLORONCOLOR);
                ReleaseDC(hwnd_, dc);
            }
            return 0;
        case WM_NCCALCSIZE:
            // Removing the native frame requires handling the TRUE form. Let
            // DefWindowProc handle the RECT-only form.
            if (wParam) return 0;
            break;
        case WM_NCACTIVATE:
            // Suppress both the legacy non-client frame and the separate DWM
            // border that otherwise changes colour when focus leaves the player.
            suppressDwmBorder(hwnd_);
            if (IsIconic(hwnd_)) break;
            return DefWindowProcW(hwnd_, message, wParam, static_cast<LPARAM>(-1));
        case WM_NCPAINT: return 0;
        case WM_ACTIVATE:
            suppressDwmBorder(hwnd_);
            if (!IsIconic(hwnd_)) {
                forceFullRepaint();
                if (LOWORD(wParam) != WA_INACTIVE) syncPlaylistZOrder();
            }
            break;
        case WM_ACTIVATEAPP:
            suppressDwmBorder(hwnd_);
            if (wParam && !IsIconic(hwnd_)) forceFullRepaint();
            break;
        case WM_SYSCOMMAND:
            // No maximize: ignore the system maximise command entirely.
            if ((wParam & 0xFFF0) == SC_MAXIMIZE) return 0;
            break;
        case WM_GETMINMAXINFO: {
            auto* limits = reinterpret_cast<MINMAXINFO*>(lParam);
            auto dpi = GetDpiForWindow(hwnd_);
            if (!dpi) dpi = GetDpiForSystem();
            // The window has no native frame (WM_NCCALCSIZE returns 0), so the
            // client area equals the full window. The minimum is the 369x479
            // design in device pixels (never less at any DPI): scale is always
            // >= 1.0, so StretchBlt never shrinks the bitmap and text stays 1:1
            // and crisp. On high-DPI displays the window therefore opens at
            // 1:1 pixels rather than being enlarged by the DPI factor.
            limits->ptMinTrackSize = {layout::width, layout::height};
            // Not maximizable: tracks cannot exceed the design size.
            limits->ptMaxTrackSize = {layout::width, layout::height};
            MONITORINFO monitor{};
            monitor.cbSize = sizeof(monitor);
            if (GetMonitorInfoW(MonitorFromWindow(hwnd_, MONITOR_DEFAULTTONEAREST), &monitor)) {
                limits->ptMaxPosition = {monitor.rcWork.left - monitor.rcMonitor.left,
                                         monitor.rcWork.top - monitor.rcMonitor.top};
                limits->ptMaxSize = {monitor.rcWork.right - monitor.rcWork.left,
                                     monitor.rcWork.bottom - monitor.rcWork.top};
            } else app_.trace(L"Could not read monitor geometry.");
            return 0;
        }
        case WM_DPICHANGED: {
            const auto& area = *reinterpret_cast<const RECT*>(lParam);
            if (!SetWindowPos(hwnd_, nullptr, area.left, area.top, area.right - area.left,
                              area.bottom - area.top, SWP_NOZORDER | SWP_NOACTIVATE))
                app_.report(L"COULD NOT APPLY DPI CHANGE", GetLastError());
            return 0;
        }
        case WM_NCHITTEST: {
            POINT point{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
            if (!ScreenToClient(hwnd_, &point)) return HTCLIENT;
            const auto design = designPoint(point);
            const auto control = controlAt(design);
            if (control >= Control::Minimize && control <= Control::Close) return HTCLIENT;
            if (!IsZoomed(hwnd_)) {
                RECT r{};
                GetClientRect(hwnd_, &r);
                const auto grip = std::max(3, MulDiv(5, static_cast<int>(GetDpiForWindow(hwnd_)), 96));
                const bool left = point.x < grip;
                const bool right = point.x >= r.right - grip;
                const bool top = point.y < grip;
                const bool bottom = point.y >= r.bottom - grip;
                if (top) return left ? HTTOPLEFT : right ? HTTOPRIGHT : HTTOP;
                if (bottom) return left ? HTBOTTOMLEFT : right ? HTBOTTOMRIGHT : HTBOTTOM;
                if (left) return HTLEFT;
                if (right) return HTRIGHT;
            }
            if (layout::contains(layout::caption, design)) return HTCAPTION;
            return HTCLIENT;
        }
        case WM_NCLBUTTONDBLCLK:
            // Title-bar double click does nothing: the player cannot be maximized.
            return 0;
        case WM_ERASEBKGND: return 1;
        case WM_PAINT: {
            const PaintHandle paint{hwnd_};
            if (!paint.dc) {
                app_.trace(L"BeginPaint failed.");
                return 0;
            }
            PlayerWindow::paint(paint.dc, paint.state.rcPaint, false);
            return 0;
        }
        case WM_LBUTTONDOWN: {
            const auto point = designPoint(lParam);
            view_.hovered = controlAt(point);
            redraw();
            click(point);
            refresh();
            return 0;
        }
        case WM_MOUSEMOVE: {
            TRACKMOUSEEVENT tracking{sizeof(tracking), TME_LEAVE, hwnd_, 0};
            TrackMouseEvent(&tracking);
            const auto point = designPoint(lParam);
            const auto hovered = controlAt(point);
            bool menuChanged = false;
            if (view_.openMenu >= 0) {
                const int hoveredMenu = layout::menuIndex(hovered);
                if (hoveredMenu >= 0 && hoveredMenu != view_.openMenu) {
                    openMenu(hoveredMenu, false);
                    menuChanged = true;
                } else {
                    int row = -1;
                    const auto& items = menuItems(view_.openMenu);
                    for (std::size_t i = 0; i < items.size(); ++i) {
                        if (!items[i].separator &&
                            layout::contains(layout::popupRow(view_.openMenu, i), point)) {
                            row = static_cast<int>(i);
                            break;
                        }
                    }
                    if (row != view_.activeMenuRow) {
                        view_.activeMenuRow = row;
                        menuChanged = true;
                    }
                }
            }
            if (view_.hovered != hovered) {
                view_.hovered = hovered;
                menuChanged = true;
            }
            if (menuChanged) redraw();
            if (drag_ != Control::None && (wParam & MK_LBUTTON)) {
                updateDrag(point);
                refresh();
            } else if (pressed_ != Control::None) {
                updatePress(point, (wParam & MK_LBUTTON) != 0);
            }
            return 0;
        }
        case WM_MOUSELEAVE:
            // Preserve a hover currently owned by the playlist, but repaint
            // this surface so no stale main-window hover remains visible.
            if (view_.hovered != Control::CloseQueue &&
                view_.hovered != Control::QueueAdd &&
                view_.hovered != Control::QueueSave &&
                view_.hovered != Control::QueueClear)
                view_.hovered = Control::None;
            redraw();
            return 0;
        case WM_LBUTTONUP:
            if (drag_ != Control::None) {
                finishDrag(designPoint(lParam));
                refresh();
            } else if (pressed_ != Control::None) {
                releasePress(designPoint(lParam));
            }
            return 0;
        case WM_CANCELMODE:
            if (GetCapture() == hwnd_ && !ReleaseCapture()) app_.trace(L"Could not cancel slider capture.");
            [[fallthrough]];
        case WM_CAPTURECHANGED:
            drag_ = Control::None;
            cancelPress();
            refresh();
            return 0;
        case WM_UPDATEUISTATE:
            // Never let the system draw focus rectangles or keyboard-cue underlines.
            return 0;
        case WM_MOUSEWHEEL:
            wheelDelta_ += GET_WHEEL_DELTA_WPARAM(wParam);
            while (std::abs(wheelDelta_) >= WHEEL_DELTA) {
                const int step = wheelDelta_ > 0 ? 1 : -1;
                wheelDelta_ -= step * WHEEL_DELTA;
                if (view_.playlistVisible) scrollPlaylist(-step);
                else app_.setVolume(app_.preferences().volume + step * 5);
            }
            refresh();
            return 0;
        case WM_DROPFILES:
            handleDrop(reinterpret_cast<HDROP>(wParam));
            refresh();
            return 0;
        case WM_SYSKEYDOWN:
            if (wParam != VK_F10) break;
            [[fallthrough]];
        case WM_KEYDOWN:
            if (!keyDown(wParam)) break;
            refresh();
            return 0;
        case WM_SYSKEYUP:
            if (wParam == VK_F10) return 0;
            break;
        case WM_COMMAND:
            if (lParam != 0 || LOWORD(wParam) < CmdOpenFiles || LOWORD(wParam) > CmdMoveTrackDown) break;
            runCommand(LOWORD(wParam));
            refresh();
            return 0;
        case WM_GETOBJECT:
            if (static_cast<LONG>(lParam) == OBJID_CLIENT) return accessibleObject(*this, wParam);
            break;
        case kAccessibleAction:
            return selectAccessible(static_cast<Control>(wParam), lParam != 0) ? TRUE : FALSE;
        case WM_TIMER:
            if (wParam != kUiTimer || closing_) break;
            app_.tick();
            refresh();
            return 0;
        case kMediaEventMessage:
            if (!closing_) {
                app_.processMediaEvents();
                refresh();
            }
            return 0;
        case WM_SIZE:
            viewport_ = layout::Viewport(clientRect());
            redraw();
            // SIZE_MINIMIZED / SIZE_RESTORED / SIZE_MAXIMIZED all pass through
            // here; force the clean full repaint so no white strip survives.
            if (wParam == SIZE_MINIMIZED) {
                releaseBackbuffer();
                if (playlist_ && playlistDockEdge_ != kDockNone) playlistDockDirty_ = true;
            } else {
                forceFullRepaint();
                if (playlist_ && playlistVisible_) {
                    if (!IsWindowVisible(playlist_)) ShowWindow(playlist_, SW_SHOWNOACTIVATE);
                    updatePlaylistPlacement();
                    syncPlaylistZOrder();
                }
            }
            return 0;
        case WM_MOVE:
            syncDockedPlaylist();
            return 0;
        case WM_WINDOWPOSCHANGED: {
            const auto* pos = reinterpret_cast<const WINDOWPOS*>(lParam);
            if (pos && !(pos->flags & SWP_NOMOVE)) syncDockedPlaylist();
            break;
        }
        case WM_CLOSE:
            runCommand(CmdExit);
            return 0;
        case WM_DESTROY:
            closing_ = true;
            destroyPlaylistWindow();
            releaseBackbuffer();
            DragAcceptFiles(hwnd_, FALSE);
            if (!KillTimer(hwnd_, kUiTimer)) app_.trace(L"Could not remove UI timer.");
            app_.shutdown();
            PostQuitMessage(0);
            return 0;
        default: break;
    }
    return DefWindowProcW(hwnd_, message, wParam, lParam);
}


// ---------------------------------------------------------------------------
// Playlist window procedure
// ---------------------------------------------------------------------------

LRESULT CALLBACK PlayerWindow::playlistWindowProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam) noexcept {
    auto* self = reinterpret_cast<PlayerWindow*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (message == WM_NCCREATE) {
        const auto* create = reinterpret_cast<const CREATESTRUCTW*>(lParam);
        self = static_cast<PlayerWindow*>(create->lpCreateParams);
        SetLastError(ERROR_SUCCESS);
        if (!SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self)) && GetLastError()) return FALSE;
        if (self) self->playlist_ = hwnd;
    }
    if (!self) return DefWindowProcW(hwnd, message, wParam, lParam);
    if (message == WM_NCDESTROY) {
        SetLastError(ERROR_SUCCESS);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, 0);
        self->playlist_ = nullptr;
        self->playlistVisible_ = false;
        self->playlistDockDirty_ = false;
        self->playlistDockEdge_ = kDockNone;
        const auto result = DefWindowProcW(hwnd, message, wParam, lParam);
        return result;
    }
    try {
        return self->handlePlaylist(hwnd, message, wParam, lParam);
    } catch (const std::exception& error) {
        OutputDebugStringA(error.what());
        self->app_.trace(L"Exception while handling a playlist window message.");
        if (message == WM_CREATE) return -1;
        return 0;
    }
}

LRESULT PlayerWindow::handlePlaylist(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam) {
    const auto playlistDesignPoint = [](POINT point, int height) {
        constexpr int innerWidth = layout::playlistWidth - 8;
        const int innerHeight = MulDiv(height, innerWidth, layout::playlistWidth);
        const int offsetY = (height - innerHeight) / 2;
        return POINT{
            MulDiv(point.x - 4, layout::playlistWidth, innerWidth),
            MulDiv(point.y - offsetY, height, innerHeight)
        };
    };
    const auto playlistControlAt = [](POINT point, int height) {
        if (layout::contains(layout::plClose, point)) return Control::CloseQueue;
        if (layout::contains(layout::playlistActionButton(Control::QueueAdd, height), point))
            return Control::QueueAdd;
        if (layout::contains(layout::playlistActionButton(Control::QueueSave, height), point))
            return Control::QueueSave;
        if (layout::contains(layout::playlistActionButton(Control::QueueClear, height), point))
            return Control::QueueClear;
        return Control::None;
    };
    switch (message) {
        case WM_CREATE:
            if (!refreshCustomFrame(hwnd)) app_.report(L"COULD NOT APPLY PLAYLIST FRAME", GetLastError());
            suppressDwmBorder(hwnd);
            playlistDirty_ = true;
            return 0;
        case WM_NCCALCSIZE:
            if (wParam) return 0;
            break;
        case WM_NCACTIVATE:
            suppressDwmBorder(hwnd);
            if (IsIconic(hwnd)) break;
            return DefWindowProcW(hwnd, message, wParam, static_cast<LPARAM>(-1));
        case WM_NCPAINT: return 0;
        case WM_ERASEBKGND: return 1;
        case WM_GETMINMAXINFO: {
            auto* limits = reinterpret_cast<MINMAXINFO*>(lParam);
            limits->ptMinTrackSize = {layout::playlistWidth, layout::playlistMinHeight};
            // Lock horizontal tracking while leaving vertical growth unrestricted.
            limits->ptMaxTrackSize.x = layout::playlistWidth;
            return 0;
        }
        case WM_ACTIVATE:
            suppressDwmBorder(hwnd);
            if (!IsIconic(hwnd)) {
                playlistDirty_ = true;
                InvalidateRect(hwnd, nullptr, FALSE);
                UpdateWindow(hwnd);
            }
            // Let DefWindowProc keep normal keyboard-focus/activation behaviour.
            break;
        case WM_ACTIVATEAPP:
            suppressDwmBorder(hwnd);
            playlistDirty_ = true;
            InvalidateRect(hwnd, nullptr, FALSE);
            break;
        case WM_PAINT: {
            const PaintHandle paint{hwnd};
            if (!paint.dc) return 0;
            paintPlaylist(hwnd, paint.dc, paint.state.rcPaint, false);
            return 0;
        }
        case WM_MOVING: {
            // Live snap while dragging: once released the WM_EXITSIZEMOVE
            // handler commits the edge, this just shows the magnetic feel.
            return 0;
        }
        case WM_SIZE: {
            RECT client{};
            GetClientRect(hwnd, &client);
            const auto rows = static_cast<std::size_t>(
                layout::playlistVisibleRows(static_cast<int>(client.bottom - client.top)));
            const auto size = app_.playlist().size();
            view_.playlistScroll = std::min(view_.playlistScroll, size > rows ? size - rows : 0);
            playlistDirty_ = true;
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        }
        case WM_EXITSIZEMOVE:
            updatePlaylistPlacement();
            playlistDirty_ = true;
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        case WM_NCHITTEST: {
            POINT point{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
            if (!ScreenToClient(hwnd, &point)) return HTCLIENT;
            RECT client{};
            GetClientRect(hwnd, &client);
            const int height = static_cast<int>(client.bottom - client.top);

            const auto design = playlistDesignPoint(point, height);
            // Keep the close/footer controls clickable at the top and bottom edges.
            if (layout::contains(layout::plClose, design) ||
                layout::contains(layout::playlistActionButton(Control::QueueAdd, height), design) ||
                layout::contains(layout::playlistActionButton(Control::QueueSave, height), design) ||
                layout::contains(layout::playlistActionButton(Control::QueueClear, height), design)) return HTCLIENT;

            const int grip = std::max(3, MulDiv(5, static_cast<int>(GetDpiForWindow(hwnd)), 96));
            if (point.y < grip) return HTTOP;
            if (point.y >= client.bottom - grip) return HTBOTTOM;

            // Side hit zones deliberately remain client area: width never resizes.
            if (point.x < grip || point.x >= client.right - grip) return HTCLIENT;
            if (layout::contains(layout::playlistCaption, design)) return HTCAPTION;
            return HTCLIENT;
        }
        case WM_LBUTTONDOWN: {
            RECT client{};
            GetClientRect(hwnd, &client);
            const int height = static_cast<int>(client.bottom - client.top);
            const POINT point = playlistDesignPoint(
                POINT{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)}, height);
            const Control hit = playlistControlAt(point, height);
            if (view_.hovered != hit) {
                view_.hovered = hit;
                playlistDirty_ = true;
                InvalidateRect(hwnd, nullptr, FALSE);
            }

            const int rows = layout::playlistVisibleRows(height);
            for (int slot = 0; slot < rows; ++slot) {
                if (layout::contains(layout::playlistRowBounds(slot, height), point)) {
                    const auto index = view_.playlistScroll + static_cast<std::size_t>(slot);
                    if (index < app_.playlist().size()) {
                        app_.select(index);
                        refresh();
                    }
                    return 0;
                }
            }
            if (hit != Control::None) {
                pressed_ = hit;
                view_.pressed = hit;
                playlistDirty_ = true;
                InvalidateRect(hwnd, nullptr, FALSE);
                SetCapture(hwnd);
            }
            return 0;
        }
        case WM_MOUSEMOVE: {
            TRACKMOUSEEVENT tracking{sizeof(tracking), TME_LEAVE, hwnd, 0};
            TrackMouseEvent(&tracking);
            RECT client{};
            GetClientRect(hwnd, &client);
            const int height = static_cast<int>(client.bottom - client.top);
            const POINT point = playlistDesignPoint(
                POINT{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)}, height);
            const auto hovered = playlistControlAt(point, height);
            if (view_.hovered != hovered) {
                view_.hovered = hovered;
                playlistDirty_ = true;
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            if (pressed_ != Control::None) {
                bool inside = false;
                if (pressed_ == Control::CloseQueue) inside = layout::contains(layout::plClose, point);
                else if (pressed_ == Control::QueueAdd)
                    inside = layout::contains(layout::playlistActionButton(Control::QueueAdd, height), point);
                else if (pressed_ == Control::QueueSave)
                    inside = layout::contains(layout::playlistActionButton(Control::QueueSave, height), point);
                else if (pressed_ == Control::QueueClear)
                    inside = layout::contains(layout::playlistActionButton(Control::QueueClear, height), point);
                const auto shown = inside ? pressed_ : Control::None;
                if (view_.pressed != shown) {
                    view_.pressed = shown;
                    playlistDirty_ = true;
                    InvalidateRect(hwnd, nullptr, FALSE);
                }
            }
            return 0;
        }
        case WM_MOUSELEAVE:
            if (view_.hovered == Control::CloseQueue ||
                view_.hovered == Control::QueueAdd ||
                view_.hovered == Control::QueueSave ||
                view_.hovered == Control::QueueClear)
                view_.hovered = Control::None;
            playlistDirty_ = true;
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        case WM_LBUTTONUP: {
            if (pressed_ == Control::None) return 0;
            const auto hit = pressed_;
            pressed_ = Control::None;
            view_.pressed = Control::None;
            if (GetCapture() == hwnd) ReleaseCapture();

            RECT client{};
            GetClientRect(hwnd, &client);
            const int height = static_cast<int>(client.bottom - client.top);
            const POINT point = playlistDesignPoint(
                POINT{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)}, height);
            view_.hovered = playlistControlAt(point, height);
            bool inside = false;
            if (hit == Control::CloseQueue) inside = layout::contains(layout::plClose, point);
            else if (hit == Control::QueueAdd)
                inside = layout::contains(layout::playlistActionButton(Control::QueueAdd, height), point);
            else if (hit == Control::QueueSave)
                inside = layout::contains(layout::playlistActionButton(Control::QueueSave, height), point);
            else if (hit == Control::QueueClear)
                inside = layout::contains(layout::playlistActionButton(Control::QueueClear, height), point);

            if (inside) {
                switch (hit) {
                    case Control::CloseQueue: showPlaylistWindow(false); break;
                    case Control::QueueAdd: runCommand(CmdAddFiles); break;
                    case Control::QueueSave: runCommand(CmdSavePlaylist); break;
                    case Control::QueueClear: runCommand(CmdClearPlaylist); break;
                    default: break;
                }
            }
            playlistDirty_ = true;
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        }
        case WM_CAPTURECHANGED:
            if (pressed_ != Control::None) {
                pressed_ = Control::None;
                view_.pressed = Control::None;
                playlistDirty_ = true;
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;
        case WM_MOUSEWHEEL: {
            const int delta = GET_WHEEL_DELTA_WPARAM(wParam) > 0 ? -1 : 1;
            const auto size = app_.playlist().size();
            RECT client{};
            GetClientRect(hwnd, &client);
            const auto rows = static_cast<std::size_t>(
                layout::playlistVisibleRows(static_cast<int>(client.bottom - client.top)));
            const auto last = size > rows ? size - rows : 0;
            if (delta > 0 && view_.playlistScroll < last) ++view_.playlistScroll;
            else if (delta < 0 && view_.playlistScroll > 0) --view_.playlistScroll;
            playlistDirty_ = true;
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        }
        case WM_CLOSE:
            showPlaylistWindow(false);
            return 0;
        case WM_DESTROY:
            if (playlistBackDc_) {
                if (playlistBackOriginal_) SelectObject(playlistBackDc_, playlistBackOriginal_);
                DeleteDC(playlistBackDc_);
            }
            if (playlistBackBitmap_) DeleteObject(playlistBackBitmap_);
            playlistBackDc_ = nullptr;
            playlistBackBitmap_ = nullptr;
            playlistBackOriginal_ = nullptr;
            playlistBackWidth_ = playlistBackHeight_ = 0;
            return 0;
        default: break;
    }
    return DefWindowProcW(hwnd, message, wParam, lParam);
}
} // namespace xpplayer::ui

#pragma once

#include "app/application.hpp"
#include "ui/file_dialogs.hpp"
#include "ui/icon_atlas.hpp"
#include "ui/renderer.hpp"

#include <shellapi.h>
#include <utility>

namespace xpplayer::ui {

class PlayerWindow {
public:
    explicit PlayerWindow(Application& app);
    ~PlayerWindow();

    int run(HINSTANCE instance, int showCommand);

    [[nodiscard]] HWND hwnd() const noexcept { return hwnd_; }
    [[nodiscard]] HWND playlistHwnd() const noexcept { return playlist_; }
    [[nodiscard]] bool playlistShown() const noexcept { return playlistVisible_; }
    [[nodiscard]] Control focusControl() const noexcept { return view_.focus; }
    [[nodiscard]] bool visible(Control control) const;
    [[nodiscard]] std::wstring controlName(Control control) const;
    [[nodiscard]] std::wstring controlValue(Control control) const;
    [[nodiscard]] RECT controlScreenRect(Control control) const;
    [[nodiscard]] Control controlAtScreen(POINT point) const;
    [[nodiscard]] long controlState(Control control) const;
    bool selectAccessible(Control control, bool activate);

private:
    static LRESULT CALLBACK windowProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam) noexcept;
    static LRESULT CALLBACK playlistWindowProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam) noexcept;
    LRESULT handle(UINT message, WPARAM wParam, LPARAM lParam);
    LRESULT handlePlaylist(HWND window, UINT message, WPARAM wParam, LPARAM lParam);
    void refresh();
    void redraw();
    void forceFullRepaint();
    void paint(HDC target, const RECT& update, bool full);
    bool ensureBackbuffer(HDC target);
    void releaseBackbuffer();
    void invalidate(RECT bounds);
    void open(OpenKind kind, bool replace = false);
    void savePlaylist();
    void showTrackInfo();
    void showMessage(const wchar_t* title, const wchar_t* message, UINT icon);
    void runCommand(int command);
    void changeTopmost(bool enabled);
    void closeMenu();
    void openMenu(int index, bool keyboard);
    void changeMenuRow(int direction);
    void togglePlaylist();
    void scrollPlaylist(int direction);
    void changeFocus(Control control);
    void moveFocus(bool back);
    bool keyDown(WPARAM key);
    void activate(Control control);
    void click(POINT point);
    void updatePress(POINT point, bool down);
    void releasePress(POINT point);
    void cancelPress();
    void beginDialog();
    void endDialog();
    void handleDrop(HDROP drop);
    void updateDrag(POINT point);
    void finishDrag(POINT point);
    Control controlAt(POINT design) const;
    POINT designPoint(LPARAM point) const;
    RECT clientRect() const;
    bool playlistControlAt(POINT design, Control& control) const;
    RECT playlistRowRect(int slot, RECT client) const;

    // Floating playlist window (detachable, magnetic docking).
    void createPlaylistWindow();
    void destroyPlaylistWindow();
    void showPlaylistWindow(bool show);
    void updatePlaylistPlacement();
    void syncDockedPlaylist();
    void invalidatePlaylist();
    void drawPlaylistDesign(HDC reference);
    void paintPlaylist(HWND window, HDC target, const RECT& update, bool full);

    Application& app_;
    HINSTANCE instance_ = nullptr;
    HWND hwnd_ = nullptr;
    HWND playlist_ = nullptr;
    bool playlistVisible_ = false;
    bool playlistDirty_ = true;
    bool playlistDockDirty_ = false;
    int playlistDockEdge_ = 0; // 0 none, 1 right, 2 left, 3 top, 4 bottom
    std::pair<int, int> playlistDockOffset_{0, 0};
    RECT playlistDockRef_{};
    HDC playlistBackDc_ = nullptr;
    HBITMAP playlistBackBitmap_ = nullptr;
    HGDIOBJ playlistBackOriginal_ = nullptr;
    int playlistBackWidth_ = 0;
    int playlistBackHeight_ = 0;
    HDC playlistDesignDc_ = nullptr;
    HBITMAP playlistDesignBitmap_ = nullptr;
    HGDIOBJ playlistDesignOriginal_ = nullptr;

    IconAtlas icons_;
    View view_;
    Canvas canvas_;
    // Double-buffered client surface: the whole client (face colour + viewport)
    // is composed here and copied to the window DC in one BitBlt per paint.
    HDC backDc_ = nullptr;
    HBITMAP backBitmap_ = nullptr;
    HGDIOBJ backOriginal_ = nullptr;
    int backWidth_ = 0;
    int backHeight_ = 0;
    layout::Viewport viewport_;
    std::wstring caption_;
    std::wstring selectedPath_;
    std::optional<std::size_t> current_;
    std::size_t listSize_ = 0;
    std::size_t revision_ = 0;
    Control drag_ = Control::None;
    Control pressed_ = Control::None;
    bool pressedInside_ = false;
    int seekPreview_ = 0;
    int wheelDelta_ = 0;
    bool dirty_ = true;
    bool closing_ = false;
};

} // namespace xpplayer::ui

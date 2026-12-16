#pragma once

#include <windows.h>
#include <string>
#include <vector>

namespace xpplayer::ui {

enum class OpenKind { Audio, Folder, Playlist, Artwork };

HRESULT openPaths(HWND owner, OpenKind kind, std::vector<std::wstring>& paths);
HRESULT savePlaylistPath(HWND owner, std::wstring& path);

} // namespace xpplayer::ui

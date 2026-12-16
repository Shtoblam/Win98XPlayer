#pragma once

#include "playlist/player_core.hpp"

#include <filesystem>
#include <functional>
#include <iosfwd>
#include <stop_token>
#include <system_error>

namespace xpplayer {

struct Preferences {
    int volume = 38;
    bool muted = false;
    RepeatMode repeat = RepeatMode::Off;
    bool alwaysOnTop = false;
    bool showStatus = true;
};

struct Settings {
    Preferences preferences;
    bool shuffle = false;
};

struct SessionPosition {
    std::size_t selected = 0;
    double seconds = 0;
};

struct PlaylistFile {
    std::vector<std::wstring> paths;
    SessionPosition position;
    std::size_t invalidLines = 0;
};

std::error_code writeFileAtomically(const std::filesystem::path& target,
                                    const std::function<void(std::ostream&)>& write);
Settings readSettings(const std::filesystem::path& path, std::error_code& error);
std::error_code writeSettings(const std::filesystem::path& path, const Settings& settings);
PlaylistFile readPlaylist(const std::filesystem::path& path, std::error_code& error,
                          std::stop_token stop = {});
std::error_code writePlaylist(const std::filesystem::path& path, const std::vector<Track>& tracks,
                             std::optional<SessionPosition> position = std::nullopt);
std::wstring fromUtf8(const std::string& value);
std::string toUtf8(const std::wstring& value);

} // namespace xpplayer

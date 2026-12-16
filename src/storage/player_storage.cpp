#include "storage/player_storage.hpp"

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <objbase.h>
#else
#include <codecvt>
#include <random>
#endif

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <fstream>
#include <iomanip>
#include <limits>
#include <locale>
#include <sstream>
#include <string_view>

namespace xpplayer {
namespace fs = std::filesystem;
namespace {

std::error_code ioError() {
    return std::make_error_code(std::errc::io_error);
}

fs::path temporaryPath(const fs::path& target) {
#ifdef _WIN32
    GUID guid{};
    wchar_t suffix[40]{};
    if (FAILED(CoCreateGuid(&guid)) || !StringFromGUID2(guid, suffix, 40)) return {};
    return target.parent_path() / (std::wstring(L"xpplayer-") + suffix + L".tmp");
#else
    std::random_device random;
    return target.parent_path() /
        ("xpplayer-" + std::to_string(random()) + "-" + std::to_string(random()) + ".tmp");
#endif
}

struct PendingFile {
    fs::path path;
    ~PendingFile() {
        if (path.empty()) return;
        std::error_code ignored;
        fs::remove(path, ignored);
    }
};

} // namespace

std::error_code writeFileAtomically(const fs::path& target,
                                    const std::function<void(std::ostream&)>& write) {
    std::error_code error;
    PendingFile temp{temporaryPath(target)};
    if (temp.path.empty()) return ioError();
    {
        std::ofstream file(temp.path, std::ios::binary);
        if (!file) return ioError();
        write(file);
        file.close();
        if (!file) error = ioError();
    }
    if (!error) {
#ifdef _WIN32
        if (!MoveFileExW(temp.path.c_str(), target.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
            error = {static_cast<int>(GetLastError()), std::system_category()};
#else
        fs::rename(temp.path, target, error);
#endif
    }
    if (!error) temp.path.clear();
    return error;
}

namespace {

std::string_view trim(std::string_view text) {
    const auto first = text.find_first_not_of(" \t\r");
    if (first == std::string_view::npos) return {};
    return text.substr(first, text.find_last_not_of(" \t\r") - first + 1);
}

int readInt(std::string_view value, int fallback) {
    int result = 0;
    const auto parsed = std::from_chars(value.data(), value.data() + value.size(), result);
    return parsed.ec == std::errc{} && parsed.ptr == value.data() + value.size() ? result : fallback;
}

std::string sanitizedLabel(const Track& track) {
    auto label = toUtf8(trackArtist(&track) + L" - " + track.title);
    std::replace_if(label.begin(), label.end(), [](char ch) { return ch == '\r' || ch == '\n'; }, ' ');
    return label;
}

} // namespace

std::wstring fromUtf8(const std::string& value) {
    if (value.empty() || value.size() > static_cast<std::size_t>(std::numeric_limits<int>::max())) return {};
#ifdef _WIN32
    const auto length = static_cast<int>(value.size());
    const int count = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, value.data(), length, nullptr, 0);
    if (count <= 0) return {};
    std::wstring result(static_cast<std::size_t>(count), L'\0');
    if (!MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, value.data(), length, result.data(), count)) return {};
    return result;
#else
    try {
        return std::wstring_convert<std::codecvt_utf8<wchar_t>>{}.from_bytes(value);
    } catch (const std::range_error&) {
        return {};
    }
#endif
}

std::string toUtf8(const std::wstring& value) {
    if (value.empty() || value.size() > static_cast<std::size_t>(std::numeric_limits<int>::max())) return {};
#ifdef _WIN32
    const auto length = static_cast<int>(value.size());
    const int count = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, value.data(), length,
                                         nullptr, 0, nullptr, nullptr);
    if (count <= 0) return {};
    std::string result(static_cast<std::size_t>(count), '\0');
    if (!WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, value.data(), length, result.data(),
                             count, nullptr, nullptr)) return {};
    return result;
#else
    try {
        return std::wstring_convert<std::codecvt_utf8<wchar_t>>{}.to_bytes(value);
    } catch (const std::range_error&) {
        return {};
    }
#endif
}

Settings readSettings(const fs::path& path, std::error_code& error) {
    error.clear();
    Settings settings;
    const auto exists = fs::exists(path, error);
    if (!exists || error) return settings;
    std::ifstream file(path, std::ios::binary);
    if (!file) {
        error = ioError();
        return settings;
    }

    std::string data;
    std::array<char, 8193> bytes{};
    file.read(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    if (!file.eof() || file.bad()) {
        error = ioError();
        return settings;
    }
    data.assign(bytes.data(), static_cast<std::size_t>(file.gcount()));
    if (data.starts_with("\xEF\xBB\xBF")) data.erase(0, 3);
    if (data.starts_with("\xFF\xFE")) {
        // The legacy Win32 profile API could also write a UTF-16LE INI.
        std::string ascii;
        for (std::size_t i = 2; i + 1 < data.size(); i += 2)
            ascii += data[i + 1] ? '?' : data[i];
        data = std::move(ascii);
    }
    std::istringstream input(data);
    std::string line;
    bool playerSection = false;
    bool repeatTrack = false;
    bool repeatPlaylist = false;
    auto& prefs = settings.preferences;
    while (std::getline(input, line)) {
        const auto text = trim(line);
        if (text.starts_with('[')) {
            playerSection = text == "[Player]";
            continue;
        }
        const auto equal = text.find('=');
        if (!playerSection || equal == std::string_view::npos) continue;
        const auto key = trim(text.substr(0, equal));
        const auto value = trim(text.substr(equal + 1));
        if (key == "Volume") prefs.volume = std::clamp(readInt(value, prefs.volume), 0, 100);
        else if (key == "Mute") prefs.muted = readInt(value, prefs.muted) != 0;
        else if (key == "Repeat") repeatPlaylist = readInt(value, repeatPlaylist) != 0;
        else if (key == "RepeatTrack") repeatTrack = readInt(value, repeatTrack) != 0;
        else if (key == "Shuffle") settings.shuffle = readInt(value, settings.shuffle) != 0;
        else if (key == "AlwaysOnTop") prefs.alwaysOnTop = readInt(value, prefs.alwaysOnTop) != 0;
        else if (key == "ShowStatus") prefs.showStatus = readInt(value, prefs.showStatus) != 0;
    }
    prefs.repeat = repeatTrack ? RepeatMode::Track : repeatPlaylist ? RepeatMode::Playlist : RepeatMode::Off;
    return settings;
}

std::error_code writeSettings(const fs::path& path, const Settings& settings) {
    const auto& prefs = settings.preferences;
    return writeFileAtomically(path, [&](std::ostream& file) {
        file << "[Player]\r\nVolume=" << prefs.volume << "\r\nMute=" << prefs.muted
             << "\r\nRepeat=" << (prefs.repeat == RepeatMode::Playlist)
             << "\r\nRepeatTrack=" << (prefs.repeat == RepeatMode::Track)
             << "\r\nShuffle=" << settings.shuffle << "\r\nAlwaysOnTop=" << prefs.alwaysOnTop
             << "\r\nShowStatus=" << prefs.showStatus << "\r\n";
    });
}

PlaylistFile readPlaylist(const fs::path& path, std::error_code& error, std::stop_token stop) {
    error.clear();
    PlaylistFile result;
    std::ifstream file(path, std::ios::binary);
    if (!file) {
        error = ioError();
        return result;
    }
    const auto base = fs::absolute(path, error).parent_path();
    if (error) return result;
    constexpr std::string_view sessionPrefix = "#XPPLAYER-SESSION:";
    std::string line;
    bool firstLine = true;
    while (!stop.stop_requested() && std::getline(file, line)) {
        if (firstLine && line.starts_with("\xEF\xBB\xBF")) line.erase(0, 3);
        firstLine = false;
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.starts_with(sessionPrefix)) {
            std::istringstream info(line.substr(sessionPrefix.size()));
            info.imbue(std::locale::classic());
            SessionPosition position;
            if (info >> position.selected >> position.seconds && std::isfinite(position.seconds) &&
                position.seconds >= 0) result.position = position;
        }
        if (line.empty() || line[0] == '#') continue;
        const auto decoded = fromUtf8(line);
        if (decoded.empty() || line.find('\0') != std::string::npos) {
            ++result.invalidLines;
            continue;
        }
        const fs::path entry(std::u8string(line.begin(), line.end()));
        const auto absolute = (entry.is_absolute() ? entry : base / entry).lexically_normal();
#ifdef _WIN32
        result.paths.push_back(absolute.wstring());
#else
        result.paths.push_back(fromUtf8(absolute.string()));
#endif
    }
    if (file.bad() || (!file.eof() && file.fail())) error = ioError();
    if (result.position.selected < result.paths.size()) return result;
    result.position = {};
    return result;
}

std::error_code writePlaylist(const fs::path& path, const std::vector<Track>& tracks,
                              std::optional<SessionPosition> position) {
    std::error_code error;
    const auto base = fs::absolute(path, error).parent_path();
    if (error) return error;
    return writeFileAtomically(path, [&](std::ostream& file) {
        file.imbue(std::locale::classic());
        file << "#EXTM3U\r\n";
        if (position && position->selected < tracks.size()) {
            const double seconds = std::isfinite(position->seconds) ? std::max(0.0, position->seconds) : 0.0;
            file << "#XPPLAYER-SESSION:" << position->selected << ' ' << std::setprecision(17) << seconds << "\r\n";
        }
        for (const auto& track : tracks) {
            const auto duration = track.durationSeconds;
            const auto seconds = duration > 0 && duration < static_cast<double>(std::numeric_limits<long long>::max())
                ? static_cast<long long>(duration) : -1;
            const auto encodedPath = toUtf8(track.path);
            const fs::path nativePath(std::u8string(encodedPath.begin(), encodedPath.end()));
            const auto relative = nativePath.lexically_relative(base);
            const auto& stored = relative.empty() ? nativePath : relative;
            const auto utf8 = stored.u8string();
            std::string entry(utf8.begin(), utf8.end());
            if (entry.empty() || entry.find_first_of("\r\n") != std::string::npos ||
                entry.find('\0') != std::string::npos) {
                file.setstate(std::ios::failbit);
                return;
            }
            if (entry.front() == '#') entry.insert(0, "./");
            file << "#EXTINF:" << seconds << ',' << sanitizedLabel(track) << "\r\n" << entry << "\r\n";
        }
    });
}

} // namespace xpplayer

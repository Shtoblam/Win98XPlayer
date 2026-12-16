#include "audio/playback_state.hpp"
#include "playlist/player_core.hpp"
#include "storage/player_storage.hpp"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>
#include <set>
#include <stdexcept>
#include <string_view>

namespace {

using namespace xpplayer;
namespace fs = std::filesystem;

void check(bool passed, const char* expression, int line) {
    if (!passed) throw std::runtime_error("line " + std::to_string(line) + ": " + expression);
}

#define CHECK(expression) check(static_cast<bool>(expression), #expression, __LINE__)

Track track(std::wstring title, std::wstring path = {}) {
    Track result;
    result.title = std::move(title);
    result.path = std::move(path);
    return result;
}

std::vector<Track> sample(std::size_t count = 4) {
    std::vector<Track> tracks;
    for (std::size_t i = 0; i < count; ++i) tracks.push_back(track(std::to_wstring(i)));
    return tracks;
}

void playlist() {
    Playlist list;
    CHECK(list.empty());
    CHECK(list.currentTrack() == nullptr);
    CHECK(!list.next());
    CHECK(!list.previous(0));
    CHECK(!list.afterEnd(RepeatMode::Track));
    CHECK(!list.remove(0));
    CHECK(!list.select(0));
    CHECK(!list.move(0, 0));

    list.replace(sample(3));
    CHECK(list.current() == 0);
    CHECK(list.previous(0, 3, true) == 2);
    CHECK(list.previous(10) == 2);
    CHECK(list.next(true) == 0);
    CHECK(list.next() == 1);
    CHECK(list.next() == 2);
    CHECK(!list.next());
    CHECK(list.next(true) == 0);
    CHECK(list.select(2));
    CHECK(list.previous(1.0) == 1);
    CHECK(list.previous(4.0) == 1);
    CHECK(list.move(1, 2));
    CHECK(list.current() == 2);
    CHECK(list.currentTrack()->title == L"1");
    CHECK(list.tracks()[1].title == L"2");
    CHECK(list.move(2, 0));
    CHECK(list.currentTrack()->title == L"1");
    CHECK(list.remove(0));
    CHECK(list.current() == 0);
    CHECK(list.currentTrack()->title == L"0");
    CHECK(list.select(1));
    CHECK(list.remove(0));
    CHECK(list.currentTrack()->title == L"2");
    CHECK(list.remove(0));
    CHECK(list.empty());
    CHECK(!list.current());

    list.add(sample(1));
    CHECK(list.current() == 0);
    CHECK(list.previous(1) == 0);
    CHECK(!list.next());
    CHECK(list.next(true) == 0);
    CHECK(list.afterEnd(RepeatMode::Track) == 0);
    CHECK(list.afterEnd(RepeatMode::Playlist) == 0);
    CHECK(!list.afterEnd(RepeatMode::Off));
    list.clear();
    list.replace(sample(), 2);
    CHECK(list.current() == 2);
    CHECK(list.afterEnd(RepeatMode::Track) == 2);
    CHECK(list.next() == 3);
    CHECK(list.afterEnd(RepeatMode::Playlist) == 0);

    CHECK(formatTime(0) == L"0:00");
    CHECK(formatTime(65) == L"1:05");
    CHECK(formatTime(3661) == L"1:01:01");
    CHECK(formatTime(-1) == L"--:--");
    CHECK(formatTime(std::numeric_limits<double>::quiet_NaN()) == L"--:--");
    CHECK(formatTime(std::numeric_limits<double>::max()) == L"--:--");
    CHECK(fileTitle(L"C:\\Music\\demo.track.m4a") == L"demo.track");
    CHECK(fileTitle(L"C:\\Music\\nested\\noextension") == L"noextension");
    CHECK(fileTitle(L"/music/.hidden") == L".hidden");
}

void shuffle() {
    for (std::size_t count : {2, 3, 10, 31}) {
        Playlist list;
        list.replace(sample(count), count - 1);
        list.setShuffle(true);
        CHECK(list.current() == count - 1);
        CHECK(list.previous(1) == list.current());
        std::set<std::size_t> first;
        first.insert(*list.current());
        while (const auto next = list.afterEnd(RepeatMode::Off)) CHECK(first.insert(*next).second);
        CHECK(first.size() == count);
        const auto last = list.current();
        CHECK(list.afterEnd(RepeatMode::Track) == last);
        const auto fresh = list.afterEnd(RepeatMode::Playlist);
        CHECK(fresh && fresh != last);
        CHECK(list.previous(1) == last);
        CHECK(list.next(true) == fresh);
        CHECK(list.previous(5) == fresh);

        for (int cycle = 0; cycle != 10; ++cycle) {
            std::set<std::size_t> visited{*list.current()};
            for (std::size_t i = 1; i < count; ++i) CHECK(visited.insert(*list.next(true)).second);
            const auto prior = list.current();
            CHECK(list.next(true) != prior);
        }
    }

    Playlist list;
    list.setShuffle(true);
    list.add(sample(1));
    CHECK(!list.next());
    CHECK(list.next(true) == 0);
    CHECK(list.afterEnd(RepeatMode::Track) == 0);
    list.replace(sample(5));
    CHECK(list.select(3));
    CHECK(list.previous(0) == 0);
    CHECK(list.next() == 3);
    CHECK(list.move(3, 4));
    CHECK(list.currentTrack()->title == L"3");
    CHECK(list.remove(4));
    CHECK(list.currentTrack()->title != L"3");
    auto added = sample(2);
    added[0].title = L"new one";
    added[1].title = L"new two";
    list.add(std::move(added));
    std::set<std::wstring> remaining{list.currentTrack()->title};
    while (list.next()) CHECK(remaining.insert(list.currentTrack()->title).second);
    CHECK(remaining.size() == 5);
    CHECK(remaining.contains(L"new one"));
    CHECK(remaining.contains(L"new two"));
    const auto selected = list.current();
    list.setShuffle(false);
    CHECK(list.current() == selected);
    list.setShuffle(true);
    list.clear();
    CHECK(!list.next(true));
    CHECK(!list.select(0));
    CHECK(list.shuffled());
}

void playback() {
    PlaybackState state;
    CHECK(state.phase() == PlaybackPhase::Empty);
    CHECK(!state.wantsPlayback());
    CHECK(!state.canStart());
    CHECK(!state.ended());

    state.load(true);
    CHECK(state.wantsPlayback());
    CHECK(!state.canStart());
    state.requestDuringLoad(false);
    CHECK(!state.ready());
    CHECK(state.phase() == PlaybackPhase::Ready);
    CHECK(state.canStart());
    state.starting();
    CHECK(state.wantsPlayback());
    CHECK(!state.ready());
    CHECK(state.playing());
    CHECK(!state.playing());
    CHECK(state.phase() == PlaybackPhase::Playing);
    state.paused();
    CHECK(!state.playing());
    CHECK(!state.ended());
    CHECK(!state.wantsPlayback());
    CHECK(state.canStart());
    state.starting();
    CHECK(state.ended());
    CHECK(state.canStart());
    state.stopped();
    CHECK(!state.ended());
    state.failed();
    CHECK(!state.ready());
    CHECK(!state.canStart());

    state.load(false);
    state.requestDuringLoad(true);
    CHECK(state.ready());
    state.clear();
    CHECK(state.phase() == PlaybackPhase::Empty);
    CHECK(!state.wantsPlayback());
}

struct TempDirectory {
    fs::path path = fs::temp_directory_path() / ("xpplayer-tests-" + std::to_string(std::random_device{}()));
    TempDirectory() { CHECK(fs::create_directory(path)); }
    ~TempDirectory() {
        std::error_code error;
        fs::remove_all(path, error);
    }
};

std::wstring widePath(const fs::path& path) {
    const auto utf8 = path.u8string();
    return fromUtf8(std::string(utf8.begin(), utf8.end()));
}

void settings() {
    const TempDirectory temp;
    const auto path = temp.path / "settings.ini";
    std::error_code error;
    auto values = readSettings(path, error);
    CHECK(!error);
    CHECK(values.preferences.volume == 38);
    CHECK(values.preferences.showStatus);
    CHECK(!values.shuffle);
    CHECK(values.preferences.repeat == RepeatMode::Off);

    {
        std::ofstream old(path, std::ios::binary);
        old << "[Unrelated]\r\nVolume=0\r\n[Player]\r\nVolume=123\r\nRepeat=1\r\n"
               "ShowStatus=0\r\nShuffle=1\r\nRepeatTrack=1\r\nAlwaysOnTop=1\r\n";
        CHECK(old.good());
    }
    values = readSettings(path, error);
    CHECK(!error);
    CHECK(values.preferences.volume == 100);
    CHECK(values.preferences.repeat == RepeatMode::Track);
    CHECK(!values.preferences.showStatus);
    CHECK(values.shuffle);
    CHECK(values.preferences.alwaysOnTop);
    CHECK(!values.preferences.muted);

    values.preferences.volume = 16;
    values.preferences.muted = true;
    values.preferences.repeat = RepeatMode::Playlist;
    CHECK(!writeSettings(path, values));
    const auto copy = readSettings(path, error);
    CHECK(!error);
    CHECK(copy.shuffle);
    CHECK(copy.preferences.volume == 16);
    CHECK(copy.preferences.muted);
    CHECK(copy.preferences.repeat == RepeatMode::Playlist);
    CHECK(copy.preferences.alwaysOnTop);
    CHECK(!copy.preferences.showStatus);
    CHECK(writeSettings(temp.path / "missing" / "settings.ini", values));
    {
        std::ofstream old(path, std::ios::binary);
        old << "\xFF\xFE";
        for (const char ch : std::string_view("[Player]\r\nVolume=7\r\nShuffle=1\r\nShowStatus=invalid\r\n"))
            old << ch << '\0';
    }
    values = readSettings(path, error);
    CHECK(!error);
    CHECK(values.preferences.volume == 7);
    CHECK(values.preferences.showStatus);
    CHECK(values.shuffle);
}

void serialization() {
    const TempDirectory temp;
    const auto first = temp.path / fs::path(u8"\u043c\u0443\u0437\u044b\u043a\u0430") / "track.wav";
    const auto second = temp.path / "#second.mp3";
    const auto session = temp.path / "last-session.m3u8";
    std::vector tracks{track(L"Title\r\n#directive", widePath(first)), track(L"Other", widePath(second))};
    tracks[0].durationSeconds = 12.5;

    CHECK(!writePlaylist(session, tracks, SessionPosition{1, 12.75}));
    std::error_code error;
    auto copy = readPlaylist(session, error);
    CHECK(!error);
    CHECK(copy.paths == std::vector<std::wstring>({widePath(first), widePath(second)}));
    CHECK(copy.position.selected == 1);
    CHECK(copy.position.seconds == 12.75);
    {
        const std::ifstream input(session, std::ios::binary);
        CHECK(input.good());
    }
    const auto originalPaths = copy.paths;
    tracks[0].path.clear();
    CHECK(writePlaylist(session, tracks));
    copy = readPlaylist(session, error);
    CHECK(!error);
    CHECK(copy.paths == originalPaths);
    CHECK(!writePlaylist(session, {}));
    copy = readPlaylist(session, error);
    CHECK(!error);
    CHECK(copy.paths.empty());

    {
        std::ofstream old(session, std::ios::binary);
        old << "\xEF\xBB\xBF" "#EXTM3U\r\n#EXTINF:-1,Legacy\r\n#Not an entry\r\n"
            << "sub/../entry.wav\r\n"
            << "missing.wav\r\n" << '\xFF' << "\r\n";
    }
    copy = readPlaylist(session, error);
    CHECK(!error);
    CHECK(copy.paths.size() == 2);
    CHECK(copy.paths[0] == widePath(temp.path / "entry.wav"));
    CHECK(copy.paths[1] == widePath(temp.path / "missing.wav"));
    CHECK(copy.invalidLines == 1);
    CHECK(copy.position.selected == 0);
    CHECK(copy.position.seconds == 0);

    std::stop_source stop;
    stop.request_stop();
    CHECK(readPlaylist(session, error, stop.get_token()).paths.empty());
    CHECK(!error);
    CHECK(readPlaylist(temp.path / "missing.m3u8", error).paths.empty());
    CHECK(error);
}

} // namespace

int main(int argc, char** argv) {
    const std::pair<std::string_view, void(*)()> tests[] = {
        {"playlist", playlist}, {"shuffle", shuffle}, {"playback", playback},
        {"settings", settings}, {"serialization", serialization}
    };
    bool found = false;
    for (const auto& [name, run] : tests) {
        if (argc > 1 && name != argv[1]) continue;
        found = true;
        try {
            run();
            std::cout << name << " passed\n";
        } catch (const std::exception& error) {
            std::cerr << name << " failed at " << error.what() << '\n';
            return 1;
        }
    }
    return found ? 0 : 1;
}

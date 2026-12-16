#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <random>
#include <string>
#include <vector>

namespace xpplayer {

struct Track {
    std::wstring path;
    std::wstring title;
    std::vector<std::wstring> artists;
    std::vector<std::wstring> albumArtists;
    std::wstring album;
    std::wstring genre;
    std::wstring comment;
    std::wstring year;
    std::wstring codec;
    std::wstring artworkPath;
    int trackNumber = 0;
    int discNumber = 0;
    int bitrateKbps = 0;
    int sampleRateHz = 0;
    int channels = 0;
    double durationSeconds = 0;
    std::optional<std::uintmax_t> fileSize;
};

enum class RepeatMode { Off, Track, Playlist };

class Playlist {
public:
    void replace(std::vector<Track> tracks, std::size_t selected = 0);
    void add(std::vector<Track> tracks);
    void clear();
    bool remove(std::size_t index);
    bool move(std::size_t from, std::size_t to) noexcept;

    [[nodiscard]] const std::vector<Track>& tracks() const noexcept { return tracks_; }
    [[nodiscard]] std::size_t size() const noexcept { return tracks_.size(); }
    [[nodiscard]] bool empty() const noexcept { return tracks_.empty(); }
    [[nodiscard]] std::optional<std::size_t> current() const noexcept;
    [[nodiscard]] Track* currentTrack() noexcept;
    [[nodiscard]] const Track* currentTrack() const noexcept;
    [[nodiscard]] bool shuffled() const noexcept { return shuffled_; }

    void setShuffle(bool enabled);
    bool select(std::size_t index);
    std::optional<std::size_t> next(bool repeatPlaylist = false);
    std::optional<std::size_t> afterEnd(RepeatMode repeat);
    std::optional<std::size_t> previous(double positionSeconds, double restartThreshold = 3.0,
                                        bool repeatPlaylist = false) noexcept;

private:
    void shuffleOrder(std::size_t count, std::size_t first);

    std::vector<Track> tracks_;
    std::vector<std::size_t> order_;
    std::mt19937 random_{std::random_device{}()};
    std::size_t cursor_ = 0;
    std::size_t cycleStart_ = 0;
    bool shuffled_ = false;
};

[[nodiscard]] std::wstring formatTime(double seconds);
[[nodiscard]] std::wstring fileTitle(const std::wstring& path);
[[nodiscard]] std::wstring trackArtist(const Track* track);
[[nodiscard]] std::wstring joinPeople(const std::vector<std::wstring>& people);

} // namespace xpplayer

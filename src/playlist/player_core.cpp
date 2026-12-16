#include "playlist/player_core.hpp"

#include <algorithm>
#include <cmath>
#include <iomanip>
#include <iterator>
#include <limits>
#include <numeric>
#include <sstream>

namespace xpplayer {

void Playlist::replace(std::vector<Track> tracks, std::size_t selected) {
    const auto first = selected < tracks.size() ? selected : 0;
    if (shuffled_) shuffleOrder(tracks.size(), first);
    tracks_ = std::move(tracks);
    cursor_ = shuffled_ ? 0 : first;
    cycleStart_ = 0;
}

void Playlist::add(std::vector<Track> tracks) {
    if (tracks.empty()) return;
    const auto oldSize = size();
    if (shuffled_) order_.reserve(order_.size() + tracks.size());
    tracks_.insert(tracks_.end(), std::make_move_iterator(tracks.begin()),
                   std::make_move_iterator(tracks.end()));
    if (!shuffled_) return;
    if (oldSize == 0) {
        shuffleOrder(size(), 0);
        return;
    }

    const auto firstUnplayed = std::max(cycleStart_, cursor_ + 1);
    for (auto index = oldSize; index < size(); ++index) {
        const auto place = std::uniform_int_distribution<std::size_t>(firstUnplayed, order_.size())(random_);
        order_.insert(order_.begin() + static_cast<std::ptrdiff_t>(place), index);
    }
}

void Playlist::clear() {
    tracks_.clear();
    order_.clear();
    cursor_ = cycleStart_ = 0;
}

bool Playlist::remove(std::size_t index) {
    if (index >= size()) return false;
    tracks_.erase(tracks_.begin() + static_cast<std::ptrdiff_t>(index));
    if (empty()) {
        clear();
    } else if (shuffled_) {
        std::size_t newCursor = 0;
        std::size_t newCycleStart = 0;
        std::size_t write = 0;
        for (std::size_t read = 0; read < order_.size(); ++read) {
            const auto value = order_[read];
            if (value == index) continue;
            if (read < cursor_) ++newCursor;
            if (read < cycleStart_) ++newCycleStart;
            order_[write++] = value > index ? value - 1 : value;
        }
        order_.resize(write);
        cursor_ = std::min(newCursor, write - 1);
        cycleStart_ = newCycleStart;
    } else {
        if (index < cursor_) --cursor_;
        cursor_ = std::min(cursor_, size() - 1);
    }
    return true;
}

bool Playlist::move(std::size_t from, std::size_t to) noexcept {
    if (from >= size() || to >= size()) return false;
    if (from == to) return true;
    const auto source = tracks_.begin() + static_cast<std::ptrdiff_t>(from);
    const auto target = tracks_.begin() + static_cast<std::ptrdiff_t>(to);
    if (from < to) std::rotate(source, source + 1, target + 1);
    else std::rotate(target, source, source + 1);
    const auto remap = [from, to](std::size_t index) {
        if (index == from) return to;
        if (from < index && index <= to) return index - 1;
        if (to <= index && index < from) return index + 1;
        return index;
    };
    if (shuffled_) {
        for (auto& index : order_) index = remap(index);
    } else cursor_ = remap(cursor_);
    return true;
}

std::optional<std::size_t> Playlist::current() const noexcept {
    if (empty()) return std::nullopt;
    return shuffled_ ? order_[cursor_] : cursor_;
}

Track* Playlist::currentTrack() noexcept {
    const auto index = current();
    return index ? &tracks_[*index] : nullptr;
}

const Track* Playlist::currentTrack() const noexcept {
    const auto index = current();
    return index ? &tracks_[*index] : nullptr;
}

void Playlist::shuffleOrder(std::size_t count, std::size_t first) {
    order_.resize(count);
    if (order_.empty()) return;
    std::iota(order_.begin(), order_.end(), std::size_t{0});
    std::swap(order_.front(), order_[first]);
    std::shuffle(order_.begin() + 1, order_.end(), random_);
}

void Playlist::setShuffle(bool enabled) {
    if (enabled == shuffled_) return;
    const auto selected = current().value_or(0);
    if (enabled) shuffleOrder(size(), selected);
    else order_.clear();
    cursor_ = enabled ? 0 : selected;
    cycleStart_ = 0;
    shuffled_ = enabled;
}

bool Playlist::select(std::size_t index) {
    if (index >= size()) return false;
    if (!shuffled_) {
        cursor_ = index;
    } else if (current() != index) {
        const auto first = std::max(cursor_ + 1, cycleStart_);
        const auto unplayed = order_.begin() + static_cast<std::ptrdiff_t>(first);
        const auto next = std::find(unplayed, order_.end(), index);
        if (next != order_.end()) {
            std::rotate(unplayed, next, next + 1);
            cursor_ = first;
        } else {
            const auto previous = std::find(std::make_reverse_iterator(unplayed), order_.rend(), index);
            cursor_ = static_cast<std::size_t>((previous.base() - 1) - order_.begin());
        }
    }
    return true;
}

std::optional<std::size_t> Playlist::next(bool repeatPlaylist) {
    if (empty()) return std::nullopt;
    const auto length = shuffled_ ? order_.size() : size();
    if (cursor_ + 1 < length) {
        ++cursor_;
    } else if (!repeatPlaylist) {
        return std::nullopt;
    } else if (!shuffled_) {
        cursor_ = 0;
    } else if (size() > 1) {
        // Keep one completed cycle so Previous also works across a shuffle boundary.
        std::vector<std::size_t> nextCycle(size());
        std::iota(nextCycle.begin(), nextCycle.end(), std::size_t{0});
        std::shuffle(nextCycle.begin(), nextCycle.end(), random_);
        if (nextCycle.front() == order_.back()) {
            const auto other = std::uniform_int_distribution<std::size_t>(1, size() - 1)(random_);
            std::swap(nextCycle.front(), nextCycle[other]);
        }
        order_.reserve(size() + order_.size() - cycleStart_);
        order_.erase(order_.begin(), order_.begin() + static_cast<std::ptrdiff_t>(cycleStart_));
        cursor_ = cycleStart_ = order_.size();
        order_.insert(order_.end(), nextCycle.begin(), nextCycle.end());
    }
    return current();
}

std::optional<std::size_t> Playlist::afterEnd(RepeatMode repeat) {
    if (repeat == RepeatMode::Track) return current();
    return next(repeat == RepeatMode::Playlist);
}

std::optional<std::size_t> Playlist::previous(double positionSeconds, double restartThreshold,
                                              bool repeatPlaylist) noexcept {
    if (empty() || positionSeconds > restartThreshold) return current();
    if (cursor_ > 0) --cursor_;
    else if (!shuffled_ && repeatPlaylist) cursor_ = size() - 1;
    return current();
}

std::wstring formatTime(double seconds) {
    if (!std::isfinite(seconds) || seconds < 0 ||
        seconds >= static_cast<double>(std::numeric_limits<long long>::max())) return L"--:--";
    const auto total = static_cast<long long>(seconds);
    const auto hours = total / 3600;
    const auto minutes = (total / 60) % 60;
    const auto secs = total % 60;
    std::wostringstream out;
    out << std::setfill(L'0');
    if (hours > 0) out << hours << L':' << std::setw(2) << minutes;
    else out << total / 60;
    out << L':' << std::setw(2) << secs;
    return out.str();
}

std::wstring fileTitle(const std::wstring& path) {
    const auto slash = path.find_last_of(L"\\/");
    const auto begin = slash == std::wstring::npos ? 0 : slash + 1;
    const auto dot = path.find_last_of(L'.');
    const auto end = dot == std::wstring::npos || dot <= begin ? path.size() : dot;
    return path.substr(begin, end - begin);
}

std::wstring joinPeople(const std::vector<std::wstring>& people) {
    std::wstring result;
    for (const auto& person : people) {
        if (person.empty()) continue;
        if (!result.empty()) result += L" / ";
        result += person;
    }
    return result;
}

std::wstring trackArtist(const Track* track) {
    if (!track) return L"Unknown artist";
    auto artist = joinPeople(track->artists);
    if (artist.empty()) artist = joinPeople(track->albumArtists);
    return artist.empty() ? L"Unknown artist" : artist;
}

} // namespace xpplayer

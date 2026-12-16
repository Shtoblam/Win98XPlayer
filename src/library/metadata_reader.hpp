#pragma once

#include "playlist/player_core.hpp"

namespace xpplayer {

struct EmbeddedArtwork {
    std::wstring mime;
    std::vector<std::uint8_t> data;
};

bool readTrackMetadata(Track& track, EmbeddedArtwork& artwork);

} // namespace xpplayer

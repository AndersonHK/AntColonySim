#pragma once

#include "DistanceField.h"

#include <array>
#include <cstdint>
#include <span>
#include <stdexcept>

namespace antcolonysim {

struct YardArtLayout {
    // Clockwise from the top left, relative to the unshifted patch anchor.
    std::array<GridPoint, 4> marker;
    GridPoint swarm;
    int blackBarLeft, redBarLeft, barBottom, blackBarWidth, redBarWidth;
    int rainCount, rainLeft, rainWidth, rainHeight;
};

inline constexpr std::size_t yardArtWords = 19;

[[nodiscard]] inline YardArtLayout decodeYardArtLayout(std::span<const std::uint8_t> bytes) {
    const auto invalid = [] { throw std::runtime_error("Invalid private Yard art layout"); };
    if (bytes.size() != yardArtWords * 2) invalid();
    std::size_t cursor = 0;
    const auto word = [&] {
        const auto low = bytes[cursor++];
        return static_cast<int>(low | (static_cast<unsigned>(bytes[cursor++]) << 8));
    };
    std::array<GridPoint, 4> marker;
    for (auto &point : marker) point = {word(), word()};
    const YardArtLayout art{marker, {word(), word()}, word(), word(), word(), word(), word(),
                           word(), word(), word(), word()};
    const auto [tl, tr, br, bl] = art.marker;
    for (const auto &[x, y] : art.marker)
        if (x >= 512 || y >= 256) invalid();
    if (tl.x >= tr.x || bl.x >= br.x || tl.y != tr.y || bl.y != br.y ||
        tl.y >= bl.y || bl.y - tl.y > 32 || art.swarm.x >= 512 || art.swarm.y >= 256 ||
        art.blackBarLeft >= 512 || art.redBarLeft >= 512 || art.barBottom >= 256 ||
        art.blackBarWidth < 1 || art.blackBarWidth > 32 ||
        art.redBarWidth < 1 || art.redBarWidth > 32 || art.rainCount > 32 ||
        art.rainLeft >= 512 || art.rainWidth >= 513 || art.rainHeight >= 257) invalid();
    return art;
}

} // namespace antcolonysim

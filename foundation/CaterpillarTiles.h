#pragma once

#include "DistanceField.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>

namespace antcolonysim::caterpillarTiles {

// These bytes identify the same ground-bank entries in MapA and the planar atlas.
enum class Tile : std::uint8_t {
    WestHead = 0x68,
    HorizontalBody = 0x69,
    HorizontalTip = 0x6a,
    EastHead = 0x6b,
    NorthHead = 0x6c,
    VerticalBody = 0x6d,
    VerticalTip = 0x6e,
    SouthHead = 0x6f,
};

[[nodiscard]] constexpr std::uint8_t encode(Tile tile) noexcept {
    return static_cast<std::uint8_t>(tile);
}

[[nodiscard]] constexpr std::optional<Tile> decode(int tile) noexcept {
    if (tile < encode(Tile::WestHead) || tile > encode(Tile::SouthHead))
        return std::nullopt;
    return static_cast<Tile>(tile);
}

// Both callers provide an occupied segment. A one-cell body uses the stored heading.
[[nodiscard]] inline Tile segment(std::span<const GridPoint> body, GridDirection heading,
                                  std::size_t index, bool tip) noexcept {
    GridPoint tangent = gridNeighbor({0, 0}, heading);
    if (body.size() > 1) {
        const auto ahead = body[index == 0 ? 0 : index - 1];
        const auto behind = body[index == 0 ? 1 : index];
        tangent = {ahead.x - behind.x, ahead.y - behind.y};
    }
    if (index == 0) {
        if (tangent.x != 0)
            return tangent.x > 0 ? Tile::EastHead : Tile::WestHead;
        return tangent.y > 0 ? Tile::SouthHead : Tile::NorthHead;
    }
    if (tangent.x != 0)
        return tip ? Tile::HorizontalTip : Tile::HorizontalBody;
    return tip ? Tile::VerticalTip : Tile::VerticalBody;
}

} // namespace antcolonysim::caterpillarTiles

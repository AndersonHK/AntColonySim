#pragma once

#include "NestConstruction.h"

#include <array>
#include <cstdint>

namespace antcolonysim::construction {

namespace excavation {

inline constexpr int roomSize = 64;
inline constexpr int dryWallBase = 0x1f;
inline constexpr int lastDryEarth = 0x2e;
inline constexpr int lastDryWall = 0x2f;
inline constexpr int floodedFloor = 0x4e;
inline constexpr int surfaceMouth = 0x18;
inline constexpr int pairedTunnel = 0x14;
inline constexpr int floorStyles = 8;
inline constexpr int firstPairedTunnelRow = 54;
inline constexpr int pairedTunnelRoll = 64;

inline constexpr std::array<Cell, 4> cardinalOffsets{{
    {0, -1}, {1, 0}, {0, 1}, {-1, 0},
}};

[[nodiscard]] inline constexpr bool inRoom(Cell cell) noexcept {
    return cell.column >= 0 && cell.column < roomSize && cell.row >= 0 && cell.row < roomSize;
}

[[nodiscard]] inline constexpr bool isWall(std::uint8_t tile) noexcept {
    return (tile > dryWallBase && tile <= lastDryWall) || tile > floodedFloor;
}

} // namespace excavation

// Recompute one tile from its current four neighbors. Terrain returns the
// stored byte by reference. A dry wall with no remaining edges becomes floor.
template <typename Terrain, typename HasEntrance, typename Draw>
void retileWalls(Cell at, Terrain&& terrain, HasEntrance&& hasEntrance, Draw&& draw) {
    using namespace excavation;
    if (!inRoom(at)) {
        return;
    }
    auto& tile = terrain(at);
    if (at.row == 0) {
        if (tile <= lastDryWall && hasEntrance(at.column)) {
            tile = surfaceMouth;
        }
        return;
    }
    if (!isWall(tile)) {
        return;
    }

    unsigned mask = 0;
    unsigned bit = 1;
    for (const auto offset : cardinalOffsets) {
        const Cell adjacent{at.column + offset.column, at.row + offset.row};
        if (!inRoom(adjacent) || adjacent.row == 0 || isWall(terrain(adjacent))) {
            mask |= bit;
        }
        bit <<= 1;
    }

    if (tile > floodedFloor) {
        tile = static_cast<std::uint8_t>(floodedFloor + mask);
    } else {
        tile = static_cast<std::uint8_t>(mask == 0 ? draw(floorStyles) : dryWallBase + mask);
    }
}

// Excavate the requested plane and update its neighboring walls in map-bit
// order. A successful deep black tunnel prepares the red side before the
// black neighbor sweep. Both planes and the edge pass share one draw stream.
template <typename Terrain, typename Count, typename HasEntrance, typename Draw>
void excavateCell(bool red, Cell at, Terrain&& terrain, Count&& count, HasEntrance&& hasEntrance, Draw&& draw) {
    using namespace excavation;
    if (!inRoom(at)) {
        return;
    }

    const auto cutFloor = [&](bool redSide) {
        auto& tile = terrain(redSide, at);
        if (tile <= dryWallBase || tile > lastDryEarth) {
            return false;
        }
        tile = static_cast<std::uint8_t>(draw(floorStyles));
        ++count(redSide);
        return true;
    };
    const auto reshapeEdges = [&](bool redSide) {
        const auto sideTerrain = [&](Cell cell) -> std::uint8_t& { return terrain(redSide, cell); };
        const auto sideEntrance = [&](int column) { return hasEntrance(redSide, column); };
        for (const auto offset : cardinalOffsets) {
            retileWalls(Cell{at.column + offset.column, at.row + offset.row},
                        sideTerrain, sideEntrance, draw);
        }
    };

    const bool openedFloor = cutFloor(red);
    if (openedFloor && !red && at.row >= firstPairedTunnelRow && draw(pairedTunnelRoll) == 0) {
        cutFloor(true);
        reshapeEdges(true);
        terrain(true, at) = pairedTunnel;
        terrain(false, at) = pairedTunnel;
    }
    reshapeEdges(red);
}

} // namespace antcolonysim::construction

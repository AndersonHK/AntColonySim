#pragma once

#include <algorithm>
#include <array>
#include <cstdint>

namespace antcolonysim::construction {

struct Cell {
    int column;
    int row;
};

struct QueenChamber {
    Cell entrance;
    Cell head;
    Cell abdomen;
};

inline constexpr int minimumShaftColumn = 8;
inline constexpr int maximumShaftColumn = 56;

// Carve executes the caller's terrain update immediately. It shares the RNG
// with Draw, so a draw cannot be moved across a call to Carve.
template <typename Draw, typename Carve>
[[nodiscard]] QueenChamber buildQueenChamber(bool red, int entranceColumn,
                                            Draw draw, Carve carve) {
    const int chamberRow = 9 + draw(4);
    int shaftColumn = entranceColumn;
    int stepAcross = 0;
    carve(Cell{shaftColumn, 1});

    for (int row = 2; row <= chamberRow - 2; ++row) {
        if (red || draw(2) == 0) {
            stepAcross = draw(3) - 1;
        }
        shaftColumn = std::clamp(shaftColumn + stepAcross, minimumShaftColumn, maximumShaftColumn);
        carve(Cell{shaftColumn, row});
    }

    carve(Cell{shaftColumn + 1, chamberRow - 1});
    const QueenChamber chamber{
        .entrance = {shaftColumn + 2, chamberRow},
        .head = {shaftColumn + 4, chamberRow},
        .abdomen = {shaftColumn + 3, chamberRow},
    };
    carve(chamber.entrance);
    carve(chamber.head);
    carve(chamber.abdomen);
    return chamber;
}

// InitialCarve handles the existing shaft cell. OpenCell excavates a selected
// walk cell even if the tile there was previously opened. Both callbacks share
// Draw's RNG, as does ConnectEntrance. The normal attempt budget is 16 per
// resident. A direct budget also lets the compatibility checks compare prefixes.
template <typename Draw, typename Terrain, typename InitialCarve, typename OpenCell,
          typename ConnectEntrance>
void buildEstablishedNest(int entranceColumn, std::int64_t attempts, Draw draw, Terrain terrain,
                          InitialCarve initialCarve, OpenCell openCell, ConnectEntrance connectEntrance) {
    constexpr std::array<Cell, 8> compass{{
        {0, -1}, {1, -1}, {1, 0}, {1, 1}, {0, 1}, {-1, 1}, {-1, 0}, {-1, -1},
    }};
    constexpr int north = 0;
    constexpr int east = 2;
    constexpr int south = 4;
    constexpr int west = 6;
    constexpr int turnChoices = 5;
    constexpr int firstTurn = -3;
    constexpr int minimumColumn = 1;
    constexpr int maximumColumn = 62;
    constexpr int maximumRow = 62;
    const auto earth = [&terrain](Cell cell) {
        const auto tile = terrain(cell);
        return tile >= 0x20 && tile <= 0x2e;
    };
    Cell current{entranceColumn, 1};
    int heading = south;
    initialCarve(current);

    for (std::int64_t attempt = 0; attempt < attempts; ++attempt) {
        constexpr int headingCount = static_cast<int>(compass.size());
        heading = (heading + draw(turnChoices) + firstTurn + headingCount) % headingCount;
        const auto offset = compass[heading];
        Cell candidate{current.column + offset.column, current.row + offset.row};
        if (candidate.column < minimumColumn) {
            candidate.column = minimumColumn;
            heading = east;
        } else if (candidate.column > maximumColumn) {
            candidate.column = maximumColumn;
            heading = west;
        }
        if (candidate.row <= 1) {
            candidate.row = 1;
            heading = south;
        } else if (candidate.row > maximumRow) {
            candidate.row = maximumRow;
            heading = north;
        }

        if (!earth({candidate.column, candidate.row + 1}) ||
            (candidate.row > 2 && !earth({candidate.column, candidate.row - 1}))) {
            continue;
        }

        current = candidate;
        openCell(current);
        if (current.row == 1) {
            connectEntrance(current.column);
        }
    }
}

} // namespace antcolonysim::construction

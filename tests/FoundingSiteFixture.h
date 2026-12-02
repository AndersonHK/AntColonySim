#pragma once

#include "QuickGame.h"
#include <algorithm>
#include <cstdlib>
#include <limits>

namespace antcolonysim::test {

inline bool rockTile(std::uint8_t tile) {
    return tile >= 0x54 && tile <= 0x5f;
}

// The callers use the surface view and inspect the same terrain/occupancy as a player.
inline bool openFoundingFootprint(const QuickGame &game, GridPoint at) {
    for (int dy = -1; dy <= 1; ++dy)
        for (int dx = -1; dx <= 1; ++dx) {
            const auto occupant = game.lifeAt(at.x + dx, at.y + dy);
            if (game.groundAt(at.x + dx, at.y + dy) >= 16 || (occupant && occupant != 0xff))
                return false;
        }
    return true;
}

inline bool hasRockBeyondFootprint(const QuickGame &game, GridPoint at) {
    for (int dy = -2; dy <= 2; ++dy)
        for (int dx = -2; dx <= 2; ++dx)
            if (std::max(std::abs(dx), std::abs(dy)) == 2 &&
                rockTile(game.groundAt(at.x + dx, at.y + dy)))
                return true;
    return false;
}

inline std::optional<GridPoint> nearbyFoundingSite(const QuickGame &game, bool nearRock = false) {
    const auto queen = game.yellow();
    std::optional<GridPoint> best;
    int bestDistance = std::numeric_limits<int>::max();
    for (int y = 8; y <= SurfaceWorld::height - 10; ++y)
        for (int x = nearRock ? 2 : 1; x < SurfaceWorld::width / 2; ++x) {
            const GridPoint point{x, y};
            const int distance = (x - queen.x) * (x - queen.x) + (y - queen.y) * (y - queen.y);
            if (distance >= bestDistance || !openFoundingFootprint(game, point) ||
                (nearRock && !hasRockBeyondFootprint(game, point)))
                continue;
            best = point;
            bestDistance = distance;
        }
    return best;
}

} // namespace antcolonysim::test

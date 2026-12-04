#include "ScentNavigation.h"

#include <algorithm>
#include <cstddef>
#include <cstdlib>

namespace antcolonysim {
namespace {

std::optional<GridDirection> steer(GridDirection heading, GridDirection desired,
                                   const ScentTurnTable &turns) noexcept {
    const auto from = static_cast<std::size_t>(heading);
    const auto toward = static_cast<std::size_t>(desired);
    if (from >= turns.size() || toward >= clockwiseDirections.size()) {
        return std::nullopt;
    }
    const auto selected = turns[from][toward];
    if (static_cast<std::size_t>(selected) >= clockwiseDirections.size()) {
        return std::nullopt;
    }
    return selected;
}

GridDirection strongestBearing(const ScentSample &sample, SurfaceScentField::Concentration maximum,
                               GameRandom &random) {
    std::array<GridDirection, 8> tied{};
    int count = 0;
    for (std::size_t i = 0; i < sample.neighbors.size(); ++i)
        if (sample.neighbors[i] == maximum)
            tied[count++] = clockwiseDirections[i];
    if (count == 1)
        return tied[0];

    // Map the generator's 65,535 nonzero states evenly onto the tied bearings.
    constexpr int range = 65535;
    const int limit = range - range % count;
    int pick;
    do { pick = random.draw(range); } while (pick >= limit);
    return tied[pick % count];
}
} // namespace

std::optional<GridDirection> forageDirection(GridDirection heading, const ScentSample &sample,
                                             GridDirection randomDirection,
                                             const ScentTurnTable &turns, GameRandom &random) noexcept {
    const auto strongest = std::ranges::max_element(sample.neighbors);
    if (*strongest == 0) {
        return steer(heading, randomDirection, turns);
    }
    if (sample.current > *strongest) {
        return std::nullopt;
    }
    const auto bearing = strongestBearing(sample, *strongest, random);
    return steer(heading, bearing, turns);
}

std::optional<GridDirection>
exploreDirection(GridPoint at, const SurfaceScentField &home, const ScentSample &food,
                  std::span<const GridDirection> legal, GridDirection heading,
                  GridDirection ordinary, unsigned randomSample) noexcept {
    if (food.current || std::ranges::any_of(food.neighbors, [](auto strength) { return strength != 0; }))
        return std::nullopt;

    const auto currentCell = SurfaceScentField::cellOf(at);
    const auto ordinaryStrength = home.sample(gridNeighbor(at, ordinary));
    auto lowest = ordinaryStrength;
    int tightestTurn = 4;
    std::array<GridDirection, clockwiseDirections.size()> choices{};
    std::size_t count = 0;
    for (const auto direction : legal) {
        const auto next = gridNeighbor(at, direction);
        if (SurfaceScentField::cellOf(next) == currentCell)
            continue;
        const auto strength = home.sample(next);
        const auto delta = std::abs(static_cast<int>(direction) - static_cast<int>(heading));
        const auto turn = std::min(delta, 8 - delta);
        if (turn == 4 || strength >= ordinaryStrength || strength > lowest ||
            (strength == lowest && turn > tightestTurn))
            continue;
        if (strength < lowest || turn < tightestTurn) {
            lowest = strength;
            tightestTurn = turn;
            count = 0;
        }
        choices[count++] = direction;
    }
    if (!count)
        return std::nullopt;
    return choices[randomSample % count];
}

std::optional<GridDirection> homeDirection(GridDirection heading, const ScentSample &sample,
                                           GridDirection randomDirection,
                                           const ScentTurnTable &turns,
                                           GameRandom &random, std::optional<GridDirection> homeBearing) noexcept {
    const auto strongest = std::ranges::max_element(sample.neighbors);
    if (*strongest == 0 || sample.current > *strongest) {
        return steer(heading, homeBearing.value_or(randomDirection), turns);
    }
    const auto bearing = strongestBearing(sample, *strongest, random);
    return steer(heading, bearing, turns);
}

} // namespace antcolonysim

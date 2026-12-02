#include "ScentNavigation.h"

#include <algorithm>
#include <cstddef>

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

} // namespace

std::optional<GridDirection> forageDirection(GridDirection heading, const ScentSample &sample,
                                             GridDirection randomDirection,
                                             const ScentTurnTable &turns) noexcept {
    const auto strongest = std::ranges::max_element(sample.neighbors);
    if (*strongest == 0) {
        return steer(heading, randomDirection, turns);
    }
    if (sample.current > *strongest) {
        return std::nullopt;
    }
    const auto bearing =
        clockwiseDirections[static_cast<std::size_t>(strongest - sample.neighbors.begin())];
    return steer(heading, bearing, turns);
}

std::optional<GridDirection> homeDirection(GridDirection heading, const ScentSample &sample,
                                           GridDirection randomDirection,
                                           const ScentTurnTable &turns,
                                           std::optional<GridDirection> homeBearing) noexcept {
    const auto strongest = std::ranges::max_element(sample.neighbors);
    if (*strongest == 0 || sample.current > *strongest) {
        return steer(heading, homeBearing.value_or(randomDirection), turns);
    }
    const auto bearing =
        clockwiseDirections[static_cast<std::size_t>(strongest - sample.neighbors.begin())];
    return steer(heading, bearing, turns);
}

} // namespace antcolonysim

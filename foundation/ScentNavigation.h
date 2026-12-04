#pragma once

#include "GameRandom.h"
#include "SurfaceScentField.h"

#include <array>
#include <optional>
#include <span>

namespace antcolonysim {

struct ScentSample {
    SurfaceScentField::Concentration current{};
    std::array<SurfaceScentField::Concentration, clockwiseDirections.size()> neighbors{};
};

// Indexed by current heading, then by desired bearing. Each entry gives
// the actual heading selected by the caller's turning rule.
using ScentTurnTable =
    std::array<std::array<GridDirection, clockwiseDirections.size()>, clockwiseDirections.size()>;

// Equally strong positive neighbors share one seeded choice.
// A strictly higher current cell asks the caller to re-evaluate. With no
// positive neighbor, the caller-supplied search direction is used.
[[nodiscard]] std::optional<GridDirection> forageDirection(GridDirection heading,
                                                           const ScentSample &sample,
                                                           GridDirection randomDirection,
                                                           const ScentTurnTable &turns, GameRandom &random) noexcept;

// Look for a legal step into a weaker home-scent tile when food scent is absent.
// A null result retains the caller's ordinary wander.
[[nodiscard]] std::optional<GridDirection>
exploreDirection(GridPoint at, const SurfaceScentField &home, const ScentSample &food,
                 std::span<const GridDirection> legal, GridDirection heading,
                 GridDirection ordinary, unsigned randomSample) noexcept;

// Homeward movement uses the supplied home bearing or search direction when
// there is no useful scent to follow, including at a local maximum.
[[nodiscard]] std::optional<GridDirection>
homeDirection(GridDirection heading, const ScentSample &sample, GridDirection randomDirection,
              const ScentTurnTable &turns, GameRandom &random,
              std::optional<GridDirection> homeBearing = {}) noexcept;

} // namespace antcolonysim

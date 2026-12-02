#pragma once

#include "DistanceField.h"

#include <array>
#include <optional>

namespace antcolonysim {

struct ScentSample {
    unsigned current{};
    std::array<unsigned, clockwiseDirections.size()> neighbors{};
};

// Indexed by current heading, then by desired bearing. Each entry gives
// the actual heading selected by the caller's turning rule.
using ScentTurnTable =
    std::array<std::array<GridDirection, clockwiseDirections.size()>, clockwiseDirections.size()>;

// Positive neighbors are ranked clockwise from North for equal strengths.
// A strictly higher current cell asks the caller to re-evaluate. With no
// positive neighbor, the caller-supplied search direction is used.
[[nodiscard]] std::optional<GridDirection> forageDirection(GridDirection heading,
                                                           const ScentSample &sample,
                                                           GridDirection randomDirection,
                                                           const ScentTurnTable &turns) noexcept;

// Homeward movement uses the supplied home bearing or search direction when
// there is no useful scent to follow, including at a local maximum.
[[nodiscard]] std::optional<GridDirection>
homeDirection(GridDirection heading, const ScentSample &sample, GridDirection randomDirection,
              const ScentTurnTable &turns, std::optional<GridDirection> homeBearing = {}) noexcept;

} // namespace antcolonysim

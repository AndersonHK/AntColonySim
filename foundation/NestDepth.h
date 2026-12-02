#pragma once

#include "DistanceField.h"

namespace antcolonysim {

// Build the field from currently walkable tunnel tiles and the valid entrances
// as its targets. The first preferred neighbor one step farther from its nearest
// entrance is returned. Unreachable pockets and equal-depth steps are skipped.
// The caller may omit occupied neighbors from preference before selecting.
[[nodiscard]] std::optional<GridDirection>
nestInwardStep(const DistanceField &depth, GridPoint from,
               std::span<const GridDirection> preference = clockwiseDirections) noexcept;

} // namespace antcolonysim

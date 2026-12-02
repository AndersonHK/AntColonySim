#pragma once

#include "DistanceField.h"

namespace antcolonysim {

using ChamberSteps = std::array<bool, clockwiseDirections.size()>;

// Open directions describe physical walkability. The descent rule constrains
// directed movement only. A failed directed search permits one fallback draw.
template <typename DrawDirection>
[[nodiscard]] std::optional<GridDirection>
chooseChamberStep(GridPoint from, std::optional<GridPoint> center, bool descend,
                  const ChamberSteps &open, const DrawDirection &drawDirection) {
    if (!center || *center == from)
        return std::nullopt;

    const auto towardX = std::int64_t{center->x} - from.x;
    const auto towardY = std::int64_t{center->y} - from.y;
    std::int64_t bestGain = 0;
    std::optional<GridDirection> best;
    for (const auto direction : clockwiseDirections) {
        if (!open[static_cast<std::size_t>(direction)])
            continue;
        const auto step = gridNeighbor({0, 0}, direction);
        if (descend && step.y <= 0)
            continue;

        const auto gain = 2 * (towardX * step.x + towardY * step.y) -
                          (step.x * step.x + step.y * step.y);
        if (gain > bestGain) {
            bestGain = gain;
            best = direction;
        }
    }
    if (best)
        return best;

    const auto fallback = drawDirection();
    return open[static_cast<std::size_t>(fallback)] ? std::optional{fallback} : std::nullopt;
}

} // namespace antcolonysim

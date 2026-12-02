#include "NestDepth.h"

namespace antcolonysim {

std::optional<GridDirection> nestInwardStep(const DistanceField &depth, GridPoint from,
                                            std::span<const GridDirection> preference) noexcept {
    const int current = depth.distance(from);
    if (current < 0) {
        return std::nullopt;
    }
    for (const auto direction : preference) {
        if (depth.distance(gridNeighbor(from, direction)) == current + 1) {
            return direction;
        }
    }
    return std::nullopt;
}

} // namespace antcolonysim

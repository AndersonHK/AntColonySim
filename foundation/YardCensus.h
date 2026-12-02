#pragma once

#include "Scenario.h"

#include <cstddef>
#include <span>

namespace antcolonysim {

struct YardCensus {
    unsigned establishedBlackSites{};
    unsigned occupiedHouseSites{};
    bool redPresent{};
};

[[nodiscard]] inline YardCensus censusYard(std::span<const YardPatch> patches,
                                           std::size_t activePatch) noexcept {
    YardCensus census;
    for (std::size_t i = 0; i < patches.size(); ++i) {
        const auto &patch = patches[i];
        census.establishedBlackSites += patch.black > 0;
        census.redPresent |= patch.red != 0;
        census.occupiedHouseSites += i != activePatch && patch.house && (patch.black || patch.red);
    }
    return census;
}

} // namespace antcolonysim

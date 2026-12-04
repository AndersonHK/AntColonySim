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

[[nodiscard]] inline YardCensus censusYard(std::span<const YardPatch> patches) noexcept {
    YardCensus census;
    for (const auto &patch : patches) {
        census.establishedBlackSites += patch.black > 0;
        census.redPresent |= patch.red != 0;
        census.occupiedHouseSites += patch.house && (patch.black || patch.red);
    }
    return census;
}

} // namespace antcolonysim

#pragma once

#include "DistanceField.h"
#include "GameRandom.h"

#include <optional>

namespace antcolonysim {

// The founding search is centered on the left side of the yard. Availability
// belongs to the caller so terrain and occupant checks stay with the world.
template <typename Available>
[[nodiscard]] constexpr std::optional<GridPoint>
chooseFounderSite(GameRandom &random, const Available &available) {
    constexpr GridPoint center{32, 32};
    constexpr int proposalLimit = 100;
    const auto centeredOffset = [&](int width) {
        const int left = random.draw(width);
        return random.draw(width) - left;
    };
    for (int attempt = 0; attempt < proposalLimit; ++attempt) {
        const GridPoint site{center.x + centeredOffset(16), center.y + centeredOffset(8)};
        if (available(site))
            return site;
    }

    // A crowded start searches the sheltered part of the yard without another draw.
    constexpr GridPoint first{1, 8}, last{63, 54};
    for (int y = first.y; y <= last.y; ++y) {
        for (int x = first.x; x <= last.x; ++x) {
            const GridPoint site{x, y};
            if (available(site))
                return site;
        }
    }
    return std::nullopt;
}

} // namespace antcolonysim

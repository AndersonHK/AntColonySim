#include "ColonySimulation.h"
#include "EditionProfile.h"
#include "Resources.h"

#include <cstdint>
#include <iostream>
#include <stdexcept>
#include <vector>

namespace {
using namespace antcolonysim;
constexpr auto red = Nest::Colony::Red;

void require(bool condition, const char *reason) {
    if (!condition)
        throw std::runtime_error(reason);
}

struct TunnelSize {
    int shallow{}, total{};
};

TunnelSize redTunnelSize(const Nest &nest) {
    TunnelSize size;
    for (int y = 1; y < Nest::height; ++y) {
        for (int x = 0; x < Nest::width; ++x) {
            if (nest.tile(x, y, red) < 0x18) {
                ++size.total;
                if (y <= 3)
                    ++size.shallow;
            }
        }
    }
    return size;
}

bool verifyTraffic(std::uint16_t seed, const std::vector<std::uint8_t> &sine,
                   const std::optional<RaidPolicy> &policy) {
    SurfaceWorld world(seed);
    Nest nest(world);
    ColonySimulation simulation(world, nest, sine, GameMode::Quick, false, policy);
    const auto initial = redTunnelSize(nest);
    unsigned deliveriesAt2200 = 0;
    bool storedBelowMouth = false;
    bool storedBelowApproach = false;
    for (unsigned turn = 1; turn <= 4'400; ++turn) {
        const unsigned before = simulation.census(red).delivered;
        simulation.step();
        world.advanceSowBugs();
        const unsigned after = simulation.census(red).delivered;
        if (turn == 2'200)
            deliveriesAt2200 = after;
        if (after == before)
            continue;
        for (int x = 0; x < Nest::width; ++x) {
            const auto landing = nest.tile(x, 1, red);
            require(landing < 0x10 || landing > 0x13,
                    "A returned load was stored on entrance row one");
            for (int y = 2; y < Nest::height; ++y) {
                const auto tile = nest.tile(x, y, red);
                if (tile >= 0x10 && tile <= 0x13) {
                    storedBelowMouth = true;
                    storedBelowApproach |= y >= 4;
                }
            }
        }
    }

    bool foragerOutside = false;
    for (int x = 0; x < SurfaceWorld::width; ++x) {
        for (int y = 0; y < SurfaceWorld::height; ++y) {
            const auto marker = world.life(x, y);
            const auto caste = marker & 0x70;
            foragerOutside |= marker >= 0x80 && marker < 0xfe && (caste == 0x10 || caste == 0x30);
        }
    }
    const auto final = redTunnelSize(nest);
    require(foragerOutside && simulation.census(red).delivered > deliveriesAt2200,
            "Red exit traffic stalled after turn 2200");
    require(storedBelowMouth, "Red did not leave physical food below the entrance landing");
    // The delivery counter updates after a successful tile write. A hungry colony can eat
    // that same ration before the step ends, as in DOS DoFoodInR.
    require(simulation.census(red).deepestDeposit >= 4,
            "Red could not carry food past the entrance approach");
    require(final.total - initial.total > final.shallow - initial.shallow,
            "Red excavation only widened the entrance approach");
    std::cout << "Traffic seed " << seed << " delivered " << deliveriesAt2200 << " then "
              << simulation.census(red).delivered << " loads at turns 2200 and 4400, reaching row "
              << simulation.census(red).deepestDeposit << ".\n";
    return storedBelowApproach;
}

void verifyLocalFoodContact(const std::vector<std::uint8_t> &sine) {
    SurfaceWorld world(1);
    Nest nest(world, Nest::Start{0, 0, false});
    ColonySimulation simulation(world, nest, sine, GameMode::Experimental);
    constexpr auto black = Nest::Colony::Black;
    for (int y = 4; y < 24; ++y) {
        for (int x = 4; x < 24; ++x) {
            if (world.tile(x, y) >= 16 || world.tile(x - 1, y) >= 16)
                continue;
            // A fresh worker faces east and the only food is in the cell behind it.
            require(simulation.addAnt({x, y}, false, black, black) && world.putFood(x - 1, y),
                    "Local food contact setup failed");
            simulation.step();
            require(simulation.census(black).pickedUp == 1 && world.foodUnits() == 0 &&
                        (world.life(x, y) & 0xf8) == 0x18,
                    "A worker missed reachable food behind its initial heading");
            return;
        }
    }
    throw std::runtime_error("Local food contact fixture had no adjacent grass cells");
}

} // namespace

void checkColonyTraffic(const antcolonysim::Resources &resources) {
    const auto sine = resources.record(ResourceKind::TileSet, 1000);
    require(sine.has_value(), "Food resource missing from colony traffic check");
    verifyLocalFoodContact(*sine);
    const auto policy = readEditionProfile(resources.dataDirectory() / editionProfileFilename).raidPolicy;
    if (!policy) {
        require(verifyTraffic(1, *sine, policy),
                "An unprofiled colony could not store food below its entrance approach");
        return;
    }
    int deepStores = 0;
    for (const auto seed : {std::uint16_t{1}, std::uint16_t{16}, std::uint16_t{14161}})
        deepStores += verifyTraffic(seed, *sine, policy);
    require(deepStores >= 2, "Expected physical food below the approach in two seeded nests");
}

#include "ColonySimulation.h"
#include "QuickGame.h"
#include "Resources.h"

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <optional>
#include <stdexcept>

namespace {
using namespace antcolonysim;
using namespace std::chrono_literals;
using Side = Nest::Colony;

void require(bool condition, const char *message) {
    if (!condition)
        throw std::runtime_error(message);
}

struct Nursery {
    SurfaceWorld surface;
    Nest nest{surface};
    ColonySimulation colony;

    explicit Nursery(const std::vector<std::uint8_t> &sine, std::uint16_t seed = 7,
                     bool clearLayingTile = true)
        : surface(seed), colony(surface, nest, sine) {
        colony.setAllocation(false, {0, 0, 100});
        if (!clearLayingTile)
            return;
        require(nest.command(32, 0), "Nursery fixture could not select the exit");
        for (unsigned t = 0; t < 64 && nest.yellow().underground; ++t)
            nest.step();
        require(!nest.yellow().underground, "Nursery fixture could not clear the laying site");
    }

    const ColonyCensus &census() const {
        return colony.census(Side::Black);
    }
};

struct BroodTrace {
    GridPoint at;
    int stage;
};

bool isNestCell(GridPoint at) {
    return at.x >= 0 && at.x < Nest::width && at.y > 0 && at.y < Nest::height;
}

bool isBroodMarker(int value) {
    return value >= 1 && value <= 7;
}

GridPoint layingTile(const Nursery &nursery) {
    const auto head = nursery.colony.queen(Side::Black);
    const auto heading = nursery.nest.life(head.x, head.y, Side::Black) & 7;
    const auto back = clockwiseDirections[(heading + 4) % 8];
    return gridNeighbor(gridNeighbor(head, back), back);
}

std::optional<BroodTrace> heldBrood(const Nursery &nursery) {
    for (int y = 1; y < Nest::height; ++y)
        for (int x = 0; x < Nest::width; ++x)
            if (const auto stage = nursery.colony.carriedBroodStage(Side::Black, {x, y}))
                return BroodTrace{{x, y}, *stage};
    return std::nullopt;
}

int distance(GridPoint a, GridPoint b) {
    return std::max(std::abs(a.x - b.x), std::abs(a.y - b.y));
}

void requireBroodAccounting(const Nursery &nursery) {
    const auto &census = nursery.census();
    require(census.laid == static_cast<unsigned>(census.eggs) + census.hatched + census.broodLost &&
                census.carriedBrood <= census.eggs,
            "Brood accounting counted a carried record twice or lost a brood unexpectedly");
}

struct Transport {
    GridPoint laying;
    BroodTrace carrying;
    unsigned groundBefore;
};

Transport waitForPickup(Nursery &nursery) {
    GridPoint before{};
    unsigned groundBefore = 0;
    for (unsigned i = 0; i < 800 && !nursery.census().carriedBrood; ++i) {
        before = layingTile(nursery);
        groundBefore = nursery.colony.groundBroodAt(Side::Black, before);
        nursery.colony.step();
    }
    require(nursery.census().delivered > 0 && nursery.census().carriedBrood == 1 &&
                nursery.census().eggs > 0 && isNestCell(before),
            "A nurse assigned after normal foraging did not pick up an existing brood");
    const auto carrying = heldBrood(nursery);
    require(carrying && isBroodMarker(carrying->stage) && carrying->at != before &&
                nursery.nest.life(carrying->at.x, carrying->at.y, Side::Black) >= 0x10,
            "Pickup did not attach brood to a live nurse beside the laying site");
    requireBroodAccounting(nursery);
    return {before, *carrying, groundBefore};
}

void checkTransport(const std::vector<std::uint8_t> &sine) {
    Nursery nursery(sine);
    const auto trace = waitForPickup(nursery);
    const auto remaining = nursery.colony.groundBroodAt(Side::Black, trace.laying);
    require(trace.groundBefore >= 2 && remaining == trace.groundBefore - 1 &&
                nursery.nest.life(trace.laying.x, trace.laying.y, Side::Black) != 0,
            "Picking up one brood did not leave the others on the physical laying tile");
    std::optional<GridPoint> placed;
    for (unsigned i = 0; i < 24 && !nursery.census().broodRelocations; ++i) {
        const auto held = heldBrood(nursery);
        require(held && held->stage == trace.carrying.stage,
                "The nurse changed brood maturity while carrying it");
        std::array<GridPoint, 8> emptyNeighbors{};
        std::size_t count = 0;
        for (const auto heading : clockwiseDirections) {
            const auto at = gridNeighbor(held->at, heading);
            if (isNestCell(at) && !nursery.nest.life(at.x, at.y, Side::Black) &&
                nursery.nest.tile(at.x, at.y, Side::Black) < 8)
                emptyNeighbors[count++] = at;
        }
        nursery.colony.step();
        if (nursery.census().broodRelocations)
            for (const auto at : std::span{emptyNeighbors}.first(count))
                if (nursery.nest.life(at.x, at.y, Side::Black) == held->stage &&
                    distance(at, trace.laying) >= 2) {
                    placed = at;
                    break;
                }
    }
    require(nursery.census().broodRelocations == 1 && nursery.census().carriedBrood == 0 && placed,
            "Nurse deposit did not move the same brood to reachable dry nursery floor");
    requireBroodAccounting(nursery);
}

void checkLosses(const std::vector<std::uint8_t> &sine) {
    Nursery struck(sine);
    const auto target = waitForPickup(struck).carrying.at;
    const auto initial = struck.census();
    const auto resting = struck.colony.groundBroodAt(Side::Black, target);
    require(struck.colony.removeAnt(target, true, Side::Black) &&
                struck.census().eggs == initial.eggs - 1 && struck.census().carriedBrood == 0 &&
                struck.census().broodLost == initial.broodLost + 1 &&
                struck.colony.groundBroodAt(Side::Black, target) == resting &&
                (resting ? isBroodMarker(struck.nest.life(target.x, target.y, Side::Black))
                         : struck.nest.life(target.x, target.y, Side::Black) == 0),
            "Removing a nurse left behind or duplicated the brood it carried");
    requireBroodAccounting(struck);

    Nursery flooded(sine);
    const auto courier = waitForPickup(flooded).carrying.at;
    const auto beforeFlood = flooded.census();
    const auto lost = flooded.colony.setFloodDepth(courier.y);
    const auto blackLoss = flooded.census().broodLost - beforeFlood.broodLost;
    require(blackLoss > 0 && lost.brood >= blackLoss &&
                flooded.census().eggs == beforeFlood.eggs - static_cast<int>(blackLoss) &&
                flooded.census().carriedBrood == 0 &&
                flooded.nest.life(courier.x, courier.y, Side::Black) == 0,
            "Flooding the carrier did not record the loss of its brood");
    require(flooded.colony.setFloodDepth(courier.y).brood == 0,
            "Reapplying the same floodline counted carried brood twice");
    requireBroodAccounting(flooded);
}

void checkCoveredBrood(const std::vector<std::uint8_t> &sine) {
    Nursery nursery(sine, 3, false);
    const auto player = nursery.nest.yellow();
    for (unsigned i = 0; i < 800 && !nursery.census().carriedBrood; ++i)
        nursery.colony.step();
    require(nursery.census().carriedBrood == 1 &&
                nursery.nest.life(player.x, player.y, Side::Black) == 0xff,
            "Picking up brood beneath the controlled ant disturbed its occupancy");
    requireBroodAccounting(nursery);
}

void checkHatch(const Resources &resources, std::uint16_t seed, int nurse) {
    QuickGame manual(resources, seed), automatic(resources, seed);
    manual.setAllocation(false, {100 - nurse, 0, nurse});
    automatic.setAllocation(false, {100 - nurse, 0, nurse}, true);
    manual.setAllocation(true, {0, 100, 0});
    automatic.setAllocation(true, {0, 100, 0});
    require(!manual.simulation().automaticNursing() && automatic.simulation().automaticNursing(),
            "Quick Game did not retain the selected nursing mode");
    const auto &rejected = manual.simulation().census(Side::Black);
    const auto &black = automatic.simulation().census(Side::Black);
    unsigned laidAt = 0, manualTrial = 0, automaticHatch = 0;
    ColonyCensus previous{};
    for (unsigned t = 1; t <= 1600 && !manualTrial && !automaticHatch; ++t) {
        previous = black;
        manual.update(125ms);
        automatic.update(125ms);
        if (!laidAt && black.laid)
            laidAt = t;
        if (rejected.broodLost > black.broodLost)
            manualTrial = t;
        if (black.hatched)
            automaticHatch = t;
        if (!manualTrial && !automaticHatch)
            require(rejected.laid == black.laid && rejected.eggs == black.eggs &&
                        rejected.hatched == 0,
                    "Identical seeds diverged before the first nursery trial");
    }
    require(laidAt && automaticHatch == manualTrial && automaticHatch >= laidAt + 7,
            "Manual and Auto did not reach the first maturity trial together after laying");
    require(rejected.hatched == 0 && rejected.soldiers == previous.soldiers &&
                rejected.workers == previous.workers,
            "Manual low nursing did not withhold the first mature brood from the adult census");
    require(black.hatched > 0 && black.broodLost == 0 &&
                black.soldiers - previous.soldiers == static_cast<int>(black.hatched) &&
                black.workers == previous.workers,
            "Auto nursing did not admit the first hatch using the selected soldier caste");
    automatic.showPlane(true, Side::Black);
    bool liveSoldier = false;
    for (int y = 1; y < Nest::height && !liveSoldier; ++y)
        for (int x = 0; x < Nest::width; ++x)
            if ((automatic.lifeAt(x, y) & 0xf0) == 0x30 && automatic.groundAt(x, y) < 0x20) {
                liveSoldier = true;
                break;
            }
    require(liveSoldier, "The first soldier hatch had no live occupant on open nest floor");
    auto loaded = QuickGame::fromDos(resources, automatic.toDos());
    const auto &restored = *loaded;
    const auto &replayed = restored.simulation().census(Side::Black);
    require(restored.simulation().automaticNursing() && replayed.soldiers == black.soldiers &&
                replayed.hatched == black.hatched && replayed.broodLost == black.broodLost,
            "Automatic nursery admission changed across journal replay");
}
} // namespace

void checkNursing(const antcolonysim::Resources &resources) {
    const auto sine = resources.record(antcolonysim::ResourceKind::TileSet, 1000);
    require(sine.has_value(), "Missing the surface food sine table");
    checkTransport(*sine);
    checkLosses(*sine);
    checkCoveredBrood(*sine);
    checkHatch(resources, 2, 0);
    checkHatch(resources, 7, 1);
}

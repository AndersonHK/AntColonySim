#include "ColonySimulation.h"
#include "DosSimSave.h"
#include "EditionProfile.h"
#include "QuickGame.h"
#include "Resources.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <iostream>
#include <stdexcept>
#include <tuple>
#include <vector>

namespace {
using namespace antcolonysim;
using Side = Nest::Colony;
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
    // A single red colony exercises transport for the whole observation window.
    Nest nest(world, Nest::Start{0, 1, false});
    ColonySimulation simulation(world, nest, sine, GameMode::Quick, false, policy);
    const auto initial = redTunnelSize(nest);
    unsigned deliveriesAt2200 = 0;
    bool storedBelowMouth = false;
    bool storedBelowApproach = false;
    bool lateForagerOutside = false;
    for (unsigned turn = 1; turn <= 4'400; ++turn) {
        const unsigned before = simulation.census(red).delivered;
        simulation.step();
        world.advanceSowBugs();
        const unsigned after = simulation.census(red).delivered;
        if (turn == 2'200)
            deliveriesAt2200 = after;
        if (turn > 2'200 && !(turn & 31) && !lateForagerOutside) {
            for (int x = 0; x < SurfaceWorld::width && !lateForagerOutside; ++x)
                for (int y = 0; y < SurfaceWorld::height; ++y) {
                    const auto marker = world.life(x, y);
                    const auto caste = marker & 0x70;
                    if (marker >= 0x80 && marker < 0xfe && (caste == 0x10 || caste == 0x30)) {
                        lateForagerOutside = true;
                        break;
                    }
                }
        }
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

    const auto final = redTunnelSize(nest);
    require(lateForagerOutside && simulation.census(red).delivered > deliveriesAt2200,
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

void verifyWorkerBypass(Side side, bool occupied) {
    SurfaceWorld world(42);
    Nest nest(world, Nest::Start{0, 0, false});
    const bool isRed = side == Side::Red;
    require(world.placeStartingEntrance(isRed, 32), "Worker bypass fixture has no paired entrance");
    DosSimSave saved;
    saved.set("MeMode", 2);
    const auto nestMap = saved.record(isRed ? "MapR" : "MapB");
    std::ranges::fill(nestMap, std::uint8_t{0x2e});
    const auto tileIndex = [](GridPoint at) { return static_cast<std::size_t>(at.x * Nest::height + at.y); };
    constexpr GridPoint start{32, 5};
    constexpr GridPoint blocked{32, 4};
    constexpr GridPoint first{33, 6};
    constexpr GridPoint second{34, 6};
    constexpr std::array floor{GridPoint{32, 1}, GridPoint{32, 2}, GridPoint{32, 3}, start,
        first, second, GridPoint{35, 5}, GridPoint{35, 4}, GridPoint{35, 3}, GridPoint{34, 2}, GridPoint{33, 1}};
    for (const auto cell : floor)
        nestMap[tileIndex(cell)] = 0;
    nestMap[tileIndex({32, 0})] = 0x18;
    if (occupied)
        nestMap[tileIndex(blocked)] = 0;
    nest.readDos(saved);

    ColonySimulation colony(world, nest, {}, GameMode::Experimental);
    require(colony.addAnt(start, true, side, side), "Could not place an ordinary exiting worker");
    const auto workerType = static_cast<std::uint8_t>(isRed ? 0x90 : 0x10);
    if (occupied) {
        // Keep a mobile-looking occupant in place to hold the congestion for every turn.
        nest.setAnt(blocked.x, blocked.y, side, workerType);
    }
    world.random() = GameRandom(1);
    colony.step();
    const auto workerAt = [&](GridPoint at) {
        return (nest.adultAt(at.x, at.y, side) & 0xf8) == workerType;
    };
    require(workerAt(first) && !nest.adultAt(start.x, start.y, side),
            "Worker did not promptly take the dry bypass below a blocked upper cell");
    colony.step();
    require(workerAt(second) && !nest.adultAt(first.x, first.y, side),
            "Worker backtracked to the occupied shortcut instead of continuing its bypass");
    const auto exited = [&] {
        for (int x = 0; x < SurfaceWorld::width; ++x)
            for (int y = 0; y < SurfaceWorld::height; ++y)
                if ((world.life(x, y) & 0xf8) == workerType)
                    return true;
        return false;
    };
    for (int turn = 0; turn < 12 && !exited(); ++turn)
        colony.step();
    require(exited() && colony.census(side).workers == 1, "Bypass did not let the worker reach the surface");
    require(nest.adultAt(blocked.x, blocked.y, side) == (occupied ? workerType : 0) &&
                nest.terrainTile(blocked.x, blocked.y, side) == (occupied ? 0 : 0x2e),
            "Detour displaced the occupant or excavated the blocked upper cell");
}

void verifyBreederQueue(const Resources &resources, GameMode mode, bool migrating = false) {
    QuickGame initial(resources, 42);
    auto save = initial.toDos();
    if (mode == GameMode::Full) {
        save.set("CurGameType", 2);
        save.set("MeNestStarted", 1);
    }
    auto holes = save.record("HoleMapR");
    const auto mouth = std::ranges::find_if(holes, [](std::uint8_t x) { return x != 0; });
    require(mouth != holes.end(), "Breeder queue fixture lacked a linked red entrance");
    const int column = static_cast<int>(mouth - holes.begin());
    require(column > 0 && column < Nest::width, "Breeder queue fixture had an invalid shaft column");
    const auto surfaceX = *mouth;
    std::ranges::fill(holes, std::uint8_t{0});
    holes[static_cast<std::size_t>(column)] = surfaceX;
    save.set("ListIndexA", 0);
    save.set("ListIndexR", 5);
    auto terrain = save.record("MapR");
    std::ranges::fill(terrain, std::uint8_t{0x20});
    const auto index = [](int x, int y) { return static_cast<std::size_t>(x * Nest::height + y); };
    terrain[index(column,0)] = 0x18;
    for (int y = 1; y <= 6; ++y)
        terrain[index(column,y)] = 0;
    terrain[index(column-1,6)] = 0;

    struct Actor { GridPoint position; int type; };
    const int mover = migrating ? 0xa0 : 0x90;
    const std::array actors{
        Actor{{column,2},0xc6}, Actor{{column,3},0xc6}, Actor{{column,4},mover+6},
        Actor{{column,6},0xe2}, Actor{{column-1,6},0xea},
    };
    for (std::size_t i = 0; i < actors.size(); ++i) {
        save.set("RlistX", actors[i].position.x, i);
        save.set("RlistY", actors[i].position.y, i);
        save.set("RlistT", actors[i].type, i);
        save.set("RlistM", migrating && i == 2 ? 15 : 0, i);
        save.set("RlistS", 0, i);
    }
    const auto game = QuickGame::fromDos(resources, save);
    const auto &starting = game->simulation().census(red);
    require(starting.queenAlive && (migrating ? starting.maleBreeders == 1 : starting.workers == 1) &&
                starting.newQueens == 2,
            "Breeder queue fixture did not load its departing ant, residents and queen");
    (void)game->update(std::chrono::milliseconds{125});
    game->showPlane(true, red);
    const auto worker = static_cast<std::uint8_t>(mover);
    const auto breeder = std::uint8_t{0xc0};
    require((game->lifeAt(column,3) & 0xf8) == worker && (game->lifeAt(column,4) & 0xf8) == breeder &&
                game->simulation().census(red).adults() == 4,
            "Blocked outbound ant and idle breeder did not pass each other one cell at a time");

    bool outside = false;
    for (int turn = 0; turn < 32 && !outside; ++turn) {
        (void)game->update(std::chrono::milliseconds{125});
        const auto state = game->toDos();
        const auto surface = state.record("AlistT").first(static_cast<std::size_t>(state.get("ListIndexA")));
        outside = std::ranges::any_of(surface, [worker](std::uint8_t type) { return (type & 0xf8) == worker; });
    }
    require(outside && game->simulation().census(red).queenAlive,
            "The red ant still could not reach the surface through a two-breeder queue");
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

void verifyLoadedCarrierPocket(bool landing, bool blocked) {
    constexpr auto black = Side::Black;
    constexpr GridPoint junction{17, 2};
    const GridPoint start{16, landing ? 1 : 3};
    const auto heading = landing ? GridDirection::NorthWest : GridDirection::SouthWest;
    constexpr std::uint8_t loadedWorker = 0x18;
    constexpr std::uint8_t obstruction = 0x10;
    constexpr std::uint8_t fullFood = 0x13;
    SurfaceWorld world(42);
    Nest nest(world, Nest::Start{0, 0, false});
    require(world.placeStartingEntrance(false, 17), "Loaded carrier fixture has no paired entrance");

    DosSimSave saved;
    saved.set("MeMode", 2);
    saved.set("HealthB", 100);
    saved.set("ListIndexB", 1);
    saved.record("BlistX")[0] = static_cast<std::uint8_t>(start.x);
    saved.record("BlistY")[0] = static_cast<std::uint8_t>(start.y);
    saved.record("BlistT")[0] = static_cast<std::uint8_t>(loadedWorker | static_cast<int>(heading));
    saved.record("BlistM")[0] = 3; // Returning food from a DOS save.
    const auto map = saved.record("MapB");
    std::ranges::fill(map, std::uint8_t{0x2e});
    const auto tile = [&](GridPoint at) -> std::uint8_t & { return map[at.x * Nest::height + at.y]; };
    tile({17, 0}) = 0x18;
    tile({17, 1}) = 5;
    tile(junction) = fullFood;
    tile({18, 3}) = 0;
    tile({19, 4}) = 0;
    tile(start) = landing ? 7 : fullFood;
    nest.readDos(saved);
    ColonySimulation colony(world, nest, {}, GameMode::Experimental);
    colony.readDos(saved);
    colony.rebuildDosRoutes();
    if (blocked)
        nest.setAnt(junction.x, junction.y, black, obstruction);

    const auto initialFood = nest.foodUnits(black);
    colony.step();
    const auto marker = [&](GridPoint at) { return nest.adultAt(at.x, at.y, black); };
    require(nest.foodUnits(black) == initialFood && colony.census(black).delivered == 0,
            "The loaded carrier deposited at a landing or on a full food pile");
    if (blocked) {
        require(marker(junction) == obstruction && (marker(start) & 0xf8) == loadedWorker,
                "Carrier reversed into an occupied tile or lost its cargo");
        return;
    }
    require(!marker(start) && (marker(junction) & 0xf8) == loadedWorker,
            landing ? "Loaded landing carrier could not reverse into the dry lower junction"
                    : "Loaded carrier could not reverse out of the full food pocket");
    for (int turn = 0; turn < 8 && !colony.census(black).delivered; ++turn)
        colony.step();
    require(colony.census(black).delivered == 1 && nest.foodUnits(black) == initialFood + 1,
            "Carrier did not deposit its one ration after leaving the pocket");
}

struct WorkerJobFixture {
    SurfaceWorld world{42};
    Nest nest{world, Nest::Start{0, 0, false}};
    ColonySimulation colony{world, nest, {}, GameMode::Experimental};
    DosSimSave save;

    WorkerJobFixture() {
        require(world.placeStartingEntrance(false, 32), "Worker assignment fixture has no entrance");
        save.set("MeMode", 2);
        save.set("HealthB", 100);
        save.set("ListIndexB", 1);
        std::ranges::fill(save.record("MapB"), std::uint8_t{0x2f});
        floor({32, 0}, 0x18);
        for (int y = 1; y <= 7; ++y)
            floor({32, y});
    }

    void floor(GridPoint at, std::uint8_t value = 0) {
        save.record("MapB")[static_cast<std::size_t>(at.x * Nest::height + at.y)] = value;
    }

    void load(GridPoint at, int type, int job, ColonySimulation::Weights weights) {
        save.set("BlistX", at.x, 0);
        save.set("BlistY", at.y, 0);
        save.set("BlistT", type, 0);
        save.set("BlistM", job, 0);
        nest.readDos(save);
        colony.readDos(save);
        colony.rebuildDosRoutes();
        colony.setAllocation(true, {100, 0, 0});
        colony.setAllocation(false, weights, true);
    }

    std::optional<int> indoorJob() const {
        DosSimSave state;
        colony.writeDos(state);
        for (int slot = 0; slot < state.get("ListIndexB"); ++slot) {
            const int marker = state.get("BlistT", slot) & 0xf8;
            if (marker == 0x10 || marker == 0x08 || marker == 0x18 || marker == 0x28)
                return state.get("BlistM", slot);
        }
        return std::nullopt;
    }
};

void verifyDigCadence(bool growth, bool shared = false) {
    constexpr auto side = Side::Black;
    constexpr GridPoint start{32, 3}, player{33, 2};
    const GridPoint target = growth ? GridPoint{33, 4} : GridPoint{32, 2};
    WorkerJobFixture fixture;
    std::ranges::fill(fixture.save.record("MapB"), std::uint8_t{0x2f});
    fixture.floor({32, 0}, 0x18);
    fixture.floor({32, 1});
    fixture.floor(start);
    fixture.floor(target, 0x2e);
    if (growth) {
        fixture.floor({33, 3}, 0x2e);
        fixture.floor({33, 5}, 0x2e);
    }
    if (shared) {
        fixture.floor(player);
        fixture.save.set("MeMode", 0);
        fixture.save.set("MeType", 0x10);
        fixture.save.set("MeHealth", 100);
        fixture.save.set("MePlane", 2);
        fixture.save.set("MeLocX", player.x);
        fixture.save.set("MeLocY", player.y);
    }
    fixture.load(start, 0x10, growth ? 4 : 0, {0, 100, 0});
    if (shared)
        fixture.nest.restoreDosPlayerMarker();
    const auto workerAt = [&](GridPoint cell) {
        return (fixture.nest.adultAt(cell.x, cell.y, side) & 0xf8) == 0x10;
    };
    const auto ground = [&] { return fixture.nest.terrainTile(target.x, target.y, side); };
    const auto excavated = fixture.nest.excavatedCells(side);
    fixture.colony.step();
    require(workerAt(start) && ground() == 0x2e && fixture.nest.excavatedCells(side) == excavated,
            "The first worker strike opened the tile or moved the worker");
    if (shared) {
        require(fixture.nest.command(target.x, target.y) && fixture.nest.step() == Nest::StepResult::Dug &&
                    fixture.nest.yellow().x == player.x && fixture.nest.yellow().y == player.y,
                "The player did not finish the worker's partial excavation in place");
    } else {
        fixture.colony.step();
    }
    require(workerAt(start) && ground() < 0x20 && fixture.nest.excavatedCells(side) == excavated + 1,
            "The second strike did not clear the dirt exactly once while keeping the worker in place");
    require(fixture.colony.census(side).dugTiles == static_cast<unsigned>(growth),
            "The growth job did not count exactly one completed excavation");
    fixture.colony.step();
    require(workerAt(target) && !workerAt(start) && fixture.nest.excavatedCells(side) == excavated + 1,
            "The worker did not move into the excavated tile on its next action");
}

void verifyWorkerJobBoundaries() {
    constexpr ColonySimulation::Weights forage{100, 0, 0}, dig{0, 100, 0}, nurse{0, 0, 100};
    constexpr int forageMode = 2, digMode = 4, nurseMode = 1;
    for (const auto &[weights, expected] : {std::pair{forage, forageMode}, std::pair{dig, digMode},
                                            std::pair{nurse, nurseMode}}) {
        WorkerJobFixture hatch;
        hatch.save.set("Cycle", 31);
        hatch.load({32, 3}, 7, 8, weights);
        hatch.colony.step();
        require(hatch.colony.census(Side::Black).hatched == 1 && hatch.indoorJob() == expected,
                "A worker hatch did not take the existing allocation weights");

        WorkerJobFixture deposit;
        deposit.load({32, 7}, 0x1a, 3, weights);
        deposit.colony.step();
        require(deposit.colony.census(Side::Black).delivered == 1 && deposit.indoorJob() == expected,
                "A food deposit did not give the worker its next job");
    }

    WorkerJobFixture soldier;
    std::ranges::fill(soldier.save.record("MapB"), std::uint8_t{0x2f});
    soldier.floor({32, 7});
    soldier.load({32, 7}, 0x3a, 3, nurse);
    const auto soldierMode = [&] {
        DosSimSave state;
        soldier.colony.writeDos(state);
        require(state.get("ListIndexB") == 1 && (state.get("BlistT", 0) & 0xf8) == 0x30,
                "The food-delivery fixture lost its soldier");
        return state.get("BlistM", 0);
    };
    soldier.colony.step();
    require(soldier.colony.census(Side::Black).delivered == 1 && soldierMode() == nurseMode,
            "A soldier no longer drew its legacy job after depositing food");
    for (int turn = 0; turn < 16; ++turn)
        soldier.colony.step();
    require(soldierMode() == forageMode, "A soldier did not finish its legacy indoor duty");

    WorkerJobFixture spoil;
    spoil.load({32, 1}, 0x2a, 5, nurse);
    spoil.colony.step();
    require(!spoil.indoorJob(), "The digger did not reach the surface with its spoil");
    for (int turn = 0; turn < 4 && !spoil.indoorJob(); ++turn)
        spoil.colony.step();
    require(spoil.indoorJob() == nurseMode,
            "Disposing of dirt did not give the worker its new indoor job and a route home");

    WorkerJobFixture brood;
    brood.floor({31, 5});
    brood.floor({30, 5});
    brood.save.set("BlistS", 3, 0);
    brood.load({32, 4}, 0x0a, nurseMode, forage);
    require(brood.colony.census(Side::Black).carriedBrood == 1, "The brood fixture lost its carried egg");
    brood.colony.step();
    require(brood.indoorJob() == nurseMode && !brood.colony.census(Side::Black).broodRelocations,
            "Nursery travel changed the worker's job before setting down its load");
    for (int turn = 0; turn < 12 && !brood.colony.census(Side::Black).broodRelocations; ++turn)
        brood.colony.step();
    require(brood.colony.census(Side::Black).broodRelocations == 1 && brood.indoorJob() == forageMode,
            "A nurse did not take its next job after physically setting down its egg");

    for (const auto &[loadedJob, weights, nextJob] : {
             std::tuple{digMode, nurse, nurseMode}, std::tuple{nurseMode, dig, digMode}}) {
        WorkerJobFixture blocked;
        std::ranges::fill(blocked.save.record("MapB"), std::uint8_t{0x2f});
        blocked.floor({32, 4});
        blocked.load({32, 4}, 0x12, loadedJob, weights);
        for (int turn = 0; turn < 15; ++turn) {
            blocked.colony.step();
            require(blocked.indoorJob() == loadedJob, "An inactive worker drew a job before duty expiry");
        }
        blocked.colony.step();
        require(blocked.indoorJob() == nextJob, "An expired indoor duty did not draw a new job");
    }
}

void verifyScoutReturns() {
    SurfaceWorld world(42);
    Nest nest(world, Nest::Start{0, 0, false});
    DosSimSave save;
    save.set("MeMode", 2);
    auto surface = save.record("MapA");
    std::ranges::fill(surface, std::uint8_t{0x60});
    for (int x = 10; x <= 32; ++x)
        for (int y = 19; y <= 21; ++y)
            surface[x * SurfaceWorld::height + y] = 0;
    world.readDos(save);
    require(world.placeEntranceAt(false, 12, 20), "Scout fixture lacks a home entrance");
    nest.readDos(save);
    ColonySimulation colony(world, nest, {}, GameMode::Experimental);
    colony.setAllocation(false, {100, 0, 0});
    require(colony.addAnt({30, 20}, false, Side::Black, Side::Black), "Could not add scout");
    for (int turn = 1; turn <= 500; ++turn) {
        colony.step();
        if (nest.adultAt(12, 1, Side::Black)) {
            require(turn >= 200, "Scout went home before exhausting its outbound charge");
            return;
        }
    }
    throw std::runtime_error("Empty scout failed to return after its scent ran out");
}

void verifyDeepRedDelivery() {
    SurfaceWorld world(42);
    Nest nest(world, Nest::Start{0, 0, false});
    constexpr int column = 32;
    constexpr GridPoint mouth{96, 25};
    constexpr GridPoint emergence{mouth.x - 1, mouth.y}, ration{mouth.x - 2, mouth.y};
    DosSimSave saved;
    world.readDos(saved);
    // A single off-row shaft and ration isolate the return route from yard generation.
    require(world.placeEntranceAt(true, mouth.x, mouth.y) && world.entrance(true, column) == mouth,
            "Deep delivery fixture has no linked red shaft");
    require(world.putFood(ration.x, ration.y), "Could not place one real ration for the red worker");

    saved.set("MeMode", 2);
    auto tunnel = saved.record("MapR");
    std::ranges::fill(tunnel, std::uint8_t{0x20});
    tunnel[column * Nest::height] = 0x18;
    for (int y = 1; y <= 7; ++y)
        tunnel[column * Nest::height + y] = 0;
    nest.readDos(saved);

    ColonySimulation colony(world, nest, {}, GameMode::Experimental);
    require(colony.addAnt({column, 1}, true, red, red), "Could not place an actual red forager");
    colony.step();
    require((world.life(emergence.x, emergence.y) & 0xf0) == 0x90,
            "The red worker did not emerge beside the off-row mouth");
    bool entered = false;
    for (int turn = 1; turn < 32 && !colony.census(red).delivered; ++turn) {
        colony.step();
        entered |= (nest.adultAt(column, 1, red) & 0xf8) == 0x98;
    }

    const auto &census = colony.census(red);
    require(census.pickedUp == 1 && !world.foodAt(ration.x, ration.y) && entered && census.delivered == 1,
            "The red worker did not physically retrieve and deliver one ration");
    require(census.deepestDeposit >= 4 && nest.foodUnits(red) + static_cast<int>(census.eaten) == 1,
            "The red worker did not carry food past the approach with a clear tunnel available");
    while (colony.turns() < 96)
        colony.step();
    require(colony.scent(red, false, mouth.x, mouth.y) == SurfaceScentField::maximum &&
                colony.scent(red, false, mouth.x, column) < SurfaceScentField::maximum,
            "The colony did not refresh its home scent at the actual mouth");
}

void verifyUrgentSurfaceMeal(Side side) {
    SurfaceWorld world(42);
    Nest nest(world, Nest::Start{0, 0, false});
    constexpr GridPoint left{32, 20}, right{33, 20};
    const auto yardIndex = [](GridPoint at) {
        return static_cast<std::size_t>(at.x * SurfaceWorld::height + at.y);
    };
    DosSimSave saved;
    world.writeDos(saved);
    auto terrain = saved.record("MapA");
    std::ranges::fill(terrain, std::uint8_t{0x60});
    terrain[yardIndex(left)] = terrain[yardIndex(right)] = 0;
    world.readDos(saved);
    ColonySimulation colony(world, nest, {}, GameMode::Experimental);
    require(colony.addAnt(left, false, side, side), "Could not place the hungry surface worker");

    const int own = side == red ? 0x90 : 0x10;
    const auto position = [&] {
        if ((world.life(left.x, left.y) & 0xf0) == own)
            return left;
        require((world.life(right.x, right.y) & 0xf0) == own,
                "The surface meal worker was lost before reaching the food");
        return right;
    };
    Nourishment expected;
    // At the current movement debit, even an uninterrupted walk needs 350 turns.
    for (int turn = 0; turn < 512 && !expected.wantsFood(Nourishment::urgentHungerThreshold); ++turn) {
        const auto previous = position();
        colony.step();
        expected.advanceTurn();
        if (position() != previous)
            expected.successfulStep();
    }
    require(expected.alive() && expected.wantsFood(Nourishment::urgentHungerThreshold),
            "The worker did not become urgently hungry in this dry two-cell fixture");
    const auto other = [&] { return position() == left ? right : left; };
    const auto feedTile = other();
    require(world.putFood(feedTile.x, feedTile.y), "Could not place the emergency surface ration");
    colony.step();
    const auto &census = colony.census(side);
    const auto at = position();
    require(census.surfaceMeals == 1 && !census.pickedUp && !census.eaten &&
                !world.foodAt(feedTile.x, feedTile.y) && (world.life(at.x, at.y) & 8) == 0,
            "The hungry forager did not consume exactly one piece without taking cargo or nest stock");

    const auto extra = other();
    require(world.putFood(extra.x, extra.y), "Could not place a second piece after the meal");
    colony.step();
    const auto carrier = position();
    require(census.workers == 1 && census.surfaceMeals == 1 && census.pickedUp == 1 &&
                !census.eaten && !census.delivered && !world.foodAt(extra.x, extra.y) &&
                (world.life(carrier.x, carrier.y) & 8),
            "A fed forager could not pick up its next piece as genuine cargo");
}

} // namespace

void checkColonyTraffic(const antcolonysim::Resources &resources) {
    verifyScoutReturns();
    verifyDigCadence(true);
    verifyDigCadence(false);
    verifyDigCadence(false, true);
    verifyWorkerJobBoundaries();
    verifyBreederQueue(resources, GameMode::Quick);
    verifyBreederQueue(resources, GameMode::Full);
    verifyBreederQueue(resources, GameMode::Quick, true);
    verifyDeepRedDelivery();
    verifyUrgentSurfaceMeal(Side::Black);
    verifyUrgentSurfaceMeal(Side::Red);
    for (const bool landing : {false, true}) {
        verifyLoadedCarrierPocket(landing, false);
        verifyLoadedCarrierPocket(landing, true);
    }
    for (const auto side : {Side::Black, Side::Red}) {
        verifyWorkerBypass(side, true);
        verifyWorkerBypass(side, false);
    }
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

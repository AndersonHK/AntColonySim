#include "Tiles.h"
#include "ColonySimulation.h"
#include "DosSimSave.h"
#include "EditionProfile.h"
#include "QuickGame.h"
#include "Resources.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using namespace antcolonysim;
using namespace std::chrono_literals;
using Side = Nest::Colony;

constexpr std::array sides{Side::Black, Side::Red};
constexpr std::array sideNames{"black", "red"};
constexpr unsigned duration = 4'400;

void require(bool condition, const char *message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

void requireSide(bool condition, std::size_t side, unsigned turn, const char *message) {
    if (!condition) {
        throw std::runtime_error(std::string(sideNames[side]) + " turn " + std::to_string(turn) +
                                 " " + message);
    }
}

bool mobile(std::uint8_t marker) {
    const auto caste = marker & 0x70U;
    return marker != 0xff && marker != 0xfe && caste >= 0x10 && caste < 0x60;
}

int foodPieces(std::uint8_t ground, int first) {
    const int pieces = ground - first + 1;
    return pieces >= 1 && pieces <= 4 ? pieces : 0;
}

struct ObservedColony {
    int broodCount{};
    int nestFood{};
    int surfaceMobiles{};
    int nestMobiles{};
    int carriers{};
};

struct Board {
    std::array<ObservedColony, 2> colonies;
    int surfaceFood{};
    int yellowMarkers{};
};

Board observe(const SurfaceWorld &surface, const Nest &nest) {
    Board board;
    for (int y = 0; y < SurfaceWorld::height; ++y) {
        for (int x = 0; x < SurfaceWorld::width; ++x) {
            board.surfaceFood += foodPieces(surface.tile(x, y), 0x48);
            const auto ant = surface.life(x, y);
            if (ant == 0xff)
                ++board.yellowMarkers;
            if (mobile(ant)) {
                auto &census = board.colonies[(ant & 0x80U) != 0 ? 1u : 0u];
                ++census.surfaceMobiles;
                if ((ant & 8U) != 0)
                    ++census.carriers;
            }
        }
    }
    for (std::size_t side = 0; side < sides.size(); ++side) {
        auto &census = board.colonies[side];
        for (int y = 0; y < Nest::height; ++y) {
            for (int x = 0; x < Nest::width; ++x) {
                census.nestFood += foodPieces(nest.tile(x, y, sides[side]), 0x10);
                const auto ant = nest.life(x, y, sides[side]);
                if (ant == 0xff)
                    ++board.yellowMarkers;
                auto &owner = board.colonies[(ant & 0x80U) != 0 ? 1u : 0u];
                if (mobile(ant)) {
                    ++owner.nestMobiles;
                    if ((ant & 8U) != 0)
                        ++owner.carriers;
                }
                const auto stage = ant & 0x7fU;
                if (stage >= 1 && stage <= 7)
                    ++owner.broodCount;
            }
        }
    }
    return board;
}

struct Progress {
    unsigned firstPickup{}, firstDeposit{}, firstConsumption{}, firstEgg{}, firstHatch{};
    bool surfaceStockTaken{}, physicalDeposit{}, localMeal{};

    [[nodiscard]] bool complete() const noexcept {
        return surfaceStockTaken && physicalDeposit && localMeal && firstDeposit > firstPickup &&
               firstConsumption >= firstDeposit;
    }

    void note(unsigned turn, const ColonyCensus &now, const ColonyCensus &before) {
        if (now.pickedUp > 0 && firstPickup == 0)
            firstPickup = turn;
        if (now.delivered > 0 && firstDeposit == 0)
            firstDeposit = turn;
        if (now.eaten > 0 && firstConsumption == 0)
            firstConsumption = turn;
        if (now.laid > 0 && firstEgg == 0)
            firstEgg = turn;
        if (now.hatched > 0 && firstHatch == 0)
            firstHatch = turn;
        static_cast<void>(before);
    }
};

bool hasNewEvent(const ColonyCensus &now, const ColonyCensus &before) {
    return now.pickedUp != before.pickedUp || now.surfaceMeals != before.surfaceMeals ||
           now.delivered != before.delivered ||
           now.eaten != before.eaten || now.laid != before.laid || now.hatched != before.hatched;
}

std::array<ColonyCensus, 2> census(const ColonySimulation &simulation) {
    return {simulation.census(sides[0]), simulation.census(sides[1])};
}

std::optional<GridPoint> onlyMobile(const SurfaceWorld &surface, const Nest &nest,
                                    bool &underground) {
    std::optional<GridPoint> result;
    for (const bool inside : {false, true}) {
        for (int y = 0; y < SurfaceWorld::height; ++y) {
            for (int x = 0; x < (inside ? Nest::width : SurfaceWorld::width); ++x) {
                const auto marker = inside ? nest.life(x, y, Side::Black) : surface.life(x, y);
                if (!mobile(marker) || (marker & 0x80U) != 0)
                    continue;
                if (result)
                    return std::nullopt;
                result = GridPoint{x, y};
                underground = inside;
            }
        }
    }
    return result;
}

struct ColonyRun {
    std::array<Progress, 2> food;
    unsigned firstQueenMove;
};

ColonyRun runColony(std::uint16_t seed, const std::vector<std::uint8_t> &sine,
                    const std::optional<RaidPolicy> &policy) {
    SurfaceWorld surface(seed);
    Nest nest(surface);
    ColonySimulation simulation(surface, nest, sine, GameMode::Quick, false, policy);
    const auto initial = census(simulation);
    const auto initialBoard = observe(surface, nest);
    auto previous = initial;
    const std::array initialQueens{simulation.queen(Side::Black), simulation.queen(Side::Red)};
    unsigned firstQueenMove{};
    int previousSurfaceFood = surface.foodUnits();
    std::array<Progress, 2> witness{};
    std::optional<GridPoint> firstHatch;
    bool firstHatchInside = true;
    bool hatchMoved = false;
    const bool noBlackMobiles = seed == 2;

    require(initialBoard.surfaceFood > 0 && simulation.turns() == 0,
            "Initial stock or turn count missing");
    if (noBlackMobiles) {
        require(initial[0].adults() == 1 && initialBoard.colonies[0].nestMobiles == 0 &&
                    initialBoard.colonies[0].surfaceMobiles == 0,
                "Bootstrap fixture unexpectedly starts with mobile ants");
    }

    for (unsigned turn = 1; turn <= duration; ++turn) {
        const std::array foodBefore{nest.foodUnits(Side::Black), nest.foodUnits(Side::Red)};
        simulation.step();
        surface.advanceSowBugs();
        const auto current = census(simulation);
        require(simulation.turns() == turn, "Turn clock skipped");
        if (!firstQueenMove) {
            for (std::size_t side = 0; side < sides.size(); ++side) {
                if (current[side].queenAlive &&
                    simulation.queen(sides[side]) != initialQueens[side])
                    firstQueenMove = turn;
            }
        }

        const unsigned removed =
            current[0].pickedUp - previous[0].pickedUp + current[1].pickedUp - previous[1].pickedUp;
        const unsigned surfaceMeals = current[0].surfaceMeals - previous[0].surfaceMeals +
                                      current[1].surfaceMeals - previous[1].surfaceMeals;
        const int surfaceDecrease = previousSurfaceFood - surface.foodUnits();
        if (removed > 0 && surfaceDecrease == static_cast<int>(removed + surfaceMeals)) {
            for (std::size_t side = 0; side < sides.size(); ++side) {
                witness[side].surfaceStockTaken |= current[side].pickedUp > previous[side].pickedUp;
            }
        }
        previousSurfaceFood = surface.foodUnits();

        if (turn == firstQueenMove || turn % 128 == 0 || hasNewEvent(current[0], previous[0]) ||
            hasNewEvent(current[1], previous[1])) {
            const auto board = observe(surface, nest);
            require(board.surfaceFood == surface.foodUnits(),
                    "Surface food count differs from the live grid");
            const auto yellow = nest.yellow();
            if (!simulation.playerDefeated()) {
                require(board.yellowMarkers == 1 &&
                            (yellow.underground ? nest.life(yellow.x, yellow.y, yellow.colony)
                                                : surface.life(yellow.x, yellow.y)) == 0xff,
                        "Autonomous actors lost or duplicated the live yellow ant");
            }
            for (std::size_t side = 0; side < sides.size(); ++side) {
                const auto &observed = board.colonies[side];
                const auto &s = current[side];
                requireSide(observed.nestFood == nest.foodUnits(sides[side]), side, turn,
                            "census food differs from the actual nest tiles");
                requireSide(observed.broodCount <= s.eggs && s.hatched <= s.laid && s.health >= 0 &&
                                s.health <= 100,
                            side, turn,
                            "visible brood or health differs from the live colony state");
                if (s.queenAlive) {
                    const auto head = simulation.queen(sides[side]);
                    const auto marker = nest.life(head.x, head.y, sides[side]);
                    const auto tail =
                        gridNeighbor(head, clockwiseDirections[((marker & 7u) + 4u) % 8u]);
                    const unsigned color = side == 0 ? 0u : 0x80u;
                    requireSide((marker & 0xf8u) == color + 0x60u && tail.x >= 0 &&
                                    tail.x < Nest::width && tail.y >= 1 && tail.y < Nest::height &&
                                    static_cast<unsigned>(nest.life(tail.x, tail.y, sides[side])) ==
                                        color + 0x68u + (marker & 7u),
                                side, turn, "queen head and abdomen no longer form a live pair");
                }
                const auto deliveries = s.delivered - previous[side].delivered;
                witness[side].physicalDeposit |=
                    deliveries > 0 && observed.nestFood > foodBefore[side];
                witness[side].localMeal |=
                    s.eaten > previous[side].eaten && s.health >= previous[side].health &&
                    observed.nestFood - foodBefore[side] < static_cast<int>(deliveries);
            }
        }

        if (noBlackMobiles && current[0].hatched > 0 && current[0].hatched == 1 && !hatchMoved) {
            bool underground = true;
            const auto ant = onlyMobile(surface, nest, underground);
            if (!firstHatch && ant) {
                firstHatch = ant;
                firstHatchInside = underground;
            } else if (ant && (underground != firstHatchInside || *ant != *firstHatch)) {
                hatchMoved = true;
            }
        }
        for (std::size_t side = 0; side < sides.size(); ++side)
            witness[side].note(turn, current[side], previous[side]);
        previous = current;
    }

    if (noBlackMobiles)
        require(firstHatch && hatchMoved,
                "The first new black mobile ant did not leave its hatch cell");
    std::cout << "Colony seed " << seed << " first pickup/deposit/consumption/egg/hatch";
    for (std::size_t side = 0; side < sides.size(); ++side) {
        const auto &w = witness[side];
        requireSide(w.firstHatch == 0 || (w.firstEgg > 0 && w.firstHatch > w.firstEgg), side,
                    duration, "A colony hatched mobile ants before laying eggs");
        std::cout << ' ' << sideNames[side] << ' ' << w.firstPickup << '/' << w.firstDeposit << '/'
                  << w.firstConsumption << '/' << w.firstEgg << '/' << w.firstHatch;
    }
    std::cout << "; casualties " << previous[0].casualties << '/' << previous[1].casualties
              << "; first queen move " << firstQueenMove << '\n';
    return {witness, firstQueenMove};
}

void verifyAdultMeals(Side side, int adults, bool adjacent) {
    SurfaceWorld world(42);
    Nest nest(world, Nest::Start{0, 0, false});
    DosSimSave save;
    save.set("MeMode", 2);
    const auto terrain = save.record(side == Side::Red ? "MapR" : "MapB");
    std::ranges::fill(terrain, std::uint8_t{0x2e});
    const auto cell = [](int x) { return static_cast<std::size_t>(x * Nest::height + 8); };
    for (int i = 0; i < adults; ++i) {
        const int x = 5 + i * 3;
        terrain[cell(x)] = adjacent ? 0 : 0x12;
        if (adjacent)
            terrain[cell(x + 1)] = 0x12;
    }
    nest.readDos(save);
    ColonySimulation colony(world, nest, {}, GameMode::Experimental);
    for (int i = 0; i < adults; ++i)
        require(colony.addAnt({5 + i * 3, 8}, true, side, side), "Could not place an isolated adult");

    // At exactly 30 points the adult is still satiated; the next fractional debit triggers a meal.
    constexpr unsigned turnsToMeal = (Nourishment::maximumHealth - Nourishment::hungerThreshold) *
                                     Nourishment::turnsPerUnit + 1;
    const auto checkStock = [&](int mealsPerAdult) {
        const auto &census = colony.census(side);
        const auto eaten = mealsPerAdult * adults;
        require(census.adults() == adults && census.eaten == static_cast<unsigned>(eaten) &&
                    census.food == 3 * adults - eaten && nest.foodUnits(side) == census.food,
                "Adult meals did not conserve physical stock and report one ration per hungry adult");
    };
    for (int cycle = 0; cycle < 2; ++cycle) {
        for (unsigned turn = 1; turn < turnsToMeal; ++turn)
            colony.step();
        checkStock(cycle);
        colony.step();
        checkStock(cycle + 1);
    }
}

void verifyNestmateSharing(Side side) {
    SurfaceWorld world(42);
    Nest nest(world, Nest::Start{0, 0, false});
    DosSimSave save;
    save.set("MeMode", 2);
    auto terrain = save.record(side == Side::Red ? "MapR" : "MapB");
    std::ranges::fill(terrain, std::uint8_t{0x2e});
    terrain[5 * Nest::height + 8] = 0;
    nest.readDos(save);
    ColonySimulation colony(world, nest, {}, GameMode::Experimental);
    require(colony.addAnt({5, 8}, true, side, side), "Could not place hungry adult");
    // An isolated adult reaches nine reserve units after 91 idle metabolic periods.
    for (unsigned turn = 0; turn < 91 * Nourishment::turnsPerUnit; ++turn)
        colony.step();
    nest.excavate(6, 9, side);
    require(colony.addAnt({6, 9}, true, side, side), "Could not place a diagonal donor");
    colony.step();
    const auto &census = colony.census(side);
    require(census.shared == 1 && census.eaten == 0 && census.food == 0 &&
                colony.encounters().shared == 0,
            "Nestmate contact did not feed the hungry adult independently of stock and player events");
    colony.step();
    require(census.shared == 1, "A fed adult solicited another emergency donation immediately");
}

void verifyQueenMovement(const std::vector<std::uint8_t> &sine, const std::optional<RaidPolicy> &policy) {
    SurfaceWorld surface(2);
    Nest nest(surface);
    ColonySimulation simulation(surface, nest, sine, GameMode::Quick, false, policy);
    constexpr auto side = Side::Black;
    const auto oldHead = simulation.queen(side);
    const auto oldMarker = nest.adultAt(oldHead.x, oldHead.y, side);
    require((oldMarker & 0xf8u) == 0x60u, "Queen movement fixture has no starting head");
    const auto oldTail = gridNeighbor(oldHead, clockwiseDirections[((oldMarker & 7u) + 4u) % 8u]);

    // Open a chamber connected to the original head so the nest center moves deeper.
    for (int y = oldHead.y + 1; y <= oldHead.y + 6; ++y)
        for (int x = oldHead.x - 1; x <= oldHead.x + 4; ++x)
            nest.excavate(x, y, side);

    for (unsigned turn = 0; turn < 256; ++turn) {
        simulation.step();
        surface.advanceSowBugs();
        const auto head = simulation.queen(side);
        if (head == oldHead)
            continue;
        const auto marker = nest.adultAt(head.x, head.y, side);
        const auto heading = marker & 7u;
        require(simulation.census(side).queenAlive && head.y > oldHead.y &&
                    (marker & 0xf8u) == 0x60u &&
                    gridNeighbor(oldHead, clockwiseDirections[heading]) == head &&
                    nest.adultAt(oldHead.x, oldHead.y, side) == 0x68u + heading &&
                    nest.adultAt(oldTail.x, oldTail.y, side) == 0,
                "The queen did not advance into the chamber with her abdomen following");
        return;
    }
    throw std::runtime_error("The queen never moved after opening a connected chamber");
}

void verifyRenderedBrood(const Resources &resources) {
    QuickGame game(resources, 2);
    std::vector<std::uint32_t> frame(QuickGame::width * QuickGame::height);
    const Tiles tiles(resources);
    const auto [startLeft, startTop] = game.viewOrigin();
    require(game.command((32 - startLeft) * 16 + 8, 8 - startTop * 16, false),
            "Could not move the player away from the visible nursery fixture");
    for (int tick = 0; tick < 32 && game.yellow().underground; ++tick)
        game.update(125ms);
    require(!game.yellow().underground,
            "Player did not clear the nursery before the brood render check");
    for (const auto side : sides) {
        game.showPlane(true, side);
        const auto queen = game.simulation().queen(side);
        game.centerAt(queen.x, queen.y);
        bool rendered = false;
        for (int tick = 0; tick < 256 && !rendered; ++tick) {
            game.update(125ms);
            const auto [left, top] = game.viewOrigin();
            for (int y = 0; y < QuickGame::height / 16 && !rendered; ++y) {
                for (int x = 0; x < QuickGame::width / 16 && !rendered; ++x) {
                    const auto stage = game.lifeAt(left + x, top + y) & 0x7fU;
                    if (stage == 0 || stage > 7)
                        continue;
                    game.render(frame);
                    std::array<std::uint32_t, 256> ground;
                    tiles.draw(ground,
                               static_cast<std::uint8_t>(game.groundAt(left + x, top + y) + 0x90U));
                    for (int pixel = 0; pixel < 256; ++pixel) {
                        const int index =
                            (y * 16 + pixel / 16) * QuickGame::width + x * 16 + pixel % 16;
                        rendered |= frame[index] != ground[pixel];
                    }
                }
            }
        }
        require(rendered, "A brood cell never appeared as an overlay in the Quick Game frame");
    }
}

void verifySurfacePlayer(const Resources &resources) {
    QuickGame game(resources, 1);
    const auto [left, top] = game.viewOrigin();
    require(game.command((32 - left) * 16 + 8, 8 - top * 16, false),
            "Surface player fixture could not select its exit");
    for (int tick = 0; tick < 128 && game.yellow().underground; ++tick)
        game.update(125ms);
    const auto player = game.yellow();
    require(!player.underground && !game.underground(),
            "Live colony blocked the yellow player's starting exit");
    const auto events = game.simulation().encounters();
    bool observedSurfaceMarker = false;
    for (int tick = 0; tick < 128; ++tick) {
        game.update(125ms);
        const auto yellow = game.yellow();
        const auto currentEvents = game.simulation().encounters();
        if (currentEvents.deaths != events.deaths || currentEvents.rebirths != events.rebirths)
            break;
        require(!yellow.underground && yellow.x == player.x && yellow.y == player.y &&
                    game.lifeAt(player.x, player.y) == 0xff,
                "An autonomous actor moved or overwrote the player without a recorded encounter");
        observedSurfaceMarker = true;
    }
    require(observedSurfaceMarker,
            "Could not observe the player beside the first surface entrance");
}

void verifyRemoteFoodIsolation(const std::vector<std::uint8_t> &sine,
                               const std::optional<RaidPolicy> &policy) {
    SurfaceWorld world(2);
    Nest nest(world);
    ColonySimulation simulation(world, nest, sine, GameMode::Quick, false, policy);
    constexpr GridPoint remote{5, 55};
    require(simulation.census(Side::Black).adults() == 1,
            "Remote stock fixture needs a workerless black nest");
    nest.excavate(remote.x, remote.y, Side::Black);
    require(nest.storeFood(remote.x, remote.y, Side::Black),
            "Could not place the isolated nutrition fixture");
    for (int turn = 0; turn < 120; ++turn) {
        simulation.step();
        world.advanceSowBugs();
    }
    const auto &colony = simulation.census(Side::Black);
    require(colony.health < 100 && colony.eaten == 0 &&
                nest.tile(remote.x, remote.y, Side::Black) == 0x10,
            "A queen or worker consumed an isolated tile without reaching it");
}

void verifyRedWorkforce(const Resources &resources) {
    // Seed 28 rolls a single male or new queen on the surface in the DOS opening.
    QuickGame tutorial(resources, 28, GameMode::Tutorial);
    QuickGame quick(resources, 28);
    const auto opening = quick.simulation().census(Side::Red);
    require(tutorial.simulation().census(Side::Red).breeders == 1 && opening.workers == 1 &&
                opening.adults() == 2 && opening.queenAlive && !opening.breeders,
            "Quick Game did not reserve its lone red mobile adult for foraging");
    quick.showPlane(false, Side::Red);
    require((quick.lifeAt(79, 53) & 0xf8) == 0x90,
            "The red starter's visible sprite disagrees with its worker caste");

    QuickGame recovery(resources, 17754);
    bool lostForager = false, recovered = false;
    for (unsigned turn = 0; turn < duration; ++turn) {
        const auto before = recovery.simulation().census(Side::Red);
        recovery.update(125ms);
        const auto after = recovery.simulation().census(Side::Red);
        if (!before.hatched && after.queenAlive && after.casualties &&
            !after.workers && !after.soldiers) lostForager = true;
        if (lostForager && !recovered && after.hatched > before.hatched) {
            require(after.workers + after.soldiers > 0, "The first red recovery hatch could not forage");
            recovered = true;
        }
        if (recovered && after.pickedUp && after.delivered && after.breeders && after.queenAlive)
            return;
    }
    throw std::runtime_error("Red did not recover a forager, deliver food and resume breeder production");
}

void verifyCasteCohort(const std::vector<std::uint8_t> &sine, const std::optional<RaidPolicy> &policy) {
    SurfaceWorld world(2);
    Nest nest(world);
    ColonySimulation simulation(world, nest, sine, GameMode::Quick, false, policy);
    simulation.setAllocation(true, {50, 50, 0});
    for (unsigned turn = 0; turn < duration; ++turn) {
        auto before = simulation.census(Side::Black);
        simulation.step();
        const auto after = simulation.census(Side::Black);
        const auto count = after.hatched - before.hatched;
        if (count < 2 || after.casualties != before.casualties)
            continue;
        require(after.workers - before.workers == static_cast<int>(count) ||
                    after.soldiers - before.soldiers == static_cast<int>(count),
                "Siblings on one turn used different pre-turn caste decisions");
        return;
    }
    throw std::runtime_error("No same-turn cohort observed");
}

void verifyBreederCensus(const std::vector<std::uint8_t> &sine,
                         const std::optional<RaidPolicy> &policy) {
    SurfaceWorld world(2);
    Nest nest(world);
    ColonySimulation simulation(world, nest, sine, GameMode::Quick, false, policy);
    simulation.setAllocation(true, {0, 0, 100});

    for (unsigned turn = 0; turn < 1200; ++turn) {
        simulation.step();
        world.advanceSowBugs();
        const auto &census = simulation.census(Side::Black);
        if (census.hatched < 2)
            continue;

        std::array<int, 2> markers{};
        for (int y = 1; y < Nest::height; ++y) {
            for (int x = 0; x < Nest::width; ++x) {
                const auto caste = nest.life(x, y, Side::Black) & 0xf0;
                markers[0] += caste == 0x20;
                markers[1] += caste == 0x40;
            }
        }
        require(census.maleBreeders == 1 && census.newQueens == 1 && census.breeders == 2 &&
                    markers == std::array{census.maleBreeders, census.newQueens},
                "Breeder-only allocation failed to hatch and count both sexes");
        return;
    }
    throw std::runtime_error("The breeder census fixture did not produce two adults");
}

} // namespace

void checkColony(const antcolonysim::Resources &resources) {
    verifyAdultMeals(Side::Black, 1, false);
    verifyAdultMeals(Side::Red, 5, false);
    verifyAdultMeals(Side::Red, 1, true);
    verifyNestmateSharing(Side::Black);
    verifyNestmateSharing(Side::Red);
    const auto sine = resources.record(antcolonysim::ResourceKind::TileSet, 1000);
    require(sine.has_value(), "Starting food resource missing from colony test");
    const auto policy = readEditionProfile(resources.dataDirectory() / editionProfileFilename).raidPolicy;
    std::array<bool, 2> completed{};
    bool queenMoved = false;
    for (const auto seed : std::array<std::uint16_t, 6>{1, 2, 13, 32, 57, 0x3751}) {
        try {
            const auto run = runColony(seed, *sine, policy);
            for (std::size_t i = 0; i < sides.size(); ++i)
                completed[i] |= run.food[i].complete();
            queenMoved |= run.firstQueenMove != 0;
        } catch (const std::exception &error) {
            throw std::runtime_error("Colony seed " + std::to_string(seed) + ": " + error.what());
        }
    }
    require(completed[0] && completed[1], "No independent no-input food cycle produced pickup, "
                                          "nest stock and a local meal on both sides");
    if (policy)
        require(queenMoved, "Expected queen movement was never observed in the profiled competition fixtures");
    verifyQueenMovement(*sine, policy);
    verifyRemoteFoodIsolation(*sine, policy);
    verifyRedWorkforce(resources);
    verifyCasteCohort(*sine, policy);
    verifyBreederCensus(*sine, policy);
    verifyRenderedBrood(resources);
    verifySurfacePlayer(resources);
}

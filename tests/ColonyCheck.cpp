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
// This opening starts with no black mobile ants and tracks the first autonomous hatchling.
constexpr std::uint16_t bootstrapSeed = 68;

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
    unsigned surfacePickup{}, stocked{}, stockMeal{};

    [[nodiscard]] bool complete() const noexcept {
        return stockMeal != 0;
    }

    void note(unsigned turn, const ColonyCensus &now) {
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
    const bool noBlackMobiles = seed == bootstrapSeed;
    SurfaceWorld surface(seed);
    Nest nest(surface, Nest::Start{.player = !noBlackMobiles});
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
                if (!witness[side].surfacePickup && current[side].pickedUp > previous[side].pickedUp)
                    witness[side].surfacePickup = turn;
            }
        }
        previousSurfaceFood = surface.foodUnits();

        if (turn == firstQueenMove || turn % 128 == 0 || hasNewEvent(current[0], previous[0]) ||
            hasNewEvent(current[1], previous[1])) {
            const auto board = observe(surface, nest);
            require(board.surfaceFood == surface.foodUnits(),
                    "Surface food count differs from the live grid");
            const auto yellow = nest.yellow();
            const auto yellowMarker = yellow.underground ? nest.life(yellow.x, yellow.y, yellow.colony)
                                                         : surface.life(yellow.x, yellow.y);
            const bool alive = simulation.playerAlive();
            requireSide(board.yellowMarkers == static_cast<int>(alive) &&
                            (!alive || yellowMarker == 0xff),
                        0, turn, "yellow occupancy differs from the controlled ant's life state");
            for (std::size_t side = 0; side < sides.size(); ++side) {
                const auto &observed = board.colonies[side];
                const auto &s = current[side];
                requireSide(observed.nestFood == nest.foodUnits(sides[side]), side, turn,
                            "census food differs from the actual nest tiles");
                requireSide(observed.broodCount <= s.eggs && s.hatched <= s.laid &&
                                s.queenReserve <= Nourishment::maximumReserve,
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
                auto &food = witness[side];
                if (!food.stocked && food.surfacePickup && food.surfacePickup < turn &&
                    deliveries > 0 && observed.nestFood > foodBefore[side])
                    food.stocked = turn;
                // Direct queen handoffs can produce earlier meals without stocking the nest.
                if (!food.stockMeal && food.stocked && s.eaten > previous[side].eaten &&
                    s.queenReserve >= previous[side].queenReserve &&
                    observed.nestFood - foodBefore[side] < static_cast<int>(deliveries))
                    food.stockMeal = turn;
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
            witness[side].note(turn, current[side]);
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
                  << w.firstConsumption << '/' << w.firstEgg << '/' << w.firstHatch
                  << " (stock cycle " << w.surfacePickup << '/' << w.stocked << '/' << w.stockMeal << ')';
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

    // Automatic feeding begins below 30 points.
    constexpr unsigned turnsToMeal = (Nourishment::maximumHealth - Nourishment::hungerThreshold) *
                                     Nourishment::unitsPerPoint / Nourishment::basalCostPerTurn + 1;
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
    // Leave the isolated adult near nine reserve points before introducing a donor.
    constexpr unsigned idleTurns = 91 * Nourishment::unitsPerPoint / Nourishment::basalCostPerTurn;
    for (unsigned turn = 0; turn < idleTurns; ++turn)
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
    const int shaftColumn = game.lastEntranceColumn(Side::Black);
    require(game.command((shaftColumn - startLeft) * 16 + 8, 8 - startTop * 16, false),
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
    const int shaftColumn = game.lastEntranceColumn(Side::Black);
    require(game.command((shaftColumn - left) * 16 + 8, 8 - top * 16, false),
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
    require(colony.queenReserve < Nourishment::maximumReserve && colony.eaten == 0 &&
                nest.tile(remote.x, remote.y, Side::Black) == 0x10,
            "A queen or worker consumed an isolated tile without reaching it");
}

void verifyFreshRedBrood(const Resources &resources) {
    for (const auto mode : {GameMode::Quick, GameMode::Full}) {
        bool continued = false;
        for (const auto seed : {std::uint16_t{1}, std::uint16_t{32}}) {
            QuickGame game(resources, seed, mode);
            for (unsigned turn = 0; turn < 512; ++turn)
                game.update(125ms);
            const auto &red = game.simulation().census(Side::Red);
            require(red.queenAlive && red.laid > 0 && red.eggs > 0,
                    "The fresh red queen never established brood");
            continued |= red.laid >= 2;
            int placed = 0;
            for (int y = 1; y < Nest::height; ++y) {
                for (int x = 0; x < Nest::width; ++x) {
                    const auto eggs = game.simulation().groundBroodAt(Side::Red, {x, y});
                    require(eggs <= 1, "The fresh red queen stacked ground brood");
                    placed += eggs != 0;
                }
            }
            require(placed + red.carriedBrood == red.eggs,
                    "Fresh red brood was missing from the physical nest or nurse");
        }
        require(continued, "Neither fresh red colony continued to lay after its first egg");
    }
}

void verifyRedWorkforce(const Resources &resources) {
    // Seed 28 rolls a single male or new queen on the surface in the DOS opening.
    QuickGame tutorial(resources, 28, GameMode::Tutorial);
    QuickGame quick(resources, 28);
    const auto opening = quick.simulation().census(Side::Red);
    require(tutorial.simulation().census(Side::Red).breeders == 1,
            "Tutorial unexpectedly replaced the seeded red adult");
    for (const auto mode : {GameMode::Quick, GameMode::Full}) {
        for (const auto seed : {std::uint16_t{1}, std::uint16_t{28}, std::uint16_t{0x3751},
                                std::uint16_t{0x7ffe}, std::uint16_t{65466}}) {
            QuickGame game(resources, seed, mode);
            const auto &red = game.simulation().census(Side::Red);
            require(red.workers == 5 && red.soldiers == 1 && !red.breeders && red.adults() == 7 &&
                        red.queenAlive && red.queenReserve == Nourishment::maximumReserve && !red.food &&
                        game.simulation().countedAdults(Side::Red) == 7,
                    "The first-frame red census differs from five workers, one soldier, and the queen");
            require(!game.simulation().census(Side::Black).breeders &&
                        (mode == GameMode::Quick || game.controlledCaste() == Nest::Caste::NewQueen),
                    "A fresh opening created a black breeder or changed the Full Game founder");
            std::array<int, 4> visible{};
            for (const bool below : {false, true}) {
                game.showPlane(below, Side::Red);
                const int width = below ? Nest::width : SurfaceWorld::width;
                for (int x = 0; x < width; ++x) {
                    for (int y = 0; y < Nest::height; ++y) {
                        const auto marker = game.lifeAt(x, y) & 0xf8;
                        visible[0] += marker == 0x90;
                        visible[1] += marker == 0xb0;
                        visible[2] += marker == 0xe0;
                        visible[3] += marker == 0xa0 || marker == 0xc0;
                    }
                }
            }
            require(visible == std::array{5, 1, 1, 0},
                    "Red's visible opening ants differ from its starting census");
        }
    }

    const auto enhanced = quick.toDos();
    auto legacy = tutorial.toDos();
    require(std::ranges::equal(enhanced.record("MapB"), legacy.record("MapB")) &&
                enhanced.get("TilesDugR") > legacy.get("TilesDugR") && !opening.dugTiles,
            "Starting red excavation changed black terrain or counted as ant labor");
    const auto head = quick.simulation().queen(Side::Red);
    const auto landings = enhanced.record("HoleMapR");
    const auto oldMap = legacy.record("MapR");
    const auto newMap = enhanced.record("MapR");
    std::array<std::uint8_t, Nest::width * Nest::height> vacantFloor{};
    std::vector<GridPoint> mouths, added;
    for (int x = 0; x < Nest::width; ++x) {
        if (landings[x])
            mouths.push_back({x, 1});
        for (int y = 1; y < Nest::height; ++y) {
            const GridPoint p{x, y};
            const auto tile = x * Nest::height + y;
            vacantFloor[y * Nest::width + x] = newMap[tile] < 0x20 && p != head &&
                                              p != GridPoint{head.x - 1, head.y};
            if (oldMap[tile] >= 0x20 && newMap[tile] < 0x20)
                added.push_back(p);
        }
    }
    DistanceField exits(Nest::width, Nest::height);
    exits.rebuild(vacantFloor, mouths);
    require(added.size() == 2 && enhanced.get("TilesDugR") == legacy.get("TilesDugR") + 2 &&
                std::ranges::all_of(added, [&](GridPoint p) { return exits.distance(p) >= 0; }),
            "Red opening chamber exceeds its modest footprint or lacks a dry route to the mouth");

    legacy.set("CurGameType", 1);
    const auto loaded = QuickGame::fromDos(resources, legacy);
    const auto reencoded = loaded->toDos();
    require(loaded->simulation().census(Side::Red).breeders == 1 &&
                !loaded->simulation().census(Side::Red).workers &&
                std::ranges::equal(reencoded.record("MapR"), oldMap) &&
                reencoded.get("TilesDugR") == legacy.get("TilesDugR"),
            "Loading an older Quick Game applied the fresh opening bonus");

    const auto current = QuickGame::fromDos(resources, enhanced);
    const auto currentSave = current->toDos();
    require(current->simulation().census(Side::Red).adults() == 7 &&
                std::ranges::equal(currentSave.record("MapR"), newMap) &&
                currentSave.get("ListIndexA") == enhanced.get("ListIndexA"),
            "Reloading a fresh red opening duplicated a worker or floor tile");

    bool hadSeededBlackBreeder = false;
    for (std::uint16_t seed = 1; seed <= 32 && !hadSeededBlackBreeder; ++seed) {
        QuickGame original(resources, seed, GameMode::Tutorial);
        if (!original.simulation().census(Side::Black).breeders)
            continue;
        hadSeededBlackBreeder = true;
        QuickGame fresh(resources, seed);
        require(!fresh.simulation().census(Side::Black).breeders &&
                    fresh.simulation().census(Side::Black).workers == 1,
                "A procedural black breeder survived in the fresh Quick Game roster");
        auto old = original.toDos();
        old.set("CurGameType", 1);
        const auto restored = QuickGame::fromDos(resources, old);
        require(restored->simulation().census(Side::Black).breeders == 1,
                "Loading a saved black breeder applied the fresh Quick Game roster rule");
    }
    require(hadSeededBlackBreeder, "The opening fixture never encountered a procedural black breeder");
}

void verifyRedBreederFloor(const Resources &resources) {
    for (const auto mode : {GameMode::Quick, GameMode::Full}) {
        bool observedBreederRoll = false, allowedExactQuarter = false;
        for (std::uint16_t seed = 1; seed <= 24 && (!observedBreederRoll || !allowedExactQuarter); ++seed) {
            const QuickGame opening(resources, seed, mode);
            auto save = opening.toDos();
            const auto head = opening.simulation().queen(Side::Red);
            const auto map = save.record("MapR");
            std::vector<GridPoint> eggSites;
            for (int y = 2; y < Nest::height; ++y) {
                for (int x = 1; x < Nest::width - 1; ++x) {
                    const GridPoint p{x, y};
                    if (map[x * Nest::height + y] < 0x10 && p != head &&
                        p != GridPoint{head.x - 1, head.y})
                        eggSites.push_back(p);
                }
            }
            require(eggSites.size() > 7, "Red gate fixture lacks distinct hatch cells and a pantry");
            const auto pantry = eggSites.back();
            const auto pantryIndex = pantry.x * Nest::height + pantry.y;
            const auto pantryFloor = map[pantryIndex];
            const auto writeLife = [&](int slot, GridPoint at, int type, int role) {
                save.set("RlistX", at.x, slot);
                save.set("RlistY", at.y, slot);
                save.set("RlistT", type, slot);
                save.set("RlistM", role, slot);
            };
            writeLife(0, head, 0xe2, 9);
            writeLife(1, {head.x - 1, head.y}, 0xea, 9);
            const auto surface = save.record("MapA");
            std::vector<GridPoint> stations;
            for (int y = 8; y < 56; y += 4) {
                for (int x = 80; x < 124; x += 4) {
                    if (surface[x * SurfaceWorld::height + y] < 0x10)
                        stations.push_back({x, y});
                }
            }
            require(stations.size() >= 11, "Red gate fixture lacks open surface positions");
            save.set("BpopT", 0);
            save.set("Cycle", 127);
            save.set("GameTime", 127);
            const auto hatch = [&](int reserve, int workers, int soldiers, int breeders, int food,
                                   int eggs = 1) {
                for (int slot = 0; slot < eggs; ++slot)
                    writeLife(slot + 2, eggSites[slot], 0x87, 8);
                save.set("ListIndexR", 2 + eggs);
                const int adults = workers + soldiers + breeders;
                for (int slot = 0; slot < adults; ++slot) {
                    const auto at = stations[slot];
                    const int marker = slot < workers ? 0x92 : slot < workers + soldiers ? 0xb2
                                       : slot % 2 ? 0xa2 : 0xc2;
                    save.set("AlistX", at.x, slot);
                    save.set("AlistY", at.y, slot);
                    save.set("AlistM", 2, slot);
                    save.set("AlistT", marker, slot);
                }
                save.set("ListIndexA", adults);
                save.set("RpopT", adults + 1);
                save.set("HealthR", reserve);
                save.set("FoodR", 4);
                map[pantryIndex] = food ? static_cast<std::uint8_t>(0x0f + food) : pantryFloor;
                auto game = QuickGame::fromDos(resources, save);
                const auto before = game->simulation().census(Side::Red);
                require(before.food == food, "Loaded stock did not use physical food tiles");
                game->update(125ms);
                const auto after = game->simulation().census(Side::Red);
                require(after.hatched == static_cast<unsigned>(eggs),
                        "Red gate fixture did not hatch all its ready eggs");
                require(4 * after.breeders <= after.workers + after.soldiers + after.breeders,
                        "A hatch batch exceeded the red mobile breeder cap");
                // The fixture's older adults begin on the surface. Count the new brood
                // inside so a Full Game pair's simultaneous flight cannot mask a hatch.
                const auto result = game->toDos();
                std::array<int, 3> hatched{};
                for (int slot = 0; slot < result.get("ListIndexR"); ++slot) {
                    const int marker = result.get("RlistT", slot) & 0xf8;
                    hatched[0] += marker == 0x90;
                    hatched[1] += marker == 0xb0;
                    hatched[2] += marker == 0xa0 || marker == 0xc0;
                }
                require(hatched[0] + hatched[1] + hatched[2] == eggs,
                        "Red gate fixture did not isolate the hatched workers from older adults");
                return hatched;
            };
            if (!observedBreederRoll && hatch(64, 6, 2, 0, 4)[2] == 1) {
                observedBreederRoll = true;
                require(hatch(54, 6, 2, 0, 4) == std::array{1, 0, 0} &&
                            hatch(64, 6, 2, 0, 3) == std::array{1, 0, 0} &&
                            hatch(64, 6, 2, 0, 0) == std::array{1, 0, 0},
                        "The same breeder roll did not produce a worker at low reserve or stock");
                require(!hatch(64, 5, 3, 0, 4)[2] && !hatch(64, 6, 1, 0, 4)[2] &&
                            !hatch(64, 6, 2, 2, 4)[2],
                        "Red bypassed its workforce or projected breeder fraction gate");
                static_cast<void>(hatch(64, 6, 2, 0, 4, 6));
            }
            allowedExactQuarter |= hatch(64, 7, 2, 2, 4)[2] == 1;
        }
        require(observedBreederRoll && allowedExactQuarter,
                "Healthy red colony never accepted a breeder roll at the intended thresholds");
    }
}

void verifyCasteCohort() {
    SurfaceWorld world(2);
    Nest nest(world, Nest::Start{0, 0, false});
    DosSimSave save;
    save.set("MeMode", 2);
    save.set("SpidOn", 0);
    save.set("Cycle", 31);
    save.set("GameTime", 31);
    save.set("ModeAuto", 1);
    constexpr std::array sites{GridPoint{31, 7}, GridPoint{37, 7}};
    save.set("ListIndexB", static_cast<int>(sites.size()));
    for (std::size_t slot = 0; slot < sites.size(); ++slot) {
        const auto at = sites[slot];
        save.set("MapB", 0, static_cast<std::size_t>(at.x * Nest::height + at.y));
        save.set("BlistX", at.x, slot);
        save.set("BlistY", at.y, slot);
        save.set("BlistT", 7, slot);
        save.set("BlistM", 8, slot);
    }
    nest.readDos(save);
    ColonySimulation simulation(world, nest, {}, GameMode::Experimental);
    simulation.readDos(save);
    // Recomputing the quota after the first worker would assign the second egg to soldiers.
    simulation.setAllocation(true, {50, 50, 0});
    require(simulation.census(Side::Black).eggs == 2 && !simulation.census(Side::Black).adults(),
            "The cohort fixture did not start with two ready eggs and an even caste quota");
    simulation.step();
    const auto &after = simulation.census(Side::Black);
    require(after.hatched == 2 && after.workers == 2 && after.soldiers == 0,
            "Siblings on one turn used different pre-turn caste decisions");
}

void verifyBreederCensus(const std::vector<std::uint8_t> &sine,
                         const std::optional<RaidPolicy> &policy) {
    SurfaceWorld world(2);
    Nest nest(world, Nest::Start{0, 0, false});
    ColonySimulation simulation(world, nest, sine, GameMode::Quick, false, policy);
    DosSimSave save;
    save.set("MeMode", 2);
    save.set("SpidOn", 0);
    save.set("Cycle", 31);
    save.set("GameTime", 31);
    save.set("HealthB", 100);
    save.set("BpopT", 1);
    save.set("ModeAuto", 1);
    auto map = save.record("MapB");
    for (int x = 29; x <= 38; ++x)
        for (int y = 6; y <= 10; ++y)
            map[static_cast<std::size_t>(x * Nest::height + y)] = 0;
    map[38 * Nest::height + 8] = 0x13;
    struct Life {
        GridPoint at;
        int type, mode;
    };
    // Black caste allocation is decided once for each hatching turn. The second
    // egg needs an additional maturity cycle to see the first male in the roster.
    constexpr std::array roster{
        Life{{34, 8}, 0x62, 9}, Life{{33, 8}, 0x6a, 9},
        Life{{31, 7}, 7, 8}, Life{{37, 7}, 6, 8},
    };
    save.set("ListIndexB", static_cast<int>(roster.size()));
    for (std::size_t slot = 0; slot < roster.size(); ++slot) {
        const auto &life = roster[slot];
        save.set("BlistX", life.at.x, slot);
        save.set("BlistY", life.at.y, slot);
        save.set("BlistT", life.type, slot);
        save.set("BlistM", life.mode, slot);
    }
    nest.readDos(save);
    simulation.readDos(save);
    simulation.setAllocation(true, {0, 0, 100});

    const auto &census = simulation.census(Side::Black);
    require(census.queenAlive && census.food == 4 && census.eggs == 2 && !census.breeders,
            "The loaded breeder census fixture did not restore its stock and brood");
    simulation.step();
    require(census.hatched == 1 && census.maleBreeders == 1 && !census.newQueens,
            "The first breeder hatch did not add one male to the census");
    for (int turn = 0; turn < 32; ++turn)
        simulation.step();

    std::array<int, 2> markers{};
    for (int y = 1; y < Nest::height; ++y) {
        for (int x = 0; x < Nest::width; ++x) {
            const auto caste = nest.life(x, y, Side::Black) & 0xf0;
            markers[0] += caste == 0x20;
            markers[1] += caste == 0x40;
        }
    }
    require(census.hatched == 2 && census.maleBreeders == 1 && census.newQueens == 1 &&
                census.breeders == 2 && markers == std::array{census.maleBreeders, census.newQueens},
            "Breeder-only allocation failed to hatch and count both sexes");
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
    for (const auto seed : std::array<std::uint16_t, 8>{1, 2, 13, 32, 57, bootstrapSeed, 0x3751, 13518}) {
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
    verifyFreshRedBrood(resources);
    verifyRedWorkforce(resources);
    verifyRedBreederFloor(resources);
    verifyCasteCohort();
    verifyBreederCensus(*sine, policy);
    verifyRenderedBrood(resources);
    verifySurfacePlayer(resources);
}

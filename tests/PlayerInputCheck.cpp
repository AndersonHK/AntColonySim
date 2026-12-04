#include "DosSimPoint.h"
#include "GameDesktop.h"
#include "QuickGame.h"
#include "Resources.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <memory>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
using namespace antcolonysim;
using namespace std::chrono_literals;
using Side = Nest::Colony;

void require(bool condition, const char *message) {
    if (!condition)
        throw std::runtime_error(message);
}

std::unique_ptr<QuickGame> loadPlayerTestGame(const Resources &resources, std::uint16_t seed) {
    // Isolate player input from live encounters while preserving generated terrain and shafts.
    auto save = QuickGame(resources, seed).toDos();
    for (const auto record : {"ListIndexA", "ListIndexB", "ListIndexR", "SpidOn", "LionIndex"})
        save.set(record, 0);
    return QuickGame::fromDos(resources, save);
}

struct PlayerSession {
    std::unique_ptr<QuickGame> session;
    QuickGame &game;
    GameDesktop desktop;
    std::uint64_t successfulSteps{};

    PlayerSession(const Resources &resources, std::uint16_t seed)
        : session(loadPlayerTestGame(resources, seed)), game(*session), desktop(resources, 30) {
        desktop.begin(game);
    }

    void click(GridPoint at, bool underground, Side side, bool alternate = false) {
        game.showPlane(underground, side);
        game.centerAt(at.x, at.y);
        const auto [left, top, right, bottom] = desktop.viewBounds();
        const auto [worldLeft, worldTop] = game.viewOrigin();
        const int x = left + (at.x - worldLeft) * 16 + 8;
        const int y = top + (at.y - worldTop) * 16 + 8;
        require(x >= left && x < right && y >= top && y < bottom,
                "Player input fixture targeted a tile outside the viewport");
        const auto previous = game.actionCount();
        desktop.down(game, x, y, alternate);
        desktop.up(game, x, y);
        require(game.actionCount() == previous + 1,
                "Desktop click did not map to the requested tile and plane");
    }

    Nest::StepResult update() {
        const auto before = game.yellow();
        const auto event = game.update(125ms);
        const auto after = game.yellow();
        successfulSteps += before.x != after.x || before.y != after.y;
        return event;
    }

    template <typename Goal> bool advance(unsigned limit, const Goal &arrived) {
        for (unsigned t = 0; t < limit && !arrived(); ++t)
            if (update() == Nest::StepResult::Rejected)
                return false;
        return arrived();
    }

    bool reaches(GridPoint at, bool underground, Side side) {
        return advance(150, [&] {
            const auto player = game.yellow();
            return GridPoint{player.x, player.y} == at && player.underground == underground &&
                   (!underground || player.colony == side);
        });
    }

    void exit(Side side, int column) {
        click({column, 0}, true, side);
        require(advance(180, [&] { return !game.yellow().underground; }) && !game.underground(),
                "Desktop exit click did not emerge and follow the ant");
    }

    void enter(GridPoint hole, Side side, int column) {
        click(hole, false, side);
        const GridPoint landing{column, 1};
        const auto mouthOccupied = [&] {
            if (game.yellow().underground)
                return false;
            const auto marker = game.lifeAt(hole.x, hole.y);
            return marker != 0 && marker != 0xff;
        };
        bool landed = reaches(landing, true, side);
        // Live surface traffic can interrupt the order while the player is still en route.
        for (unsigned retry = 0; retry < 3 && !landed && mouthOccupied(); ++retry) {
            require(advance(32, [&] { return !mouthOccupied(); }),
                    "The entrance never cleared after another actor blocked the order");
            click(hole, false, side);
            landed = reaches(landing, true, side);
        }
        if (!landed || !game.underground() || game.viewedColony() != side) {
            const auto ant = game.yellow();
            throw std::runtime_error("Desktop entrance click via (" + std::to_string(hole.x) + "," +
                                     std::to_string(hole.y) + ") ended at (" + std::to_string(ant.x) +
                                     "," + std::to_string(ant.y) + ") " +
                                     (ant.underground ? "in the nest" : "on the surface"));
        }
    }

    void waitForFoodHandling(unsigned limit) {
        for (unsigned t = 0; t < limit; ++t) {
            const auto step = update();
            if (step == Nest::StepResult::FoodHandled)
                return;
            require(step != Nest::StepResult::Rejected, "The player food order was rejected");
        }
        throw std::runtime_error("The player food order did not complete");
    }
};

GridPoint pairedSurfaceHole(const QuickGame &game, int column, Side side) {
    const auto mouth = game.surfaceEntrance(side, column);
    require(mouth && game.groundAt(mouth->x, mouth->y) == 0x50,
            "The paired entrance is missing from the surface");
    return *mouth;
}

int foodUnits(int tile, int first) {
    return tile >= first && tile <= first + 3 ? tile - first + 1 : 0;
}

int visibleNestStock(const QuickGame &game) {
    int sum = 0;
    for (int y = 1; y < Nest::height; ++y)
        for (int x = 0; x < Nest::width; ++x)
            sum += foodUnits(game.groundAt(x, y), 0x10);
    return sum;
}

void checkHungrySurfaceFood(const Resources &resources) {
    PlayerSession player(resources, 13);
    auto &game = player.game;
    const int column = game.lastEntranceColumn(Side::Black);
    player.exit(Side::Black, column);
    const auto hole = pairedSurfaceHole(game, column, Side::Black);

    // Ordinary walking depletes the ant's reserve without test-only health setters.
    constexpr std::array route{GridPoint{8, 50}, GridPoint{38, 50}, GridPoint{38, 15},
                               GridPoint{8, 15}, GridPoint{8, 50}, GridPoint{38, 50}, GridPoint{38, 15}, GridPoint{8, 15}, GridPoint{8, 50}, GridPoint{38, 50}};
    for (const auto at : route) {
        player.click(at, false, Side::Black);
        require(player.reaches(at, false, Side::Black), "Could not walk the seeded surface route");
    }
    require(game.yellowHealth() < Nourishment::hungerThreshold * Nourishment::unitsPerPoint &&
                !game.yellow().carryingFood,
            "The surface route did not leave the ant hungry and empty-handed");
    const auto spent = Nourishment::basalCostPerTurn * game.turns() + Nourishment::movementCostPerStep * player.successfulSteps;
    require(spent < Nourishment::maximumReserve, "The recorded walk should leave a positive reserve");
    const unsigned expectedReserve = Nourishment::maximumReserve - static_cast<unsigned>(spent);
    const auto expectedDOS = encodeDOSHealth(expectedReserve);
    const auto worn = game.toDos();
    require(game.yellowHealth() == expectedReserve && worn.get("MeHealth") == expectedDOS &&
                QuickGame::fromDos(resources, worn)->yellowHealth() == decodeDOSHealth(expectedDOS),
            "The player route did not apply both movement and turn costs through the DOS health boundary");

    const auto forager = game.yellow();
    GridPoint pile{-1, -1};
    int nearestPile = SurfaceWorld::width + SurfaceWorld::height;
    for (int x = 0; x < SurfaceWorld::width; ++x) {
        for (int y = 0; y < SurfaceWorld::height; ++y) {
            const int distance = std::abs(x - forager.x) + std::abs(y - forager.y);
            if (distance < nearestPile && !game.lifeAt(x, y) &&
                foodUnits(game.groundAt(x, y), 0x48) >= 2) {
                pile = {x, y};
                nearestPile = distance;
            }
        }
    }
    require(pile.x >= 0, "The surface fixture did not have an accessible two-piece pile");
    const int pieces = foodUnits(game.groundAt(pile.x, pile.y), 0x48);
    player.click(pile, false, Side::Black, true);
    player.waitForFoodHandling(160);
    require(game.yellowHealth() == Nourishment::maximumReserve && !game.yellow().carryingFood &&
                foodUnits(game.groundAt(pile.x, pile.y), 0x48) == pieces - 1,
            "The hungry ant did not consume exactly one piece from the surface pile");
    const auto mealTurn = game.turns();
    player.click(pile, false, Side::Black, true);
    player.waitForFoodHandling(1);
    require(game.turns() == mealTurn + 1 && game.yellow().carryingFood &&
                foodUnits(game.groundAt(pile.x, pile.y), 0x48) == pieces - 2,
            "Eating the first piece prevented immediate pickup of the second");

    player.enter(hole, Side::Black, column);
    require(game.yellow().carryingFood, "The paired entrance lost the carried surface food");
    const auto before = game.simulation().census(Side::Black);
    player.click({column, 1}, true, Side::Black, true);
    player.waitForFoodHandling(1);
    const auto &after = game.simulation().census(Side::Black);
    const auto extraByWorkers = static_cast<int>(after.delivered - before.delivered) -
                                static_cast<int>(after.eaten - before.eaten) +
                                static_cast<int>(after.queenMeals - before.queenMeals) -
                                static_cast<int>(after.queenRationsFetched - before.queenRationsFetched);
    require(!game.yellow().carryingFood && after.food == before.food + 1 + extraByWorkers &&
                after.food == visibleNestStock(game),
            "The deposit turn did not synchronously report the physical nest stock");
}

void checkNestMealAccounting(const Resources &resources, Side side) {
    QuickGame original(resources, 1);
    auto save = original.toDos();
    for (const auto list : {"ListIndexA", "ListIndexB", "ListIndexR"})
        save.set(list, 0);
    const auto start = original.yellow();
    const bool isRed = side == Side::Red;
    save.set("MePlane", isRed ? 3 : 2);
    save.set("MeHealth", 20);
    save.record(isRed ? "MapR" : "MapB")[static_cast<std::size_t>(start.x * Nest::height + start.y)] = 0x11;
    auto game = QuickGame::fromDos(resources, save);
    const auto before = game->simulation().census(side);
    const auto other = isRed ? Side::Black : Side::Red;
    const auto otherMeals = game->simulation().census(other).eaten;
    const auto act = [&] {
        require(game->commandWorld(start.x, start.y, true, true, side) &&
                    game->update(125ms) == Nest::StepResult::FoodHandled,
                "Player failed to handle the prepared nest ration");
    };
    act();
    const auto afterMeal = game->simulation().census(side);
    require(game->yellowHealth() == Nourishment::maximumReserve && !game->yellow().carryingFood &&
                afterMeal.food == before.food - 1 && afterMeal.eaten == before.eaten + 1 &&
                game->simulation().census(other).eaten == otherMeals,
            "A yellow ant's physical meal did not credit only the nest that supplied it");
    act();
    const auto afterPickup = game->simulation().census(side);
    require(game->yellow().carryingFood && afterPickup.food == afterMeal.food - 1 &&
                afterPickup.eaten == afterMeal.eaten,
            "Taking a ration into the mandibles was counted as another meal");
}

void checkTerrainAndPlanes(const Resources &resources) {
    PlayerSession player(resources, 1);
    auto &game = player.game;
    const auto start = game.yellow();
    const GridPoint packed{start.x, 17};
    GridPoint edge{-1, -1};
    for (const auto facing : clockwiseDirections) {
        const auto neighbor = gridNeighbor(GridPoint{start.x, start.y}, facing);
        const auto tile = game.groundAt(neighbor.x, neighbor.y);
        if (tile >= 0x20 && tile < 0x2e) {
            edge = neighbor;
            break;
        }
    }
    require(edge.x >= 0 && game.groundAt(packed.x, packed.y) == 0x2e,
            "The fixture did not expose both an edged dirt tile and packed dirt");
    for (const auto at : {edge, packed}) {
        player.click(at, true, Side::Black);
        require(player.reaches(at, true, Side::Black) && game.groundAt(at.x, at.y) < 0x20,
                "A plain desktop click did not excavate and reach the dirt target");
    }
    game.showPlane(false, Side::Black);
    const int originalColumn = game.lastEntranceColumn(Side::Black);
    int column = 0;
    for (int candidate = 8; candidate < SurfaceWorld::width / 4; ++candidate) {
        if (std::abs(candidate - originalColumn) <= 2)
            continue;
        bool clear = true;
        for (int x = candidate - 1; x <= candidate + 1; ++x)
            for (int y = candidate - 1; y <= candidate + 1; ++y)
                clear &= game.groundAt(x, y) < 0x10 && !game.lifeAt(x, y);
        if (clear) {
            column = candidate;
            break;
        }
    }
    require(column != 0, "The extra mouth fixture lacked a clear mapped site");
    game.showPlane(true, Side::Black);
    const GridPoint grass{column, 0};
    const auto grassTile = game.groundAt(grass.x, grass.y);
    require(grassTile >= 0x1c && grassTile <= 0x1f, "The extra mouth fixture lacked grass");
    player.click(grass, true, Side::Black);
    require(player.advance(180, [&] { return game.groundAt(grass.x, grass.y) == 0x18; }) &&
                game.yellow().underground,
            "A plain desktop click did not dig the grass into a linked mouth");
    player.exit(Side::Black, grass.x);
    const auto addedBlack = pairedSurfaceHole(game, grass.x, Side::Black);
    const int redColumn = game.lastEntranceColumn(Side::Red);
    const auto red = pairedSurfaceHole(game, redColumn, Side::Red);
    require(addedBlack.x == grass.x &&
                std::abs(game.yellow().x - addedBlack.x) <= 1 &&
                std::abs(game.yellow().y - addedBlack.y) <= 1,
            "The new nest mouth did not exit beside its first clear surface candidate");
    player.enter(red, Side::Red, redColumn);
    player.exit(Side::Red, redColumn);
    player.enter(addedBlack, Side::Black, grass.x);
}

bool worker(int marker) {
    return (marker & 0x70) == 0x10;
}

constexpr GridPoint distantFood{91, 32};
constexpr GridPoint surfaceStart{24, 32};

DosSimSave distantFixture(const Resources &resources, bool below, bool tracking) {
    auto save = QuickGame(resources, 14161).toDos();
    save.set("MeMode", 0);
    save.set("MeType", 0x10);
    save.set("MeHealth", 100);
    save.set("MePlane", below ? 2 : 1);
    save.set("MeLocX", below ? 32 : surfaceStart.x);
    save.set("MeLocY", below ? 1 : surfaceStart.y);
    save.set("MeMoveMe", 0);
    save.set("MapPlane", 1);
    save.set("MapMode", 1);
    save.set("OptionStates", tracking, 0);
    save.set("SpidOn", 0);
    save.set("RainOn", 0);
    save.set("WaterTable", 64);
    save.set("ListIndexA", 0);
    save.set("ListIndexB", 0);
    save.set("ListIndexR", 0);
    auto surface = save.record("MapA");
    std::ranges::fill(surface, std::uint8_t{0});
    surface[distantFood.x * SurfaceWorld::height + distantFood.y] = 0x48;
    surface[35 * SurfaceWorld::height + 32] = 0x50;
    auto nest = save.record("MapB");
    std::ranges::fill(nest, std::uint8_t{0x2e});
    nest[32 * Nest::height] = 0x18;
    nest[32 * Nest::height + 1] = 0;
    std::ranges::fill(save.record("HoleMapB"), std::uint8_t{0});
    std::ranges::fill(save.record("HoleMapR"), std::uint8_t{0});
    save.set("HoleMapB", 35, 32);
    writeDosPoint(save, "LastNewHoleB", {35, 32});
    writeDosPoint(save, "LastNewExitB", {32, 0});
    writeDosPoint(save, "AMapPnt", distantFood);
    return save;
}

GridPoint localPoint(const GameDesktop &desktop, const QuickGame &game, GridPoint target) {
    const auto bounds = desktop.viewBounds();
    const auto origin = game.viewOrigin();
    const GridPoint p{bounds[0] + (target.x - origin[0]) * 16 + 8,
                      bounds[1] + (target.y - origin[1]) * 16 + 8};
    require(p.x >= bounds[0] && p.x < bounds[2] && p.y >= bounds[1] && p.y < bounds[3],
            "The distant click fixture could not see its target");
    return p;
}

void clickGesture(GameDesktop &desktop, QuickGame &game, GridPoint point, DesktopClick click) {
    const auto actions = game.actionCount();
    desktop.down(game, point.x, point.y, click);
    desktop.up(game, point.x, point.y);
    desktop.cancelPointer(); // Win32 releases capture on each physical button up.
    require(game.actionCount() == actions + 1, "A local click issued the wrong number of orders");
}

void checkEggPressNativeSave(const Resources &resources, const DosSimSave &fixture,
                             GridPoint start, GridPoint adjacent) {
    using Clock = std::chrono::steady_clock;
    const auto firstPress = Clock::time_point{} + 2s;
    const auto loadedAt = Clock::time_point{} + 7s;
    const auto position = [](const QuickGame &game) { return GridPoint{game.yellow().x, game.yellow().y}; };
    const auto tick = [](GameDesktop &desktop, QuickGame &game, Clock::time_point now) {
        desktop.advancePresentation(game, 125ms, now);
        return game.update(125ms);
    };

    GameDesktop desktop(resources, 30), restoredDesktop(resources, 30);
    auto game = QuickGame::fromDos(resources, fixture);
    desktop.begin(*game);
    game->showPlane(true, Side::Black);
    const auto pointer = localPoint(desktop, *game, adjacent);
    desktop.down(*game, pointer.x, pointer.y, DesktopClick::Primary, false, firstPress);
    desktop.up(*game, pointer.x, pointer.y);
    tick(desktop, *game, firstPress + 125ms);
    require(position(*game) == start, "An egg carry moved during the first click hold");

    const auto options = desktop.nativeOptions(firstPress + 125ms);
    const auto checkpoint = game->toNative(options);
    const auto restore = [&](std::span<const std::uint8_t> bytes) {
        std::vector<std::uint8_t> restoredOptions;
        auto restored = QuickGame::fromNative(resources, bytes, 1, &restoredOptions);
        restoredDesktop.begin(*restored, true);
        restoredDesktop.applyNativeOptions(*restored, restoredOptions, loadedAt);
        return restored;
    };
    auto restored = restore(checkpoint);
    require(restored->toNative(restoredDesktop.nativeOptions(loadedAt)) == checkpoint,
            "Reloading an egg-drop press changed its checkpoint or remaining wait");
    tick(desktop, *game, firstPress + 499ms);
    tick(restoredDesktop, *restored, loadedAt + 374ms);
    require(position(*game) == start && position(*restored) == start &&
                desktop.nativeOptions(firstPress + 499ms) == restoredDesktop.nativeOptions(loadedAt + 374ms),
            "The restored egg carrier left before the original click window expired");
    tick(desktop, *game, firstPress + 500ms);
    tick(restoredDesktop, *restored, loadedAt + 375ms);
    require(position(*game) == adjacent && position(*restored) == adjacent &&
                game->controlledType() == 0x08 && restored->controlledType() == 0x08 &&
                game->toNative(desktop.nativeOptions(firstPress + 500ms)) ==
                    restored->toNative(restoredDesktop.nativeOptions(loadedAt + 375ms)),
            "The restored single-click move failed to finish unchanged when the hold expired");

    // Replacing a session that still has a pending press must preserve the loaded hold and target.
    restored = restore(checkpoint);
    restored = restore(checkpoint);
    const auto secondPointer = localPoint(restoredDesktop, *restored, {adjacent.x, adjacent.y + 1});
    restoredDesktop.down(*restored, secondPointer.x, secondPointer.y, DesktopClick::DoublePrimary, false,
                         loadedAt + 125ms);
    restoredDesktop.up(*restored, secondPointer.x, secondPointer.y);
    require(tick(restoredDesktop, *restored, loadedAt + 125ms) == Nest::StepResult::Turned &&
                tick(restoredDesktop, *restored, loadedAt + 250ms) == Nest::StepResult::BroodHandled &&
                position(*restored) == start && restored->broodAt(adjacent.x, adjacent.y) == 3,
            "The second press after loading failed to drop on the original world target");

    const auto held = QuickGame::fromNative(resources, checkpoint);
    for (const auto version : std::array<std::uint8_t, 2>{1, 2}) {
        auto oldOptions = options;
        oldOptions[0] = version;
        oldOptions.resize(version == 1 ? 11 : 13);
        restored = restore(held->toNative(oldOptions));
        tick(restoredDesktop, *restored, loadedAt + 125ms);
        require(position(*restored) == adjacent && restored->controlledType() == 0x08,
                "A legacy desktop payload left the egg carrier stuck in an unresolvable hold");
    }
    auto invalidOptions = options;
    invalidOptions[16] = Nest::width;
    bool rejected = false;
    try {
        GameDesktop::validateNativeOptions(invalidOptions);
    } catch (const std::runtime_error &) {
        rejected = true;
    }
    require(rejected, "An out-of-bounds native egg-drop target passed desktop payload validation");
}

void checkPlayerEggDrops(const Resources &resources) {
    {
        auto entry = distantFixture(resources, false, false);
        entry.set("MeType", 0x18);
        entry.set("MeLocX", 34);
        entry.set("MeLocY", 32);
        SurfaceWorld surface(42);
        Nest nest(surface);
        surface.readDos(entry);
        nest.readDos(entry);
        nest.restoreDosPlayerMarker();
        surface.setAnt(35, 32, 0x10);
        nest.setAnt(32, 1, Side::Black, 0x10);
        require(nest.command(35, 32, true) && nest.step() == Nest::StepResult::Idle &&
                    nest.hasOrder() && nest.yellow().carryingFood,
                "A busy nest landing canceled the carrier's entry order or consumed its food");
        nest.setAnt(32, 1, Side::Black, 0);
        require(nest.step() == Nest::StepResult::Moved && nest.yellow().underground &&
                    nest.yellow().carryingFood && surface.life(35, 32) == 0x10,
                "Carrier failed to enter once the landing cleared");
    }
    // The first press of a double-click can enter the nest before the second arrives.
    for (const auto gesture : {DesktopClick::Primary, DesktopClick::Secondary}) {
        auto entry = distantFixture(resources, false, false);
        entry.set("MeType", 0x18);
        entry.set("MeLocX", 34);
        entry.set("MeLocY", 32);
        auto loaded = QuickGame::fromDos(resources, entry);
        GameDesktop desk(resources, 30);
        desk.begin(*loaded);
        loaded->centerAt(35, 32);
        const auto point = localPoint(desk, *loaded, {35, 32});
        clickGesture(desk, *loaded, point, gesture);
        loaded->update(125ms);
        require(loaded->yellow().underground && loaded->yellow().carryingFood,
                "Clicking a mouth with food failed to enter with the pellet");
        if (gesture == DesktopClick::Primary) {
            desk.down(*loaded, point.x, point.y, DesktopClick::DoublePrimary);
            desk.up(*loaded, point.x, point.y);
            loaded->update(125ms);
            require(loaded->yellow().underground && loaded->yellow().carryingFood,
                    "Second press sent the food carrier back outside");
        }
    }
    constexpr GridPoint start{32, 10}, adjacent{33, 10}, food{33, 11}, distant{37, 10};
    constexpr GridPoint edgeStart{1, 2}, edge{0, 1};
    auto save = distantFixture(resources, true, false);
    save.set("MeType", 0x08);
    save.set("MeEgg", 3);
    save.set("MeDir", static_cast<int>(GridDirection::North));
    save.set("MeLocX", start.x);
    save.set("MeLocY", start.y);
    auto floor = save.record("MapB");
    for (int x = 30; x <= 39; ++x)
        for (int y = 8; y <= 12; ++y)
            floor[x * Nest::height + y] = 0;
    floor[food.x * Nest::height + food.y] = 0x11;
    floor[edgeStart.x * Nest::height + edgeStart.y] = 0;
    floor[edge.y] = 0;
    floor[Nest::height + edge.y] = 0;

    checkEggPressNativeSave(resources, save, start, adjacent);

    GameDesktop desktop(resources, 30);
    const auto open = [&](const DosSimSave &fixture) {
        auto game = QuickGame::fromDos(resources, fixture);
        desktop.begin(*game);
        game->showPlane(true, Side::Black);
        return game;
    };
    auto game = open(save);
    const auto at = [&] { return GridPoint{game->yellow().x, game->yellow().y}; };
    const auto click = [&](GridPoint target, DesktopClick gesture) {
        clickGesture(desktop, *game, localPoint(desktop, *game, target), gesture);
    };
    const auto checkTurn = [&](GridPoint target, GridPoint stance, GridDirection facing) {
        const auto turn = game->turns();
        require(game->update(125ms) == Nest::StepResult::Turned && game->turns() == turn + 1 &&
                    at() == stance && game->yellow().direction == static_cast<int>(facing) &&
                    game->controlledType() == 0x08 && !game->broodAt(target.x, target.y),
                "Turning for an egg drop moved the ant or put down the egg on the turn tick");
    };
    const auto checkDrop = [&](GridPoint target, GridPoint stance, int terrain, GridDirection facing) {
        require(game->update(125ms) == Nest::StepResult::BroodHandled && at() == stance &&
                    game->yellow().direction == static_cast<int>(facing) &&
                    game->controlledType() == 0x10 && game->broodAt(target.x, target.y) == 3 &&
                    game->groundAt(target.x, target.y) == terrain,
                "An egg drop moved the ant or changed the egg's exact tile, stage, or floor");
    };

    click(adjacent, DesktopClick::Secondary);
    checkTurn(adjacent, start, GridDirection::East);
    checkDrop(adjacent, start, 0, GridDirection::East);

    game = open(save);
    click(food, DesktopClick::Primary);
    const auto duringGesture = std::chrono::steady_clock::now();
    desktop.advancePresentation(*game, 125ms, duringGesture + 125ms);
    game->update(125ms);
    require(at() == start && game->controlledType() == 0x08,
            "A tick between double-click presses walked onto diagonal food or lost the carried egg");
    click(food, DesktopClick::DoublePrimary);
    checkTurn(food, start, GridDirection::SouthEast);
    game = open(game->toDos());
    checkDrop(food, start, 0x11, GridDirection::SouthEast);

    game = open(save);
    click(distant, DesktopClick::Primary);
    const auto firstPress = std::chrono::steady_clock::now();
    desktop.advancePresentation(*game, 250ms, firstPress + 250ms);
    game->update(8 * 125ms);
    const GridPoint stance{distant.x - 1, distant.y};
    require(at() == stance && game->controlledType() == 0x08,
            "A distant first press failed to approach or walked onto the eventual drop tile");
    click(distant, DesktopClick::DoublePrimary);
    checkDrop(distant, stance, 0, GridDirection::East);

    auto exitSave = save;
    exitSave.set("MeLocY", 1);
    game = open(exitSave);
    constexpr GridPoint surfaceTarget{40, 32}, surfaceStance{39, 32};
    game->showPlane(false, Side::Black);
    game->centerAt(surfaceTarget.x, surfaceTarget.y);
    click(surfaceTarget, DesktopClick::Primary);
    game->update(8 * 125ms);
    require(!game->yellow().underground && at() == surfaceStance && game->controlledType() == 0x08,
            "An approach through the entrance lost its hold one step from the surface drop tile");
    click(surfaceTarget, DesktopClick::DoublePrimary);
    checkDrop(surfaceTarget, surfaceStance, 0, GridDirection::East);

    game = open(save);
    click(adjacent, DesktopClick::Primary);
    desktop.advancePresentation(*game, 501ms, std::chrono::steady_clock::now() + 501ms);
    game->update(125ms);
    require(at() == adjacent && game->controlledType() == 0x08 && !game->broodAt(adjacent.x, adjacent.y),
            "A single click failed to walk through the drop window with the egg still held");
    click(adjacent, DesktopClick::Secondary);
    checkDrop(adjacent, adjacent, 0, GridDirection::East);

    auto edgeSave = save;
    edgeSave.set("MeLocX", edgeStart.x);
    edgeSave.set("MeLocY", edgeStart.y);
    game = open(edgeSave);
    click(edge, DesktopClick::Secondary);
    checkTurn(edge, edgeStart, GridDirection::NorthWest);
    checkDrop(edge, edgeStart, 0, GridDirection::NorthWest);

    SurfaceWorld surface(14161);
    Nest nest(surface, Nest::Start{0, 0, false});
    ColonySimulation simulation(surface, nest, {}, GameMode::Experimental);
    surface.readDos(save);
    nest.readDos(save);
    simulation.readDos(save);
    nest.restoreDosPlayerMarker();
    require(nest.command(distant.x, distant.y, true) &&
                simulation.stepPlayer() == Nest::StepResult::Moved &&
                simulation.addAnt(distant, true, Side::Black, Side::Black),
            "The drop fixture could not occupy the destination after the approach began");
    for (int step = 0; step < 3; ++step)
        require(simulation.stepPlayer() == Nest::StepResult::Moved,
                "The ant did not reach the occupied drop tile's neighboring floor");
    require(simulation.stepPlayer() == Nest::StepResult::Rejected && nest.controlledType() == 0x08 &&
                !simulation.groundBroodAt(Side::Black, distant) &&
                GridPoint{nest.yellow().x, nest.yellow().y} == stance,
            "The ant lost its egg or left its stance when another ant occupied the exact drop tile");
}

void checkPlayerFoodDrops(const Resources &resources) {
    constexpr GridPoint start{32, 10}, target{33, 10}, fallback{33, 11};
    const auto fixture = [&](bool below, GridDirection facing) {
        auto save = distantFixture(resources, below, false);
        save.set("MeType", 0x18);
        save.set("MeDir", static_cast<int>(facing));
        save.set("MeLocX", start.x);
        save.set("MeLocY", start.y);
        auto floor = save.record(below ? "MapB" : "MapA");
        for (const auto at : {start, target, fallback})
            floor[at.x * Nest::height + at.y] = 0;
        return save;
    };

    GameDesktop desktop(resources, 30);
    const auto open = [&](const DosSimSave &save) {
        auto game = QuickGame::fromDos(resources, save);
        desktop.begin(*game);
        game->showPlane(game->yellow().underground, Side::Black);
        return game;
    };
    auto game = open(fixture(true, GridDirection::North));
    const auto click = [&](GridPoint at) {
        clickGesture(desktop, *game, localPoint(desktop, *game, at), DesktopClick::Secondary);
    };
    const auto checkStep = [&](Nest::StepResult expected, GridDirection facing, bool holding) {
        const auto turn = game->turns();
        const auto step = game->update(125ms);
        const auto ant = game->yellow();
        require(step == expected && game->turns() == turn + 1 && GridPoint{ant.x, ant.y} == start &&
                    ant.direction == static_cast<int>(facing) && ant.carryingFood == holding,
                "The food drop changed the ant's stance, timing, or cargo unexpectedly");
    };

    click(target);
    checkStep(Nest::StepResult::Turned, GridDirection::East, true);
    require(game->groundAt(target.x, target.y) == 0, "Food landed during the turn tick");
    game = open(game->toDos());
    checkStep(Nest::StepResult::FoodHandled, GridDirection::East, false);
    require(game->groundAt(target.x, target.y) == 0x10, "The restored order lost its food destination");

    game = open(fixture(true, GridDirection::North));
    click(start);
    checkStep(Nest::StepResult::FoodHandled, GridDirection::North, false);
    require(game->groundAt(start.x, start.y) == 0x10, "Food failed to land on the ant's own tile");

    game = open(fixture(false, GridDirection::East));
    click(target);
    checkStep(Nest::StepResult::FoodHandled, GridDirection::East, false);
    require(game->groundAt(target.x, target.y) == 0x48, "An aligned surface drop missed its tile");

    auto fullPile = fixture(true, GridDirection::East);
    fullPile.record("MapB")[target.x * Nest::height + target.y] = 0x13;
    game = open(fullPile);
    click(target);
    checkStep(Nest::StepResult::Turned, GridDirection::SouthEast, true);
    checkStep(Nest::StepResult::FoodHandled, GridDirection::SouthEast, false);
    require(game->groundAt(target.x, target.y) == 0x13 && game->groundAt(fallback.x, fallback.y) == 0x10,
            "The ant failed to face the actual food drop tile beside a full pile");
}

void checkDigCadence(const Resources &resources) {
    auto save = distantFixture(resources, true, false);
    save.set("MapPlane", 2);
    save.set("MapMode", 2);
    auto game = QuickGame::fromDos(resources, save);
    GameDesktop desktop(resources, 30);
    desktop.begin(*game);
    constexpr GridPoint start{32, 1}, dirt{32, 2}, grass{33, 0};
    game->centerAt(start.x, start.y);
    const auto at = [&] { return GridPoint{game->yellow().x, game->yellow().y}; };
    const auto click = [&](GridPoint target) {
        clickGesture(desktop, *game, localPoint(desktop, *game, target), DesktopClick::Primary);
    };
    click(dirt);
    require(game->update(125ms) == Nest::StepResult::Digging && at() == start &&
                game->groundAt(dirt.x, dirt.y) >= 0x20,
            "The first player strike opened the tile or moved the ant");
    click(dirt);
    require(game->update(125ms) == Nest::StepResult::Dug && at() == start &&
                game->groundAt(dirt.x, dirt.y) < 0x20,
            "The second player strike did not open the tile in place after a fresh click");
    game->update(125ms);
    require(at() == dirt,
            "The player did not enter the open tile on the third action");

    constexpr GridPoint landing{grass.x, 1};
    auto terrain = save.record("MapB");
    terrain[dirt.x * Nest::height + dirt.y] = 0;
    terrain[grass.x * Nest::height + grass.y] = 0x1c;
    save.set("MeLocY", dirt.y);
    game = QuickGame::fromDos(resources, save);
    desktop.begin(*game);
    game->centerAt(dirt.x, dirt.y);
    click(grass);
    require(game->update(125ms) == Nest::StepResult::Digging && at() == dirt &&
                game->groundAt(grass.x, grass.y) == 0x1c,
            "A strike at the landing changed the targeted grass roof");
    require(game->update(125ms) == Nest::StepResult::Dug && at() == dirt &&
                game->groundAt(landing.x, landing.y) < 0x20 &&
                game->groundAt(grass.x, grass.y) == 0x1c,
            "Digging the landing opened a grass roof ordered separately");
    game->update(125ms);
    require(at() == landing, "The player did not move into the excavated landing");
    require(game->update(125ms) == Nest::StepResult::Digging && at() == landing &&
                game->groundAt(grass.x, grass.y) == 0x1c,
            "The first grass strike opened the entrance or moved the player");
    require(game->update(125ms) == Nest::StepResult::Dug && at() == landing &&
                game->groundAt(grass.x, grass.y) == 0x18 && game->yellow().underground,
            "The second grass strike did not create an entrance in place");
    click(grass);
    game->update(125ms);
    require(!game->yellow().underground,
            "The player could not cross the mouth after digging through the grass");
}

void checkTransientOccupant(const Resources &resources) {
    constexpr GridPoint from{33, 9}, occupied{32, 10}, target{27, 14};
    auto save = distantFixture(resources, true, false);
    save.set("MeLocX", from.x);
    save.set("MeLocY", from.y);
    auto tiles = save.record("MapB");
    for (int y = 6; y <= 16; ++y)
        for (int x = 27; x <= 37; ++x)
            if (std::max(std::abs(x - occupied.x), std::abs(y - occupied.y)) > 1)
                tiles[x * Nest::height + y] = 0;
    for (const auto at : {from, occupied, GridPoint{31, 11}, GridPoint{32, 9}, GridPoint{31, 10}})
        tiles[at.x * Nest::height + at.y] = 0;
    // Restore an ordinary worker tending the nest instead of waiting for an unrelated birth.
    save.set("ListIndexB", 1);
    save.set("BlistX", occupied.x);
    save.set("BlistY", occupied.y);
    save.set("BlistT", 0x10);
    save.set("BlistM", 1);
    save.set("BlistS", 0);

    auto game = QuickGame::fromDos(resources, save);
    GameDesktop desktop(resources, 30);
    desktop.begin(*game);
    game->showPlane(true, Side::Black);
    game->centerAt(from.x, from.y);
    const auto ant = game->yellow();
    require(ant.underground && ant.colony == Side::Black && GridPoint{ant.x, ant.y} == from &&
                worker(game->lifeAt(occupied.x, occupied.y)) &&
                game->groundAt(occupied.x, occupied.y) < 8 && !game->lifeAt(target.x, target.y),
            "The fixture did not restore its worker on the direct diagonal");
    clickGesture(desktop, *game, localPoint(desktop, *game, target), DesktopClick::Primary);
    game->update(125ms);
    const auto next = game->yellow();
    const GridPoint stepped{next.x, next.y};
    require(next.underground && stepped != occupied && stepped != from &&
                worker(game->lifeAt(occupied.x, occupied.y)),
            "A worker still occupied the direct step, but the ant did not start a detour");
    bool reached = false, vacated = false;
    for (int tick = 0; tick < 32 && !(reached && vacated); ++tick) {
        require(game->update(125ms) != Nest::StepResult::Rejected, "The detour was rejected");
        const auto position = game->yellow();
        reached |= position.underground && position.colony == Side::Black &&
                   GridPoint{position.x, position.y} == target;
        vacated |= !worker(game->lifeAt(occupied.x, occupied.y));
    }
    require(reached && vacated, "The plain click did not reach its destination after avoiding the transient worker");
}

void checkPannedPrimary(const Resources &resources, bool tracking) {
    const auto defaults = QuickGame(resources, 14161).toDos();
    require(defaults.get("OptionStates", 0) == 0, "A new game enabled automatic tracking");
    const auto save = distantFixture(resources, false, tracking);
    auto game = QuickGame::fromDos(resources, save);
    GameDesktop desktop(resources, 30);
    desktop.begin(*game);
    auto preferences = save;
    desktop.writeDosOptions(preferences);
    require(preferences.get("OptionStates", 0) == 0, "The desktop enabled automatic tracking");
    desktop.readDosOptions(*game, save);
    constexpr GridPoint goal{89, 32};
    const auto pointer = localPoint(desktop, *game, goal);
    const auto camera = game->viewOrigin();
    require(game->yellow().x < camera[0], "The long-click fixture did not pan away from the ant");
    clickGesture(desktop, *game, pointer, DesktopClick::Primary);
    for (int turn = 0; turn < 120 && game->yellow().x != goal.x; ++turn) {
        require(game->update(125ms) != Nest::StepResult::Rejected && game->viewOrigin() == camera,
                "A long left-click was rejected or moved the manually panned camera");
    }
    const auto ant = game->yellow();
    require(GridPoint{ant.x, ant.y} == goal, "The long left-click missed the visible world cell");
    game->centerAt(3, 3);
    require(desktop.key(*game, 8) && game->viewOrigin()[0] <= ant.x &&
                game->viewOrigin()[0] + 22 > ant.x,
            "Explicit goto stopped locating the ant after a remote click");
}

void checkPannedDouble(const Resources &resources, bool below, bool tracking) {
    const auto save = distantFixture(resources, below, tracking);
    auto game = QuickGame::fromDos(resources, save);
    if (tracking && !below) {
        game->setViewport(22, 20);
        require(game->viewOrigin()[0] > surfaceStart.x,
                "The first resize discarded the saved remote view with tracking on");
    }
    GameDesktop desktop(resources, 30);
    desktop.begin(*game);
    desktop.readDosOptions(*game, save);
    game->centerAt(distantFood.x, distantFood.y);
    const auto camera = game->viewOrigin();
    const auto pointer = localPoint(desktop, *game, distantFood);
    require(game->groundAt(distantFood.x, distantFood.y) == 0x48 && game->yellow().x < camera[0],
            "The distant food fixture is not visible or remote");
    clickGesture(desktop, *game, pointer, DesktopClick::Primary);
    game->update(125ms);
    const auto stepped = game->yellow();
    require(!stepped.underground && (below || stepped.x > surfaceStart.x),
            "The ant did not step or cross planes between clicks");
    require(game->viewOrigin() == camera, "A remote order or transition moved a panned destination view");

    clickGesture(desktop, *game, pointer, DesktopClick::DoublePrimary);
    bool pickedUp = false;
    for (int turn = 0; turn < 125 && !pickedUp; ++turn) {
        const auto step = game->update(125ms);
        require(step != Nest::StepResult::Rejected && game->viewOrigin() == camera,
                "The distant double-click was rejected or moved the destination view");
        pickedUp = step == Nest::StepResult::FoodHandled;
    }
    require(pickedUp && game->yellow().carryingFood &&
                game->groundAt(distantFood.x, distantFood.y) < 0x10,
            "The double-click did not pick up the original visible food piece");
}

void checkTrackingLead(const Resources &resources) {
    const auto gameAt = [&](GridPoint at, int columns, int rows, GridPoint center) {
        auto save = distantFixture(resources, false, true);
        save.set("MeLocX", at.x);
        save.set("MeLocY", at.y);
        auto game = QuickGame::fromDos(resources, save);
        game->setViewport(columns, rows);
        game->centerAt(center.x, center.y);
        return game;
    };
    const auto step = [&](QuickGame &game, GridPoint goal, int dx, int dy) {
        const auto camera = game.viewOrigin();
        const auto before = game.yellow();
        require(game.commandAtWorld(goal, false, false, Side::Black), "The tracked edge order was rejected");
        game.update(125ms);
        const auto after = game.yellow();
        require(after.x == before.x + std::clamp(goal.x - before.x, -1, 1) &&
                    after.y == before.y + std::clamp(goal.y - before.y, -1, 1),
                "The tracked edge fixture did not advance by one tile");
        require(game.viewOrigin() == std::array{camera[0] + dx, camera[1] + dy},
                "Auto Track did not keep the smallest possible lead at a visible edge");
    };

    auto east = gameAt({24, 32}, 8, 6, {23, 32});
    step(*east, {28, 32}, 1, 0);
    const auto origin = east->viewOrigin();
    east->update(125ms);
    require(east->yellow().x == 26 && east->viewOrigin() == std::array{origin[0] + 1, origin[1]},
            "Auto Track did not maintain a two-tile lead across consecutive steps");
    auto west = gameAt({24, 32}, 8, 6, {23, 32});
    step(*west, {23, 32}, 0, 0);
    auto diagonal = gameAt({24, 32}, 8, 8, {26, 34});
    step(*diagonal, {23, 31}, -1, -1);
    auto twoColumns = gameAt({24, 32}, 2, 5, {25, 32});
    step(*twoColumns, {25, 32}, 1, 0);
    auto oneTile = gameAt({24, 32}, 1, 1, {24, 32});
    step(*oneTile, {25, 33}, 1, 1);
    auto worldEdge = gameAt({SurfaceWorld::width - 2, 32}, 8, 8, {SurfaceWorld::width - 1, 32});
    step(*worldEdge, {SurfaceWorld::width - 1, 32}, 0, 0);
}

void checkTrackedDoubleAfterScroll(const Resources &resources) {
    auto save = distantFixture(resources, false, true);
    constexpr GridPoint start{48, 32}, food{50, 32};
    save.set("MeLocX", start.x);
    save.record("MapA")[food.x * SurfaceWorld::height + food.y] = 0x48;
    auto game = QuickGame::fromDos(resources, save);
    GameDesktop desktop(resources, 30);
    desktop.begin(*game);
    desktop.readDosOptions(*game, save);
    game->centerAt(start.x, start.y);
    const int wantedLeft = start.x - game->viewColumns() + 3;
    game->pan(wantedLeft - game->viewOrigin()[0], 0);
    const auto origin = game->viewOrigin();
    const auto pointer = localPoint(desktop, *game, food);
    clickGesture(desktop, *game, pointer, DesktopClick::Primary);
    game->update(125ms);
    require(game->yellow().x == start.x + 1 && game->viewOrigin() == std::array{origin[0] + 1, origin[1]},
            "The tracked double-click fixture did not scroll between presses");
    clickGesture(desktop, *game, pointer, DesktopClick::DoublePrimary);
    require(game->update(125ms) == Nest::StepResult::FoodHandled && game->yellow().carryingFood &&
                game->groundAt(food.x, food.y) < 0x10,
            "An edge scroll moved the world target of a double-click");
}

void checkCrossingOutsideViewedPlane(const Resources &resources) {
    const auto save = distantFixture(resources, true, true);
    auto game = QuickGame::fromDos(resources, save);
    require(game->commandAtWorld(distantFood, false, false, Side::Black),
            "Could not queue an exit before switching to the other colony");
    game->showPlane(true, Side::Red);
    game->centerAt(54, 54);
    const auto origin = game->viewOrigin();
    game->update(125ms);
    require(!game->yellow().underground && game->underground() && game->viewedColony() == Side::Red &&
                game->viewOrigin() == origin,
            "An off-view plane crossing switched or moved the red nest camera");
}
} // namespace

void checkPlayerInputs(const antcolonysim::Resources &resources) {
    checkNestMealAccounting(resources, Side::Black);
    checkNestMealAccounting(resources, Side::Red);
    checkHungrySurfaceFood(resources);
    checkPlayerEggDrops(resources);
    checkPlayerFoodDrops(resources);
    checkTerrainAndPlanes(resources);
    checkDigCadence(resources);
    checkTransientOccupant(resources);
    checkTrackingLead(resources);
    checkTrackedDoubleAfterScroll(resources);
    checkCrossingOutsideViewedPlane(resources);
    for (const bool tracking : {false, true})
        checkPannedPrimary(resources, tracking);
    for (const bool below : {false, true}) {
        for (const bool tracking : {false, true})
            checkPannedDouble(resources, below, tracking);
    }
}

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
#include <stdexcept>
#include <string>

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

    void enter(GridPoint hole, Side side) {
        click(hole, false, side);
        const GridPoint landing{hole.y, 1};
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

GridPoint pairedSurfaceHole(QuickGame &game, int column, Side side) {
    const int begin = side == Side::Black ? 1 : SurfaceWorld::width / 2;
    const int end = side == Side::Black ? SurfaceWorld::width / 2 : SurfaceWorld::width;
    for (int x = begin; x < end; ++x)
        if (game.groundAt(x, column) == 0x50)
            return {x, column};
    throw std::runtime_error("The paired entrance is missing from the surface");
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
    player.exit(Side::Black, 32);
    const auto hole = pairedSurfaceHole(game, 32, Side::Black);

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

    constexpr GridPoint pile{59, 43};
    const int pieces = foodUnits(game.groundAt(pile.x, pile.y), 0x48);
    require(pieces >= 2, "The surface fixture did not have two pieces on the selected tile");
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

    player.enter(hole, Side::Black);
    require(game.yellow().carryingFood, "The paired entrance lost the carried surface food");
    const auto before = game.simulation().census(Side::Black);
    player.click({hole.y, 1}, true, Side::Black, true);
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
    constexpr GridPoint edge{31, 8}, packed{31, 17}, grass{20, 0};
    const auto edgeTile = game.groundAt(edge.x, edge.y);
    require(edgeTile >= 0x20 && edgeTile < 0x2e && game.groundAt(packed.x, packed.y) == 0x2e,
            "The fixture did not expose both an edged dirt tile and packed dirt");
    for (const auto at : {edge, packed}) {
        player.click(at, true, Side::Black);
        require(player.reaches(at, true, Side::Black) && game.groundAt(at.x, at.y) < 0x20,
                "A plain desktop click did not excavate and reach the dirt target");
    }
    const auto grassTile = game.groundAt(grass.x, grass.y);
    require(grassTile >= 0x1c && grassTile <= 0x1f, "The extra mouth fixture lacked grass");
    player.click(grass, true, Side::Black);
    require(player.advance(180, [&] { return game.groundAt(grass.x, grass.y) == 0x18; }) &&
                game.yellow().underground,
            "A plain desktop click did not dig the grass into a linked mouth");
    player.exit(Side::Black, grass.x);
    const auto addedBlack = pairedSurfaceHole(game, grass.x, Side::Black);
    const auto red = pairedSurfaceHole(game, 32, Side::Red);
    require(game.yellow().y == grass.x, "The new nest mouth exited on the wrong surface row");
    player.enter(red, Side::Red);
    player.exit(Side::Red, red.y);
    player.enter(addedBlack, Side::Black);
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

void checkDigCadence(const Resources &resources) {
    auto save = distantFixture(resources, true, false);
    save.set("MapPlane", 2);
    save.set("MapMode", 2);
    auto game = QuickGame::fromDos(resources, save);
    GameDesktop desktop(resources, 30);
    desktop.begin(*game);
    constexpr GridPoint start{32, 1}, dirt{32, 2}, grass{31, 0};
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

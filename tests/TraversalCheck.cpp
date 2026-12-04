#include "DosSimSave.h"
#include "Nest.h"
#include "QuickGame.h"
#include "Resources.h"
#include "SurfaceWorld.h"

#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <utility>
#include <vector>

namespace {
using namespace antcolonysim;
using namespace std::chrono_literals;

void require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

bool inMouthBand(int x, int column, bool red = false) {
    return x > 0 && x < SurfaceWorld::width - 1 && x == SurfaceWorld::surfaceX(red, column);
}

template<typename Done>
void travel(Nest& nest, Done done, const char* failure) {
    for (int turn = 0; turn < 512; ++turn) {
        if (done()) return;
        const auto from = nest.yellow();
        const auto result = nest.step();
        require(result != Nest::StepResult::Rejected && result != Nest::StepResult::Idle, failure);
        const auto after = nest.yellow();
        if (after.underground == from.underground && after.colony == from.colony) {
            require(std::abs(from.x - after.x) <= 1 && std::abs(from.y - after.y) <= 1,
                    "Traversal crossed multiple cells in a single step");
        }
    }
    throw std::runtime_error(failure);
}

int markers(const SurfaceWorld& world, const Nest& nest) {
    int count = 0;
    for (int x = 0; x < SurfaceWorld::width; ++x) {
        for (int y = 0; y < SurfaceWorld::height; ++y) count += world.life(x,y) == 0xff ? 1 : 0;
    }
    for (const auto colony : {Nest::Colony::Black, Nest::Colony::Red}) {
        for (int x = 0; x < Nest::width; ++x) {
            for (int y = 0; y < Nest::height; ++y) count += nest.life(x,y,colony) == 0xff ? 1 : 0;
        }
    }
    return count;
}

void verifyMarker(const SurfaceWorld& world, const Nest& nest) {
    const auto ant = nest.yellow();
    require(markers(world, nest) == 1, "Exactly one yellow ant marker must survive traversal");
    require((ant.underground ? nest.life(ant.x, ant.y, ant.colony) : world.life(ant.x, ant.y)) == 0xff,
            "Yellow ant marker and position disagree");
}

void verifyExitLanding(const SurfaceWorld &world, const Nest &nest, GridPoint mouth, bool red) {
    const auto ant = nest.yellow();
    const int preferredDirection = red ? 6 : 2;
    const auto preferred = gridNeighbor(mouth, clockwiseDirections[preferredDirection]);
    const auto occupant = world.life(preferred.x, preferred.y);
    const GridPoint landing{ant.x, ant.y};
    if (world.walkable(preferred.x, preferred.y) && (occupant == 0 || occupant == 0xff)) {
        require(landing == preferred && ant.direction == preferredDirection,
                "Exit skipped the free preferred landing");
    } else {
        require(landing == gridNeighbor(mouth, clockwiseDirections[ant.direction]) &&
                    world.walkable(ant.x, ant.y),
                "Exit did not use a free landing beside its paired mouth");
    }
}

std::array<int, 2> foodTarget(const SurfaceWorld& world, GridPoint from) {
    std::array result{-1, -1};
    int best = 128 * 128 + 64 * 64;
    for (int x = 0; x < SurfaceWorld::width; ++x) {
        for (int y = 0; y < SurfaceWorld::height; ++y) {
            const auto tile = world.tile(x, y);
            if (tile < 0x48 || tile > 0x4b || world.life(x, y) != 0) continue;
            const int dx = x - from.x, dy = y - from.y;
            const int distance = dx * dx + dy * dy;
            if (distance < best) {
                best = distance;
                result = {x, y};
            }
        }
    }
    require(result[0] >= 0, "Starting food patch is missing");
    return result;
}

void roundTrip(std::uint16_t seed, std::span<const std::uint8_t> sine) {
    SurfaceWorld world(seed);
    Nest nest(world);
    world.placeStartingFood(sine);
    const int blackColumn = world.lastEntranceColumn(false), redColumn = world.lastEntranceColumn(true);
    const auto blackEntrance = world.entrance(false, blackColumn);
    const auto redEntrance = world.entrance(true, redColumn);
    require(blackColumn > 0 && redColumn > 0 && blackEntrance && redEntrance &&
                inMouthBand(blackEntrance->x, blackColumn) && inMouthBand(redEntrance->x, redColumn, true) &&
                blackEntrance->x < SurfaceWorld::width / 2 && redEntrance->x >= SurfaceWorld::width / 2,
            "Initial entrances did not use their colony's mapped surface columns");
    require(world.tile(blackEntrance->x, blackEntrance->y) == 0x50 &&
                world.tile(redEntrance->x, redEntrance->y) == 0x50,
            "The hole lookup must use the surface's drawn entrance tiles");
    require(!nest.command(-1, 0), "An off-map target was accepted");
    require(nest.command(blackColumn, 0), "Black exit command failed");
    travel(nest, [&] { return !nest.yellow().underground; }, "Black tunnel route failed");
    verifyExitLanding(world, nest, *blackEntrance, false);
    verifyMarker(world, nest);

    const auto outside = nest.yellow();
    const auto [foodX,foodY] = foodTarget(world, {outside.x, outside.y});
    const auto originalFood = world.tile(foodX, foodY);
    require(nest.command(foodX,foodY,true), "Food pickup command failed");
    travel(nest, [&] { return nest.yellow().carryingFood; }, "Surface route or food pickup failed");
    require(world.tile(foodX,foodY) < 0x48 || world.tile(foodX,foodY) + 1 == originalFood,
            "Pickup did not remove one piece of food");
    require(nest.command(blackEntrance->x, blackEntrance->y), "Black entrance command failed");
    travel(nest, [&] { return nest.yellow().underground; }, "Food carrier could not return to the black nest");
    const auto landed = nest.yellow();
    require(landed.colony == Nest::Colony::Black && landed.x == blackColumn && landed.y == 1 &&
            landed.direction == 4 && landed.carryingFood, "Black re-entry lost position, facing, or cargo");
    verifyMarker(world, nest);

    require(nest.command(landed.x,landed.y,true), "Drop food command failed");
    travel(nest, [&] { return !nest.yellow().carryingFood; }, "Nest food drop failed");
    int foodTiles = 0;
    for (int x = landed.x - 1; x <= landed.x + 1; ++x) {
        for (int y = landed.y - 1; y <= landed.y + 1; ++y) foodTiles += nest.tile(x,y) == 0x10 ? 1 : 0;
    }
    require(foodTiles == 1, "Food drop did not place one piece on the nest terrain");
    require(nest.command(blackColumn, 0), "Second black exit command failed");
    travel(nest, [&] { return !nest.yellow().underground; }, "Second black exit failed");
    require(nest.command(redEntrance->x, redEntrance->y), "Red entrance command failed");
    travel(nest, [&] { return nest.yellow().underground; }, "Red entrance could not be reached");
    const auto red = nest.yellow();
    require(red.colony == Nest::Colony::Red && red.x == redColumn && red.y == 1 && red.direction == 4,
            "Entering the red portal used the wrong nest");
    require(nest.command(redColumn, 0), "Red exit command failed");
    travel(nest, [&] { return !nest.yellow().underground; }, "Red tunnel route failed");
    verifyExitLanding(world, nest, *redEntrance, true);
    verifyMarker(world,nest);
}

void checkObstructedRoute() {
    SurfaceWorld world(0x3751);
    Nest nest(world);
    require(nest.command(world.lastEntranceColumn(false), 0), "Obstacle fixture could not start at the exit");
    travel(nest, [&] { return !nest.yellow().underground; }, "Obstacle fixture could not reach the surface");
    require(nest.command(14,25), "Obstacle fixture could not select the approach tile");
    travel(nest, [&] { return nest.yellow().x == 14 && nest.yellow().y == 25; }, "Could not approach the rock");

    // Every neighbor strictly closer to (14,21) is blocked by this yard's rock.
    for (const int x : {13, 14, 15}) {
        require(world.tile(x,24) > 0x53, "Obstacle fixture no longer has the direct path blocked");
    }
    require(nest.command(14,21), "Obstacle fixture could not select the destination");
    require(nest.step() == Nest::StepResult::Moved && nest.yellow().y >= 25,
            "First step did not route around the obstacle");
    travel(nest, [&] { return nest.yellow().x == 14 && nest.yellow().y == 21; }, "Route around the rock stalled");
    verifyMarker(world,nest);
}

int clearShaftColumn(const SurfaceWorld &world) {
    for (int column = 8; column < SurfaceWorld::width / 4; ++column)
        if (world.foundingSiteClear(false, column, column) &&
            world.foundingSiteClear(false, column + 1, column))
            return column;
    throw std::runtime_error("The traversal fixture has no clear surface site for a new shaft");
}

void checkNewEntrance() {
    SurfaceWorld world(0x3751);
    Nest nest(world);
    const int originalColumn = world.lastEntranceColumn(false);
    const auto original = world.entrance(false, originalColumn);
    const int column = originalColumn > 1 ? originalColumn - 1 : originalColumn + 1;
    world.setAnt(column, column, 0x10);
    world.setAnt(column + 1, column, 0x11);
    require(!world.entrance(false, column) && nest.command(column, 0),
            "New entrance fixture could not target the grass");
    travel(nest, [&] { return !nest.hasOrder(); }, "Dig could not open the grass");
    const auto exit = world.entrance(false, column);
    require(original && exit && inMouthBand(exit->x, column) && exit->y != column &&
                world.tile(exit->x, exit->y) == 0x50 && world.entranceColumnAt(false, *exit) == column &&
                world.entrance(false, originalColumn) == original &&
                nest.tile(column, 0) == 0x18 && nest.yellow().underground,
            "Dig failed to open an offset link beside the existing shaft");
    const auto landing = gridNeighbor(*exit, GridDirection::East);
    require(nest.commandInView(landing.x, landing.y, false, false, Nest::Colony::Black),
            "The newest entrance did not accept a command to the surface");
    travel(nest, [&] { return !nest.yellow().underground; }, "Newly dug exit failed");
    require(GridPoint{nest.yellow().x, nest.yellow().y} == landing,
            "New exit used the original entrance's coordinates");
    require(nest.command(exit->x, exit->y), "New surface hole did not accept a command");
    travel(nest, [&] { return nest.yellow().underground; }, "Newly dug hole failed to re-enter");
    require(nest.yellow().x == column && nest.yellow().y == 1, "New hole used the original nest column");
    verifyMarker(world,nest);
}

void checkEntrancePreservesStock() {
    SurfaceWorld world(0x3751);
    Nest nest(world);
    const int column = clearShaftColumn(world);
    const int x = column;
    const int originalColumn = world.lastEntranceColumn(false);
    require(world.putFood(x, column), "Entrance fixture could not place food on the mapped site");
    const auto visibleFood = [&] {
        int pieces = 0;
        for (int x = 0; x < SurfaceWorld::width; ++x) {
            for (int y = 0; y < SurfaceWorld::height; ++y) {
                const int tile = world.tile(x, y);
                if (tile >= 0x48 && tile <= 0x4b)
                    pieces += tile - 0x47;
            }
        }
        return pieces;
    };
    const int stock = world.foodUnits();
    require(stock > 0 && visibleFood() == stock,
            "Entrance fixture's food count differs from its map");
    require(nest.command(column, 1, true), "Food-covered entrance fixture could not start digging");
    travel(
        nest, [&] { return nest.yellow().x == column && nest.yellow().y == 1; },
        "Food-covered entrance fixture did not reach row one");
    require(world.foodUnits() == stock && visibleFood() == stock,
            "Entrance placement destroyed food");
    const auto mouth = world.entrance(false, column);
    require(mouth && inMouthBand(mouth->x, column) && std::abs(mouth->y - column) > 1 &&
                world.tile(mouth->x, mouth->y) == 0x50 && nest.tile(column, 0) == 0x18 &&
                world.foodAt(x, column) == 1,
            "A food-covered preferred surface site prevented an offset entrance or lost food");

    const auto original = world.entrance(false, originalColumn);
    const auto revision = world.terrainRevision();
    const auto random = world.randomState();
    require(original && world.placeEntrance(false, originalColumn) &&
                world.entrance(false, originalColumn) == original &&
                world.terrainRevision() == revision && world.randomState() == random,
            "Repeated entrance placement changed the existing link");
}

// An older Full Game save has its founding mouth at (55,46). Digging to the
// right used to put a second surface mouth at (50,50), to the founder's left.
void checkRightOfFoundingMouth(Nest::Colony side) {
    const bool red = side == Nest::Colony::Red;
    const auto holes = red ? "HoleMapR" : "HoleMapB";
    const auto ground = red ? "MapR" : "MapB";
    DosSimSave fixture;
    fixture.set(holes, 55, 46);
    fixture.set("MapA", 0x50, 55 * SurfaceWorld::height + 46);
    fixture.set(ground, 0x18, 46 * Nest::height);
    fixture.set(ground, 0x1e, 50 * Nest::height);
    fixture.set("MapA", 0x51, SurfaceWorld::surfaceX(red, 50) * SurfaceWorld::height + 50);
    fixture.set("MePlane", red ? 3 : 2);
    fixture.set("MeLocX", 50);
    fixture.set("MeLocY", 1);
    fixture.set("MeHealth", 100);
    SurfaceWorld world(37);
    Nest nest(world);
    world.readDos(fixture);
    nest.readDos(fixture);
    nest.restoreDosPlayerMarker();
    require(nest.command(50, 0) && nest.step() == Nest::StepResult::Digging &&
                nest.step() == Nest::StepResult::Dug, "Right-hand roof did not open after two strikes");
    const auto hole = world.entrance(red, 50);
    require(hole && hole->x == SurfaceWorld::surfaceX(red, 50) && hole->y != 50 && world.tile(hole->x, 50) == 0x51 &&
                world.entrance(red, 46) == GridPoint{55, 46},
            "A roof dig reversed the surface order or replaced an existing object");
    world.writeDos(fixture);
    nest.writeDos(fixture);
    world.readDos(fixture);
    nest.readDos(fixture);
    nest.restoreDosPlayerMarker();
    require(world.entrance(red, 50) == hole && nest.command(50, 0) &&
                nest.step() == Nest::StepResult::Moved && !nest.yellow().underground,
            "The shifted right-hand exit was lost on reload");
    require(nest.command(hole->x, hole->y), "The shifted surface mouth rejected re-entry");
    travel(nest, [&] { return nest.yellow().underground; }, "Return through the shifted mouth stalled");
    require(nest.yellow().colony == side && nest.yellow().x == 50 && nest.yellow().y == 1,
            "An offset mouth returned the ant to the wrong shaft or colony");
}

void checkBlockedEntranceHasNoMouth() {
    SurfaceWorld world(0x3751);
    Nest nest(world);
    const int column = clearShaftColumn(world);
    const int x = column;
    for (int row = 1; row < SurfaceWorld::height - 1; ++row) {
        world.setAnt(x, row, 0x10);
        world.setAnt(x + 1, row, 0x11);
    }
    require(nest.command(column, 1, true), "Blocked entrance fixture could not start digging");
    travel(
        nest, [&] { return nest.yellow().x == column && nest.yellow().y == 1; },
        "Blocked entrance fixture did not reach row one");
    require(!world.entrance(false, column) && nest.tile(column, 0) != 0x18 &&
                world.life(x, column) == 0x10 && world.life(x + 1, column) == 0x11,
            "Failed surface placement left an unpaired nest mouth");
}

void checkMoundRockClearance() {
    constexpr int y = 20, x = y;
    constexpr std::uint8_t rock = 0x5b;
    SurfaceWorld world(0x3751);
    DosSimSave save;
    save.set("MapA", rock, (x - 1) * SurfaceWorld::height + y);
    save.set("MapA", rock, (x + 2) * SurfaceWorld::height + y);
    world.readDos(save);
    world.random() = GameRandom(32780); // First sampled surface row is 20.
    const auto revision = world.terrainRevision();
    require(world.placeStartingEntrance(false, y) && world.entrance(false, y) == GridPoint{x, y + 2} &&
                world.tile(x - 1, y) == rock && world.tile(x + 2, y) == rock &&
                world.terrainRevision() == revision + 1,
            "A rim collision did not select the first clear offset row in the same band");

    save.set("MapA", rock, x * SurfaceWorld::height + y + 3);
    world.readDos(save);
    world.random() = GameRandom(32780); // First sampled surface row is 20.
    require(world.placeStartingEntrance(false, y) && world.entrance(false, y) == GridPoint{x, y - 2},
            "A blocked positive offset did not try the matching negative offset");

    save.set("MapA", 0, x * SurfaceWorld::height + y + 3);
    save.set("MapA", 0, (x + 2) * SurfaceWorld::height + y);
    world.readDos(save);
    world.random() = GameRandom(32780); // First sampled surface row is 20.
    require(world.placeStartingEntrance(false, y) && world.entrance(false, y) == GridPoint{x, y + 2} &&
                world.tile(x - 1, y) == rock,
            "Blocking the first candidate's rim did not select the second candidate in the band");

    save.set("MapA", 0, (x - 1) * SurfaceWorld::height + y);
    save.set("MapA", rock, (x + 2) * SurfaceWorld::height + y);
    world.readDos(save);
    world.random() = GameRandom(32780); // First sampled surface row is 20.
    world.setAnt(x + 1, y, 0x10);
    require(world.placeStartingEntrance(false, y) && world.entrance(false, y) == GridPoint{x, y} &&
                world.tile(x + 2, y) == rock && world.life(x + 1, y) == 0x10 &&
                !world.life(x, y + 1) &&
                world.tile(x, y + 1) <= 0x53,
            "A rock clear of the rim or an occupied preferred landing blocked a valid mouth");
}

void checkFoundingRejectsBlockedLanding() {
    SurfaceWorld world(0x3751);
    Nest nest(world, Nest::Start{0, 1, true});
    const auto start = nest.yellow();
    std::optional<GridPoint> best;
    int distance = SurfaceWorld::width * SurfaceWorld::height;
    for (int y = 8; y <= SurfaceWorld::height - 10; ++y)
        for (int x = 1; x < SurfaceWorld::width / 2; ++x) {
            const int d = (x - start.x) * (x - start.x) + (y - start.y) * (y - start.y);
            if (d < distance && x != y && world.foundingSiteClear(false, x, y)) {
                best = GridPoint{x, y};
                distance = d;
            }
        }
    require(best && nest.command(best->x, best->y), "Could not approach the founding footprint");
    travel(
        nest, [&] { return nest.yellow().x == best->x && nest.yellow().y == best->y; },
        "Could not reach the founding footprint");
    const auto queen = nest.yellow();
    const auto ground = world.tile(queen.x, queen.y);
    const int column = queen.x;
    nest.setAnt(column, 1, Nest::Colony::Black, 0x10);
    require(!nest.digFoundingHole() && !nest.yellow().underground &&
                world.life(queen.x, queen.y) == 0xff && world.tile(queen.x, queen.y) == ground &&
                !world.entrance(false, column),
            "A blocked founding landing left an unusable hole or lost the queen marker");
    nest.setAnt(column, 1, Nest::Colony::Black, 0);
    require(nest.digFoundingHole() && nest.yellow().underground &&
                nest.yellow().x == column && world.entrance(false, column) == *best &&
                world.entranceColumnAt(false, *best) == column,
            "Clearing the founding landing did not permit a paired entrance");
}

bool clickTile(QuickGame& game, int x, int y, bool alternate) {
    const auto [left,top] = game.viewOrigin();
    game.pan(x - 20 - left, y - 15 - top);
    const auto [actualLeft,actualTop] = game.viewOrigin();
    return game.command((x - actualLeft) * 16 + 8,(y - actualTop) * 16 + 8,alternate);
}

struct ViewFixture {
    std::unique_ptr<QuickGame> game;
    GridPoint mouth;
    std::array<int, 2> food;
};

ViewFixture viewFixture(const Resources &resources) {
    constexpr std::uint16_t seed = 0x3751;
    const QuickGame generated(resources, seed);
    auto save = generated.toDos();
    // Exercise player commands and tracking without workers or predators intercepting the route.
    for (const auto record : {"ListIndexA", "ListIndexB", "ListIndexR", "SpidOn", "LionIndex"})
        save.set(record, 0);
    auto game = QuickGame::fromDos(resources, save);
    const int column = game->lastEntranceColumn(Nest::Colony::Black);
    const auto mouth = game->surfaceEntrance(Nest::Colony::Black, column);
    require(mouth && generated.surfaceEntrance(Nest::Colony::Black, column) == mouth,
            "Logical click fixture did not restore the generated surface mouth");
    SurfaceWorld surface(seed);
    surface.readDos(save);
    return {std::move(game), *mouth, foodTarget(surface, *mouth)};
}

void checkView(const Resources& resources) {
    auto fixture = viewFixture(resources);
    auto &game = *fixture.game;
    const auto [mouthX, mouthY] = fixture.mouth;
    std::vector<std::uint32_t> frame(QuickGame::width * QuickGame::height);
    const int column = game.lastEntranceColumn(Nest::Colony::Black);
    const auto [initialLeft,initialTop] = game.viewOrigin();
    const int exitX = (column - initialLeft) * 16 + 8;
    const int exitY = -initialTop * 16 + 8;
    require(game.command(exitX,exitY,false), "Logical click missed the nest exit");
    for (int tick = 0; tick < 128 && game.underground(); ++tick) game.update(125ms);
    require(!game.underground() && !game.yellow().underground, "View did not follow the ant to the surface");
    game.render(frame);
    const auto [surfaceLeft,surfaceTop] = game.viewOrigin();
    const int reentryX = (mouthX - surfaceLeft) * 16 + 8;
    const int reentryY = (mouthY - surfaceTop) * 16 + 8;

    const auto [foodX,foodY] = fixture.food;
    require(clickTile(game,foodX,foodY,true), "Logical food pickup click failed");
    for (int tick = 0; tick < 512 && !game.yellow().carryingFood; ++tick) game.update(125ms);
    require(game.yellow().carryingFood && !game.underground(), "Surface click did not pick up food");
    game.render(frame);
    require(clickTile(game,mouthX,mouthY,false), "Logical click missed the drawn surface hole");
    for (int tick = 0; tick < 512 && !game.underground(); ++tick) game.update(125ms);
    require(game.underground() && game.yellow().underground && game.yellow().x == column && game.yellow().y == 1,
            "View did not follow the ant back to the nest");
    require(game.yellow().carryingFood && clickTile(game,game.yellow().x,game.yellow().y,true),
            "Logical food drop click failed");
    require(game.update(125ms) == Nest::StepResult::FoodHandled && !game.yellow().carryingFood,
            "Nest click did not deposit carried food");
    game.render(frame);
    std::cout << "Seed 0x3751 logical clicks: exit (" << exitX << ',' << exitY
              << "), re-entry (" << reentryX << ',' << reentryY << "); surface food at tile ("
              << foodX << ',' << foodY << ").\n";
}

void checkCrossPlaneView(const Resources& resources) {
    auto fixture = viewFixture(resources);
    auto &game = *fixture.game;
    const int column = game.lastEntranceColumn(Nest::Colony::Black);
    game.switchView();
    require(!game.underground() && game.yellow().underground,
            "Inspecting the surface moved the player");
    const auto [foodX, foodY] = fixture.food;
    require(clickTile(game,foodX,foodY,true), "Tab surface view rejected an across-plane food destination");
    for (int tick = 0; tick < 512 && !game.yellow().carryingFood; ++tick) game.update(125ms);
    require(game.yellow().carryingFood && !game.yellow().underground && !game.underground(),
            "Across-plane command did not climb out, walk, and complete food pickup");

    game.switchView();
    require(game.underground() && !game.yellow().underground, "Inspecting the nest moved the surface ant");
    int targetX = -1;
    constexpr int targetY = 2;
    for (const int x : {column, column - 1, column + 1}) {
        if (game.groundAt(x,targetY) <= 0x18 && game.lifeAt(x,targetY) == 0) {
            targetX = x;
            break;
        }
    }
    require(targetX >= 0 && clickTile(game,targetX,targetY,false),
            "Tab nest view rejected a nearby, free across-plane destination");
    for (int tick = 0; tick < 512; ++tick) {
        const auto ant = game.yellow();
        if (ant.underground && ant.x == targetX && ant.y == targetY) break;
        game.update(125ms);
    }
    const auto returned = game.yellow();
    require(game.underground() && returned.underground && returned.carryingFood && returned.x == targetX &&
            returned.y == targetY, "Across-plane command did not re-enter and walk to the nest destination");
    require(clickTile(game,returned.x,returned.y,true) && game.update(125ms) == Nest::StepResult::FoodHandled,
            "Across-plane journey could not complete the colony food deposit");
}

} // namespace

void checkTraversal(const antcolonysim::Resources& resources) {
    const auto sine = resources.record(antcolonysim::ResourceKind::TileSet, 1000);
    require(sine.has_value(), "Missing starting food sine table");
    for (const auto seed : {std::uint16_t{1}, std::uint16_t{0x3751}, std::uint16_t{0x59e9},
                            std::uint16_t{0x7ffe}, std::uint16_t{0xffff}, std::uint16_t{14834},
                            std::uint16_t{34913}, std::uint16_t{51526}, std::uint16_t{51891}}) {
        try {
            roundTrip(seed, *sine);
        } catch (const std::exception& error) {
            throw std::runtime_error("Seed " + std::to_string(seed) + ": " + error.what());
        }
    }
    {
        SurfaceWorld world(0x3751);
        Nest nest(world);
        const auto a = nest.yellow();
        nest.nourishment() = antcolonysim::Nourishment(19);
        require(nest.storeFood(a.x, a.y, a.colony) && nest.storeFood(a.x, a.y, a.colony),
                "Unable to prepare two food pieces");
        const auto stock = nest.foodUnits(a.colony);
        require(nest.command(a.x, a.y, true) && nest.step() == Nest::StepResult::FoodHandled &&
                    nest.nourishment().health() == Nourishment::maximumReserve && !nest.yellow().carryingFood,
                "Hungry pickup did not consume exactly one meal");
        require(nest.command(a.x, a.y, true) && nest.step() == Nest::StepResult::FoodHandled &&
                    nest.yellow().carryingFood && nest.foodUnits(a.colony) == stock - 2,
                "Eating a piece blocked immediate cargo pickup");
        require(nest.command(a.x, a.y, true) && nest.step() == Nest::StepResult::FoodHandled &&
                    !nest.yellow().carryingFood && nest.foodUnits(a.colony) == stock - 1,
                "Freshly fed yellow ant failed to deliver its second piece");
    }
    checkObstructedRoute();
    checkNewEntrance();
    checkRightOfFoundingMouth(Nest::Colony::Black);
    checkRightOfFoundingMouth(Nest::Colony::Red);
    {
        SurfaceWorld surface(0x3751);
        Nest nest(surface);
        const int column = clearShaftColumn(surface);
        require(nest.command(column, 0, true), "Could not dig directly into the grass row");
        for (int i = 0; i < 512 && nest.hasOrder(); ++i)
            nest.step();
        require(nest.tile(column, 0, Nest::Colony::Black) == 0x18 &&
                    surface.entranceX(false, column) == column,
                "Grass row command did not make a linked entrance");
    }
    checkEntrancePreservesStock();
    checkBlockedEntranceHasNoMouth();
    checkMoundRockClearance();
    checkFoundingRejectsBlockedLanding();
    checkView(resources);
    checkCrossPlaneView(resources);
}

void checkAllStartingExits() {
    unsigned longest = 0;
    for (unsigned seed = 1; seed <= 0xffff; ++seed) {
        antcolonysim::SurfaceWorld world(static_cast<std::uint16_t>(seed));
        antcolonysim::Nest nest(world);
        const int blackColumn = world.lastEntranceColumn(false), redColumn = world.lastEntranceColumn(true);
        const auto hole = world.entrance(false, blackColumn);
        const auto redHole = world.entrance(true, redColumn);
        if (blackColumn == 0 || redColumn == 0 || !hole || !redHole || !inMouthBand(hole->x, blackColumn) ||
            !inMouthBand(redHole->x, redColumn, true) || hole->x >= SurfaceWorld::width / 2 ||
            redHole->x < SurfaceWorld::width / 2 ||
            !nest.command(blackColumn, 0))
            throw std::runtime_error("Missing starting entrance for seed " + std::to_string(seed));
        unsigned turns = 0;
        while (nest.yellow().underground && turns < 128) {
            nest.step();
            ++turns;
        }
        if (nest.yellow().underground || !nest.command(hole->x, hole->y))
            throw std::runtime_error("Cannot leave the starting nest for seed " + std::to_string(seed));
        if (turns > longest) longest = turns;
        for (int turn = 0; turn < 128 && !nest.yellow().underground; ++turn) nest.step();
        const auto ant = nest.yellow();
        if (!ant.underground || ant.colony != antcolonysim::Nest::Colony::Black || ant.x != blackColumn || ant.y != 1)
            throw std::runtime_error("Cannot return to the starting nest for seed " + std::to_string(seed));
    }
    std::cout << "All 65,535 starting seeds have both entrances and a working black-nest round trip. "
              << "Longest exit took " << longest << " turns.\n";
}

#include "Nest.h"
#include "QuickGame.h"
#include "Resources.h"
#include "SurfaceWorld.h"

#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <iostream>
#include <stdexcept>
#include <vector>

namespace {
using namespace antcolonysim;
using namespace std::chrono_literals;

void require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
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

std::array<int, 2> foodTarget(const SurfaceWorld& world, Nest::Ant ant) {
    std::array result{-1, -1};
    int best = 128 * 128 + 64 * 64;
    for (int x = 0; x < SurfaceWorld::width; ++x) {
        for (int y = 0; y < SurfaceWorld::height; ++y) {
            const auto tile = world.tile(x, y);
            if (tile < 0x48 || tile > 0x4b || world.life(x, y) != 0) continue;
            const int dx = x - ant.x, dy = y - ant.y;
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
    const int blackEntrance = world.entranceX(false,32), redEntrance = world.entranceX(true,32);
    require(blackEntrance != 0 && redEntrance != 0, "Initial entrances are missing");
    require(world.tile(blackEntrance,32) == 0x50 && world.tile(redEntrance,32) == 0x50,
            "The hole lookup must use the surface's drawn entrance tiles");
    require(!nest.command(-1, 0), "An off-map target was accepted");
    require(nest.command(32,0), "Black exit command failed");
    travel(nest, [&] { return !nest.yellow().underground; }, "Black tunnel route failed");
    verifyExitLanding(world, nest, {blackEntrance, 32}, false);
    verifyMarker(world, nest);

    const auto [foodX,foodY] = foodTarget(world, nest.yellow());
    const auto originalFood = world.tile(foodX, foodY);
    require(nest.command(foodX,foodY,true), "Food pickup command failed");
    travel(nest, [&] { return nest.yellow().carryingFood; }, "Surface route or food pickup failed");
    require(world.tile(foodX,foodY) < 0x48 || world.tile(foodX,foodY) + 1 == originalFood,
            "Pickup did not remove one piece of food");
    require(nest.command(blackEntrance,32), "Black entrance command failed");
    travel(nest, [&] { return nest.yellow().underground; }, "Food carrier could not return to the black nest");
    const auto landed = nest.yellow();
    require(landed.colony == Nest::Colony::Black && landed.x == 32 && landed.y == 1 &&
            landed.direction == 4 && landed.carryingFood, "Black re-entry lost position, facing, or cargo");
    verifyMarker(world, nest);

    require(nest.command(landed.x,landed.y,true), "Drop food command failed");
    travel(nest, [&] { return !nest.yellow().carryingFood; }, "Nest food drop failed");
    int foodTiles = 0;
    for (int x = landed.x - 1; x <= landed.x + 1; ++x) {
        for (int y = landed.y - 1; y <= landed.y + 1; ++y) foodTiles += nest.tile(x,y) == 0x10 ? 1 : 0;
    }
    require(foodTiles == 1, "Food drop did not place one piece on the nest terrain");
    require(nest.command(32,0), "Second black exit command failed");
    travel(nest, [&] { return !nest.yellow().underground; }, "Second black exit failed");
    require(nest.command(redEntrance,32), "Red entrance command failed");
    travel(nest, [&] { return nest.yellow().underground; }, "Red entrance could not be reached");
    const auto red = nest.yellow();
    require(red.colony == Nest::Colony::Red && red.x == 32 && red.y == 1 && red.direction == 4,
            "Entering the red portal used the wrong nest");
    require(nest.command(32,0), "Red exit command failed");
    travel(nest, [&] { return !nest.yellow().underground; }, "Red tunnel route failed");
    verifyExitLanding(world, nest, {redEntrance, 32}, true);
    verifyMarker(world,nest);
}

void checkObstructedRoute() {
    SurfaceWorld world(0x3751);
    Nest nest(world);
    require(nest.command(32,0), "Obstacle fixture could not start at the exit");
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

void checkNewEntrance() {
    SurfaceWorld world(0x3751);
    Nest nest(world);
    require(world.entranceX(false,20) == 0 && nest.command(20,0),
            "New entrance fixture could not target the grass");
    travel(nest, [&] { return !nest.hasOrder(); }, "Dig could not open the grass");
    const int exit = world.entranceX(false,20);
    require(exit > 0 && exit < world.entranceX(false,32) && world.tile(exit,20) == 0x50 &&
                nest.tile(20,0) == 0x18 && nest.yellow().underground,
            "Dig failed to link both entrance endpoints");
    require(nest.commandInView(exit + 1,20,false,false,Nest::Colony::Black),
            "The newest entrance did not accept a command to the surface");
    travel(nest, [&] { return !nest.yellow().underground; }, "Newly dug exit failed");
    require(nest.yellow().x == exit + 1 && nest.yellow().y == 20, "New exit used the original entrance's coordinates");
    require(nest.command(exit,20), "New surface hole did not accept a command");
    travel(nest, [&] { return nest.yellow().underground; }, "Newly dug hole failed to re-enter");
    require(nest.yellow().x == 20 && nest.yellow().y == 1, "New hole used the original nest column");
    verifyMarker(world,nest);
}

void checkEntrancePreservesStock() {
    constexpr int column = 20;
    SurfaceWorld world(0x3751);
    Nest nest(world);
    for (int x = column - 2; x <= column + 2; ++x) {
        for (int y = column - 1; y <= column + 1; ++y) {
            if (!world.life(x, y))
                (void)world.putFood(x, y);
        }
    }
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

    const auto entrance = world.entranceX(false, column);
    require(entrance && world.tile(entrance, column) == 0x50 && nest.tile(column, 0) == 0x18,
            "Food-covered entrance was not created as a pair");

    const auto original = world.entranceX(false, 32);
    const auto revision = world.terrainRevision();
    const auto random = world.randomState();
    require(original && world.placeEntrance(false, 32) && world.entranceX(false, 32) == original &&
                world.terrainRevision() == revision && world.randomState() == random,
            "Repeated entrance placement changed the existing link");
}

void checkBlockedEntranceHasNoMouth() {
    constexpr int column = 20;
    SurfaceWorld world(0x3751);
    Nest nest(world);
    for (int x = 1; x < SurfaceWorld::width / 2; ++x) {
        world.setAnt(x, column, 0x10);
    }
    require(nest.command(column, 1, true), "Blocked entrance fixture could not start digging");
    travel(
        nest, [&] { return nest.yellow().x == column && nest.yellow().y == 1; },
        "Blocked entrance fixture did not reach row one");
    require(world.entranceX(false, column) == 0 && nest.tile(column, 0) != 0x18,
            "Failed surface placement left an unpaired nest mouth");
}

void checkCrowdedRockEntrance() {
    constexpr int x = 21, y = 11;
    SurfaceWorld world(0x3751);
    const auto rock = world.tile(x + 1, y);
    require(rock == 0x5b && world.tile(x, y) < 0x10 && world.tile(x, y + 1) < 0x10,
            "Rock fallback fixture lacked a soil center and side landing");
    for (int col = 1; col < SurfaceWorld::width / 2; ++col)
        if (col != x && col != x + 1)
            world.setAnt(col, y, 0x10);
    require(world.placeStartingEntrance(false, y) && world.entranceX(false, y) == x &&
                world.tile(x + 1, y) == rock && !world.life(x, y + 1) &&
                world.tile(x, y + 1) <= 0x53,
            "The entrance fallback changed a rock instead of using the clear side landing");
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
            if (d < distance && world.foundingSiteClear(false, x, y)) {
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
    nest.setAnt(queen.y, 1, Nest::Colony::Black, 0x10);
    require(!nest.digFoundingHole() && !nest.yellow().underground &&
                world.life(queen.x, queen.y) == 0xff && world.tile(queen.x, queen.y) == ground &&
                !world.entranceX(false, queen.y),
            "A blocked founding landing left an unusable hole or lost the queen marker");
    nest.setAnt(queen.y, 1, Nest::Colony::Black, 0);
    require(nest.digFoundingHole() && nest.yellow().underground &&
                world.entranceX(false, queen.y) == queen.x,
            "Clearing the founding landing did not permit a paired entrance");
}

bool clickTile(QuickGame& game, int x, int y, bool alternate) {
    const auto [left,top] = game.viewOrigin();
    game.pan(x - 20 - left, y - 15 - top);
    const auto [actualLeft,actualTop] = game.viewOrigin();
    return game.command((x - actualLeft) * 16 + 8,(y - actualTop) * 16 + 8,alternate);
}

void checkView(const Resources& resources, std::span<const std::uint8_t> sine) {
    constexpr std::uint16_t seed = 0x3751;
    SurfaceWorld world(seed);
    Nest nest(world);
    world.placeStartingFood(sine);
    QuickGame game(resources, seed);
    std::vector<std::uint32_t> frame(QuickGame::width * QuickGame::height);
    const auto [initialLeft,initialTop] = game.viewOrigin();
    const int exitX = (32 - initialLeft) * 16 + 8;
    const int exitY = -initialTop * 16 + 8;
    require(game.command(exitX,exitY,false), "Logical click missed the nest exit");
    for (int tick = 0; tick < 128 && game.underground(); ++tick) game.update(125ms);
    require(!game.underground() && !game.yellow().underground, "View did not follow the ant to the surface");
    game.render(frame);
    const auto [surfaceLeft,surfaceTop] = game.viewOrigin();
    const int reentryX = (world.entranceX(false,32) - surfaceLeft) * 16 + 8;
    const int reentryY = (32 - surfaceTop) * 16 + 8;

    const auto [foodX,foodY] = foodTarget(world, game.yellow());
    require(clickTile(game,foodX,foodY,true), "Logical food pickup click failed");
    for (int tick = 0; tick < 512 && !game.yellow().carryingFood; ++tick) game.update(125ms);
    require(game.yellow().carryingFood && !game.underground(), "Surface click did not pick up food");
    game.render(frame);
    require(clickTile(game,world.entranceX(false,32),32,false), "Logical click missed the drawn surface hole");
    for (int tick = 0; tick < 512 && !game.underground(); ++tick) game.update(125ms);
    require(game.underground() && game.yellow().underground && game.yellow().y == 1,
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
    QuickGame game(resources, 0x3751);
    game.switchView();
    require(!game.underground() && game.yellow().underground,
            "Inspecting the surface moved the player");
    require(clickTile(game,59,49,true), "Tab surface view rejected an across-plane food destination");
    for (int tick = 0; tick < 512 && !game.yellow().carryingFood; ++tick) game.update(125ms);
    require(game.yellow().carryingFood && !game.yellow().underground && !game.underground(),
            "Across-plane command did not climb out, walk, and complete food pickup");

    game.switchView();
    require(game.underground() && !game.yellow().underground, "Inspecting the nest moved the surface ant");
    // A queen may lay in the vacated starting chamber while the player is away.
    // Aim at a free, open tile immediately below the entrance instead.
    int targetX = -1;
    constexpr int targetY = 2;
    for (const int x : {32,31,33}) {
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
    {
        SurfaceWorld surface(0x3751);
        Nest nest(surface);
        require(nest.command(20, 0, true), "Could not dig directly into the grass row");
        for (int i = 0; i < 512 && nest.hasOrder(); ++i)
            nest.step();
        require(nest.tile(20, 0, Nest::Colony::Black) == 0x18 && surface.entranceX(false, 20) != 0,
                "Grass row command did not make a linked entrance");
    }
    checkEntrancePreservesStock();
    checkBlockedEntranceHasNoMouth();
    checkCrowdedRockEntrance();
    checkFoundingRejectsBlockedLanding();
    checkView(resources, *sine);
    checkCrossPlaneView(resources);
}

void checkAllStartingExits() {
    unsigned longest = 0;
    for (unsigned seed = 1; seed <= 0xffff; ++seed) {
        antcolonysim::SurfaceWorld world(static_cast<std::uint16_t>(seed));
        antcolonysim::Nest nest(world);
        const int hole = world.entranceX(false, 32);
        if (!hole || !world.entranceX(true, 32) || !nest.command(32, 0))
            throw std::runtime_error("Missing starting entrance for seed " + std::to_string(seed));
        unsigned turns = 0;
        while (nest.yellow().underground && turns < 128) {
            nest.step();
            ++turns;
        }
        if (nest.yellow().underground || !nest.command(hole, 32))
            throw std::runtime_error("Cannot leave the starting nest for seed " + std::to_string(seed));
        if (turns > longest) longest = turns;
        for (int turn = 0; turn < 128 && !nest.yellow().underground; ++turn) nest.step();
        const auto ant = nest.yellow();
        if (!ant.underground || ant.colony != antcolonysim::Nest::Colony::Black || ant.x != 32 || ant.y != 1)
            throw std::runtime_error("Cannot return to the starting nest for seed " + std::to_string(seed));
    }
    std::cout << "All 65,535 starting seeds have both entrances and a working black-nest round trip. "
              << "Longest exit took " << longest << " turns.\n";
}

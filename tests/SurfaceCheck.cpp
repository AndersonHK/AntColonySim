#include "../foundation/DosSimSave.h"
#include "../foundation/DosSimPoint.h"
#include "../foundation/SurfaceWorld.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <iostream>
#include <stdexcept>
#include <string>

namespace {

struct Snapshot {
    int step;
    std::uint16_t state;
    std::uint64_t terrain;
};

struct Fixture {
    std::uint16_t seed;
    std::array<Snapshot, 5> snapshots;
};

// Ground and RNG checkpoints observed in the supported DOS edition.
constexpr std::array fixtures{
    Fixture{0x3751, {{{0, 0xdbfb, 0xa6496e0551bcb604ull},
                      {1, 0xa1c8, 0x6d6031f835d12298ull},
                      {2, 0xff17, 0x13741af466da47dbull},
                      {4, 0x27a4, 0x1046f1cec654697eull},
                      {8, 0x9b62, 0x9973a0a946f035c0ull}}}},
    Fixture{0x59e9, {{{0, 0x1ba2, 0x9377d145957dfad0ull},
                      {1, 0xdd10, 0x9377d145957dfad0ull},
                      {2, 0xf1d1, 0x5ead7981a9ede0eaull},
                      {4, 0x0e7f, 0xb7fa5623710f59efull},
                      {8, 0x93c9, 0xee8b855a46504719ull}}}},
};

std::uint64_t hashTerrain(const antcolonysim::SurfaceWorld& world)
{
    auto hash = 14695981039346656037ull;
    for (int x = 0; x < antcolonysim::SurfaceWorld::width; ++x) {
        for (int y = 0; y < antcolonysim::SurfaceWorld::height; ++y) {
            hash = (hash ^ world.tile(x, y)) * 1099511628211ull;
            if (world.life(x, y) != 0) {
                throw std::runtime_error("Unexpected LifeA population in first-patch fixture");
            }
        }
    }
    return hash;
}

void verify(const Fixture& fixture)
{
    antcolonysim::SurfaceWorld world(fixture.seed);
    int step = 0;
    for (const auto& expected : fixture.snapshots) {
        while (step < expected.step) {
            world.advanceSowBugs();
            ++step;
        }
        if (world.randomState() != expected.state || hashTerrain(world) != expected.terrain) {
            throw std::runtime_error("Surface checkpoint differs for seed " + std::to_string(fixture.seed) +
                                     " at sow update " + std::to_string(step));
        }
    }
}

void checkProtectedFoodCells() {
    antcolonysim::SurfaceWorld world(0x3751);
    if (world.tile(0, 0) >= 16 || world.putFood(0, 0) || world.foodUnits() != 0)
        throw std::runtime_error("Surface food overlapped the sow bug's initial cell");
    for (int y = 0; y < antcolonysim::SurfaceWorld::height; ++y) {
        for (int x = 0; x < antcolonysim::SurfaceWorld::width; ++x) {
            if (world.tile(x, y) != 0x38)
                continue;
            if (world.putFood(x, y) || world.tile(x, y) != 0x38)
                throw std::runtime_error("Surface food replaced a pit center");
            world.setPitFrame(x, y, 3);
            if (world.putFood(x, y) || world.tile(x, y) != 0x3b || world.foodUnits() != 0)
                throw std::runtime_error("Surface food changed an animated pit or its stock count");
            return;
        }
    }
    throw std::runtime_error("The protected-food fixture was missing a pit");
}

void checkCompleteFoodErase() {
    antcolonysim::SurfaceWorld world(0x3751);
    std::array<std::array<int, 2>, 2> cells{};
    std::size_t next = 0;
    for (int x = 8; x < 40 && next < cells.size(); ++x)
        if (world.tile(x, 20) < 16 && world.editFood(x, 20, false))
            cells[next++] = {x, 20};
    if (next != cells.size())
        throw std::runtime_error("Could not prepare the surface food count fixture");
    const auto [x, y] = cells.front();
    const auto [otherX, otherY] = cells.back();
    if (!world.editFood(x, y, false) || !world.editFood(x, y, false) || world.foodUnits() != 4 ||
        !world.editFood(x, y, true) || world.foodUnits() != 1 || world.tile(x, y) >= 16 ||
        world.tile(otherX, otherY) != 0x48)
        throw std::runtime_error(
            "A food erasure did not remove exactly the target stack from stock");
}

void checkStartingAdultPlacementLimit() {
    constexpr int blackAttempts = 318, redAttempts = 312;
    constexpr int drawsPerSite = 3, casteSetupDraws = 4, perColorCollisionRetries = 49;
    constexpr std::uint8_t existingAdult = 0x16;
    for (const bool occupied : {false, true}) {
        antcolonysim::DosSimSave terrain;
        std::ranges::fill(terrain.record("MapA"), occupied ? std::uint8_t{0} : std::uint8_t{0x51});
        antcolonysim::SurfaceWorld world(0x3751);
        world.readDos(terrain);
        if (occupied) {
            for (int x = 0; x < antcolonysim::SurfaceWorld::width; ++x)
                for (int y = 0; y < antcolonysim::SurfaceWorld::height; ++y)
                    world.setAnt(x, y, existingAdult);
        }

        auto expected = world.random();
        // Blocked terrain consumes one sample. An occupied world uses each color's full retry
        // budget.
        const int samples =
            blackAttempts + redAttempts + (occupied ? perColorCollisionRetries * 2 : 0);
        for (int i = 0; i < casteSetupDraws + drawsPerSite * samples; ++i)
            expected.draw(1);
        world.populateStartingAnts(blackAttempts, redAttempts);
        if (world.randomState() != expected.state())
            throw std::runtime_error(
                "Starting adults did not share one placement retry budget per color");
        for (int x = 0; x < antcolonysim::SurfaceWorld::width; ++x)
            for (int y = 0; y < antcolonysim::SurfaceWorld::height; ++y)
                if (world.life(x, y) != (occupied ? existingAdult : 0))
                    throw std::runtime_error(
                        "Starting adults replaced existing occupants or used blocked terrain");
    }
}

void checkImportedIndoorSurface() {
    constexpr int height = antcolonysim::SurfaceWorld::height;
    antcolonysim::DosSimSave room;
    room.set("TERRAINset", 1);
    antcolonysim::writeDosPoint(room, "CurYardPnt", {0, 9});
    auto map = room.record("MapA");
    map[30 * height + 32] = 2;
    map[31 * height + 32] = 0x1e;
    map[32 * height + 32] = 0x8a;
    room.set("HoleMapB", 32, 32);
    map[33 * height + 32] = 0x90;
    map[34 * height + 32] = 0x91;
    map[35 * height + 32] = 0x74;
    map[4 * height + 10] = 0x30;
    map[4 * height + 11] = 3;
    for (int x = 0; x < antcolonysim::SurfaceWorld::width; ++x)
        map[x * height + 27] = 0x91;
    map[14 * height + 27] = 0;
    map[15 * height + 27] = 0x1f;
    map[112 * height + 27] = 0x66;

    antcolonysim::SurfaceWorld world(0x3751);
    world.readDos(room);
    if (!world.house() || world.dropDirection() != 2 || world.tile(35, 32) != 0x74 ||
        !world.isEntrance(32, 32) || !world.antWalkable(32, 32) || !world.walkable(33, 32) ||
        !world.antWalkable(33, 32) || world.walkable(34, 32) || world.antWalkable(34, 32) ||
        world.foodAt(31, 32) != 3 || world.foodUnits() != 7)
        throw std::runtime_error(
            "Loading an indoor surface changed terrain or used yard tile rules");
    const auto seed = world.randomState();
    world.advanceSowBugs();
    if (world.randomState() != seed || world.tile(0, 0) != 0)
        throw std::runtime_error("A yard sow bug appeared in an imported room");

    world.setAnt(112, 27, 0x90);
    if (!world.placeEntrance(false, 27) || !world.placeEntrance(true, 27) ||
        world.entranceX(false, 27) != 14 || world.entranceX(true, 27) != 112 ||
        !world.isEntrance(14, 27) || !world.isEntrance(112, 27) || world.foodAt(15, 27) != 4 ||
        world.life(112, 27) != 0x90)
        throw std::runtime_error("An indoor mouth was not paired or modified neighboring food");

    for (int stock = 1; stock <= 4; ++stock) {
        if (!world.editFood(30, 32, false) || world.foodAt(30, 32) != stock)
            throw std::runtime_error("An indoor pile did not grow by one ration");
    }
    if (world.editFood(30, 32, false) || world.tile(30, 32) != 0x23)
        throw std::runtime_error("A full indoor pile spilled into a different floor group");
    for (int stock = 3; stock >= 0; --stock) {
        if (!world.takeFood(30, 32) || world.foodAt(30, 32) != stock)
            throw std::runtime_error("Removing an indoor ration changed the wrong stock");
    }
    if (world.tile(30, 32) != 2 || !world.editFood(31, 32, true) || world.tile(31, 32) != 1 ||
        !world.putFood(4, 10) || world.tile(4, 10) != 0x30 || world.foodAt(4, 11) != 1 ||
        world.foodUnits() != 5)
        throw std::runtime_error(
            "Removing or dropping indoor food did not preserve floor and stock");

    world.writeDos(room);
    antcolonysim::SurfaceWorld restored(1);
    restored.readDos(room);
    if (!restored.house() || restored.dropDirection() != 2 || !restored.isEntrance(112, 27) ||
        restored.foodUnits() != 5 || restored.tile(35, 32) != 0x74)
        throw std::runtime_error("The indoor surface did not survive a DOS save and restore");
}

void checkMappedEntrances() {
    using antcolonysim::DosSimSave;
    using antcolonysim::SurfaceWorld;
    DosSimSave save;
    SurfaceWorld world(0x3751);
    world.readDos(save);

    // Founding places a mouth at the ant's actual surface coordinate.
    if (!world.placeEntranceAt(false, 14, 32) || !world.placeEntranceAt(true, 113, 32))
        throw std::runtime_error("The mapping fixture could not found both colony entrances");
    if (!world.putFood(7, 16))
        throw std::runtime_error("The preferred entrance lacked the fixture's food obstacle");

    for (const bool red : {false, true}) {
        if (!world.placeStartingEntrance(red, 48) || !world.placeStartingEntrance(red, 16))
            throw std::runtime_error("The mapped entrance fixture could not open both shafts");
        const int left = world.entranceX(red, 16);
        const int center = world.entranceX(red, 32);
        const int right = world.entranceX(red, 48);
        if (left != (red ? 89 : 6) || center != (red ? 113 : 14) || right != (red ? 120 : 39) ||
            !world.isEntrance(left, 16) || !world.isEntrance(center, 32) || !world.isEntrance(right, 48))
            throw std::runtime_error("New mouths did not follow the founding mouth from left to right");
    }
    if (world.foodAt(7, 16) != 1 || world.foodUnits() != 1)
        throw std::runtime_error("The mapped entrance destroyed the food at its preferred location");

    world.writeDos(save);
    SurfaceWorld restored(1);
    restored.readDos(save);
    for (const bool red : {false, true}) {
        const auto revision = restored.terrainRevision();
        const auto rng = restored.randomState();
        for (const int column : {16, 32, 48}) {
            if (!restored.placeStartingEntrance(red, column) ||
                restored.entranceX(red, column) != world.entranceX(red, column))
                throw std::runtime_error("Reloading or reopening a shaft moved its mapped mouth");
        }
        if (restored.lastEntranceColumn(red) != 16 || restored.terrainRevision() != revision ||
            restored.randomState() != rng)
            throw std::runtime_error("Reopening an existing mouth modified the restored surface");
    }

    DosSimSave older;
    older.set("HoleMapB", 40, 16);
    older.set("HoleMapB", 18, 48);
    older.set("MapA", 0x50, 40 * SurfaceWorld::height + 16);
    older.set("MapA", 0x50, 18 * SurfaceWorld::height + 48);
    restored.readDos(older);
    if (!restored.placeStartingEntrance(false, 32) || restored.entranceX(false, 32) != 32 ||
        restored.entranceX(false, 16) != 40 || restored.entranceX(false, 48) != 18)
        throw std::runtime_error("A new mouth moved existing DOS links laid out in a different order");
}

} // namespace

void checkSurface()
{
    for (const auto& fixture : fixtures) verify(fixture);
    checkProtectedFoodCells();
    checkCompleteFoodErase();
    checkStartingAdultPlacementLimit();
    checkImportedIndoorSurface();
    checkMappedEntrances();
    std::cout << "Verified first-yard terrain and RNG state at 10 surface checkpoints.\n";
}

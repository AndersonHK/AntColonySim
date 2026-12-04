#include "../foundation/DosSimSave.h"
#include "../foundation/DosSimPoint.h"
#include "../foundation/Footprint.h"
#include "../foundation/SurfaceWorld.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <iostream>
#include <stdexcept>
#include <string>

namespace {

constexpr antcolonysim::Footprint mound = antcolonysim::Footprint::centeredSquare({20, 20}, 1);
static_assert(mound.overlaps(antcolonysim::Footprint{{21, 21}, 2, 1}));
static_assert(!mound.overlaps(antcolonysim::Footprint{{22, 21}, 2, 1}));
static_assert(mound.cellAt(mound.indexOf({19, 21})) == antcolonysim::GridPoint{19, 21});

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

void checkEntranceFootprints() {
    using antcolonysim::DosSimSave;
    using antcolonysim::GridPoint;
    using antcolonysim::SurfaceWorld;
    constexpr auto offset = [](int x, int y) { return x * SurfaceWorld::height + y; };
    SurfaceWorld world(0x3751);

    DosSimSave founding;
    founding.set("HoleMapB", 63, 32);
    founding.set("MapA", 0x50, offset(63, 32));
    // The imported center has no border tiles. The founding mound would share its corner.
    world.readDos(founding);
    const auto foundingRevision = world.terrainRevision();
    const auto foundingTerrain = hashTerrain(world);
    if (world.foundingSiteClear(true, 65, 34) || world.placeEntranceAt(true, 65, 34) ||
        world.entrance(true, 32) || world.terrainRevision() != foundingRevision ||
        hashTerrain(world) != foundingTerrain)
        throw std::runtime_error("Founding overlapped a black mound across the colony boundary");
    if (!world.placeEntranceAt(true, 66, 34) || world.entrance(true, 2) != GridPoint{66, 34} ||
        !world.isEntrance(66, 34))
        throw std::runtime_error("Founding rejected a mound three columns away");

    for (const auto place : {&SurfaceWorld::placeStartingEntrance, &SurfaceWorld::placeEntrance,
                             &SurfaceWorld::placeDugEntrance}) {
        DosSimSave excavation;
        auto map = excavation.record("MapA");
        std::ranges::fill(map, std::uint8_t{0x68});
        for (int x = 61; x <= 63; ++x)
            for (int y = 30; y <= 32; ++y)
                map[offset(x, y)] = 0;
        map[offset(60, 31)] = 0x4a;
        map[offset(64, 29)] = 0x50;
        excavation.set("HoleMapR", 64, 29);
        world.readDos(excavation);
        const auto excavationRevision = world.terrainRevision();
        const auto excavationTerrain = hashTerrain(world);
        if ((world.*place)(false, 62) || world.entrance(false, 62) ||
            world.terrainRevision() != excavationRevision || hashTerrain(world) != excavationTerrain ||
            world.foodAt(60, 31) != 3 || world.foodUnits() != 3)
            throw std::runtime_error("A mapped mouth overlapped a red mound or changed surface stock");

        map[offset(64, 29)] = 0x68;
        excavation.set("HoleMapR", 0, 29);
        world.readDos(excavation);
        if (!(world.*place)(false, 62) || world.entrance(false, 62) != GridPoint{62, 31} ||
            world.foodAt(60, 31) != 3 || world.foodUnits() != 3)
            throw std::runtime_error("The clear mapped site was rejected or changed surface stock");
    }

    // A clear center is insufficient if a twig, pit rim, or rock occupies a mound corner.
    for (const auto art : {0x24, 0x30, 0x5b}) {
        DosSimSave scenery;
        auto map = scenery.record("MapA");
        std::ranges::fill(map, std::uint8_t{0x68});
        for (int x = 39; x <= 42; ++x)
            for (int y = 19; y <= 21; ++y)
                map[offset(x, y)] = 0;
        map[offset(41, 19)] = static_cast<std::uint8_t>(art);
        world.readDos(scenery);
        const auto before = hashTerrain(world);
        if (world.placeStartingEntrance(false, 40) || world.placeEntranceAt(false, 40, 20) ||
            hashTerrain(world) != before || world.entrance(false, 40))
            throw std::runtime_error("A mound stamped over part of an existing surface object");
    }

    DosSimSave room;
    room.set("TERRAINset", 1);
    world.readDos(room);
    if (!world.placeEntranceAt(false, 62, 32) || !world.placeEntranceAt(true, 65, 33) ||
        !world.isEntrance(62, 32) || !world.isEntrance(65, 33))
        throw std::runtime_error("Neighboring one-tile indoor openings could not coexist");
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
    map[64 * height + 32] = 0x8a;
    room.set("HoleMapB", 64, 32);
    map[33 * height + 32] = 0x90;
    map[34 * height + 32] = 0x91;
    map[35 * height + 32] = 0x74;
    map[4 * height + 10] = 0x30;
    map[4 * height + 11] = 3;
    for (int x = 0; x < antcolonysim::SurfaceWorld::width; ++x)
        map[x * height + 27] = 0x91;
    map[27 * height + 27] = 0;
    map[91 * height + 27] = 0x66;
    map[56 * height + 27] = 0x1f;

    antcolonysim::SurfaceWorld world(0x3751);
    world.readDos(room);
    if (!world.house() || world.dropDirection() != 2 || world.tile(35, 32) != 0x74 ||
        !world.isEntrance(64, 32) || !world.antWalkable(64, 32) || !world.walkable(33, 32) ||
        !world.antWalkable(33, 32) || world.walkable(34, 32) || world.antWalkable(34, 32) ||
        world.foodAt(31, 32) != 3 || world.foodUnits() != 7)
        throw std::runtime_error(
            "Loading an indoor surface changed terrain or used yard tile rules");
    const auto seed = world.randomState();
    world.advanceSowBugs();
    if (world.randomState() != seed || world.tile(0, 0) != 0)
        throw std::runtime_error("A yard sow bug appeared in an imported room");

    world.setAnt(91, 27, 0x90);
    world.random() = antcolonysim::GameRandom(13); // First row draw is 27.
    const bool openedBlack = world.placeEntrance(false, 27);
    world.random() = antcolonysim::GameRandom(13);
    if (!openedBlack || !world.placeEntrance(true, 27) ||
        world.entranceX(false, 27) != 27 || world.entranceX(true, 27) != 91 ||
        !world.isEntrance(27, 27) || !world.isEntrance(91, 27) || world.foodAt(56, 27) != 4 ||
        world.life(91, 27) != 0x90)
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
    if (!restored.house() || restored.dropDirection() != 2 || !restored.isEntrance(91, 27) ||
        restored.foodUnits() != 5 || restored.tile(35, 32) != 0x74)
        throw std::runtime_error("The indoor surface did not survive a DOS save and restore");
}

void checkMappedEntrances() {
    using antcolonysim::DosSimSave;
    using antcolonysim::GridPoint;
    using antcolonysim::SurfaceWorld;
    DosSimSave save;
    SurfaceWorld world(0x3751);
    world.readDos(save);

    if (!world.placeEntranceAt(false, 16, 37) || !world.placeEntranceAt(true, 80, 42) ||
        world.entrance(false, 16) != GridPoint{16, 37} || world.entrance(true, 16) != GridPoint{80, 42})
        throw std::runtime_error("Founding did not map into each colony's own half");
    if (!world.placeDugEntrance(false, 62) || !world.placeDugEntrance(true, 1) ||
        world.entranceX(false, 62) != 62 || world.entranceX(true, 1) != 65)
        throw std::runtime_error("Innermost black and red mound positions crossed");
    if (world.placeDugEntrance(false, 0) || world.placeDugEntrance(true, 63))
        throw std::runtime_error("An entrance was placed outside the usable nest columns");
    world.writeDos(save);
    if (save.get("HoleMapB", 16) != 37 || save.get("HoleMapR", 16) != 42)
        throw std::runtime_error("Entrance bytes did not store the surface rows");
    world.readDos(save);
    if (world.entrance(false, 16) != GridPoint{16, 37} || world.entrance(true, 16) != GridPoint{80, 42})
        throw std::runtime_error("Reloading changed shifted entrance rows");
}

} // namespace

void checkSurface()
{
    for (const auto& fixture : fixtures) verify(fixture);
    checkProtectedFoodCells();
    checkCompleteFoodErase();
    checkEntranceFootprints();
    checkStartingAdultPlacementLimit();
    checkImportedIndoorSurface();
    checkMappedEntrances();
    std::cout << "Verified first-yard terrain and RNG state at 10 surface checkpoints.\n";
}

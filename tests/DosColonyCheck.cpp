#include "ColonySimulation.h"
#include "DosSimSave.h"

#include <stdexcept>
#include <string>

namespace {
using namespace antcolonysim;
using Side = Nest::Colony;

void require(bool condition, const char *message) {
    if (!condition)
        throw std::runtime_error(message);
}

void slot(DosSimSave &save, std::string_view list, std::size_t index, GridPoint at, int type,
          int mode, int status = 0) {
    save.set(std::string(list) + "X", at.x, index);
    save.set(std::string(list) + "Y", at.y, index);
    save.set(std::string(list) + "T", type, index);
    save.set(std::string(list) + "M", mode, index);
    save.set(std::string(list) + "S", status, index);
}

struct World {
    SurfaceWorld surface{42};
    Nest nest{surface, Nest::Start{0, 0, false}};
    ColonySimulation colony{surface, nest, {}, GameMode::Experimental};

    World() {
        for (int x = 8; x <= 14; ++x)
            nest.excavate(x, 8, Side::Black);
    }
};

void verifyLife(const World &world) {
    const auto &black = world.colony.census(Side::Black);
    const auto &red = world.colony.census(Side::Red);
    require(black.queenAlive && world.colony.queen(Side::Black) == GridPoint{12, 8} &&
                world.nest.life(11, 8, Side::Black) == 0x6a,
            "The DOS queen pair did not restore to the black nest");
    require(black.eggs == 4 && black.carriedBrood == 1 && red.eggs == 1 &&
                world.colony.carriedBroodStage(Side::Black, {9, 8}) == 3 &&
                world.nest.life(14, 8, Side::Black) == 0x84,
            "A carried or off-plane DOS egg was lost or moved across planes");
    require(red.workers == 2 && world.surface.life(90, 45) == 0x9a &&
                world.nest.life(13, 8, Side::Black) == 0x9a,
            "A foreign DOS ant lost its physical plane or its colony identity");
    require(world.surface.life(30, 20) == 4 && world.surface.life(50, 20) == 0x62 &&
                world.surface.life(49, 20) == 0x6a,
            "Unmanaged surface life did not restore as visible legacy records");
    require(world.colony.scent(Side::Black, false, 12, 8) == 207 &&
                world.colony.automaticNursing() &&
                world.colony.allocation(false) == ColonySimulation::Weights{100, 0, 0},
            "DOS colony controls or column-major scent layout were misread");
}

bool hasLifeMode(const DosSimSave &save, std::string_view list, GridPoint at, int mode) {
    const auto name = std::string(list);
    const auto x = save.record(name + "X");
    const auto y = save.record(name + "Y");
    const auto types = save.record(name + "T");
    const auto modes = save.record(name + "M");
    for (std::size_t i = 0; i < types.size(); ++i)
        if (types[i] && x[i] == at.x && y[i] == at.y && modes[i] == mode)
            return true;
    return false;
}

void checkDepartureAndRaiderModes() {
    DosSimSave input;
    input.set("ListIndexA", 2);
    input.set("ListIndexB", 1);
    slot(input, "Alist", 0, {60, 35}, 0xb2, 7);
    slot(input, "Alist", 1, {65, 35}, 0x22, 16);
    slot(input, "Blist", 0, {10, 8}, 0x42, 15);
    World world;
    world.colony.readDos(input);
    DosSimSave output;
    world.colony.writeDos(output);
    require(hasLifeMode(output, "Alist", {60, 35}, 7) &&
                hasLifeMode(output, "Alist", {65, 35}, 16) &&
                hasLifeMode(output, "Blist", {10, 8}, 15),
            "A surface attacker or breeder departure lost its DOS behavior classification");
}

bool hasLifeRecord(const DosSimSave &save, std::string_view list, GridPoint at, int type,
                   int mode, int status) {
    const std::string name(list);
    const auto x = save.record(name + "X");
    const auto y = save.record(name + "Y");
    const auto types = save.record(name + "T");
    const auto modes = save.record(name + "M");
    const auto states = save.record(name + "S");
    for (std::size_t i = 0; i < types.size(); ++i)
        if (types[i] == type && x[i] == at.x && y[i] == at.y && modes[i] == mode &&
            states[i] == status)
            return true;
    return false;
}

void checkContextualActorModes() {
    DosSimSave input;
    input.set("ListIndexA", 4);
    input.set("ListIndexB", 7);
    input.set("ListIndexR", 3);
    // Status holds the primary life type while the map shows the fight overlay.
    slot(input, "Alist", 0, {75, 30}, 0xf2, 10, 0xb2);
    slot(input, "Alist", 1, {60, 35}, 0xb2, 7);
    slot(input, "Alist", 2, {57, 30}, 0x1a, 3);
    slot(input, "Alist", 3, {255, 255}, 0xff, 0);
    slot(input, "Blist", 0, {8, 8}, 0x0a, 1, 4);
    slot(input, "Blist", 1, {9, 8}, 0x12, 4);
    slot(input, "Blist", 2, {10, 8}, 0x92, 2);
    slot(input, "Blist", 3, {11, 8}, 0x92, 7);
    slot(input, "Blist", 4, {12, 8}, 0x9a, 3);
    slot(input, "Blist", 5, {13, 8}, 0x12, 2);
    slot(input, "Blist", 6, {14, 8}, 0x62, 9);
    slot(input, "Rlist", 0, {8, 8}, 0xca, 5);
    slot(input, "Rlist", 1, {9, 8}, 0x32, 2);
    slot(input, "Rlist", 2, {10, 8}, 0x32, 7);

    World world;
    for (int x = 8; x <= 10; ++x)
        world.nest.excavate(x, 8, Side::Red);
    world.colony.readDos(input);
    require(!world.colony.census(Side::Black).queenAlive &&
                world.colony.carriedBroodStage(Side::Black, {8, 8}) == 4 &&
                world.colony.census(Side::Red).soldiers == 3,
            "A blocked queen pair, brood cargo or former fighter was restored incorrectly");
    DosSimSave output;
    world.colony.writeDos(output);
    require(output.get("ListIndexA") == 3 &&
                hasLifeRecord(output, "Alist", {75, 30}, 0xb2, 2, 0) &&
                hasLifeRecord(output, "Alist", {60, 35}, 0xb2, 7, 0) &&
                hasLifeRecord(output, "Alist", {57, 30}, 0x1a, 3, 0),
            "A fighter overlay, attacker, food return or yellow placeholder changed role");
    require(hasLifeRecord(output, "Blist", {8, 8}, 0x0a, 1, 4) &&
                hasLifeRecord(output, "Blist", {12, 8}, 0x9a, 3, 0) &&
                hasLifeRecord(output, "Blist", {14, 8}, 0x62, 9, 0),
            "Carried brood, stolen food or a dormant queen head changed on export");
    require(hasLifeRecord(output, "Blist", {9, 8}, 0x12, 4, 0),
            "A saved underground digger lost its DOS duty");
    require(hasLifeRecord(output, "Blist", {10, 8}, 0x92, 2, 0) &&
                hasLifeRecord(output, "Blist", {11, 8}, 0x92, 7, 0) &&
                hasLifeRecord(output, "Rlist", {9, 8}, 0x32, 2, 0) &&
                hasLifeRecord(output, "Rlist", {10, 8}, 0x32, 7, 0),
            "A foreign ant withdrawing without cargo resumed advancing after load");
    require(hasLifeRecord(output, "Rlist", {8, 8}, 0xca, 5, 0),
            "A red soldier lost its soil cargo or outgoing duty");
    World restored;
    for (int x = 8; x <= 10; ++x)
        restored.nest.excavate(x, 8, Side::Red);
    restored.colony.readDos(output);
    DosSimSave reencoded;
    restored.colony.writeDos(reencoded);
    require(reencoded == output, "The contextual actor slots were unstable on a second export");
}

void checkPartialCaterpillar() {
    World original;
    DosSimSave saved;
    original.surface.writeDos(saved);
    // A DOS animal can have entered only partway across an edge.
    saved.set("PillarState", 1);
    saved.set("PillarX", 1);
    saved.set("PillarY", 18);
    saved.set("PillarSeg", 1);
    saved.set("PillDir", 1);
    saved.set("PillarMap", 4, 0);
    saved.set("PillarMap", 0x49, 1);
    auto map = saved.record("MapA");
    map[18] = 0x6a;
    map[SurfaceWorld::height + 18] = 0x6b;

    World restored;
    restored.surface.readDos(saved);
    restored.colony.readDos(saved);
    const auto *animal = restored.colony.caterpillar();
    require(animal && animal->body() == Caterpillar::Body{{1, 18}, {0, 18}} &&
                animal->heading() == GridDirection::East,
            "The DOS edge caterpillar did not regain its visible body");
    require(restored.surface.tile(0, 18) == 4 && restored.surface.tile(1, 18) == 0x49 &&
                restored.surface.foodUnits() == 2 &&
                restored.surface.life(0, 18) == ColonySimulation::caterpillarMarker &&
                restored.surface.life(1, 18) == ColonySimulation::caterpillarMarker,
            "The DOS animal's overlay did not restore backing terrain and food");
    restored.surface.writeDos(saved);
    restored.colony.writeDos(saved);
    require(saved.get("PillarX") == 1 && saved.get("PillDir") == 1 && saved.get("PillarSeg") == 1 &&
                saved.get("PillarMap", 1) == 0x49 &&
                saved.record("MapA")[18] == 0x6a &&
                saved.record("MapA")[SurfaceWorld::height + 18] == 0x6b,
            "Re-export changed a representable partial DOS animal");
}
} // namespace

void checkDosColony() {
    DosSimSave save;
    save.set("ListIndexA", 1000);
    save.set("ListIndexB", 500);
    save.set("HealthB", 87);
    save.set("HealthR", 76);
    save.set("ModeAuto", 1);
    save.set("modeLevels", 0xffff, 0);
    save.set("PherMapBN", 207, 6 * 32 + 4);
    save.set("TotalEggsLaidB", 4);
    slot(save, "Alist", 0, {30, 20}, 4, 8);
    slot(save, "Alist", 1, {50, 20}, 0x62, 9);
    slot(save, "Alist", 2, {49, 20}, 0x6a, 9);
    slot(save, "Alist", 100, {255, 255}, 0, 4);
    slot(save, "Alist", 999, {90, 45}, 0x9a, 3);
    slot(save, "Blist", 0, {12, 8}, 0x62, 9);
    slot(save, "Blist", 1, {11, 8}, 0x6a, 9);
    slot(save, "Blist", 2, {10, 8}, 2, 8);
    slot(save, "Blist", 3, {10, 8}, 5, 8);
    slot(save, "Blist", 4, {9, 8}, 0x0a, 1, 3);
    slot(save, "Blist", 5, {14, 8}, 0x84, 8);
    slot(save, "Blist", 499, {13, 8}, 0x9a, 3);

    World first;
    first.colony.readDos(save);
    first.colony.rebuildDosRoutes();
    verifyLife(first);
    DosSimSave compact;
    first.colony.writeDos(compact);
    require(compact.get("ListIndexA") == 4 && compact.get("ListIndexB") == 7,
            "Export retained dead holes or lost live entries at the capacity boundary");

    World second;
    second.colony.readDos(compact);
    second.colony.rebuildDosRoutes();
    verifyLife(second);
    DosSimSave roundTrip;
    second.colony.writeDos(roundTrip);
    require(compact == roundTrip, "The normalized colony records were unstable on a second export");

    auto invalid = save;
    invalid.set("ListIndexA", 1001);
    bool rejected = false;
    try {
        second.colony.readDos(invalid);
    } catch (const std::runtime_error &) {
        rejected = true;
    }
    require(rejected, "The DOS colony importer accepted an oversized roster");
    verifyLife(second);
    checkDepartureAndRaiderModes();
    checkContextualActorModes();
    checkPartialCaterpillar();
}

#include "ColonySimulation.h"
#include "DosSimSave.h"

#include <algorithm>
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

    void load(const DosSimSave &save) {
        surface.readDos(save);
        nest.readDos(save);
        colony.readDos(save);
        nest.restoreDosPlayerMarker();
        colony.rebuildDosRoutes();
    }

    DosSimSave save() const {
        DosSimSave save;
        save.set("GameTime", static_cast<int>(colony.turns()));
        surface.writeDos(save);
        nest.writeDos(save);
        colony.writeDos(save);
        return save;
    }
};

std::size_t mapCell(GridPoint at) {
    return static_cast<std::size_t>(at.x * SurfaceWorld::height + at.y);
}

void checkWorkerStarvation() {
    constexpr GridPoint fedWorker{10, 20}, nursingWorker{18, 30}, breeder{25, 24},
                        emptySoldier{70, 20}, loadedSoldier{70, 50}, foreignCarrier{40, 38};
    World world;
    auto save = world.save();
    save.set("SpidOn", 0);
    for (const auto map : {"MapB", "MapR"})
        std::ranges::fill(save.record(map), std::uint8_t{0x4e});
    std::ranges::fill(save.record("MapA"), std::uint8_t{0x54});
    const auto floor = [&](const char *map, GridPoint at) {
        save.set(map, 0, at.x * SurfaceWorld::height + at.y);
    };
    for (const auto at : {fedWorker, nursingWorker, foreignCarrier})
        floor("MapB", at);
    floor("MapR", breeder);
    for (const auto at : {emptySoldier, loadedSoldier})
        floor("MapA", at);
    save.set("ListIndexA", 2);
    save.set("ListIndexB", 3);
    save.set("ListIndexR", 1);
    slot(save, "Blist", 0, fedWorker, 0x12, 2);
    slot(save, "Blist", 1, nursingWorker, 0x0a, 1, 4);
    slot(save, "Blist", 2, foreignCarrier, 0x9a, 3);
    slot(save, "Rlist", 0, breeder, 0xa2, 2);
    slot(save, "Alist", 0, emptySoldier, 0xb2, 2);
    slot(save, "Alist", 1, loadedSoldier, 0xba, 3);

    world.load(save);
    auto &colony = world.colony;
    require(colony.census(Side::Black).adults() == 2 && colony.census(Side::Red).adults() == 4 &&
                colony.census(Side::Black).carriedBrood == 1,
            "The starvation fixture did not restore the intended mobile ant roster");

    // The first empty tick counts toward the 100-tick grace period.
    constexpr unsigned turnsUntilEmpty =
        (Nourishment::maximumReserve + Nourishment::basalCostPerTurn - 1) / Nourishment::basalCostPerTurn;
    constexpr unsigned deadline = turnsUntilEmpty + 99;
    for (unsigned tick = 1; tick < deadline; ++tick)
        colony.step();
    require(colony.encounters().deaths == 0 && colony.encounters().mobileCargoMeals == 0 &&
                world.nest.adultAt(fedWorker.x, fedWorker.y, Side::Black) != 0 &&
                world.nest.adultAt(breeder.x, breeder.y, Side::Red) == 0xa2 &&
                world.surface.life(emptySoldier.x, emptySoldier.y) == 0xb2 &&
                world.surface.life(loadedSoldier.x, loadedSoldier.y) == 0xba,
            "An isolated worker died, moved, or spent physical cargo before its starvation deadline");

    const auto savedAtDeadline = world.save();
    World restored;
    restored.load(savedAtDeadline);
    restored.colony.step();
    require(restored.colony.census(Side::Black).adults() == 2 &&
                restored.colony.census(Side::Red).adults() == 4 &&
                restored.colony.encounters().mobileAntStarvations == 0,
            "Restoring an ordinary DOS ant carried over a native starvation deadline");

    require(world.nest.storeFood(fedWorker.x, fedWorker.y, Side::Black),
            "Could not supply a real meal on the worker's final grace turn");
    colony.step();
    const auto &black = colony.census(Side::Black);
    const auto &red = colony.census(Side::Red);
    const auto &events = colony.encounters();
    require(black.adults() == 1 && black.eaten == 1 && !black.food &&
                world.nest.adultAt(fedWorker.x, fedWorker.y, Side::Black) != 0 &&
                !world.nest.adultAt(nursingWorker.x, nursingWorker.y, Side::Black) &&
                black.broodLost == 1 && !black.carriedBrood && !black.eggs,
            "Starvation lost the rescue meal or retained a dead nurse or its brood");
    require(red.adults() == 2 && !red.eaten && !world.nest.adultAt(breeder.x, breeder.y, Side::Red) &&
                !world.surface.life(emptySoldier.x, emptySoldier.y) &&
                world.surface.life(loadedSoldier.x, loadedSoldier.y) == 0xb2 &&
                world.nest.adultAt(foreignCarrier.x, foreignCarrier.y, Side::Black) == 0x92 &&
                events.mobileCargoMeals == 2 && events.raidCargoLost == 1 && !events.raidDeposits,
            "Off-plane starvation or cargo rescue failed to update its actual occupancy and stock");
    require(black.casualties == 1 && red.casualties == 2 && events.mobileAntStarvations == 3 &&
                events.deaths == 3 && !black.fightsWon && !red.fightsWon,
            "Mobile starvation was wrongly scored as combat or counted more than once");
    require(colony.corpseAt({nursingWorker.x, nursingWorker.y, CombatPlane::BlackNest}) ==
                    AntCorpse::Black &&
                colony.corpseAt({breeder.x, breeder.y, CombatPlane::RedNest}) == AntCorpse::Red &&
                colony.corpseAt({emptySoldier.x, emptySoldier.y, CombatPlane::Surface}) ==
                    AntCorpse::Red &&
                !colony.corpseAt({breeder.x, breeder.y, CombatPlane::BlackNest}) &&
                !colony.corpseAt({loadedSoldier.x, loadedSoldier.y, CombatPlane::Surface}) &&
                !world.surface.tile(emptySoldier.x, emptySoldier.y),
            "A starvation corpse changed the terrain or used the wrong plane, color, or ant");

    require(world.nest.storeFood(nursingWorker.x, nursingWorker.y, Side::Black),
            "A starvation corpse blocked food storage");
    const auto afterStarvation = world.save();
    require(afterStarvation.get("MapA", mapCell(emptySoldier)) == 0x14 + corpsePoseAt(emptySoldier) &&
                afterStarvation.get("MapR", mapCell(breeder)) == 0x0c + corpsePoseAt(breeder) &&
                afterStarvation.get("MapB", mapCell(nursingWorker)) == 0x10,
            "DOS corpse export omitted ordinary floor or replaced a real food pile");
    restored.load(afterStarvation);
    require(restored.colony.corpseAt({emptySoldier.x, emptySoldier.y, CombatPlane::Surface}) ==
                    AntCorpse::Red && !restored.surface.tile(emptySoldier.x, emptySoldier.y) &&
                restored.colony.corpseAt({breeder.x, breeder.y, CombatPlane::RedNest}) ==
                    AntCorpse::Red && !restored.nest.tile(breeder.x, breeder.y, Side::Red) &&
                restored.nest.foodUnits(Side::Black) == 1,
            "DOS corpse overlays, ordinary floor or protected food stock did not restore after export");
    colony.step();
    require(black.adults() == 1 && red.adults() == 2 && events.mobileAntStarvations == 3,
            "Rescued ants failed to reset their starvation grace");
}

void checkCorpseDecay() {
    constexpr CombatPosition surface{70, 20, CombatPlane::Surface};
    constexpr CombatPosition blackNest{18, 30, CombatPlane::BlackNest};
    constexpr CombatPosition redNest{25, 24, CombatPlane::RedNest};
    World world;
    auto save = world.save();
    save.set("SpidOn", 0);
    save.set("GameTime", 1200);
    save.set("MeMode", 0);
    save.set("MeHealth", 1);
    save.set("MeType", 0x10);
    save.set("MePlane", 2);
    save.set("MeLocX", blackNest.x);
    save.set("MeLocY", blackNest.y);
    std::ranges::fill(save.record("MapA"), std::uint8_t{0x54});
    const auto surfaceCell = mapCell({surface.x, surface.y});
    const auto blackCell = mapCell({blackNest.x, blackNest.y});
    const auto redCell = mapCell({redNest.x, redNest.y});
    save.set("MapA", 0x16, surfaceCell);
    save.set("MapB", 0x0f, blackCell);
    save.set("MapR", 0x09, redCell);
    save.set("ListIndexA", 2);
    slot(save, "Alist", 0, {surface.x, surface.y}, 0xa2, 2);
    slot(save, "Alist", 1, {surface.x, surface.y}, 4, 8);
    world.load(save);

    auto &colony = world.colony;
    const auto appearance = colony.corpseAppearanceAt(surface);
    const auto roundTrip = world.save();
    require(appearance && appearance->color == AntCorpse::Red && appearance->pose == 2 &&
                colony.corpseAt(blackNest) == AntCorpse::Red &&
                colony.corpseAt(redNest) == AntCorpse::Black &&
                roundTrip.get("MapA", surfaceCell) == 0x16 && roundTrip.get("MapB", blackCell) == 0x0f &&
                roundTrip.get("MapR", redCell) == 0x09,
            "Import changed the color, plane or pose of a DOS corpse");
    require(world.surface.putFood(surface.x, surface.y),
            "A corpse imported from DOS still blocked food placement on its floor");

    constexpr auto lifetime = ColonySimulation::corpseLifetimeTurns;
    const auto originalExpiry = colony.turns() + lifetime;
    while (!colony.encounters().playerStarvations && colony.turns() < originalExpiry)
        colony.step();
    require(colony.turns() < originalExpiry && colony.corpseAt(blackNest) == AntCorpse::Yellow,
            "The starvation fixture failed to replace the corpse on the yellow ant's tile");
    const auto replacementExpiry = colony.turns() + lifetime;
    const auto advanceTo = [&](unsigned turn) {
        while (colony.turns() < turn)
            colony.step();
    };
    advanceTo(originalExpiry - 1);
    require(colony.corpseAt(surface) && colony.corpseAt(redNest), "A corpse expired a tick early");
    advanceTo(originalExpiry);
    require(!colony.corpseAt(surface) && !colony.corpseAt(redNest) &&
                colony.corpseAt(blackNest) == AntCorpse::Yellow &&
                world.surface.tile(surface.x, surface.y) == 0x48 &&
                (world.surface.life(surface.x, surface.y) & 0xf8) == 0xa0 &&
                world.surface.broodAt(surface.x, surface.y) == 4,
            "Corpse decay erased a replacement corpse, food, adult or brood on the same tile");
    advanceTo(replacementExpiry - 1);
    require(colony.corpseAt(blackNest) == AntCorpse::Yellow, "The replacement corpse expired a tick early");
    advanceTo(replacementExpiry);
    const auto cleared = world.save();
    require(!colony.corpseAt(blackNest) && cleared.get("MapB", blackCell) == 0 &&
                cleared.get("MapR", redCell) == 0 && cleared.get("MapA", surfaceCell) == 0x48,
            "Expired corpses persisted in DOS terrain or changed its underlying tiles");

    auto indoor = world.save();
    indoor.set("TERRAINset", 1);
    indoor.set("MeMode", 2);
    indoor.set("ListIndexA", 0);
    indoor.set("MapA", 0x13, surfaceCell);
    world.load(indoor);
    require(world.surface.house() && world.surface.tile(surface.x, surface.y) == 2 &&
                colony.corpseAt(surface) == AntCorpse::Red && world.save().get("MapA", surfaceCell) == 0x13,
            "An indoor DOS corpse lost its underlying floor type or corpse tile");
    advanceTo(colony.turns() + lifetime);
    require(!colony.corpseAt(surface) && world.surface.tile(surface.x, surface.y) == 2,
            "An indoor corpse failed to decay to its original floor");
}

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
    require(world.surface.broodAt(30, 20) == 4 && world.surface.life(30, 20) == 0 &&
                world.surface.life(50, 20) == 0x62 &&
                world.surface.life(49, 20) == 0x6a,
            "Unmanaged surface life did not restore as visible legacy records");
    require(world.colony.scent(Side::Black, false, 12, 8) == 414 &&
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
    constexpr std::array fields{"PherMapA", "PherMapBN", "PherMapBT", "PherMapRN", "PherMapRT"};
    for (std::size_t channel = 0; channel < fields.size(); ++channel) {
        auto raw = save.record(fields[channel]);
        for (std::size_t i = 0; i < raw.size(); ++i)
            raw[i] = static_cast<std::uint8_t>((i + 37 * channel) % 256);
    }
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
    for (const auto field : fields)
        require(std::ranges::equal(save.record(field), compact.record(field)),
                "A DOS pheromone channel changed bytes on load and save");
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
    checkWorkerStarvation();
    checkCorpseDecay();
}

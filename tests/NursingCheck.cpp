#include "ColonySimulation.h"
#include "DosSimSave.h"
#include "QuickGame.h"
#include "Resources.h"

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <optional>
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

struct Nursery {
    SurfaceWorld surface{7};
    Nest nest{surface, Nest::Start{0, 0, false}};
    ColonySimulation colony;

    explicit Nursery(int stage = 4, bool olderNearby = false, int caste = 0x10, int cycle = 2,
                     std::uint8_t floorTile = 0, GridDirection heading = GridDirection::East)
        : colony(surface, nest, {}, GameMode::Experimental) {
        DosSimSave save;
        save.set("MeMode", 2);
        save.set("SpidOn", 0);
        save.set("GameTime", cycle);
        save.set("Cycle", cycle);
        save.set("HealthB", 100);
        auto floor = save.record("MapB");
        std::ranges::fill(floor, std::uint8_t{0x2e});
        for (int x = 24; x <= 38; ++x)
            for (int y = 6; y <= 13; ++y)
                floor[static_cast<std::size_t>(x * Nest::height + y)] = floorTile;
        const auto append = [&](std::size_t slot, GridPoint at, int type, int mode) {
            save.set("BlistX", at.x, slot);
            save.set("BlistY", at.y, slot);
            save.set("BlistT", type, slot);
            save.set("BlistM", mode, slot);
        };
        save.set("ListIndexB", olderNearby ? 5 : 4);
        append(0, {34, 8}, 0x62, 9);
        append(1, {33, 8}, 0x6a, 9);
        append(2, {stage == 1 ? 31 : 29, 8}, caste + static_cast<int>(heading), 1);
        append(3, {32, 8}, stage, 8);
        if (olderNearby)
            append(4, {31, 7}, 6, 8);
        nest.readDos(save);
        colony.readDos(save);
        colony.setAllocation(false, {0, 0, 100});
    }

    const ColonyCensus &census() const {
        return colony.census(Side::Black);
    }
};

struct BroodTrace {
    GridPoint at;
    int stage;
};

bool isNestCell(GridPoint at) {
    return at.x >= 0 && at.x < Nest::width && at.y > 0 && at.y < Nest::height;
}

bool isBroodMarker(int value) {
    return value >= 1 && value <= 7;
}

std::optional<BroodTrace> heldBrood(const Nursery &nursery) {
    for (int y = 1; y < Nest::height; ++y)
        for (int x = 0; x < Nest::width; ++x)
            if (const auto stage = nursery.colony.carriedBroodStage(Side::Black, {x, y}))
                return BroodTrace{{x, y}, *stage};
    return std::nullopt;
}

int distance(GridPoint a, GridPoint b) {
    return std::max(std::abs(a.x - b.x), std::abs(a.y - b.y));
}

void requireBroodAccounting(const Nursery &nursery) {
    const auto &census = nursery.census();
    require(census.laid == static_cast<unsigned>(census.eggs) + census.hatched + census.broodLost &&
                census.carriedBrood <= census.eggs,
            "Brood accounting counted a carried record twice or lost a brood unexpectedly");
}

struct Transport {
    GridPoint laying;
    BroodTrace carrying;
};

Transport waitForPickup(Nursery &nursery) {
    std::optional<GridPoint> source;
    for (unsigned i = 0; i < 800 && !nursery.census().carriedBrood; ++i) {
        std::vector<GridPoint> ground;
        const auto save = [&] {
            DosSimSave result;
            nursery.colony.writeDos(result);
            return result;
        }();
        for (int record = 0; record < save.get("ListIndexB"); ++record) {
            const auto slot = static_cast<std::size_t>(record);
            if (save.get("BlistM", slot) == 8) {
                const GridPoint at{save.get("BlistX", slot), save.get("BlistY", slot)};
                require(std::ranges::find(ground, at) == ground.end(), "Fresh brood stacked on one tile");
                ground.push_back(at);
            }
        }
        nursery.colony.step();
        if (nursery.census().carriedBrood)
            for (const auto at : ground)
                if (!nursery.colony.groundBroodAt(Side::Black, at)) {
                    source = at;
                    break;
                }
    }
    require(nursery.census().carriedBrood == 1 && nursery.census().eggs > 0 && source,
            "A nurse did not pick up an existing single egg");
    const auto carrying = heldBrood(nursery);
    require(carrying && isBroodMarker(carrying->stage) &&
                nursery.nest.life(carrying->at.x, carrying->at.y, Side::Black) >= 0x10,
            "Pickup did not attach brood to a live nurse");
    requireBroodAccounting(nursery);
    return {*source, *carrying};
}

void checkTransport(std::uint8_t floorTile) {
    Nursery nursery(4, false, 0x10, 2, floorTile);
    const auto trace = waitForPickup(nursery);
    const auto remaining = nursery.colony.groundBroodAt(Side::Black, trace.laying);
    require(!remaining,
            "Pickup did not clear its single egg from the brood layer");
    std::optional<GridPoint> placed;
    for (unsigned i = 0; i < 24 && !nursery.census().broodRelocations; ++i) {
        const auto held = heldBrood(nursery);
        require(held && held->stage == trace.carrying.stage,
                "The nurse changed brood maturity while carrying it");
        std::array<GridPoint, 8> emptyNeighbors{};
        std::size_t count = 0;
        for (const auto heading : clockwiseDirections) {
            const auto at = gridNeighbor(held->at, heading);
            if (isNestCell(at) && !nursery.nest.life(at.x, at.y, Side::Black) &&
                nursery.nest.tile(at.x, at.y, Side::Black) == floorTile)
                emptyNeighbors[count++] = at;
        }
        nursery.colony.step();
        if (nursery.census().broodRelocations)
            for (const auto at : std::span{emptyNeighbors}.first(count))
                if (nursery.nest.life(at.x, at.y, Side::Black) == held->stage &&
                    distance(at, trace.laying) >= 2) {
                    placed = at;
                    break;
                }
    }
    require(nursery.census().broodRelocations == 1 && nursery.census().carriedBrood == 0 && placed,
            "Nurse deposit did not move the same brood to reachable dry nursery floor");
    require(nursery.nest.terrainTile(placed->x, placed->y, Side::Black) == floorTile,
            "Brood placement altered the underlying floor or food pile");
    requireBroodAccounting(nursery);
}

void checkNurseDropFacing(bool alreadyFacing) {
    constexpr GridPoint nurse{31, 8};
    constexpr auto direction = GridDirection::SouthWest;
    const auto target = gridNeighbor(nurse, direction);
    Nursery nursery(1, false, 0x10, 2, 0, alreadyFacing ? direction : GridDirection::East);
    nursery.colony.step();
    const auto pickup = heldBrood(nursery);
    require(pickup && pickup->at == nurse && pickup->stage == 1 && !nursery.census().broodRelocations,
            "The nurse did not pick up the egg before attempting the adjacent drop");

    nursery.colony.step();
    if (!alreadyFacing) {
        const auto turned = heldBrood(nursery);
        require(turned && turned->at == nurse && turned->stage == pickup->stage &&
                    !nursery.colony.groundBroodAt(Side::Black, target) && !nursery.census().broodRelocations &&
                    (nursery.nest.adultAt(nurse.x, nurse.y, Side::Black) & 7) == static_cast<int>(direction),
                "Facing the adjacent drop site consumed cargo or failed to turn in place");
        // The selected cell remains available even though the west cell now has more room.
        require(nursery.nest.editTunnel(29, 10, Side::Black, true),
                "Could not narrow the floor around the selected drop site");
        nursery.colony.step();
    }
    require(!heldBrood(nursery) && nursery.census().broodRelocations == 1 &&
                nursery.colony.groundBroodAt(Side::Black, target) == 1 &&
                (nursery.nest.adultAt(nurse.x, nurse.y, Side::Black) & 7) == static_cast<int>(direction),
            "The facing nurse did not drop on the selected cell on its next tick");
}

void checkFreshPickup(bool olderNearby) {
    Nursery nursery(1, olderNearby, 0x10, 15);
    constexpr auto side = Side::Black;
    constexpr GridPoint site{32, 8}, oldEgg{31, 7}, queen{34, 8};
    const auto laid = nursery.census().laid;
    nursery.surface.random() = GameRandom(1);
    nursery.colony.step();
    const auto carrier = heldBrood(nursery);
    require(carrier && carrier->stage == 1 && carrier->at != site &&
                nursery.colony.groundBroodAt(side, oldEgg) == static_cast<unsigned>(olderNearby),
            "The nurse ignored a fresh laying-site egg in favor of another egg");
    require(nursery.colony.queen(side) == queen && nursery.census().laid == laid + 1 &&
                nursery.colony.groundBroodAt(side, site) == 1 && !nursery.nest.adultAt(site.x, site.y, side),
            "A carried egg or its nurse kept blocking the source tile after pickup");
    DosSimSave exported;
    nursery.colony.writeDos(exported);
    int groundAtSource = 0, carried = 0;
    for (int i = 0; i < exported.get("ListIndexB"); ++i) {
        const auto slot = static_cast<std::size_t>(i);
        const GridPoint at{exported.get("BlistX", slot), exported.get("BlistY", slot)};
        if (at == site && exported.get("BlistM", slot) == 8)
            ++groundAtSource;
        if (at == carrier->at && (exported.get("BlistT", slot) & 0x78) == 8)
            ++carried;
    }
    require(groundAtSource == 1 && carried == 1,
            "Saving a fresh pickup serialized a second ground egg at its old site");
    requireBroodAccounting(nursery);
}

void checkFreshQueenRing() {
    Nursery nursery(1);
    constexpr auto side = Side::Black;
    constexpr GridPoint head{34, 8}, laying{32, 8}, upper{32, 7}, lower{32, 9};
    DosSimSave save;
    nursery.nest.writeDos(save);
    nursery.colony.writeDos(save);
    auto map = save.record("MapB");
    std::ranges::fill(map, std::uint8_t{0x2e});
    for (int x = 26; x <= 35; ++x)
        for (int y = 7; y <= 9; ++y)
            save.set("MapB", x >= 28 && x <= 30 ? 0x15 : 0, x * Nest::height + y);
    const auto appendEgg = [&](std::size_t slot, GridPoint at) {
        save.set("BlistX", at.x, slot);
        save.set("BlistY", at.y, slot);
        save.set("BlistT", 1, slot);
        save.set("BlistM", 8, slot);
    };
    save.set("BlistM", 2, 2); // An initially free worker can fill the nursery vacancy.
    appendEgg(3, upper);
    appendEgg(4, lower);
    save.set("ListIndexB", 5);
    save.set("ListIndexA", 1);
    save.set("AlistX", 60, 0);
    save.set("AlistY", 20, 0);
    save.set("AlistT", 0x12, 0);
    save.set("AlistM", 2, 0);
    nursery.surface.readDos(save);
    nursery.nest.readDos(save);
    nursery.colony.readDos(save);
    nursery.colony.setAllocation(false, {0, 0, 100});

    const auto laid = nursery.census().laid;
    for (unsigned cycle = 3; cycle <= 32; ++cycle) {
        if (cycle % 16 == 0)
            nursery.surface.random() = GameRandom(1);
        nursery.colony.step();
        require(nursery.colony.queen(side) == head, "Nursed brood displaced the laying queen");
        if (cycle == 3)
            require(nursery.census().carriedBrood == 1 &&
                        nursery.colony.groundBroodAt(side, upper) + nursery.colony.groundBroodAt(side, lower) == 1,
                    "A spare nurse ignored both fresh eggs beside the queen");
        if (cycle == 16)
            require(nursery.census().broodRelocations >= 2 && nursery.census().laid == laid + 1 &&
                        nursery.colony.groundBroodAt(side, laying) == 1 &&
                        !nursery.colony.groundBroodAt(side, upper) && !nursery.colony.groundBroodAt(side, lower),
                    "The nurse did not clear the young ring brood before the first laying turn");
    }
    unsigned distantBrood = 0;
    for (int x = 26; x <= 27; ++x)
        for (int y = 7; y <= 9; ++y)
            distantBrood += nursery.colony.groundBroodAt(side, {x, y});
    require(distantBrood == 3 && nursery.census().broodRelocations == 3 && nursery.census().laid == laid + 2 &&
                nursery.colony.groundBroodAt(side, laying) == 1,
            "The queen could not reuse the cleared laying cell on the next laying turn");
    requireBroodAccounting(nursery);
}

void checkSoldierBrood() {
    Nursery soldier(4, false, 0x30);
    // The old soldier route carried the older egg onto this unrelated fresh egg.
    constexpr GridPoint otherEgg{31, 6};
    DosSimSave save;
    soldier.nest.writeDos(save);
    soldier.colony.writeDos(save);
    const auto slot = static_cast<std::size_t>(save.get("ListIndexB"));
    save.set("ListIndexB", static_cast<int>(slot + 1));
    save.set("BlistX", otherEgg.x, slot);
    save.set("BlistY", otherEgg.y, slot);
    save.set("BlistT", 1, slot);
    save.set("BlistM", 8, slot);
    soldier.nest.readDos(save);
    soldier.colony.readDos(save);
    const auto before = soldier.census().eggs;
    for (int i = 0; i < 8; ++i)
        soldier.colony.step();
    require(soldier.census().eggs == before && !soldier.census().carriedBrood &&
                !soldier.census().broodRelocations &&
                soldier.colony.groundBroodAt(Side::Black, {32, 8}) == 1 &&
                soldier.colony.groundBroodAt(Side::Black, otherEgg) == 1,
            "A soldier took brood cargo that cannot be represented in a DOS soldier record");
}

struct BreederCare {
    SurfaceWorld world{7};
    Nest nest{world, Nest::Start{0, 0, false}};
    ColonySimulation colony{world, nest, {}, GameMode::Experimental};
    const Side side;
    const int caste;
    const int tint;
    const std::string list, map, count;

    BreederCare(Side owner, int type, bool food)
        : side(owner), caste(type), tint(owner == Side::Red ? 0x80 : 0),
          list(tint ? "Rlist" : "Blist"), map(tint ? "MapR" : "MapB"),
          count(tint ? "ListIndexR" : "ListIndexB") {
        DosSimSave save;
        world.writeDos(save);
        save.set("MeMode", 2);
        save.set("SpidOn", 0);
        save.set("GameTime", 2);
        save.set("Cycle", 2);
        save.set(tint ? "HealthR" : "HealthB", food ? 10 : 100);
        std::ranges::fill(save.record(map), std::uint8_t{0x2e});
        for (int x = 23; x <= 38; ++x)
            for (int y = 6; y <= 12; ++y)
                save.set(map, 0, x * Nest::height + y);
        save.set(count, food ? 3 : 4);
        append(save, list, 0, {34, 8}, tint + 0x62, 9);
        append(save, list, 1, {33, 8}, tint + 0x6a, 9);
        append(save, list, 2, food ? GridPoint{26, 8} : GridPoint{31, 8}, tint + caste + 2, 2);
        if (food)
            save.set(map, 0x10, 24 * Nest::height + 8);
        else
            append(save, list, 3, {32, 8}, tint + 4, 8);
        load(save);
    }

    static void append(DosSimSave &save, const std::string &roster, std::size_t slot, GridPoint at,
                       int type, int mode) {
        save.set(roster + "X", at.x, slot);
        save.set(roster + "Y", at.y, slot);
        save.set(roster + "T", type, slot);
        save.set(roster + "M", mode, slot);
        save.set(roster + "S", 0, slot);
    }

    void load(const DosSimSave &save) {
        world.readDos(save);
        nest.readDos(save);
        colony.readDos(save);
        colony.rebuildDosRoutes();
        colony.setAllocation(false, {0, 0, 100});
    }

    DosSimSave save() const {
        DosSimSave snapshot;
        world.writeDos(snapshot);
        nest.writeDos(snapshot);
        colony.writeDos(snapshot);
        return snapshot;
    }

    std::size_t slot(const DosSimSave &data) const {
        for (int i = 0; i < data.get(count); ++i) {
            const auto at = static_cast<std::size_t>(i);
            if ((data.get(list + "T", at) & 0xf8) == (tint + caste))
                return at;
        }
        throw std::runtime_error("A breeder lost its caste in the DOS roster");
    }

    GridPoint position(const DosSimSave &data) const {
        const auto at = slot(data);
        return {data.get(list + "X", at), data.get(list + "Y", at)};
    }

    const ColonyCensus &census() const { return colony.census(side); }
};

void checkBreederCare(Side side, int caste) {
    const bool male = caste == static_cast<int>(Nest::Caste::Male);
    BreederCare nurse(side, caste, false);
    nurse.colony.step();
    const auto broodSave = nurse.save();
    const auto nurseAt = nurse.position(broodSave);
    require(nurse.colony.carriedBroodStage(side, nurseAt) == 4 && nurse.census().workers == 0 &&
                nurse.census().carriedBrood == 1 && !nurse.colony.groundBroodAt(side, {32, 8}),
            "An idle breeder did not take an existing egg without a forager");
    nurse.load(broodSave);
    require(nurse.colony.carriedBroodStage(side, nurseAt) == 4 && nurse.census().eggs == 1 &&
                nurse.census().maleBreeders == static_cast<int>(male) &&
                nurse.census().newQueens == static_cast<int>(!male),
            "A breeder or its single carried egg changed caste or stage on reload");
    for (int i = 0; i < 8 && !nurse.census().broodRelocations; ++i)
        nurse.colony.step();
    require(nurse.census().broodRelocations == 1 && !nurse.census().carriedBrood &&
                nurse.census().eggs == 1,
            "A loaded breeder did not finish moving the same single egg to nursery floor");

    BreederCare courier(side, caste, true);
    for (int i = 0; i < 8 && !courier.census().queenRationsFetched; ++i)
        courier.colony.step();
    const auto foodSave = courier.save();
    const auto foodAt = courier.position(foodSave);
    require(courier.census().queenRationsFetched == 1 && !courier.census().food &&
                !courier.census().queenMeals && foodSave.get(courier.list + "M", courier.slot(foodSave)) == 3 &&
                (courier.nest.adultAt(foodAt.x, foodAt.y, side) & 0xf8) == (courier.tint + caste),
            "An idle breeder failed to collect one ration or took the soil-carrier caste marker");
    courier.load(foodSave);
    for (int i = 0; i < 12 && !courier.census().queenMeals; ++i)
        courier.colony.step();
    const auto delivered = courier.save();
    require(courier.census().queenMeals == 1 && !courier.census().queenRationsFetched &&
                courier.census().maleBreeders == static_cast<int>(male) &&
                courier.census().newQueens == static_cast<int>(!male) &&
                delivered.get(courier.list + "M", courier.slot(delivered)) != 3,
            "A reloaded breeder did not deliver the same ration without changing caste");
}

void checkBroodBeforeFlight(Side side, bool blocked) {
    constexpr int male = static_cast<int>(Nest::Caste::Male);
    constexpr int newQueen = static_cast<int>(Nest::Caste::NewQueen);
    constexpr GridPoint pocket{20, 10}, adjacent{21, 10};
    BreederCare nurse(side, male, false);
    nurse.colony.step();
    auto save = nurse.save();
    const auto slot = nurse.slot(save);
    auto at = nurse.position(save);
    if (blocked) {
        at = pocket;
        save.set(nurse.list + "X", at.x, slot);
        save.set(nurse.list + "Y", at.y, slot);
        save.set(nurse.map, 0x15, at.x * Nest::height + at.y);
    }
    if (side == Side::Red) {
        save.set("ListIndexA", 1);
        BreederCare::append(save, "Alist", 0, {100, 45}, 0x80 + newQueen, 2);
    }
    nurse.load(save);
    unsigned swarm = 0;
    nurse.colony.flyBreeders(side, 1, swarm);
    save = nurse.save();
    require(!swarm && save.get(nurse.list + "M", nurse.slot(save)) == 15,
            "The mating call did not retain the egg holder as a pending departure");
    nurse.load(save);
    require(nurse.colony.carriedBroodStage(side, at) == 4,
            "Reloading a pending mating call lost its attached egg");
    const auto deadline = blocked ? YardCampaign::matingTurns + 1 : 0;
    for (unsigned turn = 0; turn < deadline; ++turn) {
        nurse.colony.step();
        nurse.colony.flyBreeders(side, 0, swarm);
    }
    if (blocked) {
        const auto waiting = nurse.save();
        require(nurse.colony.carriedBroodStage(side, pocket) == 4 && !swarm &&
                    waiting.get(nurse.list + "M", nurse.slot(waiting)) == 15,
                "A sealed breeder lost its cargo or mating call before finding a drop site");
        nurse.nest.excavate(adjacent.x, adjacent.y, side);
        nurse.colony.step();
        require(nurse.colony.carriedBroodStage(side, adjacent) == 4 &&
                    !nurse.colony.groundBroodAt(side, adjacent),
                "The breeder deposited in the same action that moved it to the drop site");
        at = adjacent;
    }
    nurse.colony.step();
    require(!nurse.census().carriedBrood && nurse.colony.groundBroodAt(side, at) == 1 &&
                nurse.position(nurse.save()) == at && !swarm,
            "The breeder did not put its egg down in a separate action before responding");
}

void checkSurfaceCargoBeforeFlight(Side side, bool blocked, bool egg = false) {
    constexpr int male = static_cast<int>(Nest::Caste::Male);
    constexpr int newQueen = static_cast<int>(Nest::Caste::NewQueen);
    constexpr GridPoint start{100, 45}, open{101, 45}, partner{110, 45};
    BreederCare fixture(side, male, !egg);
    unsigned swarm = 0;
    if (egg) {
        fixture.colony.step();
        fixture.colony.flyBreeders(side, 1, swarm);
    }
    DosSimSave save = fixture.save();
    const int broodStatus = egg ? save.get(fixture.list + "S", fixture.slot(save)) : 0;
    save.set(fixture.count, 2);
    save.set("ListIndexA", side == Side::Red ? 2 : 1);
    std::ranges::fill(save.record("MapA"), std::uint8_t{0x54});
    save.set("MapA", blocked ? (egg ? 0x20 : 0x4b) : 0,
             start.x * SurfaceWorld::height + start.y);
    save.set("MapA", 0, open.x * SurfaceWorld::height + open.y);
    save.set("MapA", 0, partner.x * SurfaceWorld::height + partner.y);
    BreederCare::append(save, "Alist", 0, start, fixture.tint + male, egg ? 16 : 3);
    save.set("AlistS", broodStatus, 0);
    if (side == Side::Red)
        BreederCare::append(save, "Alist", 1, partner, fixture.tint + newQueen, 2);
    fixture.load(save);
    fixture.world.random() = GameRandom(16);
    fixture.colony.flyBreeders(side, 1, swarm);
    require(!swarm, "A breeder flew away before it could put its cargo down");
    fixture.load(fixture.save());
    const auto drop = blocked ? open : start;
    const auto deposited = [&] {
        return egg ? fixture.world.broodAt(drop.x, drop.y) == (fixture.tint + 4) :
                     fixture.world.foodAt(drop.x, drop.y) == 1;
    };
    if (blocked) {
        fixture.colony.step();
        require((fixture.world.life(drop.x, drop.y) & 0xf8) == (fixture.tint + male) &&
                    !deposited(),
                "The breeder could not leave an unusable tile or dropped cargo during its move");
    }
    fixture.colony.step();
    fixture.world.random() = GameRandom(16);
    fixture.colony.flyBreeders(side, 0, swarm);
    require(!swarm && deposited(),
            "The breeder lost reloaded cargo or took off on the same turn it put it down");
    fixture.colony.step();
    fixture.world.random() = GameRandom(16);
    fixture.colony.flyBreeders(side, 0, swarm);
    require(swarm == (side == Side::Red ? 2u : 1u) && deposited(),
            "The breeder did not respond after unloading or removed its cargo during takeoff");
}

void checkLosses() {
    Nursery struck;
    const auto target = waitForPickup(struck).carrying.at;
    const auto initial = struck.census();
    const auto resting = struck.colony.groundBroodAt(Side::Black, target);
    require(struck.colony.removeAnt(target, true, Side::Black) &&
                struck.census().eggs == initial.eggs - 1 && struck.census().carriedBrood == 0 &&
                struck.census().broodLost == initial.broodLost + 1 &&
                struck.colony.groundBroodAt(Side::Black, target) == resting &&
                (resting ? isBroodMarker(struck.nest.life(target.x, target.y, Side::Black))
                         : struck.nest.life(target.x, target.y, Side::Black) == 0),
            "Removing a nurse left behind or duplicated the brood it carried");
    requireBroodAccounting(struck);

    Nursery flooded;
    const auto courier = waitForPickup(flooded).carrying.at;
    const auto beforeFlood = flooded.census();
    const auto lost = flooded.colony.setFloodDepth(courier.y);
    const auto blackLoss = flooded.census().broodLost - beforeFlood.broodLost;
    require(blackLoss > 0 && lost.brood >= blackLoss &&
                flooded.census().eggs == beforeFlood.eggs - static_cast<int>(blackLoss) &&
                flooded.census().carriedBrood == 0 &&
                flooded.nest.life(courier.x, courier.y, Side::Black) == 0,
            "Flooding the carrier did not record the loss of its brood");
    require(flooded.colony.setFloodDepth(courier.y).brood == 0,
            "Reapplying the same floodline counted carried brood twice");
    requireBroodAccounting(flooded);
}

struct LayingFixture {
    bool hasRoom = true;
    bool covered = false;
    bool ready = true;
    bool blockedSite = true;
    bool hiddenTailEgg = false;
    bool reblock = false;
    int wait = 0;
};

void checkBlockedLaying(Side side, LayingFixture fixture = {}) {
    const auto [hasRoom, covered, ready, blockedSite, hiddenTailEgg, reblock, wait] = fixture;
    SurfaceWorld world(42);
    Nest nest(world, Nest::Start{0, 0, false});
    DosSimSave save;
    save.set("MeMode", 2);
    save.set("SpidOn", 0);
    save.set("GameTime", wait ? 0 : 15);
    save.set("Cycle", wait ? 0 : 15);
    const bool red = side == Side::Red;
    const int color = red ? 0x80 : 0;
    constexpr GridPoint head{34, 9}, tail{33, 9}, blocked{32, 9};
    if (covered) {
        save.set("MeMode", 0);
        save.set("MePlane", red ? 3 : 2);
        save.set("MeType", color + 0x10);
        save.set("MeLocX", blocked.x);
        save.set("MeLocY", blocked.y);
        save.set("MeHealth", 100);
    }
    save.set(red ? "HealthR" : "HealthB", 100);
    if (wait)
        save.set(red ? "EatCountR" : "EatCountB", 1);
    auto map = save.record(red ? "MapR" : "MapB");
    std::ranges::fill(map, std::uint8_t{0x2e});
    const auto floor = [&](GridPoint at) { map[static_cast<std::size_t>(at.x * Nest::height + at.y)] = 0; };
    for (const auto cell : {head, tail}) floor(cell);
    if (hasRoom) {
        floor(blocked);
        for (int x = 35; x <= 42; ++x) floor({x, 9});
        floor({35, 8});
        floor({33, 10});
    } else {
        // The head can step into the alcove, but no reachable pose opens a laying cell.
        floor({35, 8});
    }
    const std::string list = red ? "Rlist" : "Blist";
    const auto actor = [&](std::size_t i, GridPoint at, int type, int mode) {
        save.set(list + "X", at.x, i);
        save.set(list + "Y", at.y, i);
        save.set(list + "T", color + type, i);
        save.set(list + "M", mode, i);
    };
    const bool importedStack = blockedSite && hasRoom;
    save.set(red ? "ListIndexR" : "ListIndexB", (importedStack ? 4 : 2) + int(hiddenTailEgg));
    actor(0, head, 0x62, 9);
    actor(1, tail, 0x6a, 9);
    if (importedStack) {
        actor(2, blocked, 3, 8);
        actor(3, blocked, 5, 8);
    }
    if (hiddenTailEgg)
        actor(importedStack ? 4u : 2u, tail, 4, 8);
    nest.readDos(save);
    ColonySimulation colony(world, nest, {}, GameMode::Experimental);
    colony.readDos(save);
    nest.restoreDosPlayerMarker();
    const auto laidBefore = colony.census(side).laid;
    for (int t = 1; t < wait; ++t) {
        world.random() = GameRandom(31);
        colony.step();
    }
    world.random() = GameRandom(ready ? 0 : 31);
    colony.step();
    const auto healthAfterFirstTurn = colony.census(side).queenReserve;
    require(colony.groundBroodAt(side, blocked) == (importedStack ? 2u : unsigned(ready && !blockedSite)),
            "A laying attempt changed an existing imported brood stack");
    require(!covered || nest.adultAt(blocked.x, blocked.y, side) == 0xff,
            "Queen laying disturbed the player covering imported brood");
    if (hasRoom && ready && blockedSite) {
        auto destination = hiddenTailEgg ? GridPoint{35, 8} : GridPoint{35, 9};
        auto newSite = hiddenTailEgg ? GridPoint{33, 10} : tail;
        require(colony.queen(side) == destination &&
                    (nest.adultAt(head.x, head.y, side) & 0xf8) == color + 0x68,
                "A blocked queen did not choose the centerward body step with a free laying cell");
        require(colony.census(side).laid == laidBefore,
                "The queen laid on her repositioning turn");
        if (reblock) {
            // A worker can take the proposed site between the move and the next laying turn.
            nest.setAnt(newSite.x, newSite.y, side, static_cast<std::uint8_t>(color + 0x12));
            world.random() = GameRandom(31);
            colony.step();
            require(colony.queen(side) == GridPoint{36, 9} && colony.census(side).laid == laidBefore &&
                        !colony.groundBroodAt(side, newSite),
                    "The pending egg ignored a new occupant instead of taking a separate legal step");
            destination = {36, 9};
            newSite = head;
        }
        world.random() = GameRandom(31);
        colony.step();
        require(colony.census(side).laid == laidBefore + 1 && colony.groundBroodAt(side, newSite) == 1,
                "The pending egg did not reach the newly clear cell on the next turn");
        require(colony.queen(side) == destination, "The queen moved on the pending egg's laying turn");
        require(!hiddenTailEgg || colony.groundBroodAt(side, tail) == 1,
                "The queen stacked another egg on brood hidden under her old tail");
    } else {
        const unsigned expected = ready && !blockedSite ? 1u : 0u;
        require(colony.census(side).laid == laidBefore + expected && colony.queen(side) == head &&
                    (nest.adultAt(tail.x, tail.y, side) & 0xf8) == color + 0x68,
                "The queen moved without a fertile, blocked attempt that could open a laying cell");
    }
    if (wait)
        require(healthAfterFirstTurn == Nourishment::maximumReserve - wait * Nourishment::basalCostPerTurn -
                    (hasRoom ? Nourishment::movementCostPerStep : 0),
                "Queen reserve did not reflect one quarter-point per successful body step");
}

void checkFoodMovementDefersLaying(Side side) {
    SurfaceWorld world(42);
    Nest nest(world, Nest::Start{0, 0, false});
    DosSimSave save;
    const bool red = side == Side::Red;
    const int color = red ? 0x80 : 0;
    save.set("MeMode", 2);
    save.set("SpidOn", 0);
    save.set("GameTime", 15);
    save.set("Cycle", 15);
    save.set(red ? "HealthR" : "HealthB", 30);
    auto map = save.record(red ? "MapR" : "MapB");
    std::ranges::fill(map, std::uint8_t{0x2e});
    for (int x = 32; x <= 37; ++x)
        map[static_cast<std::size_t>(x * Nest::height + 9)] = x == 37 ? 0x10 : 0;
    const std::string list = red ? "Rlist" : "Blist";
    save.set(red ? "ListIndexR" : "ListIndexB", 2);
    for (const auto slot : {0u, 1u}) {
        save.set(list + "X", 34 - static_cast<int>(slot), slot);
        save.set(list + "Y", 9, slot);
        save.set(list + "T", color + 0x62 + static_cast<int>(slot) * 8, slot);
        save.set(list + "M", 9, slot);
    }
    nest.readDos(save);
    ColonySimulation colony(world, nest, {}, GameMode::Experimental);
    colony.readDos(save);
    world.random() = GameRandom(0);
    colony.step();
    require(colony.queen(side) == GridPoint{35, 9} && !colony.census(side).laid,
            "A fertile queen laid while taking her first step toward food");
    world.random() = GameRandom(31);
    colony.step();
    require(colony.queen(side) == GridPoint{36, 9} && !colony.census(side).laid,
            "A pending egg was laid while the queen was still traveling toward food");
    colony.step();
    require(colony.queen(side) == GridPoint{36, 9} && colony.census(side).queenMeals == 1 &&
                colony.census(side).laid == 1 && colony.groundBroodAt(side, {34, 9}) == 1,
            "The queen did not lay her pending egg on the first stationary turn after reaching food");
}

void checkHatch(const Resources &resources, std::uint16_t seed, int nurse) {
    QuickGame opening(resources, seed);
    const int shaftColumn = opening.lastEntranceColumn(Side::Black);
    require(opening.commandAtWorld({shaftColumn, 0}, false, true, Side::Black),
            "The hatch fixture could not leave the only starting laying cell");
    for (int turn = 0; turn < 64 && opening.yellow().underground; ++turn)
        opening.update(125ms);
    require(!opening.yellow().underground, "The hatch fixture did not clear the queen's chamber");

    // Keep the seeded nest and let its brood mature even if a queen dies across the patch.
    auto fixture = opening.toDos();
    fixture.set("CurGameType", 3); // DOS Experimental Game
    const auto manualGame = QuickGame::fromDos(resources, fixture);
    const auto automaticGame = QuickGame::fromDos(resources, fixture);
    auto &manual = *manualGame;
    auto &automatic = *automaticGame;
    manual.setAllocation(false, {100 - nurse, 0, nurse});
    automatic.setAllocation(false, {100 - nurse, 0, nurse}, true);
    manual.setAllocation(true, {0, 100, 0});
    automatic.setAllocation(true, {0, 100, 0});
    require(!manual.simulation().automaticNursing() && automatic.simulation().automaticNursing(),
            "The hatch fixture did not retain the selected nursing mode");
    const auto &rejected = manual.simulation().census(Side::Black);
    const auto &black = automatic.simulation().census(Side::Black);
    unsigned laidAt = 0, manualTrial = 0, automaticHatch = 0;
    ColonyCensus previous{};
    for (unsigned t = 1; t <= 1600 && !manualTrial && !automaticHatch; ++t) {
        previous = black;
        manual.update(125ms);
        automatic.update(125ms);
        if (!laidAt && black.laid)
            laidAt = t;
        if (rejected.broodLost > black.broodLost)
            manualTrial = t;
        if (black.hatched)
            automaticHatch = t;
        if (!manualTrial && !automaticHatch)
            require(rejected.laid == black.laid && rejected.eggs == black.eggs &&
                        rejected.hatched == 0,
                    "Identical seeds diverged before the first nursery trial");
    }
    if (!laidAt || automaticHatch != manualTrial || automaticHatch < laidAt + 7)
        throw std::runtime_error("Manual and Auto did not reach the first maturity trial together after laying (" +
                                 std::to_string(laidAt) + ", " + std::to_string(manualTrial) + ", " +
                                 std::to_string(automaticHatch) + ") for seed " + std::to_string(seed) +
                                 " at game turn " + std::to_string(automatic.turns()) + ". Brood " +
                                 std::to_string(black.eggs) + " remaining, " + std::to_string(black.broodLost) +
                                 " lost, queen reserve " + std::to_string(black.queenReserve));
    require(rejected.hatched == 0 && rejected.soldiers == previous.soldiers &&
                rejected.workers == previous.workers,
            "Manual low nursing did not withhold the first mature brood from the adult census");
    require(black.hatched > 0 && black.broodLost == 0 &&
                black.soldiers - previous.soldiers == static_cast<int>(black.hatched) &&
                black.workers == previous.workers,
            "Auto nursing did not admit the first hatch using the selected soldier caste");
    automatic.showPlane(true, Side::Black);
    bool liveSoldier = false;
    for (int y = 1; y < Nest::height && !liveSoldier; ++y)
        for (int x = 0; x < Nest::width; ++x)
            if ((automatic.lifeAt(x, y) & 0xf0) == 0x30 && automatic.groundAt(x, y) < 0x20) {
                liveSoldier = true;
                break;
            }
    require(liveSoldier, "The first soldier hatch had no live occupant on open nest floor");
    auto loaded = QuickGame::fromDos(resources, automatic.toDos());
    const auto &restored = *loaded;
    const auto &replayed = restored.simulation().census(Side::Black);
    require(restored.simulation().automaticNursing() && replayed.soldiers == black.soldiers &&
                replayed.hatched == black.hatched && replayed.broodLost == black.broodLost,
            "Automatic nursery admission changed across DOS save restore");
}

void checkBacklog(const Resources &resources, bool allowNursing, bool spareForager, bool assigned) {
    auto save = QuickGame(resources, 14161, GameMode::Experimental).toDos();
    save.set("GameTime", 2);
    save.set("Cycle", 2);
    save.set("MeMode", 2);
    save.set("SpidOn", 0);
    save.set("RainOn", 0);
    save.set("WaterTable", 64);
    save.set("ModeAuto", 0);
    save.set("modeLevels", allowNursing ? 32768 : 65535, 0);
    save.set("modeLevels", 0, 1);
    save.set("modeLevels", allowNursing ? 32767 : 0, 2);
    save.set("ListIndexA", spareForager ? 1 : 0);
    save.set("ListIndexB", 6);
    save.set("ListIndexR", 0);
    std::ranges::fill(save.record("AlistT"), std::uint8_t{0});
    std::ranges::fill(save.record("BlistT"), std::uint8_t{0});
    std::ranges::fill(save.record("RlistT"), std::uint8_t{0});
    std::ranges::fill(save.record("MapA"), std::uint8_t{0});
    std::ranges::fill(save.record("MapB"), std::uint8_t{0x2e});
    std::ranges::fill(save.record("HoleMapB"), std::uint8_t{0});
    for (int x = 25; x <= 35; ++x)
        for (int y = 7; y <= 11; ++y)
            save.set("MapB", 0, x * Nest::height + y);
    constexpr GridPoint disconnected{28, 21};
    save.set("MapB", 0, disconnected.x * Nest::height + disconnected.y);
    const auto append = [&](std::size_t i, GridPoint p, int type, int mode) {
        save.set("BlistX", p.x, i);
        save.set("BlistY", p.y, i);
        save.set("BlistT", type, i);
        save.set("BlistM", mode, i);
        save.set("BlistS", 0, i);
    };
    constexpr GridPoint former{28, 8}, fresh{35, 11};
    append(0, {34, 8}, 0x62, 9);
    append(1, {33, 8}, 0x6a, 9);
    append(2, {29, 8}, 0x12, assigned ? 1 : 2);
    append(3, former, 3, 8);
    append(4, former, 6, 8);
    append(5, fresh, 1, 8);
    if (spareForager) {
        save.set("AlistX", 60, 0);
        save.set("AlistY", 20, 0);
        save.set("AlistT", 0x12, 0);
        save.set("AlistM", 2, 0);
    }
    auto loaded = QuickGame::fromDos(resources, save);
    const bool shouldMove = allowNursing && (assigned || spareForager);
    const auto &sim = loaded->simulation();
    bool carriedOlder = false;
    for (int i = 0; i < 8 && sim.census(Side::Black).broodRelocations == 0; ++i) {
        loaded->update(125ms);
        for (int x = 25; x <= 35; ++x)
            for (int y = 7; y <= 11; ++y)
                carriedOlder |= sim.carriedBroodStage(Side::Black, {x, y}) == 6;
    }
    require(sim.census(Side::Black).delivered == 0 && sim.census(Side::Black).eggs == 3 &&
                sim.groundBroodAt(Side::Black, fresh) == 1 &&
                sim.groundBroodAt(Side::Black, disconnected) == 0,
            "Backlog clearing disturbed fresh brood, lost brood or used an unreachable chamber");
    require(sim.census(Side::Black).broodRelocations == (shouldMove ? 1u : 0u) &&
                sim.groundBroodAt(Side::Black, former) == (shouldMove ? 1u : 2u) &&
                carriedOlder == shouldMove,
            "A loaded nursery backlog ignored reachable brood, allocation or the last forager");
}
} // namespace

void checkNursing(const antcolonysim::Resources &resources) {
    checkTransport(0);
    checkTransport(0x13);
    checkNurseDropFacing(false);
    checkNurseDropFacing(true);
    checkLosses();
    checkFreshPickup(false);
    checkFreshPickup(true);
    checkFreshQueenRing();
    checkSoldierBrood();
    for (const auto side : {Side::Black, Side::Red}) {
        for (const auto caste : {Nest::Caste::Male, Nest::Caste::NewQueen})
            checkBreederCare(side, static_cast<int>(caste));
        checkBroodBeforeFlight(side, side == Side::Red);
        checkSurfaceCargoBeforeFlight(side, side == Side::Black);
        checkBlockedLaying(side);
        checkBlockedLaying(side, {.hasRoom = false});
        checkBlockedLaying(side, {.reblock = true});
        checkFoodMovementDefersLaying(side);
    }
    checkBlockedLaying(Side::Black, {.covered = true});
    checkSurfaceCargoBeforeFlight(Side::Black, true, true);
    checkBlockedLaying(Side::Black, {.ready = false});
    checkBlockedLaying(Side::Black, {.blockedSite = false});
    checkBlockedLaying(Side::Black, {.hiddenTailEgg = true});
    checkBlockedLaying(Side::Black, {.wait = 16});
    checkBlockedLaying(Side::Black, {.wait = 48});
    checkBlockedLaying(Side::Black, {.hasRoom = false, .wait = 48});
    checkBacklog(resources, true, true, false);
    checkBacklog(resources, true, false, true);
    checkBacklog(resources, true, false, false);
    checkBacklog(resources, false, true, true);
    checkHatch(resources, 2, 0);
    checkHatch(resources, 7, 1);
}

#include "ColonySimulation.h"
#include "DosSimSave.h"

#include <algorithm>
#include <array>
#include <span>
#include <stdexcept>
#include <string>

namespace {
using namespace antcolonysim;
using Side = Nest::Colony;

enum class QueenCare { Home, Outside, Blocked, NoWorker, NoFood, Carrying, Lost, CarryingBrood, LocalFood, LocalAndCargo };

void require(bool ok, const char *reason) {
    if (!ok)
        throw std::runtime_error(reason);
}

void putActor(DosSimSave &save, const std::string &list, unsigned index, GridPoint at,
              int type, int mode) {
    save.set(list + "X", at.x, index);
    save.set(list + "Y", at.y, index);
    save.set(list + "T", type, index);
    save.set(list + "M", mode, index);
}

void verifyQueenCare(Side side, QueenCare situation) {
    SurfaceWorld world(42);
    Nest nest(world, Nest::Start{0, 0, false});
    DosSimSave save;
    save.set("MeMode", 2);
    const bool red = side == Side::Red;
    const int color = red ? 0x80 : 0;
    const bool outside = situation == QueenCare::Outside;
    const bool local = situation == QueenCare::LocalFood || situation == QueenCare::LocalAndCargo;
    const bool loaded = situation == QueenCare::Carrying || situation == QueenCare::LocalAndCargo;
    const bool seeksFood = situation == QueenCare::NoWorker;
    const bool worker = !seeksFood && situation != QueenCare::LocalFood;
    const bool stock = situation != QueenCare::NoFood;
    constexpr int shaft = 32;
    constexpr GridPoint initialHead{35, 9};
    if (outside) {
        save.set("MapA", 0x60, SurfaceWorld::surfaceX(red, shaft) * SurfaceWorld::height + shaft);
        world.readDos(save);
        require(world.placeStartingEntrance(red, shaft), "Could not construct the outside courier entrance");
    }
    const auto map = save.record(red ? "MapR" : "MapB");
    std::ranges::fill(map, std::uint8_t{0x2e});
    const auto at = [&](int x, int y) -> std::uint8_t & { return map[static_cast<std::size_t>(x * 64 + y)]; };
    for (int x = 30; x <= 35; ++x)
        at(x, 9) = 0;
    if (stock)
        at(local ? 36 : 30, 9) = 0x11;
    if (situation == QueenCare::Blocked)
        at(32, 9) = 0x2e;
    if (situation == QueenCare::Lost)
        at(32, 10) = 0;
    if (outside) {
        for (int y = 1; y < 9; ++y)
            at(shaft, y) = 0;
        at(shaft, 0) = 0x18;
    }
    const std::string list = red ? "Rlist" : "Blist";
    save.set(red ? "ListIndexR" : "ListIndexB", situation == QueenCare::Lost ? 4 : worker && !outside ? 3 : 2);
    save.set(red ? "HealthR" : "HealthB", 2);
    putActor(save, list, 0, initialHead, color + 0x62, 9);
    putActor(save, list, 1, {34, 9}, color + 0x6a, 9);
    if (situation == QueenCare::CarryingBrood) {
        putActor(save, list, 2, {30, 9}, color + 0x0a, 1);
        save.set(list + "S", 4, 2);
    } else if (worker && !outside) {
        putActor(save, list, 2, {loaded ? 33 : 31, 9}, color + (loaded ? 0x1a : 0x12), loaded ? 3 : 0);
    }
    if (situation == QueenCare::Lost)
        putActor(save, list, 3, {32, 10}, color + 0x12, 0);
    if (outside) {
        const auto mouth = world.entrance(red, shaft);
        require(mouth && mouth->y != shaft, "Outside courier fixture did not relocate its mouth");
        const auto beside = gridNeighbor(*mouth, red ? GridDirection::West : GridDirection::East);
        require(world.antWalkable(beside.x, beside.y), "Outside courier fixture has no adjacent spawn");
        save.set("ListIndexA", 1);
        putActor(save, "Alist", 0, beside, color + 0x12, 0);
    }
    nest.readDos(save);
    ColonySimulation colony(world, nest, {}, GameMode::Experimental);
    colony.readDos(save);
    require(colony.census(side).queenAlive && colony.census(side).queenReserve == 2 * Nourishment::unitsPerPoint,
            "Queen care fixture lost the queen before the test");
    world.random() = GameRandom(0);
    if (situation == QueenCare::CarryingBrood) {
        require(colony.census(side).carriedBrood == 1, "Queen fixture lost its nurse's carried brood");
        colony.step();
        const auto &outcome = colony.census(side);
        require(outcome.food == 2 && !outcome.queenRationsFetched && !outcome.queenMeals,
                "A nurse carrying brood also took a queen's ration");
        return;
    }
    bool visibleLoad = false, entered = false, lostCarrier = false;
    unsigned rescueTurn = 0;
    for (unsigned turn = 1; turn <= 257 && colony.census(side).queenAlive; ++turn) {
        colony.step();
        for (int y = 1; y <= 9; ++y)
            for (int x = 29; x <= 33; ++x) {
                const auto marker = nest.adultAt(x, y, side) & 0xf8;
                visibleLoad |= marker == color + 0x18;
                entered |= marker == color + 0x10 || marker == color + 0x18;
            }
        if (situation == QueenCare::Lost && !lostCarrier &&
            (nest.adultAt(30, 9, side) & 0xf8) == color + 0x18) {
            require(colony.removeAnt({30, 9}, true, side), "Could not remove the first loaded courier");
            lostCarrier = true;
        }
        if (colony.census(side).queenMeals) {
            rescueTurn = turn;
            break;
        }
    }
    const auto &outcome = colony.census(side);
    const bool supplied = situation == QueenCare::Home || situation == QueenCare::Outside ||
                          situation == QueenCare::Carrying || situation == QueenCare::Lost ||
                          seeksFood || local;
    if (supplied) {
        const unsigned fetched = situation == QueenCare::Carrying ? 0u : (situation == QueenCare::Lost ? 2u : 1u);
        require(rescueTurn && outcome.queenAlive && outcome.queenMeals == 1 && outcome.eaten == 1 &&
                    outcome.queenReserve > 2 * Nourishment::unitsPerPoint &&
                    outcome.queenReserve <= 7 * Nourishment::unitsPerPoint &&
                    outcome.queenRationsFetched == fetched &&
                    outcome.food == 2 - static_cast<int>(fetched) + static_cast<int>(outcome.delivered),
                "Queen delivery did not preserve physical ration custody and credit a single meal");
        require(local || loaded || seeksFood || visibleLoad,
                "Queen provision never occupied a worker's carry slot");
        require(!seeksFood || (outcome.adults() == 1 && colony.queen(side) != initialHead),
                "A queen without a courier did not reach her own food");
        require(!outside || entered, "A surface courier fed without entering its nest");
        require(situation != QueenCare::Lost || lostCarrier,
                "The replacement courier fixture did not lose its first loaded worker");
    } else {
        require(!outcome.queenAlive && !outcome.queenMeals && !outcome.queenRationsFetched &&
                    outcome.food == (stock ? 2 : 0),
                "An unfed queen survived or a blocked pile was debited");
    }
}
void checkQueenBasalCost(Side side) {
    SurfaceWorld world(42);
    Nest nest(world, Nest::Start{0, 0, false});
    DosSimSave save;
    save.set("MeMode", 2);
    const bool red = side == Side::Red;
    const char *health = red ? "HealthR" : "HealthB";
    const char *list = red ? "Rlist" : "Blist";
    const int color = red ? 0x80 : 0;
    save.set(health, 42);
    save.set(red ? "ListIndexR" : "ListIndexB", 2);
    putActor(save, list, 0, {35, 9}, color + 0x62, 9);
    putActor(save, list, 1, {34, 9}, color + 0x6a, 9);
    const auto map = save.record(red ? "MapR" : "MapB");
    std::ranges::fill(map, std::uint8_t{0x2e});
    map[33 * Nest::height + 9] = map[34 * Nest::height + 9] = 0;
    // The head's floor is passable but cannot hold an egg after a turnaround.
    map[35 * Nest::height + 9] = 0x14;
    nest.readDos(save);
    ColonySimulation colony(world, nest, {}, GameMode::Experimental);
    colony.readDos(save);
    world.random() = GameRandom(0);
    for (unsigned turn = 0; turn < 64; ++turn)
        colony.step();

    // Each lay here costs 0.625 points. A basal debit of two Q8.8 units per turn
    // reaches exactly half a point at turn 64 and crosses it at turn 65.
    const auto &census = colony.census(side);
    const auto laid = census.laid;
    const int afterLaying = 42 * Nourishment::unitsPerPoint - 5 * Nourishment::unitsPerPoint / 8 * laid;
    const int expectedReserve = afterLaying - 64 * Nourishment::basalCostPerTurn;
    const int expected = encodeDOSHealth(expectedReserve);
    colony.writeDos(save);
    require(census.queenAlive && laid && census.queenReserve == expectedReserve && save.get(health) == expected,
            "Resident queen spent too much basal reserve before the DOS rounding boundary");
    const auto column = red ? ColonySimulation::redQueenReserveHistoryColumn
                            : ColonySimulation::blackQueenReserveHistoryColumn;
    require(colony.historySamples() == 4 && colony.history()[3][column] == static_cast<int>(expectedReserve) &&
                save.get(red ? "H_RHeal" : "H_BHeal", 3) == expected,
            "Queen history lost a fraction before serialization or changed its DOS value");
    colony.step();
    colony.writeDos(save);
    require(census.queenAlive && census.laid == laid &&
                census.queenReserve == expectedReserve - Nourishment::basalCostPerTurn &&
                save.get(health) == encodeDOSHealth(expectedReserve - Nourishment::basalCostPerTurn),
            "Resident queen spent too little basal reserve across the DOS rounding boundary");
}

constexpr GridPoint queenHead{35, 9}, queenTail{34, 9};

void prepareQueen(DosSimSave &save, Side side, int health) {
    const bool red = side == Side::Red;
    const char *list = red ? "Rlist" : "Blist";
    const int color = red ? 0x80 : 0;
    save.set("MeMode", 2);
    save.set(red ? "HealthR" : "HealthB", health);
    save.set(red ? "ListIndexR" : "ListIndexB", 2);
    putActor(save, list, 0, queenHead, color + 0x62, 9);
    putActor(save, list, 1, queenTail, color + 0x6a, 9);
}

void checkMealThreshold(Side side, int initial) {
    SurfaceWorld world(42);
    Nest nest(world, Nest::Start{0, 0, false});
    DosSimSave save;
    prepareQueen(save, side, initial);
    const auto map = save.record(side == Side::Red ? "MapR" : "MapB");
    std::ranges::fill(map, std::uint8_t{0x2e});
    map[queenHead.x * Nest::height + queenHead.y] = 0x11;
    map[queenTail.x * Nest::height + queenTail.y] = 0;
    nest.readDos(save);
    ColonySimulation colony(world, nest, {}, GameMode::Experimental);
    colony.readDos(save);
    colony.step();
    colony.step();
    const auto &census = colony.census(side);
    const unsigned meals = initial <= 95 ? 1 : 0;
    require(census.queenAlive &&
                census.queenReserve == (static_cast<unsigned>(initial) + 5 * meals) *
                    Nourishment::unitsPerPoint - 2 * Nourishment::basalCostPerTurn &&
                census.queenMeals == meals && census.eaten == meals &&
                census.queenRationsFetched == meals && census.food == 2 - static_cast<int>(meals),
            "Queen meal eligibility, dose, cap or physical ration debit differed");
}

void checkSeeking(Side side, int initial, bool sealed, bool flooded) {
    SurfaceWorld world(42);
    Nest nest(world, Nest::Start{0, 0, false});
    DosSimSave save;
    prepareQueen(save, side, initial);
    if (flooded)
        save.set("WaterTable", 10);
    const auto map = save.record(side == Side::Red ? "MapR" : "MapB");
    const auto at = [&](GridPoint cell) -> std::uint8_t & { return map[cell.x * Nest::height + cell.y]; };
    std::ranges::fill(map, std::uint8_t{0x2e});
    for (const auto cell : {queenHead, queenTail, GridPoint{36, 9}, GridPoint{36, 10},
                           GridPoint{35, 11}, GridPoint{34, 11}, GridPoint{33, 10}, GridPoint{32, 9}})
        at(cell) = 0;
    at({31, 9}) = 0x10;
    if (sealed)
        at({33, 10}) = 0x2e;
    nest.readDos(save);
    ColonySimulation colony(world, nest, {}, GameMode::Experimental);
    colony.readDos(save);
    const auto &census = colony.census(side);
    const bool shouldSeek = initial <= 30 && !sealed && !flooded;
    GridPoint head = queenHead, tail = queenTail;
    unsigned moves = 0;
    int turns = 0;
    for (; turns < 12 && !census.queenMeals; ++turns) {
        world.random() = GameRandom(1); // A routine renewal draw cannot cause the directed move.
        colony.step();
        const auto next = colony.queen(side);
        if (next == head)
            continue;
        const auto marker = nest.adultAt(next.x, next.y, side);
        require(shouldSeek && next != tail &&
                    gridNeighbor(head, clockwiseDirections[marker & 7]) == next &&
                    (marker & 0x78) == 0x60 &&
                    nest.adultAt(head.x, head.y, side) == marker + 8 &&
                    !nest.adultAt(tail.x, tail.y, side),
                "Urgent queen movement did not preserve the two physical body segments");
        ++moves;
        tail = head;
        head = next;
    }
    const auto reserve = (initial + (shouldSeek ? 5 : 0)) * static_cast<int>(Nourishment::unitsPerPoint) -
                         turns * Nourishment::basalCostPerTurn -
                         static_cast<int>(moves) * Nourishment::movementCostPerStep;
    require(census.queenAlive && census.queenMeals == (shouldSeek ? 1u : 0u) &&
                census.food == (shouldSeek ? 0 : 1) &&
                (shouldSeek ? moves >= 2 : !moves) &&
                census.queenReserve == reserve,
            "Queen seeking failed on connected, sealed or flooded food");
}

void checkLayingOnFood(Side side, unsigned pieces) {
    SurfaceWorld world(42);
    Nest nest(world, Nest::Start{0, 0, false});
    DosSimSave save;
    prepareQueen(save, side, 100);
    auto map = save.record(side == Side::Red ? "MapR" : "MapB");
    const auto index = [](GridPoint cell) { return cell.x * Nest::height + cell.y; };
    constexpr GridPoint site{33, 9};
    std::ranges::fill(map, std::uint8_t{0x2e});
    map[index(queenHead)] = map[index(queenTail)] = 0;
    map[index(site)] = static_cast<std::uint8_t>(0x0f + pieces);
    nest.readDos(save);
    ColonySimulation colony(world, nest, {}, GameMode::Experimental);
    colony.readDos(save);
    world.random() = GameRandom(0);
    for (unsigned turn = 0; turn < 48; ++turn) {
        const int before = colony.census(side).queenReserve;
        colony.step();
        if (turn == 15)
            require(before - colony.census(side).queenReserve == 5 * Nourishment::unitsPerPoint / 8 + Nourishment::basalCostPerTurn,
                    "Laying one egg did not spend one eighth of a queen ration plus the basal turn cost");
        require((turn >= 31 || colony.queen(side) == queenHead) && nest.foodUnits(side) + colony.census(side).queenMeals == pieces &&
                    colony.groundBroodAt(side, site) == (turn < 15 ? 0u : 1u),
                "Laying on food moved the queen early, changed the pile, or stacked a second egg");
    }
    const int remainingFood = nest.foodUnits(side);
    colony.writeDos(save);
    nest.writeDos(save);
    nest.readDos(save);
    colony.readDos(save);
    require(nest.foodUnits(side) == remainingFood && colony.groundBroodAt(side, site) == 1,
            "DOS restore lost the egg or its underlying food");
}

void checkLayingTurnaround(Side side, bool aroundBend) {
    SurfaceWorld world(42);
    Nest nest(world, Nest::Start{0, 0, false});
    DosSimSave save;
    prepareQueen(save, side, 100);
    const bool red = side == Side::Red;
    const int retreat = red ? 1 : -1;
    const int color = red ? 0x80 : 0;
    const int facing = red ? 6 : 2;
    const GridPoint tail{queenHead.x + retreat, queenHead.y};
    const GridPoint blocked{queenHead.x + 2 * retreat, queenHead.y};
    const GridPoint bend{blocked.x, blocked.y + 1};
    const GridPoint exit{bend.x + retreat, bend.y + 1};
    const char *list = red ? "Rlist" : "Blist";
    save.set("GameTime", 15);
    save.set("Cycle", 15);
    save.set(red ? "ListIndexR" : "ListIndexB", aroundBend ? 2 : 3);
    putActor(save, list, 0, queenHead, color + 0x60 + facing, 9);
    putActor(save, list, 1, tail, color + 0x68 + facing, 9);
    auto map = save.record(red ? "MapR" : "MapB");
    std::ranges::fill(map, std::uint8_t{0x2e});
    const auto tile = [&](GridPoint cell) -> std::uint8_t & { return map[cell.x * Nest::height + cell.y]; };
    const auto layingSite = aroundBend ? tail : queenHead;
    tile(queenHead) = tile(tail) = 0;
    if (aroundBend) {
        tile(bend) = tile(exit) = 0;
    } else {
        putActor(save, list, 2, blocked, color + 1, 8);
        tile(blocked) = 0;
        // The head can also go forward, but that route takes longer to reach a laying cell.
        for (int advance = 1; advance <= 3; ++advance)
            tile({queenHead.x - retreat * advance, queenHead.y - 1}) = 0;
    }
    tile(layingSite) = 0x13;
    nest.readDos(save);
    ColonySimulation colony(world, nest, {}, GameMode::Experimental);
    colony.readDos(save);
    world.random() = GameRandom(0);

    const std::array route{tail, aroundBend ? bend : blocked, exit};
    const int moves = aroundBend ? 3 : 2;
    const auto laidBefore = colony.census(side).laid;
    GridPoint previousTail = tail;
    for (const auto destination : std::span{route}.first(moves)) {
        const auto previousHead = colony.queen(side);
        colony.step();
        const int marker = nest.adultAt(destination.x, destination.y, side);
        const auto head = colony.queen(side);
        if (head != destination || (marker & 0xf8) != color + 0x60 ||
            gridNeighbor(previousHead, clockwiseDirections[marker & 7]) != destination ||
            nest.adultAt(previousHead.x, previousHead.y, side) != marker + 8 ||
            (destination != previousTail && nest.adultAt(previousTail.x, previousTail.y, side)) ||
            colony.census(side).laid != laidBefore) {
            const auto position = [](GridPoint cell) {
                return std::to_string(cell.x) + "," + std::to_string(cell.y);
            };
            throw std::runtime_error(std::string(red ? "Red" : "Black") +
                (aroundBend ? " queen on the bend" : " queen in the straight corridor") +
                " failed to move from " + position(previousHead) + " to " + position(destination) +
                " before laying. Actual head " + position(head) + ", destination marker " +
                std::to_string(marker) + ", new eggs " + std::to_string(colony.census(side).laid - laidBefore));
        }
        previousTail = previousHead;
    }
    colony.step();
    const auto &census = colony.census(side);
    require(colony.queen(side) == route[moves - 1] && census.laid == laidBefore + 1 &&
                census.eggs == (aroundBend ? 1 : 2) && census.food == 4 &&
                colony.groundBroodAt(side, blocked) == static_cast<unsigned>(!aroundBend) &&
                colony.groundBroodAt(side, layingSite) == 1 &&
                !nest.adultAt(layingSite.x, layingSite.y, side) &&
                census.queenReserve == Nourishment::maximumReserve - (moves + 1) * Nourishment::basalCostPerTurn -
                    moves * Nourishment::movementCostPerStep - 5 * Nourishment::unitsPerPoint / 8,
            "A relocated queen failed to lay on the next stationary turn without disturbing brood or food");
}

void checkPlayerQueenMeal(bool abdomen, bool offer, int reserve) {
    SurfaceWorld world(42);
    Nest nest(world, Nest::Start{0, 0, false});
    DosSimSave save;
    constexpr auto side = Side::Black;
    prepareQueen(save, side, reserve);
    save.set("MeMode", 0);
    save.set("MePlane", 2);
    save.set("MeType", 0x18);
    save.set("MeHealth", 100);
    save.set("MeLocX", abdomen ? 30 : 40);
    save.set("MeLocY", 9);
    auto map = save.record("MapB");
    std::ranges::fill(map, std::uint8_t{0x2e});
    for (int x = 30; x <= 40; ++x)
        map[x * Nest::height + 9] = 0;
    nest.readDos(save);
    ColonySimulation colony(world, nest, {}, GameMode::Experimental);
    colony.readDos(save);
    nest.restoreDosPlayerMarker();

    const auto target = abdomen ? queenTail : queenHead;
    require(nest.yellow().carryingFood && (!offer || colony.nearestAnt(false, true) == target) &&
                !colony.nearestAnt(false) && colony.chooseAnt(target.x, target.y, true, side, offer),
            "The player could not select the queen to give a carried ration");
    const auto &census = colony.census(side);
    int turns = 0;
    while (turns < 8 && !census.queenMeals && !colony.encounters().refused) {
        ++turns;
        colony.step();
        nest.step();
    }
    const bool accepted = reserve <= 95;
    require(turns > 1 && nest.yellow().x == (abdomen ? 33 : 36) && nest.yellow().y == 9 &&
                nest.yellow().carryingFood == !accepted && census.queenMeals == static_cast<unsigned>(accepted) &&
                census.eaten == census.queenMeals && !census.queenRationsFetched && !census.food &&
                colony.encounters().refused == static_cast<unsigned>(!accepted) &&
                census.queenReserve == (reserve + (accepted ? 5 : 0)) * Nourishment::unitsPerPoint -
                    turns * Nourishment::basalCostPerTurn,
            "Queen ration handoff failed to conserve the physical piece or credit the meal");
    nest.writeDos(save);
    require(((save.get("MeType") & 8) != 0) == !accepted,
            "Queen ration handoff saved the wrong player carry state");
}

void checkFractionalSurplus() {
    SurfaceWorld world(42);
    Nest nest(world, Nest::Start{0, 0, false});
    DosSimSave save;
    save.set("MeMode", 0);
    save.set("MePlane", 2);
    save.set("MeLocX", 30);
    save.set("MeLocY", 9);
    save.set("MeHealth", 20);
    save.set("HealthB", 0);
    // The last published population is 100, so a 20-unit surplus contributes
    // less than a whole point to the queen before the next census.
    save.set("BpopT", 100);
    save.set("ListIndexB", 2);
    putActor(save, "Blist", 0, {35, 9}, 0x62, 9);
    putActor(save, "Blist", 1, {34, 9}, 0x6a, 9);
    const auto map = save.record("MapB");
    std::ranges::fill(map, std::uint8_t{0x2e});
    for (int x = 30; x <= 35; ++x)
        map[static_cast<std::size_t>(x * 64 + 9)] = x == 30 ? 0x10 : 0;
    nest.readDos(save);
    ColonySimulation colony(world, nest, {}, GameMode::Experimental);
    colony.readDos(save);
    nest.restoreDosPlayerMarker();
    require(nest.command(30, 9, true) && nest.step() == Nest::StepResult::FoodHandled,
            "Fractional test's yellow meal failed");
    world.random() = GameRandom(0);
    colony.step();
    const auto &live = colony.census(Side::Black);
    require(live.queenAlive && live.queenReserve > 0 &&
                live.queenReserve < Nourishment::unitsPerPoint / 2 && !live.queenMeals,
            "A fractional food surplus was discarded or confused with a whole meal");
    DosSimSave roundtrip;
    colony.writeDos(roundtrip);
    require(roundtrip.get("HealthB") == 1, "A positive subpoint queen reserve must save alive");
    for (unsigned i = 1; i < 15; ++i)
        colony.step();
    require(live.queenAlive && live.queenReserve > 0 &&
                live.queenReserve < Nourishment::unitsPerPoint / 2 && !live.laid,
            "Basal cost killed the queen before her scheduled laying turn");
    colony.step();
    require(live.laid == 0 && live.queenReserve > 0, "An underfunded queen laid an egg");
    for (int turn = 0; turn < 128 && live.queenAlive; ++turn)
        colony.step();
    const auto at = colony.queen(Side::Black);
    require(!live.queenAlive && live.queenReserve == 0 &&
                colony.corpseAt({at.x, at.y, CombatPlane::BlackNest}) == AntCorpse::Black &&
                !nest.adultAt(at.x, at.y, Side::Black),
            "A starved resident queen failed to leave her body on the floor");
}

} // namespace

void checkQueenCare() {
    checkFractionalSurplus();
    checkPlayerQueenMeal(false, false, 95);
    checkPlayerQueenMeal(true, false, 95);
    checkPlayerQueenMeal(true, true, 95);
    checkPlayerQueenMeal(false, false, 100);
    for (const auto side : {Side::Black, Side::Red}) {
        checkQueenBasalCost(side);
        for (unsigned pieces = 1; pieces <= 4; ++pieces)
            checkLayingOnFood(side, pieces);
        checkLayingTurnaround(side, false);
        checkLayingTurnaround(side, true);
        for (const int initial : {94, 95, 96})
            checkMealThreshold(side, initial);
        checkSeeking(side, 30, false, false);
        checkSeeking(side, 31, false, false);
        checkSeeking(side, 30, true, false);
        checkSeeking(side, 30, false, true);
        for (const auto situation : {QueenCare::Home, QueenCare::Outside, QueenCare::Blocked,
                                     QueenCare::NoWorker, QueenCare::NoFood, QueenCare::Carrying,
                                     QueenCare::Lost, QueenCare::CarryingBrood, QueenCare::LocalFood,
                                     QueenCare::LocalAndCargo})
            verifyQueenCare(side, situation);
    }
}

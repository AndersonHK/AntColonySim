#include "Tiles.h"
#include "EditionProfile.h"
#include "GameDesktop.h"
#include "IndexedFrameOracle.h"
#include "LocalWorldScene.h"
#include "QuickGame.h"
#include "Resources.h"

#include <algorithm>
#include <array>
#include <cstdlib>
#include <iostream>
#include <stdexcept>
#include <vector>

namespace {

using namespace antcolonysim;
using namespace std::chrono_literals;
using Side = Nest::Colony;

void require(bool condition, const char *message) {
    if (!condition)
        throw std::runtime_error(message);
}

void show(QuickGame &game, CombatPlane plane) {
    game.showPlane(plane != CombatPlane::Surface,
                   plane == CombatPlane::RedNest ? Side::Red : Side::Black);
}

unsigned totalWins(const QuickGame &game) {
    const auto &simulation = game.simulation();
    return simulation.census(Side::Black).fightsWon + simulation.census(Side::Red).fightsWon;
}

void putCombatant(DosSimSave &save, Side plane, std::size_t slot, GridPoint at, int type, int mode) {
    const std::string list = plane == Side::Black ? "Blist" : "Rlist";
    save.set(list + "X", at.x, slot);
    save.set(list + "Y", at.y, slot);
    save.set(list + "T", type, slot);
    save.set(list + "M", mode, slot);
    save.set(list + "S", 0, slot);
}

DosSimSave combatFixture(const Resources &resources, std::uint16_t seed = 1) {
    QuickGame initial(resources, seed);
    auto save = initial.toDos();
    save.set("MeMode", 2);
    save.set("MeMoveMe", 0);
    save.set("ListIndexA", 0);
    for (const auto side : {Side::Black, Side::Red}) {
        const bool red = side == Side::Red;
        auto terrain = save.record(red ? "MapR" : "MapB");
        for (int x = 24; x <= 46; ++x)
            for (int y = 5; y <= 15; ++y)
                terrain[static_cast<std::size_t>(x * Nest::height + y)] = 0;
        save.set(red ? "ListIndexR" : "ListIndexB", 2);
        save.set(red ? "HealthR" : "HealthB", 100);
        putCombatant(save, side, 0, {42, 10}, red ? 0xe2 : 0x62, 9);
        putCombatant(save, side, 1, {41, 10}, red ? 0xea : 0x6a, 9);
    }
    return save;
}

void requireFightTile(QuickGame &game, CombatPosition tile, GridPoint origin) {
    show(game, tile.plane);
    const auto side = game.viewedColony();
    const auto &colony = game.simulation();
    require(game.lifeAt(tile.x, tile.y) && colony.fightingAt(tile.x, tile.y, true, side) &&
                !game.lifeAt(origin.x, origin.y) && !colony.fightingAt(origin.x, origin.y, true, side),
            "Fighters did not occupy only their shared fight tile");
    std::array<LocalWorldCell, 9> cells{};
    LocalWorldScene scene{{tile.x - 1, tile.y - 1}, 3, 3, cells, {}};
    describeLocalWorld(game, scene, -1, -1, nullptr, false);
    require(cells[4].sprite && cells[4].sprite->index >= 0x70 && cells[4].sprite->index < 0x77 &&
                std::ranges::count_if(cells, [](const LocalWorldCell &cell) {
                    return cell.sprite && cell.sprite->index >= 0x70 && cell.sprite->index < 0x77;
                }) == 1,
            "A shared fight did not render one animation at its occupied tile");
}

void verifyFight(const Resources &resources) {
    auto save = combatFixture(resources);
    constexpr CombatPosition tile{31, 9, CombatPlane::BlackNest};
    constexpr GridPoint origin{32, 9};
    save.set("ListIndexB", 4);
    putCombatant(save, Side::Black, 2, origin, 0xb6, 7);
    putCombatant(save, Side::Black, 3, {tile.x, tile.y}, 0x12, 0);
    auto game = QuickGame::fromDos(resources, save);
    const auto &simulation = game->simulation();
    const auto castes = [&] {
        const auto &black = simulation.census(Side::Black);
        const auto &red = simulation.census(Side::Red);
        return std::array{black.workers, black.soldiers, red.workers, red.soldiers};
    };
    require(castes() == std::array{1, 0, 0, 1}, "The combat fixture has the wrong starting castes");
    const auto winsBefore = totalWins(*game);
    (void)game->update(125ms);
    require(simulation.encounters().fights == 1, "Adjacent enemies did not start one fight");
    requireFightTile(*game, tile, origin);
    require(castes() == std::array{1, 0, 0, 1},
            "Sharing one fight tile changed the roster count or caste of a live fighter");

    auto restored = QuickGame::fromDos(resources, game->toDos());
    show(*restored, tile.plane);
    require(restored->lifeAt(tile.x, tile.y) == 0x12 && restored->lifeAt(origin.x, origin.y) == 0xb6,
            "Saving during a fight did not keep both live ants in distinct tiles");

    const auto checkpoint = game->toNative();
    auto resumed = QuickGame::fromNative(resources, checkpoint, 2);
    requireFightTile(*resumed, tile, origin);
    require(resumed->toNative() == checkpoint, "The native checkpoint changed an active fight");
    for (int turn = 0; turn < 512 && game->simulation().encounters().deaths == 0; ++turn) {
        (void)game->update(125ms);
        (void)resumed->update(125ms);
        require(resumed->toNative() == game->toNative(),
                "A native checkpoint changed combat on continuation");
    }
    const auto &encounter = simulation.encounters();
    const auto winner = game->lifeAt(tile.x, tile.y);
    const bool redWon = (winner & 0x80) != 0;
    require(encounter.deaths == 1 && encounter.lastVictim == tile && encounter.lastVictimId >= 4 &&
                winner && !simulation.fightingAt(tile.x, tile.y, true, Side::Black) &&
                simulation.corpseAt(tile) == ((winner & 0x80) ? AntCorpse::Black : AntCorpse::Red) &&
                totalWins(*game) == winsBefore + 1,
            "The losing ant did not leave a corpse under the surviving ant on the fight tile");
    require(castes() == (redWon ? std::array{0, 0, 0, 1} : std::array{1, 0, 0, 0}) &&
                (winner & 0xf8) == (redWon ? 0xb0 : 0x10),
            "The winning ant's caste or the losing ant's census removal was incorrect");
    std::array<LocalWorldCell, 1> cells{};
    LocalWorldScene scene{{tile.x, tile.y}, 1, 1, cells, {}};
    describeLocalWorld(*game, scene, -1, -1, nullptr, false);
    require(cells[0].sprite && cells[0].sprite->index == (winner & 0x7f) &&
                cells[0].corpse && cells[0].corpse->bank == TileSprite::Bank::Corpse,
            "A released fight tile did not draw the survivor over the corpse");

    (void)game->update(125ms * 29);
    (void)resumed->update(125ms * 29);
    const auto agedCorpse = game->toNative();
    require(resumed->toNative() == agedCorpse, "The resumed fight changed recovery or corpse aging");
    auto afterCombat = QuickGame::fromNative(resources, agedCorpse);
    require(simulation.corpseAt(tile) &&
                afterCombat->simulation().corpseAt(tile) == simulation.corpseAt(tile) &&
                afterCombat->toNative() == agedCorpse,
            "The native checkpoint lost the aged corpse or its remaining lifetime");
}

void verifyRelinquishedAntFights(const Resources &resources) {
    auto save = combatFixture(resources);
    constexpr GridPoint worker{31, 9}, enemy{32, 9};
    save.set("MeMode", 0);
    save.set("MeType", 0x10);
    save.set("MeHealth", 100);
    save.set("MePlane", 2);
    save.set("MeLocX", worker.x);
    save.set("MeLocY", worker.y);
    save.set("ListIndexB", 3);
    putCombatant(save, Side::Black, 2, enemy, 0xb6, 7);

    SurfaceWorld world(1);
    Nest nest(world);
    ColonySimulation colony(world, nest, {}, GameMode::Experimental);
    world.readDos(save);
    nest.readDos(save);
    colony.readDos(save);
    nest.restoreDosPlayerMarker();
    colony.rebuildDosRoutes();

    colony.releasePlayerControl();
    colony.step();
    require(!nest.playerActive() && colony.encounters().fights == 1 &&
                colony.encounters().yellowFights == 0 &&
                colony.fightingAt(worker.x, worker.y, true, Side::Black),
            "A relinquished ant was treated as the controlled ant during offscreen combat");
    for (int turn = 0; turn < 512 && colony.encounters().deaths == 0; ++turn)
        colony.step();
    const auto corpse = colony.corpseAt({worker.x, worker.y, CombatPlane::BlackNest});
    require(colony.encounters().deaths == 1 && colony.encounters().playerBattleDeaths == 0 &&
                corpse && corpse != AntCorpse::Yellow,
            "Defeat in offscreen combat was treated as a controlled-ant death");
}

void verifyQueenFight(const Resources &resources) {
    bool queenWon = false, soldierWon = false;
    for (std::uint16_t seed = 1; seed <= 8 && (seed <= 2 || !queenWon || !soldierWon); ++seed) {
        const bool attackTail = seed % 2 == 0;
        auto save = combatFixture(resources, seed);
        const CombatPosition tile{attackTail ? 41 : 42, 10, CombatPlane::RedNest};
        const GridPoint origin{attackTail ? 40 : 43, 10};
        const GridPoint otherSegment{attackTail ? 42 : 41, 10};
        save.set("MeMode", 0);
        save.set("MeType", 0x10);
        save.set("MeHealth", 100);
        save.set("MePlane", 3);
        save.set("MeLocX", origin.x);
        save.set("MeLocY", origin.y);

        auto worker = QuickGame::fromDos(resources, save);
        (void)worker->update(125ms);
        require(!worker->simulation().encounters().fights,
                "A worker attacked a resident enemy queen");

        save.set("MeType", 0x30);
        auto game = QuickGame::fromDos(resources, save);
        require(game->commandWorld(tile.x, tile.y, false, true, Side::Red),
                "The yellow soldier could not target the queen segment");
        (void)game->update(125ms);
        require(game->simulation().encounters().yellowFights == 1 &&
                    game->yellow().x == tile.x && game->yellow().y == tile.y,
                "The yellow soldier did not join the targeted queen segment");
        requireFightTile(*game, tile, origin);
        const auto otherMarker = game->lifeAt(otherSegment.x, otherSegment.y);
        require(otherMarker == (attackTail ? 0xe2 : 0xea), "The queen's other segment moved during combat");

        auto restored = QuickGame::fromDos(resources, game->toDos());
        show(*restored, tile.plane);
        require(restored->yellow().x == origin.x && restored->yellow().y == origin.y &&
                    restored->lifeAt(tile.x, tile.y) == (attackTail ? 0xea : 0xe2),
                "A saved yellow-queen fight did not preserve both actors");

        GameDesktop desktop(resources, 30);
        desktop.begin(*game);
        for (int turn = 0; turn < 512 && game->simulation().encounters().deaths == 0; ++turn)
            (void)game->update(125ms);
        const auto &simulation = game->simulation();
        const bool queenAlive = simulation.census(Side::Red).queenAlive;
        require(simulation.encounters().deaths == 1 && simulation.encounters().lastVictim == tile &&
                    !simulation.fightingAt(tile.x, tile.y, true, Side::Red) &&
                    simulation.corpseAt(tile) == (queenAlive ? AntCorpse::Yellow : AntCorpse::Red) &&
                    game->lifeAt(tile.x, tile.y) == (queenAlive ? (attackTail ? 0xea : 0xe2) : 0xff) &&
                    game->lifeAt(otherSegment.x, otherSegment.y) == (queenAlive ? otherMarker : 0),
                "A queen fight did not preserve the winner and remove the losing ant");
        queenWon |= queenAlive;
        soldierWon |= !queenAlive;
        if (queenAlive) {
            show(*game, CombatPlane::BlackNest);
            desktop.observe(*game);
            const auto [left, top] = game->viewOrigin();
            require(game->viewedColony() == Side::Red && game->underground() &&
                        left + game->viewColumns() / 2 == tile.x && top == 0,
                    "A red nest battle death did not focus its actual plane and fight cell");
            auto defeated = game->toDos();
            require(defeated.get("MeMode") == 1 && defeated.get("MeHealth") == 0,
                    "The defeated yellow soldier was exported as alive");
            const auto slot = defeated.get("ListIndexB");
            putCombatant(defeated, Side::Black, static_cast<std::size_t>(slot), {40, 10}, 1, 8);
            defeated.set("ListIndexB", slot + 1);
            auto rebirth = QuickGame::fromDos(resources, defeated);
            (void)rebirth->update(125ms);
            require(rebirth->simulation().encounters().rebirths == 1 &&
                        rebirth->simulation().rebornFromBrood(),
                    "A loaded combat defeat did not allow the yellow ant to be reborn");
        }
    }
    require(queenWon && soldierWon, "The contact fixtures missed one of the two queen fight outcomes");
}

constexpr std::uint16_t establishedRaidSeed = 2;

GridPoint prepareEstablishedRaid(const SurfaceWorld &yard, Nest &nest) {
    const int redColumn = yard.lastEntranceColumn(true);
    for (int x = std::max(1, redColumn - 8); x <= std::min(Nest::width - 2, redColumn + 8); ++x)
        for (int y = 2; y <= 24; ++y)
            nest.excavate(x, y, Side::Red);
    const GridPoint ration{yard.lastEntranceColumn(false), 2};
    nest.excavate(ration.x, ration.y, Side::Black);
    require(nest.storeFood(ration.x, ration.y, Side::Black),
            "Could not supply the defended nest with one physical ration");
    return ration;
}

void verifyRaidBalance(const Resources &resources, const std::optional<RaidPolicy> &policy) {
    const auto sine = resources.record(ResourceKind::TileSet, 1000);
    require(sine.has_value(), "Food resource missing from raid check");

    SurfaceWorld defensiveYard(1);
    Nest defensiveNest(defensiveYard, Nest::Start{64, 16, true});
    ColonySimulation defensive(defensiveYard, defensiveNest, *sine, GameMode::Quick, false, policy);
    require(defensive.census(Side::Red).soldiers > 0 &&
                defensive.census(Side::Black).adults() > defensive.census(Side::Red).adults(),
            "Defensive fixture did not start with an outnumbered red force");
    for (int turn = 0; turn < 160; ++turn) {
        defensive.step();
        defensiveYard.advanceSowBugs();
    }
    require(!defensive.census(Side::Red).raids &&
                defensive.encounters().raidEntries == defensive.encounters().blackRaidEntries,
            "The outnumbered red colony opened with a tunnel invasion");

    SurfaceWorld establishedYard(establishedRaidSeed);
    Nest establishedNest(establishedYard, Nest::Start{4, 155, true});
    const auto ration = prepareEstablishedRaid(establishedYard, establishedNest);
    ColonySimulation established(establishedYard, establishedNest, *sine, GameMode::Quick, false, policy);
    if (!policy) {
        for (int turn = 0; turn < 160; ++turn) {
            established.step();
            establishedYard.advanceSowBugs();
        }
        require(!established.census(Side::Red).raids &&
                    established.encounters().raidEntries == established.encounters().blackRaidEntries,
                "An installation without a raid profile initiated a raid");
        std::cout << "Unprofiled established colony kept its forces home for 160 turns.\n";
        return;
    }
    unsigned dispatchTurn = 0;
    unsigned entryTurn = 0;
    unsigned theftTurn = 0;
    unsigned withdrawalTurn = 0;
    unsigned homeTurn = 0;
    CombatantId carrier = 0;
    for (unsigned turn = 1; turn <= 1'400; ++turn) {
        const auto beforeBlack = established.census(Side::Black);
        const auto beforeRed = established.census(Side::Red);
        const auto previous = established.encounters();
        established.step();
        establishedYard.advanceSowBugs();
        const auto &black = established.census(Side::Black);
        const auto &red = established.census(Side::Red);
        const auto &encounter = established.encounters();
        require(black.food == beforeBlack.food +
                                  static_cast<int>(black.delivered - beforeBlack.delivered) -
                                  static_cast<int>(black.eaten - beforeBlack.eaten) +
                                  static_cast<int>(black.queenMeals - beforeBlack.queenMeals) -
                                  static_cast<int>(black.queenRationsFetched - beforeBlack.queenRationsFetched) -
                                  static_cast<int>(encounter.raidThefts - previous.raidThefts) &&
                    red.food == beforeRed.food +
                                    static_cast<int>(red.delivered - beforeRed.delivered) -
                                    static_cast<int>(red.eaten - beforeRed.eaten) +
                                    static_cast<int>(red.queenMeals - beforeRed.queenMeals) -
                                    static_cast<int>(red.queenRationsFetched - beforeRed.queenRationsFetched),
                "Raid transfer did not balance both physical nest inventories");
        if (!dispatchTurn && established.census(Side::Red).raids) {
            require(beforeRed.adults() > beforeBlack.adults(),
                    "The established raid started without a population advantage");
            dispatchTurn = turn;
        }
        if (!entryTurn && encounter.raidEntries > encounter.blackRaidEntries) {
            const auto hole = encounter.raidHole;
            const auto landing = encounter.raidLanding;
            require(dispatchTurn && turn >= dispatchTurn && hole.x > 0 &&
                        establishedYard.entranceColumnAt(false, hole) == landing.x &&
                        landing.y == 1 && establishedYard.tile(hole.x, hole.y) == 0x50 &&
                        establishedNest.tile(landing.x, 0, Side::Black) == 0x18 &&
                        (establishedNest.life(landing.x, 1, Side::Black) & 0x80) != 0,
                    "A dispatched red ant failed to cross a paired black entrance");
            entryTurn = turn;
        }
        if (!theftTurn && encounter.raidThefts) {
            const auto source = encounter.lastRaidTheft;
            require(entryTurn && encounter.raidThefts == 1 && source.tile == ration &&
                        establishedNest.tile(ration.x, ration.y, Side::Black) < 0x10 &&
                        (establishedNest.life(ration.x, ration.y, Side::Black) & 0x88) == 0x88,
                    "The raid did not debit the defended tile and mark the carrier");
            theftTurn = turn;
            carrier = source.ant;
        }
        const auto &withdrawal = encounter.lastRaidWithdrawal;
        if (carrier && !withdrawalTurn && encounter.raidWithdrawals > previous.raidWithdrawals &&
            withdrawal.ant == carrier) {
            const auto exit = withdrawal.surface;
            require(withdrawal.loaded && withdrawal.landing.y == 1 &&
                        establishedYard.entranceColumnAt(false, withdrawal.mouth) == withdrawal.landing.x &&
                        std::max(std::abs(exit.x - withdrawal.mouth.x),
                                 std::abs(exit.y - withdrawal.mouth.y)) == 1 &&
                        (establishedYard.life(exit.x, exit.y) & 0x88) == 0x88,
                    "The loaded raider did not withdraw beside a paired black entrance");
            withdrawalTurn = turn;
        }
        const auto &arrival = encounter.lastRaidReturn;
        if (carrier && !homeTurn && encounter.raidReturns > previous.raidReturns &&
            arrival.ant == carrier) {
            require(withdrawalTurn && arrival.loaded &&
                        arrival.landing.y == 1 &&
                        establishedYard.entranceColumnAt(true, arrival.mouth) == arrival.landing.x &&
                        (establishedNest.life(arrival.landing.x, 1, Side::Red) & 0x88) == 0x88,
                    "The same loaded actor did not reach a paired friendly entrance");
            homeTurn = turn;
        }
        if (homeTurn && encounter.raidDeposits && encounter.lastRaidDeposit.ant == carrier) {
            const auto destination = encounter.lastRaidDeposit.tile;
            require(encounter.raidThefts == 1 && encounter.raidDeposits == 1 &&
                        !encounter.raidCargoLost && red.delivered > beforeRed.delivered &&
                        (establishedNest.life(destination.x, destination.y, Side::Red) & 0x88) ==
                            0x80,
                    "The returning expedition failed to store its one stolen unit");
            std::cout << "Established expedition dispatched at " << dispatchTurn << ", crossed at "
                      << entryTurn << ", took one unit at " << theftTurn << ", withdrew at "
                      << withdrawalTurn << ", returned at " << homeTurn << " and deposited at "
                      << turn << ".\n";
            return;
        }
    }
    throw std::runtime_error("Established expedition did not complete one physical food transfer");
}

void verifyRaidCargoLoss(const Resources &resources, const RaidPolicy &policy) {
    const auto sine = resources.record(ResourceKind::TileSet, 1000);
    require(sine.has_value(), "Food resource missing from raid loss check");
    SurfaceWorld yard(establishedRaidSeed);
    Nest nest(yard, Nest::Start{4, 155, true});
    prepareEstablishedRaid(yard, nest);
    ColonySimulation simulation(yard, nest, *sine, GameMode::Quick, false, policy);
    for (unsigned turn = 1; turn <= 160; ++turn) {
        simulation.step();
        yard.advanceSowBugs();
        const auto before = simulation.encounters();
        if (!before.lastRaidWithdrawal.loaded)
            continue;
        const auto at = before.lastRaidWithdrawal.surface;
        const auto redStock = nest.foodUnits(Side::Red);
        const auto blackStock = nest.foodUnits(Side::Black);
        require((yard.life(at.x, at.y) & 0x88) == 0x88,
                "Raid casualty fixture did not find the loaded ant outside");
        const auto result = simulation.strikeSurface({at.x, at.y, 1, 1}, HazardCause::Foot);
        const auto &after = simulation.encounters();
        require(result.adults == 1 && !yard.life(at.x, at.y) &&
                    after.raidCargoLost == before.raidCargoLost + 1 &&
                    after.raidDeposits == before.raidDeposits &&
                    nest.foodUnits(Side::Red) == redStock &&
                    nest.foodUnits(Side::Black) == blackStock,
                "A raider casualty changed nest stock or failed to account for its carried ration");
        return;
    }
    throw std::runtime_error("Raid cargo loss fixture had no loaded withdrawal");
}

struct SoldierRaidFixture {
    DosSimSave save;
    GridPoint mouth;
    int shaftColumn;
};

SoldierRaidFixture soldierRaidFixture(const Resources &resources, GameMode mode, bool sold) {
    QuickGame initial(resources, 1);
    auto save = initial.toDos();
    if (mode == GameMode::Full) {
        save.set("CurGameType", 2);
        save.set("MeNestStarted", 1);
        save.set("ForSaleState", sold);
    }

    constexpr GridPoint gate{96, 32};
    constexpr int shaftColumn = gate.x - SurfaceWorld::nestColumns;
    auto yard = save.record("MapA");
    std::ranges::fill(save.record("HoleMapR"), std::uint8_t{0});
    for (int x = gate.x - 5; x <= gate.x + 2; ++x)
        for (int y = gate.y - 2; y <= gate.y + 2; ++y)
            yard[static_cast<std::size_t>(x * SurfaceWorld::height + y)] = 0;
    SurfaceWorld surface(1);
    surface.readDos(save);
    require(surface.placeEntranceAt(true, gate.x, gate.y) && surface.entrance(true, shaftColumn) == gate,
            "Black raid fixture could not create an off-row red mouth");
    surface.writeDos(save);

    const bool hasQueen = mode == GameMode::Quick;
    const int soldiers = hasQueen ? 24 : 3;
    const auto addSoldier = [&](int i, GridPoint at) {
        yard[static_cast<std::size_t>(at.x * SurfaceWorld::height + at.y)] = 0;
        save.set("AlistX", at.x, i);
        save.set("AlistY", at.y, i);
        save.set("AlistT", 0x32, i);
        save.set("AlistM", 0, i);
        save.set("AlistS", 0, i);
        const auto cell = SurfaceScentField::cellOf(at);
        const auto distance = std::max(std::abs(gate.x - at.x), std::abs(gate.y - at.y));
        save.set("PherMapRN", 255 - distance * 20,
                 static_cast<std::size_t>(cell.x * SurfaceScentField::height + cell.y));
    };
    save.set("ListIndexA", soldiers);
    addSoldier(0, {gate.x - 1, gate.y});
    const int top = std::clamp(gate.y - 2, 0, SurfaceWorld::height - 5);
    int added = 1;
    for (int dx = 1; dx <= 5 && added < soldiers; ++dx) {
        for (int y = top; y < top + 5 && added < soldiers; ++y) {
            if (dx != 1 || y != gate.y)
                addSoldier(added++, {gate.x - dx, y});
        }
    }
    const auto scent = SurfaceScentField::cellOf(gate);
    save.set("PherMapRN", 255, static_cast<std::size_t>(scent.x * SurfaceScentField::height + scent.y));

    auto tunnels = save.record("MapR");
    std::ranges::fill(tunnels, std::uint8_t{0x20});
    const auto shaft = static_cast<std::size_t>(shaftColumn * Nest::height);
    tunnels[shaft] = 0x18;
    for (std::size_t y = 1; y <= 7; ++y)
        tunnels[shaft + y] = 0;
    save.set("ListIndexR", hasQueen ? 2 : 1);
    for (int i = 0; i < (hasQueen ? 2 : 1); ++i) {
        save.set("RlistX", shaftColumn, i);
        save.set("RlistY", hasQueen ? 6 + i : 5, i);
        save.set("RlistT", hasQueen ? 0xe4 + i * 8 : 0x94, i);
        save.set("RlistM", 0, i);
        save.set("RlistS", 0, i);
    }
    return {std::move(save), gate, shaftColumn};
}

void verifyBlackSoldierRaids(const Resources &resources) {
    for (const auto &[mode, sold] : {std::pair{GameMode::Quick, false},
                                   std::pair{GameMode::Full, false},
                                   std::pair{GameMode::Full, true}}) {
        const auto fixture = soldierRaidFixture(resources, mode, sold);
        auto game = QuickGame::fromDos(resources, fixture.save);
        require(game->outcome() == CampaignOutcome::InProgress &&
                    game->simulation().census(Side::Red).adults() > 0,
                "Black raid fixture did not begin with a live enemy");
        (void)game->update(125ms);
        require(game->simulation().census(Side::Black).raids > 0 &&
                    game->simulation().encounters().blackRaidEntries == 0,
                "A soldier did not detect and approach the red scent at an adjacent mouth");
        game = QuickGame::fromDos(resources, game->toDos());

        bool crossed = false;
        for (int turn = 0; turn < 1024; ++turn) {
            (void)game->update(125ms);
            if (!crossed && game->simulation().encounters().blackRaidEntries) {
                const auto &arrival = game->simulation().encounters().lastBlackRaidEntry;
                game->showPlane(true, Side::Red);
                require(arrival.mouth == fixture.mouth && arrival.landing == GridPoint{fixture.shaftColumn, 1} &&
                            arrival.ant >= 4 && (game->lifeAt(arrival.landing.x, 1) & 0xf0) == 0x30,
                        "A saved black raider did not arrive as an actual soldier below the red mouth");
                crossed = true;
            }
            const auto active = game->yard().current();
            if (game->outcome() != CampaignOutcome::InProgress ||
                (mode == GameMode::Full && !game->yard().patch(active.x, active.y).red))
                break;
        }
        const auto &encounter = game->simulation().encounters();
        std::cout << "Black raid mode " << static_cast<int>(mode) << ", sold " << sold
                  << ": " << encounter.blackRaidEntries << " crossings, " << encounter.fights
                  << " fights, " << game->simulation().census(Side::Red).adults()
                  << " surviving red ants, outcome " << static_cast<int>(game->outcome()) << ".\n";
        const auto &red = game->simulation().census(Side::Red);
        const bool defeated = mode == GameMode::Quick ? !red.queenAlive : !red.adults();
        require(crossed && defeated &&
                    encounter.fights > 0 && encounter.lastVictim.plane == CombatPlane::RedNest,
                "A black raid entered without fighting and removing the final red defender");
        const bool won = mode == GameMode::Quick || sold;
        require(game->outcome() == (won ? CampaignOutcome::Won : CampaignOutcome::InProgress),
                "A real raid bypassed or failed to satisfy the campaign victory conditions");
    }

    auto decoy = soldierRaidFixture(resources, GameMode::Quick, false);
    std::ranges::fill(decoy.save.record("HoleMapR"), std::uint8_t{0});
    auto game = QuickGame::fromDos(resources, decoy.save);
    (void)game->update(125ms);
    require(!game->simulation().census(Side::Black).raids &&
                !game->simulation().encounters().blackRaidEntries,
            "A scent or entrance tile without a linked shaft triggered an invasion");
}

bool requestFromAdjacentCarrier(QuickGame &game) {
    const auto player = game.yellow();
    if (!player.underground)
        return false;
    game.showPlane(true, player.colony);
    for (const int dx : {-1, 0, 1}) {
        for (const int dy : {-1, 0, 1}) {
            const int x = player.x + dx;
            const int y = player.y + dy;
            if (x < 0 || y < 0 || x >= Nest::width || y >= Nest::height)
                continue;
            const auto marker = game.lifeAt(x, y);
            const unsigned caste = marker & 0x70U;
            if (marker < 0x80 && (marker & 8) && caste >= 0x10 && caste < 0x60 &&
                game.commandWorld(x, y, true, true, player.colony))
                return true;
        }
    }
    return false;
}

bool checkSharingSeed(const Resources &resources, std::uint16_t seed) {
    QuickGame game(resources, seed);
    for (unsigned turn = 1; turn <= 2'400; ++turn) {
        const auto before = game.simulation().encounters().shared;
        const bool requested = requestFromAdjacentCarrier(game);
        (void)game.update(125ms);
        const auto &after = game.simulation().encounters();
        if (after.shared == before)
            continue;
        require(after.amount > 0 && after.donorBefore > after.donorAfter &&
                    after.receiverAfter > after.receiverBefore &&
                    after.donorBefore - after.donorAfter == after.amount &&
                    after.receiverAfter - after.receiverBefore == after.amount &&
                    after.donorBefore + after.receiverBefore ==
                        after.donorAfter + after.receiverAfter,
                "Food sharing failed to debit and credit the same amount in two bodies");
        if (!requested || after.gave)
            continue;
        std::cout << "Encounter seed " << seed << " received " << after.amount << '/' << Nourishment::unitsPerPoint
                  << " conserved food points at " << turn << ".\n";
        return true;
    }
    return false;
}

void verifySharing(const Resources &resources) {
    constexpr std::array<std::uint16_t, 3> seeds{2, 32, 57};
    require(std::ranges::any_of(seeds, [&](auto seed) { return checkSharingSeed(resources, seed); }),
            "Seeded play did not honor a food request to a friendly carrier");
}

unsigned verifySpiderFrame(const Resources &resources, QuickGame &game) {
    game.showSpider();
    require(!game.underground(), "Focusing on the predator did not switch to the surface");
    const auto predator = game.simulation().spider().position;
    const auto [left, top] = game.viewOrigin();
    std::vector<std::uint32_t> frame(QuickGame::width * QuickGame::height);
    game.render(frame);
    const Tiles tiles(resources);
    std::array<std::uint32_t, 256> baseline{};
    unsigned changed = 0;

    for (int y = std::max(top, predator.y - 2);
         y <= std::min(top + QuickGame::height / 16 - 1, predator.y + 2); ++y) {
        for (int x = std::max(left, predator.x - 2);
             x <= std::min(left + QuickGame::width / 16 - 1, predator.x + 2); ++x) {
            if (game.lifeAt(x, y) != 0)
                continue;
            tiles.draw(baseline, game.groundAt(x, y));
            for (int row = 0; row < 16; ++row) {
                const auto offset = ((y - top) * 16 + row) * QuickGame::width + (x - left) * 16;
                for (int column = 0; column < 16; ++column) {
                    if (frame[static_cast<std::size_t>(offset + column)] !=
                        baseline[static_cast<std::size_t>(16 * row + column)])
                        ++changed;
                }
            }
        }
    }
    require(changed > 0, "The rendered map had no predator pixels above empty ground");
    return changed;
}

std::array<std::uint32_t, 256> playerTile(const IndexedCompositeFrame &frame,
                                          const QuickGame &game) {
    const auto [left, top] = game.viewOrigin();
    const auto player = game.yellow();
    const int x = player.x - left;
    const int y = player.y - top;
    require(frame.valid() && x >= 0 && x < QuickGame::width / 16 && y >= 0 &&
                y < QuickGame::height / 16,
            "Rebirth presentation left the player outside the rendered view");
    std::array<std::uint32_t, 256> tile{};
    for (int row = 0; row < 16; ++row) {
        const auto start = static_cast<std::size_t>((y * 16 + row) * QuickGame::width + x * 16);
        std::ranges::copy(frame.world.subspan(start, 16), tile.begin() + row * 16);
    }
    return tile;
}

std::vector<std::uint32_t> desktopFrame(GameDesktop &desktop, QuickGame &game) {
    std::vector<std::uint32_t> frame(IndexedCompositeFrame::pixelCount);
    desktop.observe(game);
    antcolonysim::test::renderDesktop(desktop, game, frame);
    return frame;
}

void verifyRebirthPresentation(const Resources &resources, GameDesktop &dismissal,
                               GameDesktop &timeout, QuickGame &game) {
    const auto journal = game.actionCount();
    dismissal.observe(game);
    timeout.observe(game);
    const auto egg = playerTile(dismissal.layers(game), game);
    require(game.underground() && game.viewedColony() == Side::Black,
            "Rebirth presentation did not focus the black nest");
    require(dismissal.advancePresentation(100ms) && playerTile(dismissal.layers(game), game) == egg,
            "Rebirth animation failed to hold the first stage");
    require(dismissal.advancePresentation(800ms), "Rebirth stopped before its second stage");
    const auto second = playerTile(dismissal.layers(game), game);
    require(dismissal.advancePresentation(450ms), "Rebirth stopped before its later stages");
    const auto later = playerTile(dismissal.layers(game), game);
    require(egg != second && second != later && egg != later,
            "The rebirth stages did not render distinct player tiles");

    GameDesktop control(resources, 30);
    control.begin(game);
    const auto plainTile = playerTile(control.layers(game), game);
    const auto plainFrame = desktopFrame(control, game);
    require(plainTile != egg && plainTile != later, "Rebirth initially drew the ordinary player");

    require(dismissal.advancePresentation(1'400ms), "Rebirth stopped before its notification");
    require(playerTile(dismissal.layers(game), game) == plainTile &&
                desktopFrame(dismissal, game) != plainFrame,
            "The rebirth notification was not composited over the restored player");
    const auto card = resources.picture(9101);
    const auto palette = resources.palette();
    const auto frame = desktopFrame(dismissal, game);
    for (int y = 20; y < card.height; ++y)
        for (int x = 0; x < card.width; ++x) {
            const auto at = y * card.width + x;
            if (card.opaque.empty() || card.opaque[at])
                require(frame[(85 + y) * QuickGame::width + 153 + x] == palette[card.pixels[at]],
                        "Rebirth illustration differs from the installed event picture");
        }
    const auto speed = dismissal.speedFactor();
    require(dismissal.key(game, ' ') && dismissal.speedFactor() == speed &&
                !dismissal.advancePresentation(0ms) && desktopFrame(dismissal, game) == plainFrame,
            "Dismissing rebirth leaked its input or left presentation pixels behind");

    require(playerTile(timeout.layers(game), game) == egg && timeout.advancePresentation(2'750ms) &&
                desktopFrame(timeout, game) != plainFrame,
            "The independent rebirth notification did not start");
    require(timeout.advancePresentation(8s) && !timeout.advancePresentation(0ms) &&
                desktopFrame(timeout, game) == plainFrame && game.actionCount() == journal,
            "Rebirth timeout left visible state or recorded a gameplay command");
}

void verifyCaptureAndRebirth(const Resources &resources) {
    const bool importedCapture =
        readEditionProfile(resources.dataDirectory() / editionProfileFilename).events.contains(3);
    // This opening allows a heading-aligned pursuit before the guided capture.
    constexpr std::uint16_t seed = 9;
    QuickGame game(resources, seed);
    GameDesktop dismissal(resources, 30);
    GameDesktop timeout(resources, 30);
    dismissal.begin(game);
    timeout.begin(game);
    require(!dismissal.advancePresentation(0ms) && !timeout.advancePresentation(0ms),
            "Rebirth presentation was already active before the encounter");
    const auto pixels = verifySpiderFrame(resources, game);
    unsigned rayTurn = 0;
    unsigned captureTurn = 0;
    GridPoint captureCell{};
    for (unsigned turn = 1; turn <= 280; ++turn) {
        const auto before = game.simulation().encounters();
        const auto from = game.yellow();
        const auto oldSpider = game.simulation().spider();
        if (turn == 1 || turn % 8 == 0) {
            (void)game.commandWorld(oldSpider.position.x, oldSpider.position.y, false, false,
                                    Side::Black);
        }
        (void)game.update(125ms);
        const auto &after = game.simulation().encounters();
        const auto spider = game.simulation().spider();
        if (!rayTurn && !from.underground && spider.target == std::uint32_t{1}) {
            const auto heading = gridNeighbor({0, 0}, oldSpider.heading);
            const int dx = from.x - oldSpider.position.x;
            const int dy = from.y - oldSpider.position.y;
            if (std::max(std::abs(dx), std::abs(dy)) > 1 && dx * heading.x + dy * heading.y > 0 &&
                std::abs(dx * heading.y - dy * heading.x) <= 1) {
                rayTurn = turn;
            }
        }
        if (!captureTurn && after.caught > before.caught && after.lastCapturedId == 1 &&
            spider.cooldown > oldSpider.cooldown) {
            const auto victim = after.lastCaptured;
            require(!from.underground && victim.plane == CombatPlane::Surface &&
                        GridPoint{victim.x, victim.y} == spider.position,
                    "The capture did not happen on the predator's occupied surface cell");
            require(game.simulation().playerAlive() == (after.rebirths > before.rebirths),
                    "The captured yellow ant remained active without a replacement");
            captureCell = spider.position;
            captureTurn = turn;
            const auto first = desktopFrame(dismissal, game);
            const auto deathView = game.viewOrigin();
            require(!game.underground() && desktopFrame(timeout, game) == first &&
                        timeout.advancePresentation(160ms),
                    "The independent capture picture did not start on the same frame");
            require(dismissal.advancePresentation(160ms), "Spider attack presentation stopped early");
            require((desktopFrame(dismissal, game) != first) == importedCapture,
                    "Spider attack did not use the prepared overlay or static fallback");
            require(dismissal.advancePresentation(900ms), "A long update stopped a looping view");
            for (int frame = 0; frame < 6; ++frame) {
                require(timeout.advancePresentation(150ms),
                        "A short update stopped a looping view");
            }
            require(desktopFrame(dismissal, game) == desktopFrame(timeout, game),
                    "Capture animation phase depended on how elapsed time was split");
            require(!game.underground() && game.viewOrigin() == deathView,
                    "The spider picture moved away from the death site before dismissal");
            require(dismissal.key(game, 13) && timeout.key(game, 13),
                    "Spider attack picture did not dismiss");
        }
        if (captureTurn && after.rebirths > before.rebirths) {
            const auto player = game.yellow();
            require(player.underground && player.colony == Side::Black &&
                        game.yellowHealth() > 90 * Nourishment::unitsPerPoint,
                    "A captured player did not return to the black nest in good health");
            show(game, CombatPlane::BlackNest);
            require(game.lifeAt(player.x, player.y) == 0xff,
                    "Rebirth did not place the new player on the map");
            show(game, CombatPlane::Surface);
            require(game.lifeAt(captureCell.x, captureCell.y) != 0xff,
                    "The captured player marker survived at the old surface position");
            require(rayTurn != 0, "No heading-aligned player pursuit occurred before capture");
            show(game, CombatPlane::BlackNest);
            verifyRebirthPresentation(resources, dismissal, timeout, game);
            QuickGame replacement(resources, seed);
            desktopFrame(timeout, replacement);
            require(!timeout.advancePresentation(0ms),
                    "Changing to a session with a lower capture count replayed the capture");
            std::cout << "Encounter seed " << seed << " rendered " << pixels
                      << " predator pixels, acquired a ray target at " << rayTurn
                      << ", captured at " << captureTurn << ", and rebirthed at " << turn << ".\n";
            return;
        }
    }
    throw std::runtime_error(
        "Guided seeded play did not realize predator capture and player rebirth");
}

} // namespace

void checkRaidPolicy() {
    constexpr std::array<std::uint8_t, raidPolicyBytes> bytes{
        8, 0, 24, 0, 46, 0, 3, 0, 3, 0, 90, 0, 4, 0, 17, 0,
        5, 0, 9, 0, 12, 0, 40, 0,
    };
    const std::optional policy{decodeRaidPolicy(bytes)};
    RaidObservation observation{60, 30, 80 * Nourishment::unitsPerPoint, 180, true, true, 0};
    std::vector<int> ranges;
    const auto draw = [&](int range) {
        ranges.push_back(range);
        return range == 40 ? 4 : 0;
    };
    const auto opened = assessRaid(observation, policy, draw);
    require(opened.priority == ColonyNeed::None && opened.window == RaidWindow::Opened &&
                opened.turns == 16 && ranges == std::vector{5, 9, 40},
            "Raid controller did not consume the imported probe and duration ranges in order");
    observation.space = 179;
    ranges.clear();
    const auto expanding = assessRaid(observation, policy, draw);
    require(expanding.priority == ColonyNeed::Expansion && expanding.window == RaidWindow::None &&
                ranges.empty(),
            "The imported floor requirement failed to defer a raid");

    observation.population = 150;
    observation.queenReserve = 40 * Nourishment::unitsPerPoint;
    const auto defensive = assessRaid(observation, {}, draw);
    require(defensive.priority == ColonyNeed::Recovery && defensive.window == RaidWindow::None &&
                ranges.empty(), "Defensive fallback opened a raid or drew RNG");
    observation.queenReserve = 25 * Nourishment::unitsPerPoint - 1;
    require(assessRaid(observation, {}, draw).priority == ColonyNeed::UrgentRecovery,
            "A subpoint shortage was ignored at the raid recovery boundary");
    ++observation.queenReserve;
    require(assessRaid(observation, {}, draw).priority == ColonyNeed::Recovery,
            "Equality was counted as a shortage at the raid recovery boundary");
    observation.activeTurns = 3;
    const auto resumed = assessRaid(observation, {}, draw);
    require(resumed.window == RaidWindow::Existing && resumed.turns == 2 && ranges.empty(),
            "Defensive fallback discarded or extended an existing raid window");

    auto invalid = bytes;
    invalid[6] = 0;
    bool rejected = false;
    try {
        static_cast<void>(decodeRaidPolicy(invalid));
    } catch (const std::runtime_error &) {
        rejected = true;
    }
    require(rejected, "Raid profile accepted a zero population divisor");
}

void checkEncounter(const antcolonysim::Resources &resources) {
    const auto policy = readEditionProfile(resources.dataDirectory() / editionProfileFilename).raidPolicy;
    verifyFight(resources);
    verifyRelinquishedAntFights(resources);
    verifyQueenFight(resources);
    verifyRaidBalance(resources, policy);
    if (policy)
        verifyRaidCargoLoss(resources, *policy);
    verifyBlackSoldierRaids(resources);
    verifySharing(resources);
    verifyCaptureAndRebirth(resources);
}

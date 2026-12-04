#include "DosSimPoint.h"
#include "Nest.h"
#include "Scenario.h"
#include "SurfaceWorld.h"
#include "LocalTables.h"
#include "YardLife.h"

#include <algorithm>
#include <array>
#include <limits>
#include <stdexcept>
#include <string>

namespace antcolonysim {
namespace {

int ranged(const DosSimSave &save, std::string_view name, int low, int high,
           std::size_t index = 0) {
    const auto value = save.get(name, index);
    if (value < low || value > high) {
        throw std::runtime_error("Invalid DOS saved value for " + std::string(name));
    }
    return static_cast<int>(value);
}

std::uint16_t word(const DosSimSave &save, std::string_view name, std::size_t index = 0) {
    return static_cast<std::uint16_t>(save.get(name, index));
}

constexpr bool surfaceWater(std::uint8_t tile) noexcept {
    return tile >= 0x74 && tile <= 0x77;
}

constexpr int pileUnits(int tile, int first) noexcept {
    return tile >= first && tile <= first + 3 ? tile - first + 1 : 0;
}

bool validBoyFrame(int frame) {
    const auto &art = localTables().yard;
    // Walking, standing and mowing use bands. The authored interior and doorway
    // poses supply the other frame numbers, including -1 for a hidden pose.
    return (frame >= 0 && frame < 12) || (frame >= 20 && frame < 24) ||
           (frame >= 100 && frame < 112) || frame == 905 ||
           std::ranges::find(art.outF, frame) != art.outF.end() ||
           std::ranges::any_of(art.poses,
                               [frame](const auto &pose) { return pose.frame == frame; });
}

constexpr std::array holeRecords{"HoleMapB", "HoleMapR"};
constexpr std::array lastHoleRecords{"LastNewHoleB", "LastNewHoleR"};
constexpr std::array lastExitRecords{"LastNewExitB", "LastNewExitR"};

} // namespace

void SurfaceWorld::readDos(const DosSimSave &save) {
    const auto map = save.record("MapA");
    house_ = save.get("TERRAINset") == 1;
    const auto yard = readDosPoint(save, "CurYardPnt");
    // The indoor drop direction is determined by the yard cell and has no DOS save record.
    dropDirection_ = house_ ? houseDropDirection(yard.x * 16 + yard.y) : 0;
    foodUnits_ = 0;
    for (std::size_t x = 0; x < ground_.size(); ++x) {
        for (std::size_t y = 0; y < ground_[x].size(); ++y) {
            const auto tile = map[x * height + y];
            // The DOS map has already overwritten the dry grass under a raindrop.
            ground_[x][y] = !house_ && surfaceWater(tile) ? 0 : tile;
            foodUnits_ += foodUnitsForTile(ground_[x][y]);
        }
        life_[x].fill(0);
        brood_[x].fill(0);
        barrierUnderlay_[x].fill(0);
    }
    std::array<int, width> linksAtX{};
    for (std::size_t side = 0; side < entrances_.size(); ++side) {
        const auto holes = save.record(holeRecords[side]);
        const bool storesRows = readDosPoint(save, lastExitRecords[side]).y == 1;
        for (int c = 0; c < nestColumns; ++c) {
            if (!holes[c])
                continue;
            const int x = storesRows ? surfaceX(side != 0, c) : holes[c];
            if (x >= width)
                throw std::runtime_error("DOS hole map points outside the surface");
            ++linksAtX[x];
        }
    }
    const auto stampedMouth = [&](GridPoint at) {
        const auto tile = map[at.x * height + at.y];
        return house_ ? tile >= 0x80 && tile <= 0x8f : tile == 0x50;
    };
    for (std::size_t side = 0; side < entrances_.size(); ++side) {
        const auto holes = save.record(holeRecords[side]);
        const auto latestMouth = readDosPoint(save, lastHoleRecords[side]);
        const auto latestExit = readDosPoint(save, lastExitRecords[side]);
        const auto findMouth = [&](int x, int column) {
            const GridPoint nominal{x, column};
            // The DOS column supplies Y for legacy links. A shifted native mouth stays
            // in the column's two-X band and is the only link using that surface X.
            if ((x / 2 != column && x != surfaceX(side != 0, column)) || x >= width - 1 || linksAtX[x] != 1 ||
                stampedMouth(nominal) || (house_ && map[x * height + column] == 0x59))
                return nominal;
            if (latestExit == GridPoint{column, 0} && latestMouth.x == x &&
                latestMouth.y > 0 && latestMouth.y < height - 1 && stampedMouth(latestMouth))
                return latestMouth;

            std::optional<GridPoint> found;
            for (int y = 1; y < height - 1; ++y) {
                if (!stampedMouth({x, y}))
                    continue;
                if (found)
                    return nominal;
                found = GridPoint{x, y};
            }
            return found.value_or(nominal);
        };
        int lastColumn = 0;
        auto &links = entrances_[side];
        for (int column = 0; column < nestColumns; ++column) {
            const int value = holes[column];
            if (latestExit.y == 1 && value >= height)
                throw std::runtime_error("Entrance row points outside the surface");
            links[column] = !value ? GridPoint{} : latestExit.y == 1
                ? GridPoint{surfaceX(side != 0, column), value} : findMouth(value, column);
            if (value)
                lastColumn = column;
        }
        const auto storedColumn = [&](int column) {
            return column >= 0 && column < nestColumns && links[column].x;
        };
        if ((latestExit.y == 0 || latestExit.y == 1) && storedColumn(latestExit.x) && links[latestExit.x] == latestMouth)
            lastColumn = latestExit.x;
        else if (storedColumn(latestMouth.y))
            lastColumn = latestMouth.y;
        lastEntranceColumns_[side] = lastColumn;
    }
    for (std::size_t i = 0; i < bugs_.size(); ++i) {
        auto &bug = bugs_[i];
        bug.position.x = ranged(save, "SowX", 0, width - 1, i);
        bug.position.y = ranged(save, "SowY", 0, height - 1, i);
        bug.direction = ranged(save, "SowDir", 0, 7, i);
        bug.ground = static_cast<std::uint8_t>(ranged(save, "SowSave", 0, 255, i));
    }
    ++terrainRevision_;
}

void Nest::readDos(const DosSimSave &save) {
    waterTable_ = ranged(save, "WaterTable", 1, height);
    const auto loadLayer = [&](Layer &room, std::string_view mapName, std::string_view dugName) {
        const auto map = save.record(mapName);
        room.foodUnits = 0;
        room.excavated = word(save, dugName);
        for (std::size_t x = 0; x < room.ground.size(); ++x) {
            for (std::size_t y = 0; y < room.ground[x].size(); ++y) {
                const auto wet = map[x * height + y];
                if (wet >= 0xa0)
                    throw std::runtime_error("DOS nest tile is outside the overview palette");
                auto tile = wet;
                if (flooded(static_cast<int>(y))) {
                    // The original stored only a shared water tile for flooded openings.
                    if (wet == 0x4e)
                        tile = 0;
                    else if (wet > 0x4e)
                        tile = static_cast<std::uint8_t>(wet - 0x2f);
                }
                room.ground[x][y] = tile;
                room.foodUnits += pileUnits(tile, 0x10);
            }
            room.life[x].fill(0);
            room.brood[x].fill(0);
            room.foodUnderlay[x].fill(0);
            room.firstDig[x].fill(0);
        }
    };
    loadLayer(black_, "MapB", "TilesDugB");
    loadLayer(red_, "MapR", "TilesDugR");

    const auto plane = ranged(save, "MePlane", 0, 3);
    const auto mode = ranged(save, "MeMode", 0, 2);
    const auto type = ranged(save, "MeType", 0, 0xff);
    const int kind = type & 0x78;
    const bool below = plane >= 2;
    yellow_ = {ranged(save, "MeLocX", 0, (below ? width : SurfaceWorld::width) - 1),
               ranged(save, "MeLocY", 0, height - 1), ranged(save, "MeDir", 0, 7),
               plane == 3 ? Colony::Red : Colony::Black, below};
    playerActive_ = mode != 2;
    carryingSoil_ = false;
    carriedEgg_.reset();
    controlledEggStage_ = 0;
    switch (kind) {
    case 0:
        controlledCaste_ = Caste::Egg;
        controlledEggStage_ = std::clamp(save.get("MeEgg"), 1, 7);
        break;
    case 0x20:
        controlledCaste_ = Caste::Male;
        break;
    case 0x30:
    case 0x38:
        controlledCaste_ = Caste::Soldier;
        break;
    case 0x40:
        controlledCaste_ = Caste::NewQueen;
        break;
    case 0x60:
    case 0x68:
        controlledCaste_ = Caste::Queen;
        break;
    case 0x48:
        controlledCaste_ = Caste::Soldier;
        carryingSoil_ = true;
        break;
    case 0x08: {
        const auto brood = save.get("MeEgg");
        controlledCaste_ = Caste::Worker;
        carriedEgg_ = CarriedEgg{brood & 0x80 ? Colony::Red : Colony::Black, std::clamp(brood & 7, 1, 7)};
        break;
    }
    case 0x28:
        carryingSoil_ = true;
        [[fallthrough]];
    default:
        controlledCaste_ = Caste::Worker;
        break;
    }
    body_ = Nourishment(mode == 1 ? 0u : static_cast<unsigned>(ranged(save, "MeHealth", 0, 100)));
    if (mode == 0 && (kind == 0x18 || kind == 0x38))
        body_.takeRation();
    yellowMealSurplus_ = 0;
    playerNestMeal_ = false;
    const Position reborn{save.get("RebornX"), save.get("RebornY")};
    if (valid(reborn) && reborn.y > 0) {
        birthplace_ = {reborn.x, reborn.y, 2, Colony::Black};
    }
    stop();
}

void Nest::restoreDosPlayerMarker() {
    if (!playerActive_ || !body_.alive())
        return;
    if (yellow_.underground) {
        setAnt(yellow_.x, yellow_.y, yellow_.colony, 0xff);
    } else {
        surface_.setAnt(yellow_.x, yellow_.y, 0xff);
    }
}

void Nest::restoreDosPlayerOrder(const DosSimSave &save) {
    if (!playerActive_ || !body_.alive() || save.get("MeMoveMe") == 0)
        return;
    // DOS uses a list index, not a position order, for attack and social commands.
    const int kind = ranged(save, "MeCmd", 0, 4);
    if (kind > 2)
        return;
    const auto plane = ranged(save, "MeGoalPlane", 0, 3);
    const bool below = plane >= 2;
    const auto side = plane == 3 ? Colony::Red : Colony::Black;
    const Position target{ranged(save, "MeGoalX", 0, (below ? width : SurfaceWorld::width) - 1),
                          ranged(save, "MeGoalY", 0, height - 1)};
    const auto brood = below ? layer(side).brood[target.x][target.y] : surface_.broodAt(target.x, target.y);
    const bool handlesBrood = carriedEgg_ || (!body_.hasWholeRation() && brood);
    const auto action = kind == 0 ? Action::Move : kind == 2 ? Action::Dig :
                        handlesBrood ? Action::Brood : Action::Food;
    if (!below && action == Action::Dig) {
        if (save.get("CurGameType") != 2 || save.get("MeNestStarted") ||
            !commandFoundingHole(target.x, target.y))
            return;
    } else if (!commandInView(target.x, target.y, action != Action::Move, below, side))
        return;
    if (travel_) {
        travel_->destinationAction = action;
        return;
    }
    if (!command_)
        return;
    command_->action = action;
    const Position last{save.get("MeLastX"), save.get("MeLastY")};
    if (validOnCurrentPlane(last))
        command_->last = last;
    command_->stepsAround = std::clamp(save.get("MeCrazyCnt"), -2, 16);
    command_->searchDirection = std::clamp(save.get("MeCrazyDir"), 0, 7);
    command_->rotation = std::clamp(save.get("MeCrazyRot"), -1, 1);
}

void YardCampaign::readDos(const DosSimSave &save) {
    current_ = readDosPoint(save, "CurYardPnt");
    if (!contains(current_.x, current_.y))
        throw std::runtime_error("DOS current yard patch is outside the grid");
    const auto black = save.record("YMapPopB");
    const auto red = save.record("YMapPopR");
    for (int x = 0; x < width; ++x) {
        for (int y = 0; y < height; ++y) {
            const auto wire = static_cast<std::size_t>(x * height + y);
            const auto native = index(x, y);
            patches_[native].black = black[wire];
            patches_[native].red = red[wire];
            seeds_[native] = word(save, "YMapSeeds", native);
        }
    }
    history_ = {word(save, "BColoniesStarted"), word(save, "RColoniesStarted"),
                word(save, "BColoniesKilled"), word(save, "RColoniesKilled")};
    const auto restoreFlight = [&](bool red, std::string_view queens, std::string_view swarm,
                                   std::string_view turns, std::string_view delay) {
        auto &state = flight(red);
        state.turns = static_cast<unsigned>(ranged(save, turns, 0, matingTurns));
        state.delay = word(save, delay);
        // DOS stores only a total. Assign synthetic identities in reserve order.
        addFlight(current_, red, static_cast<unsigned>(ranged(save, swarm, 0, 50)), word(save, queens));
    };
    flights_ = {};
    restoreFlight(false, "QueenStorageB", "SwarmCntB", "FlyAwayB", "SwarmDelayB");
    restoreFlight(true, "QueenStorageR", "SwarmCntR", "FlyAwayR", "SwarmDelayR");
    turns_ = word(save, "YardCycle") % 1024u;
    houseForSale_ = save.get("ForSaleState") != 0;
    foundingQueen_ = save.get("CurGameType") == 2 && save.get("MeNestStarted") == 0;
    automatic_ = save.get("LayDownQueenMode") != 0;
    outcome_ = save.get("IsGameOver") == 0 ? CampaignOutcome::InProgress
               : save.get("BlackWon") != 0 ? CampaignOutcome::Won
                                           : CampaignOutcome::Lost;
}

void YardLife::readDos(const DosSimSave &save) {
    const auto point = [&](std::string_view x, std::string_view y) {
        return GridPoint{save.get(x), save.get(y)};
    };
    turn_ = word(save, "YardCycle") % 1024u;
    waterTable_ = ranged(save, "WaterTable", 1, Nest::height);
    const bool yardTerrain = save.get("TERRAINset") == 0;
    rainTurns_ =
        yardTerrain && save.get("RainOn") != 0 ? std::max(1, ranged(save, "RainCnt", 0, 300)) : 0;
    rainSounds_ = 0;
    wetTiles_.fill(0);
    const auto map = save.record("MapA");
    bool visibleWater = false;
    if (yardTerrain) {
        for (std::size_t x = 0; x < SurfaceWorld::width; ++x) {
            for (std::size_t y = 0; y < SurfaceWorld::height; ++y) {
                const auto tile = map[x * SurfaceWorld::height + y];
                if (surfaceWater(tile)) {
                    wetTiles_[y * SurfaceWorld::width + x] = tile;
                    visibleWater = true;
                }
            }
        }
    }
    clearImportedRain_ = rainTurns_ == 0 && visibleWater;
    for (std::size_t i = 0; i < drops_.size(); ++i) {
        auto &drop = drops_[i];
        drop.x = ranged(save, "RxTab", 0, SurfaceWorld::width - 1, i);
        drop.y = ranged(save, "RyTab", 0, SurfaceWorld::height - 1, i);
        const auto tile = wetTiles_[drop.y * SurfaceWorld::width + drop.x];
        drop.frame = tile == 0 ? -1 : tile - 0x74;
    }

    node_ = ranged(save, "NodeNum", 0, 38);
    nodeFrame_ = ranged(save, "NodeCnt", 0, 0x7fff);
    const auto &sequences = localTables().yard.sequences;
    if (node_ < static_cast<int>(sequences.size()) &&
        nodeFrame_ >= std::max(1, sequences[node_].count)) {
        throw std::runtime_error("Invalid DOS yard animation node position");
    }
    human_ = point("BoyX", "BoyY");
    humanDir_ = ranged(save, "BoyDir", 0, 3);
    humanFrame_ = save.get("BoyFrame");
    if (!validBoyFrame(humanFrame_))
        throw std::runtime_error("Invalid DOS boy frame");
    humanTurn_ = save.get("BoyTurnCnt");
    stand_ = save.get("BoyStandCnt");
    outdoor_ = static_cast<Outdoor>(ranged(save, "BoyHere", 0, 5));
    mowing_ = save.get("BoyIsMowing") != 0;
    sold_ = save.get("ForSaleState") != 0;
    foot_ = save.get("FootHere") != 0 ? std::optional{point("FootX", "FootY")} : std::nullopt;
    footPatch_ = foot_ ? std::optional{readDosPoint(save, "CurYardPnt")} : std::nullopt;
    leftFoot_ = save.get("FootTog") != 0;
    lastMow_ = point("LastMowX", "LastMowY");
    mowerAt_ = point("MowX", "MowY");
    for (std::size_t i = 0; i < grass_.size(); ++i)
        grass_[i] = word(save, "GrassMap", i);

    dog_.at = point("DogX", "DogY");
    dog_.direction = ranged(save, "DogDir", 0, 5);
    dog_.frame = ranged(save, "DogFrame", 0, 103);
    if (dog_.frame >= 12 && dog_.frame < 100)
        throw std::runtime_error("Invalid DOS dog frame");
    dog_.turnDelay = save.get("DogTurnCnt");
    cat_.at = point("CatX", "CatY");
    cat_.direction = ranged(save, "CatDir", 0, 7);
    cat_.motion = static_cast<Cat::Motion>(ranged(save, "CatOn", 0, 3));
    cat_.frame = save.get("CatFrame");
    if (cat_.active() && (cat_.frame < 0 || cat_.frame >= 30 ||
                          (cat_.frame >= 6 && cat_.frame < 10) ||
                          (cat_.frame >= 13 && cat_.frame < 20))) {
        throw std::runtime_error("Invalid DOS cat frame");
    }
    cat_.cycle = save.get("CatCycle");
    bird_.at = point("BirdX", "BirdY");
    bird_.goal = point("BirdGoalX", "BirdGoalY");
    bird_.flight = static_cast<Bird::Flight>(ranged(save, "BirdOn", 0, 2));
    bird_.frame = ranged(save, "BirdFrame", 0, 1);
    bird_.targetPatch.reset();
    if (bird_.flight == Bird::Flight::Approach) {
        const auto current = readDosPoint(save, "CurYardPnt");
        const bool full = save.get("CurGameType") == 2 && YardCampaign::contains(current.x, current.y);
        bird_.locateTarget(swarmAnchor_, full ? std::optional{current} : std::nullopt);
    }
    // The DOS pet timestamp and random streams are in different clock domains.
    cat_.nextArrival = turn_;
    bird_.nextArrival = turn_;
}

} // namespace antcolonysim

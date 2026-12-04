#include "DosSimPoint.h"
#include "Nest.h"
#include "Scenario.h"
#include "SurfaceWorld.h"
#include "YardLife.h"

#include <algorithm>
#include <array>
#include <limits>
#include <stdexcept>
#include <string>

namespace antcolonysim {
namespace {

void writeWord(DosSimSave &save, std::string_view name, unsigned value) {
    save.set(name, static_cast<std::uint16_t>(value));
}

constexpr std::array holeRecords{"HoleMapB", "HoleMapR"};
constexpr std::array lastHoleRecords{"LastNewHoleB", "LastNewHoleR"};
constexpr std::array lastExitRecords{"LastNewExitB", "LastNewExitR"};

} // namespace

void SurfaceWorld::writeDos(DosSimSave &save) const {
    save.set("TERRAINset", house_ ? 1 : 0);
    auto map = save.record("MapA");
    for (std::size_t x = 0; x < ground_.size(); ++x)
        std::ranges::copy(ground_[x], map.subspan(x * height, height).begin());
    for (std::size_t side = 0; side < entrances_.size(); ++side) {
        auto holes = save.record(holeRecords[side]);
        // Older colonies can have existing mouths outside their column's band.
        bool storesRows = true;
        for (int c = 0; c < nestColumns; ++c) {
            const auto p = entrances_[side][c];
            if (p.x && (p.x != surfaceX(side != 0, c) || !p.y))
                storesRows = false;
        }
        for (int c = 0; c < nestColumns; ++c) {
            const auto p = entrances_[side][c];
            holes[c] = static_cast<std::uint8_t>(storesRows ? p.y : p.x);
        }
        const auto column = lastEntranceColumns_[side];
        const auto mouth = entrances_[side][column];
        if (mouth.x) {
            writeDosPoint(save, lastHoleRecords[side], mouth);
            // DOS always wrote zero in the second component for a roof exit.
            writeDosPoint(save, lastExitRecords[side], {column, storesRows ? 1 : 0});
        }
    }
    for (std::size_t i = 0; i < bugs_.size(); ++i) {
        const auto &bug = bugs_[i];
        save.set("SowX", bug.position.x, i);
        save.set("SowY", bug.position.y, i);
        save.set("SowDir", bug.direction, i);
        save.set("SowSave", bug.ground, i);
    }
    save.set("FoodA",
             std::min(foodUnits_, static_cast<int>(std::numeric_limits<std::int16_t>::max())));
}

void Nest::writeDos(DosSimSave &save) const {
    const auto saveLayer = [&](Colony colony, std::string_view mapName, std::string_view foodName,
                               std::string_view dugName) {
        const auto &room = layer(colony);
        auto map = save.record(mapName);
        for (int x = 0; x < width; ++x) {
            for (int y = 0; y < height; ++y) {
                map[static_cast<std::size_t>(x * height + y)] = tile(x, y, colony);
            }
        }
        save.set(foodName, room.foodUnits);
        writeWord(save, dugName, static_cast<unsigned>(room.excavated));
    };
    saveLayer(Colony::Black, "MapB", "FoodB", "TilesDugB");
    saveLayer(Colony::Red, "MapR", "FoodR", "TilesDugR");
    save.set("WaterTable", waterTable_);
    save.set("MeLocX", yellow_.x);
    save.set("MeLocY", yellow_.y);
    save.set("MeDir", yellow_.direction);
    save.set("MePlane", yellow_.underground ? (yellow_.colony == Colony::Red ? 3 : 2) : 1);
    save.set("MeMode", !playerActive_ ? 2 : body_.alive() ? 0 : 1);
    // DOS stores only whole points. A positive native reserve keeps at least one point.
    save.set("MeHealth", encodeDOSHealth(body_.health()));
    const bool egg = controlledCaste_ == Caste::Egg;
    save.set("MeType", egg ? 0 : controlledType());
    if (egg)
        save.set("MeEgg", controlledEggStage_);
    else if (carriedEgg_)
        save.set("MeEgg", carriedEgg_->stage + (carriedEgg_->side == Colony::Red ? 0x80 : 0));
    if (birthplace_.y > 0) {
        save.set("RebornX", birthplace_.x);
        save.set("RebornY", birthplace_.y);
    }

    const auto planeOf = [](bool below, Colony colony) {
        return below ? (colony == Colony::Red ? 3 : 2) : 1;
    };
    Position goal{yellow_.x, yellow_.y};
    int goalPlane = planeOf(yellow_.underground, yellow_.colony);
    Action action = Action::Move;
    if (travel_) {
        goal = travel_->destination;
        goalPlane = planeOf(travel_->underground, travel_->colony);
        if (travel_->destinationAction) {
            action = *travel_->destinationAction;
        } else {
            const auto tile = travel_->underground ? terrainTile(goal.x, goal.y, travel_->colony)
                                                   : surface_.tile(goal.x, goal.y);
            const bool diggable = travel_->underground && tile >= 0x1c && tile <= 0x2e;
            const bool hasFood = travel_->underground ? tile >= 0x10 && tile <= 0x13
                                                      : surface_.foodAt(goal.x, goal.y) > 0;
            const bool handleFood = body_.hasWholeRation() || hasFood;
            const auto brood = travel_->underground ? layer(travel_->colony).brood[goal.x][goal.y]
                                                    : surface_.broodAt(goal.x, goal.y);
            if (travel_->alternate && (carriedEgg_ || (brood && !body_.hasWholeRation())))
                action = Action::Brood;
            else if (diggable)
                action = Action::Dig;
            else if (travel_->alternate && handleFood)
                action = Action::Food;
            else if (travel_->alternate && travel_->underground)
                action = Action::Dig;
        }
    } else if (command_) {
        goal = command_->target;
        action = command_->action;
    }

    const bool moving = (travel_ || command_) && playerActive_ && body_.alive();
    save.set("MeMoveMe", moving);
    if (!moving) {
        goal = {yellow_.x, yellow_.y};
        goalPlane = planeOf(yellow_.underground, yellow_.colony);
        action = Action::Move;
        save.set("MeDis", 0);
        save.set("MePrevDis", 0);
        save.set("MeSteps", 0);
    }
    save.set("MeCmd", action == Action::Dig ? 2 : action == Action::Move ? 0 : 1);
    save.set("MeGoalPlane", goalPlane);
    save.set("MeGoalX", goal.x);
    save.set("MeGoalY", goal.y);
    const bool detour = moving && command_ && !travel_;
    save.set("MeCrazyCnt", detour ? command_->stepsAround : -2);
    save.set("MeCrazyDir", detour ? command_->searchDirection : 0);
    save.set("MeCrazyRot", detour ? command_->rotation : 0);
    const auto last = detour ? command_->last : Position{yellow_.x, yellow_.y};
    save.set("MeLastX", last.x);
    save.set("MeLastY", last.y);
}

void YardCampaign::writeDos(DosSimSave &save) const {
    writeDosPoint(save, "CurYardPnt", current_);
    auto black = save.record("YMapPopB");
    auto red = save.record("YMapPopR");
    unsigned blackSites = 0, redSites = 0;
    for (int x = 0; x < width; ++x) {
        for (int y = 0; y < height; ++y) {
            const auto wire = static_cast<std::size_t>(x * height + y);
            const auto native = index(x, y);
            const auto &patch = patches_[native];
            black[wire] = static_cast<std::uint8_t>(std::clamp(patch.black, 0, 255));
            red[wire] = static_cast<std::uint8_t>(std::clamp(patch.red, 0, 255));
            blackSites += black[wire] != 0;
            redSites += red[wire] != 0;
            save.set("YMapSeeds", seeds_[native], native);
        }
    }
    writeWord(save, "ColonyTotalBlack", blackSites);
    writeWord(save, "ColonyTotalRed", redSites);
    writeWord(save, "HouseColonies", securedSites());
    writeWord(save, "BColoniesStarted", history_.blackStarted);
    writeWord(save, "RColoniesStarted", history_.redStarted);
    writeWord(save, "BColoniesKilled", history_.blackLost);
    writeWord(save, "RColoniesKilled", history_.redLost);
    const auto flight = [&](const Flight &state, std::string_view queens, std::string_view swarm,
                            std::string_view turns, std::string_view delay) {
        writeWord(save, queens, static_cast<unsigned>(state.founders.size()));
        writeWord(save, swarm, state.swarm);
        writeWord(save, turns, state.turns);
        writeWord(save, delay, state.delay);
    };
    const auto &localFlights = flights_[index(current_.x, current_.y)];
    flight(localFlights[0], "QueenStorageB", "SwarmCntB", "FlyAwayB", "SwarmDelayB");
    flight(localFlights[1], "QueenStorageR", "SwarmCntR", "FlyAwayR", "SwarmDelayR");
    save.set("MeNestStarted", save.get("CurGameType") != 2 || !foundingQueen_);
    save.set("LayDownQueenMode", automatic_);
    if (houseForSale_ != (save.get("ForSaleState") != 0))
        save.set("ForSaleState", houseForSale_);
    save.set("IsGameOver", outcome_ != CampaignOutcome::InProgress);
    save.set("BlackWon", outcome_ == CampaignOutcome::Won);
}

void YardLife::writeDos(DosSimSave &save) const {
    const auto point = [&](GridPoint at, std::string_view x, std::string_view y) {
        save.set(x, at.x);
        save.set(y, at.y);
    };
    writeWord(save, "YardCycle", turn_ % 1024u);
    const bool yardTerrain = save.get("TERRAINset") == 0;
    save.set("RainOn", yardTerrain && raining());
    save.set("RainCnt", yardTerrain ? rainTurns_ : 0);
    save.set("ClearRainFlag", yardTerrain && (raining() || clearImportedRain_));
    auto map = save.record("MapA");
    for (int x = 0; x < SurfaceWorld::width; ++x) {
        for (int y = 0; y < SurfaceWorld::height; ++y) {
            auto &ground = map[x * SurfaceWorld::height + y];
            // An aging raindrop can outlive the grass when a mound is built on it.
            if (yardTerrain)
                ground = static_cast<std::uint8_t>(surfaceTile(x, y, ground));
        }
    }
    for (std::size_t i = 0; i < drops_.size(); ++i) {
        save.set("RxTab", drops_[i].x, i);
        save.set("RyTab", drops_[i].y, i);
    }
    save.set("NodeNum", node_);
    save.set("NodeCnt", nodeFrame_);
    point(human_, "BoyX", "BoyY");
    save.set("BoyDir", humanDir_);
    save.set("BoyFrame", humanFrame_);
    save.set("BoyTurnCnt", humanTurn_);
    save.set("BoyStandCnt", stand_);
    save.set("BoyHere", static_cast<int>(outdoor_));
    save.set("BoyIsMowing", mowing_);
    const auto localFoot = foot(readDosPoint(save, "CurYardPnt"));
    save.set("FootHere", localFoot.has_value());
    if (localFoot)
        point(*localFoot, "FootX", "FootY");
    save.set("FootTog", leftFoot_);
    point(lastMow_, "LastMowX", "LastMowY");
    point(mowerAt_, "MowX", "MowY");
    for (std::size_t i = 0; i < grass_.size(); ++i)
        save.set("GrassMap", static_cast<std::uint16_t>(grass_[i]), i);

    point(dog_.at, "DogX", "DogY");
    save.set("DogDir", dog_.direction);
    save.set("DogFrame", dog_.frame);
    save.set("DogTurnCnt", dog_.turnDelay);
    point(cat_.at, "CatX", "CatY");
    save.set("CatDir", cat_.direction);
    save.set("CatOn", static_cast<int>(cat_.motion));
    save.set("CatFrame", cat_.frame);
    save.set("CatCycle", cat_.cycle);
    point(bird_.at, "BirdX", "BirdY");
    point(bird_.goal, "BirdGoalX", "BirdGoalY");
    save.set("BirdOn", static_cast<int>(bird_.flight));
    save.set("BirdFrame", bird_.frame);
}

} // namespace antcolonysim

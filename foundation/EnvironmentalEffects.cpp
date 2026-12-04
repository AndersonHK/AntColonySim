#include "ColonySimulation.h"
#include <algorithm>

namespace antcolonysim {
namespace {
using Side = Nest::Colony;
constexpr std::array sides{Side::Black, Side::Red};

bool contains(HazardArea box, GridPoint at) noexcept {
    const auto x = static_cast<std::int64_t>(at.x) - box.x;
    const auto y = static_cast<std::int64_t>(at.y) - box.y;
    return x >= 0 && x < box.width && y >= 0 && y < box.height;
}

CombatPosition position(GridPoint at, bool underground, Side side) {
    if (!underground)
        return {at.x, at.y, CombatPlane::Surface};
    return {at.x, at.y, side == Side::Black ? CombatPlane::BlackNest : CombatPlane::RedNest};
}
} // namespace

unsigned Nest::setWaterTable(int depth) noexcept {
    const int previous = waterTable_;
    waterTable_ = std::clamp(depth, 1, height);
    unsigned lost = 0;
    for (auto *room : {&black_, &red_})
        for (int y = waterTable_; y < previous; ++y)
            for (int x = 0; x < width; ++x) {
                auto &tile = room->ground[x][y];
                if (tile < 0x10 || tile > 0x13)
                    continue;
                const int rations = tile - 0x10 + 1;
                room->foodUnits -= rations;
                lost += static_cast<unsigned>(rations);
                tile = room->foodUnderlay[x][y];
            }
    return lost;
}

bool ColonySimulation::wetSurfaceCell(GridPoint at, unsigned homeLoss) noexcept {
    if (!SurfaceScentField::covers(at))
        return false;
    for (auto &group : colonies_) {
        group.scent[0].wash(at, homeLoss);
        group.scent[1].replace(at, 0);
    }
    alarmScent_.replace(at, 0);
    return true;
}

SurfaceScentField::Concentration ColonySimulation::alarmScent(GridPoint at) const noexcept {
    return alarmScent_.sample(at);
}

void ColonySimulation::recordHazardDeath(CombatantId id, CombatPosition at) {
    ++encounters_.deaths;
    encounters_.lastVictimId = id;
    encounters_.lastVictim = at;
}

bool ColonySimulation::defeatByHazard(HazardCause cause) {
    if (!nest_.playerActive() || defeatedPlayer_)
        return false;
    const auto ant = nest_.yellow();
    const auto at = position({ant.x, ant.y}, ant.underground, ant.colony);
    nest_.clearPlayerMarker();
    nest_.stop();
    nest_.nourishment() = Nourishment{0};
    interaction_.reset();
    clearCaterpillarTarget();
    defeatedPlayer_ = true;
    ++colonies_[index(Side::Black)].census.casualties;
    ++encounters_.hazardPlayerDeaths;
    encounters_.lastPlayerHazard = cause;
    encounters_.playerHazardAt = at;
    recordHazardDeath(playerId_, at);
    return true;
}

HazardOutcome ColonySimulation::setFloodDepth(int leastFloodedRow) {
    const auto previous = nest_.waterTable();
    HazardOutcome result{};
    result.food = nest_.setWaterTable(leastFloodedRow);
    if (nest_.waterTable() == previous)
        return result;

    for (const auto side : sides) {
        auto &group = colonies_[index(side)];
        const auto adults = std::erase_if(group.ants, [&](const Worker &ant) {
            if (!ant.inside || !nest_.flooded(ant.at.y))
                return false;
            mark(ant.at, true, ant.nestSide, 0);
            recordHazardDeath(ant.id, position(ant.at, true, ant.nestSide));
            result.brood += loseCarriedBrood(group, ant.id);
            loseRaidCargo(ant);
            return true;
        });
        group.census.casualties += static_cast<unsigned>(adults);
        result.adults += static_cast<unsigned>(adults);
        if (group.census.queenAlive &&
            (nest_.flooded(group.head.y) || nest_.flooded(group.tail.y))) {
            mark(group.head, true, side, 0);
            mark(group.tail, true, side, 0);
            group.census.queenAlive = false;
            setQueenReserve(group, 0);
            ++group.census.casualties;
            ++result.adults;
            recordHazardDeath(2 + index(side), position(group.head, true, side));
        }
        const auto groundBrood = std::erase_if(group.brood, [&](const Egg &egg) {
            if (egg.carrier || !nest_.flooded(egg.at.y))
                return false;
            return true;
        });
        group.census.broodLost += static_cast<unsigned>(groundBrood);
        result.brood += static_cast<unsigned>(groundBrood);
        count(group, side);
    }
    const auto ant = nest_.yellow();
    if (ant.underground && nest_.flooded(ant.y))
        result.player = defeatByHazard(HazardCause::Flood);
    std::erase_if(fightCells_, [&](CombatPosition at) {
        return at.plane != CombatPlane::Surface && nest_.flooded(at.y);
    });
    rebuildSurfaceRoutes();
    for (const auto side : sides)
        rebuildNestRoutes(colonies_[index(side)], side);
    return result;
}

HazardOutcome ColonySimulation::strikeSurface(HazardArea area, HazardCause cause) {
    HazardOutcome result{};
    if (cause == HazardCause::Flood || area.width <= 0 || area.height <= 0)
        return result;
    for (const auto side : sides) {
        auto &group = colonies_[index(side)];
        const auto adults = std::erase_if(group.ants, [&](const Worker &ant) {
            if (ant.inside || !contains(area, ant.at))
                return false;
            mark(ant.at, false, ant.nestSide, 0);
            recordHazardDeath(ant.id, position(ant.at, false, side));
            result.brood += loseCarriedBrood(group, ant.id);
            loseRaidCargo(ant);
            return true;
        });
        if (adults) {
            group.census.casualties += static_cast<unsigned>(adults);
            result.adults += static_cast<unsigned>(adults);
            count(group, side);
        }
    }
    const auto ant = nest_.yellow();
    if (!ant.underground && contains(area, {ant.x, ant.y}))
        result.player = defeatByHazard(cause);
    std::erase_if(fightCells_, [&](CombatPosition at) {
        return at.plane == CombatPlane::Surface && contains(area, {at.x, at.y});
    });
    return result;
}

} // namespace antcolonysim

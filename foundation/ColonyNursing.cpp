#include "ColonySimulation.h"

#include <algorithm>
#include <cstdlib>

namespace antcolonysim {
namespace {
constexpr int searchRadius = 8;
constexpr int searchWidth = 2 * searchRadius + 1;

constexpr bool nestCell(GridPoint at) {
    return at.x >= 0 && at.x < Nest::width && at.y >= 0 && at.y < Nest::height;
}

constexpr int tileIndex(GridPoint at) {
    return at.y * Nest::width + at.x;
}

int distance(GridPoint a, GridPoint b) {
    return std::max(std::abs(a.x - b.x), std::abs(a.y - b.y));
}

struct NursePath {
    GridPoint position;
    std::optional<GridDirection> firstStep;
};

template <typename Open, typename Goal>
std::optional<NursePath> findPath(GridPoint from, const Open &open, const Goal &goal) {
    std::array<NursePath, searchWidth * searchWidth> queue{};
    std::array<bool, searchWidth * searchWidth> visited{};
    const auto index = [=](GridPoint point) {
        return (point.y - from.y + searchRadius) * searchWidth + point.x - from.x + searchRadius;
    };
    queue[0] = {from, {}};
    visited[index(from)] = true;
    std::size_t end = 1;
    for (std::size_t next = 0; next < end; ++next) {
        const auto cell = queue[next];
        if (goal(cell.position))
            return cell;
        for (const auto heading : clockwiseDirections) {
            const auto point = gridNeighbor(cell.position, heading);
            if (distance(from, point) > searchRadius || visited[index(point)] || !open(point))
                continue;
            visited[index(point)] = true;
            queue[end++] = {point, cell.firstStep.value_or(heading)};
        }
    }
    return std::nullopt;
}
} // namespace

std::optional<int> ColonySimulation::carriedBroodStage(Nest::Colony side, GridPoint at) const {
    const auto &group = colonies_[index(side)];
    const auto nurse = std::ranges::find_if(group.ants, [&](const Worker &ant) {
        return ant.inside && ant.nestSide == side && ant.at == at;
    });
    if (nurse == group.ants.end())
        return std::nullopt;
    const auto egg = std::ranges::find(group.brood, std::optional{nurse->id}, &Egg::carrier);
    return egg == group.brood.end() ? std::nullopt : std::optional{egg->stage};
}

unsigned ColonySimulation::groundBroodAt(Nest::Colony side, GridPoint at) const {
    const auto &group = colonies_[index(side)];
    return static_cast<unsigned>(std::ranges::count_if(
        group.brood, [&](const Egg &egg) { return !egg.carrier && egg.at == at; }));
}

unsigned ColonySimulation::loseCarriedBrood(Colony &group, CombatantId carrier) {
    const auto lost = static_cast<unsigned>(
        std::erase_if(group.brood, [&](const Egg &egg) { return egg.carrier == carrier; }));
    group.census.broodLost += lost;
    return lost;
}

bool ColonySimulation::nurseryVacancy(const Colony &group, Nest::Colony side,
                                      std::optional<CombatantId> courier) const {
    if (!group.census.queenAlive || group.brood.empty() ||
        (side == Nest::Colony::Black && !taskWeights_[2]))
        return false;
    int foragers = 0;
    for (const auto &ant : group.ants) {
        if (ant.inside && ant.nestSide == side && ant.nestTask == 2 && ant.dutyTurns)
            return false;
        if (courier == ant.id || (ant.caste != 0x10 && ant.caste != 0x30) || ant.migrating ||
            (ant.inside && ant.nestSide != side) || ant.carryingDirt || ant.dutyTurns ||
            ant.raid != RaidPhase::Idle) continue;
        const auto *combat = battles_.state(ant.id);
        if (!combat || (combat->phase != CombatPhase::Fighting && combat->phase != CombatPhase::Recovering))
            ++foragers;
    }
    if (foragers < 2)
        return false;

    // Clear the queen's next laying cell before handling older nearby brood.
    const auto laying = gridNeighbor(group.tail, clockwiseDirections[(group.queenDirection + 4) % 8]);
    std::array<std::uint8_t, Nest::width * Nest::height> seen{};
    for (const auto &egg : group.brood) {
        if (egg.carrier) continue;
        if (egg.at == laying || (egg.stage > 1 &&
            (distance(egg.at, laying) <= 1 || distance(egg.at, group.tail) <= 2)))
            return true;
        auto &cell = seen[tileIndex(egg.at)];
        if (cell && (cell == 2 || egg.stage > 1))
            return true;
        cell = egg.stage > 1 ? 2 : 1;
    }
    return false;
}

bool ColonySimulation::nurseBrood(Colony &group, Nest::Colony side, Worker &ant) {
    const auto laying =
        gridNeighbor(group.tail, clockwiseDirections[(group.queenDirection + 4) % 8]);
    auto cargo = std::ranges::find(group.brood, std::optional{ant.id}, &Egg::carrier);
    const bool carrying = cargo != group.brood.end();
    if (!carrying && (ant.caste != static_cast<int>(Nest::Caste::Worker) || !group.census.queenAlive ||
        (side == Nest::Colony::Black && !automaticNursing_ && !taskWeights_[2])))
        return false;
    const auto open = [&](GridPoint at) {
        return at != laying && at.x >= 0 && at.x < Nest::width && at.y >= 2 && at.y < Nest::height &&
               !occupant(at, true, side) && nest_.tile(at.x, at.y, side) < 0x20;
    };
    const auto walk = [&](GridDirection heading) {
        move(ant, side, gridNeighbor(ant.at, heading), true, static_cast<int>(heading));
    };
    std::array<std::uint16_t, Nest::width * Nest::height> restingBrood{};
    for (const auto &egg : group.brood)
        if (!egg.carrier)
            ++restingBrood[tileIndex(egg.at)];
    const auto plane = index(side) + 1;
    for (const auto &life : dormantDosLife_) {
        const int stage = life.type & 0x7f;
        if (life.plane == plane && stage >= 1 && stage <= 7)
            ++restingBrood[tileIndex(life.at)];
    }
    const auto nearLaying = [&](GridPoint at) {
        return distance(at, laying) <= 1 || distance(at, group.tail) <= 2;
    };
    const auto nurseryFloor = [&](GridPoint at) {
        return open(at) && nest_.tile(at.x, at.y, side) <= 0x13 && !restingBrood[tileIndex(at)];
    };
    GridPoint nursery{};
    const auto findDrop = [&](GridPoint from, GridPoint source) {
        return findPath(from, open, [&](GridPoint at) {
            int bestRoom = -1;
            for (const auto heading : clockwiseDirections) {
                const auto point = gridNeighbor(at, heading);
                if (nearLaying(point) || distance(point, source) < 2 || !nurseryFloor(point)) continue;
                const int room = static_cast<int>(std::ranges::count_if(clockwiseDirections,
                    [&](GridDirection next) { return nurseryFloor(gridNeighbor(point, next)); }));
                if (room > bestRoom) {
                    bestRoom = room;
                    nursery = point;
                }
            }
            return bestRoom >= 0;
        });
    };
    if (!carrying) {
        std::array<std::uint16_t, Nest::width * Nest::height> pickup{};
        bool needsPickup = false;
        for (std::size_t i = 0; i < group.brood.size(); ++i) {
            const auto &egg = group.brood[i];
            if (egg.carrier) continue;
            const auto index = tileIndex(egg.at);
            const bool stacked = restingBrood[index] > 1;
            if (egg.at != laying && (egg.stage == 1 || (!stacked && !nearLaying(egg.at))))
                continue;
            auto &best = pickup[index];
            if (!best || egg.stage > group.brood[best - 1u].stage)
                best = static_cast<std::uint16_t>(i + 1);
            needsPickup = true;
        }
        if (!needsPickup) return false;
        Egg *selected = nullptr;
        const auto findApproach = [&](bool exactLaying) {
            return findPath(ant.at, open, [&](GridPoint at) {
                Egg *reachable = nullptr;
                const auto consider = [&](GridPoint cell) {
                    if (!nestCell(cell) || (cell == laying) != exactLaying) return;
                    const auto record = pickup[tileIndex(cell)];
                    if (record && (!reachable || group.brood[record - 1u].stage > reachable->stage))
                        reachable = &group.brood[record - 1u];
                };
                consider(at);
                for (const auto heading : clockwiseDirections)
                    consider(gridNeighbor(at, heading));
                if (!reachable || !findDrop(at, reachable->at))
                    return false;
                selected = reachable;
                return true;
            });
        };
        auto approach = nestCell(laying) && pickup[tileIndex(laying)] ? findApproach(true) : std::nullopt;
        if (!approach)
            approach = findApproach(false);
        if (!approach) return false;
        cargo = group.brood.begin() + (selected - group.brood.data());
        if (approach->firstStep) {
            walk(*approach->firstStep);
            return true;
        }
    }
    const auto path = findDrop(ant.at, cargo->at);
    if (!path)
        return carrying;
    if (!carrying) {
        cargo->carrier = ant.id;
        if (!path->firstStep)
            return true;
    }
    if (path->firstStep) {
        walk(*path->firstStep);
    } else {
        cargo->at = nursery;
        cargo->carrier.reset();
        ++group.census.broodRelocations;
        assignWorkerJob(side, ant);
    }
    return true;
}

} // namespace antcolonysim

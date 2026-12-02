#include "ColonySimulation.h"

#include <algorithm>
#include <cstdlib>

namespace antcolonysim {
namespace {
constexpr int searchRadius = 8;
constexpr int searchWidth = 2 * searchRadius + 1;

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

bool ColonySimulation::nurseBrood(Colony &group, Nest::Colony side, Worker &ant) {
    const auto laying =
        gridNeighbor(group.tail, clockwiseDirections[(group.queenDirection + 4) % 8]);
    auto cargo = std::ranges::find(group.brood, std::optional{ant.id}, &Egg::carrier);
    const bool carrying = cargo != group.brood.end();
    if (!carrying && !group.census.queenAlive)
        return false;
    const auto open = [&](GridPoint at) {
        return at.x >= 0 && at.x < Nest::width && at.y >= 2 && at.y < Nest::height &&
               !occupant(at, true, side) && nest_.tile(at.x, at.y, side) < 0x20;
    };
    const auto walk = [&](GridDirection heading) {
        move(ant, side, gridNeighbor(ant.at, heading), true, static_cast<int>(heading));
    };
    if (!carrying) {
        cargo = std::ranges::find_if(
            group.brood, [&](const Egg &egg) { return !egg.carrier && egg.at == laying; });
        if (cargo == group.brood.end())
            return false;
        if (distance(ant.at, laying) > 1) {
            const auto path =
                findPath(ant.at, open, [&](GridPoint at) { return distance(at, laying) <= 1; });
            if (!path || !path->firstStep)
                return false;
            walk(*path->firstStep);
            return true;
        }
    }

    std::array<bool, Nest::width * Nest::height> restingBrood{};
    const auto tileIndex = [](GridPoint at) { return at.y * Nest::width + at.x; };
    for (const auto &egg : group.brood)
        if (!egg.carrier)
            restingBrood[tileIndex(egg.at)] = true;
    GridPoint nursery{};
    const auto path = findPath(ant.at, open, [&](GridPoint at) {
        // Leave the laying site and the nurse's starting position clear before depositing.
        if (!carrying && at == ant.at)
            return false;
        for (const auto heading : clockwiseDirections) {
            const auto point = gridNeighbor(at, heading);
            if (!open(point) || point == laying || distance(point, cargo->at) < 2 ||
                nest_.tile(point.x, point.y, side) >= 8 || restingBrood[tileIndex(point)])
                continue;
            nursery = point;
            return true;
        }
        return false;
    });
    if (!path)
        return carrying;
    if (!carrying)
        cargo->carrier = ant.id;
    if (path->firstStep) {
        walk(*path->firstStep);
    } else {
        cargo->at = nursery;
        cargo->carrier.reset();
        ++group.census.broodRelocations;
    }
    return true;
}

} // namespace antcolonysim

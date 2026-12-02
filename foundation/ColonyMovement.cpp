#include "ColonySimulation.h"
#include "ChamberSteering.h"
#include "LocalTables.h"
#include "NestDepth.h"
#include "ScentNavigation.h"
#include <algorithm>
#include <cmath>
#include <span>

namespace antcolonysim {
namespace {
using Side = Nest::Colony;
const ScentTurnTable &turnTable() {
    static const auto table = [] {
        const auto &source = localTables().map.TurnTab;
        ScentTurnTable result{};
        for (int i = 0; i < 8; ++i)
            for (int j = 0; j < 8; ++j)
                result[i][j] = static_cast<GridDirection>(source[8 * i + j]);
        return result;
    }();
    return table;
}
int directionTo(GridPoint a, GridPoint b) {
    const GridPoint next{a.x + std::clamp(b.x - a.x, -1, 1), a.y + std::clamp(b.y - a.y, -1, 1)};
    for (int i = 0; i < 8; ++i)
        if (gridNeighbor(a, clockwiseDirections[i]) == next)
            return i;
    return 0;
}
} // namespace

std::optional<std::pair<GridPoint, GridDirection>> ColonySimulation::exitTile(Side side,
                                                                              int column) const {
    const bool red = side == Side::Red;
    const GridPoint mouth{surface_.entranceX(red, column), column};
    if (!mouth.x || nest_.tile(column, 0, side) != 0x18 || !surface_.isEntrance(mouth.x, mouth.y))
        return std::nullopt;

    // A returning ant may be waiting on the mouth for the underground landing to clear.
    for (int offset = 0; offset < 8; ++offset) {
        const auto direction = clockwiseDirections[((red ? 6 : 2) + offset) % 8];
        const auto next = gridNeighbor(mouth, direction);
        if (next.x >= 0 && next.x < SurfaceWorld::width && next.y >= 0 &&
            next.y < SurfaceWorld::height && surface_.antWalkable(next.x, next.y) &&
            !surface_.life(next.x, next.y)) {
            return std::pair{next, direction};
        }
    }
    return std::nullopt;
}

std::optional<GridDirection> ColonySimulation::workerExitStep(
    const Colony &group, Side side, Worker &ant, std::span<const GridDirection> preferred) const {
    const auto direct = group.exits.step(ant.at, preferred);
    const int depth = group.exits.distance(ant.at);
    if (ant.caste != static_cast<int>(Nest::Caste::Worker) || ant.migrating ||
        ant.raid != RaidPhase::Idle || depth <= 1) {
        ant.exitBypassDepth.reset();
        return direct;
    }
    if (ant.exitBypassDepth && depth < *ant.exitBypassDepth)
        ant.exitBypassDepth.reset();
    if (direct && !ant.exitBypassDepth)
        return direct;

    // Keep the original depth goal until the worker has passed the obstruction.
    const int goalDepth = ant.exitBypassDepth.value_or(depth);
    constexpr int radius = 4;
    constexpr int width = 2 * radius + 1;
    struct Step { GridPoint cell; GridDirection first; };
    std::array<Step, width * width> queue{};
    std::array<bool, width * width> seen{};
    queue[0].cell = ant.at;
    seen[radius * width + radius] = true;
    std::size_t end = 1;
    for (std::size_t read = 0; read < end; ++read) {
        for (const auto direction : clockwiseDirections) {
            const auto cell = gridNeighbor(queue[read].cell, direction);
            const int dx = cell.x - ant.at.x;
            const int dy = cell.y - ant.at.y;
            if (std::abs(dx) > radius || std::abs(dy) > radius || cell.x < 0 ||
                cell.x >= Nest::width || cell.y < 1 || cell.y >= Nest::height ||
                occupant(cell, true, side) || nest_.tile(cell.x, cell.y, side) >= 0x20)
                continue;
            const auto index = static_cast<std::size_t>((dy + radius) * width + dx + radius);
            if (seen[index])
                continue;
            seen[index] = true;
            const auto first = read == 0 ? direction : queue[read].first;
            const int nextDepth = group.exits.distance(cell);
            if (nextDepth >= 0 && nextDepth < goalDepth) {
                ant.exitBypassDepth = goalDepth;
                return first;
            }
            queue[end++] = {cell, first};
        }
    }
    ant.exitBypassDepth.reset();
    return direct;
}

void ColonySimulation::exchangeTunnelCells(Worker &first, Worker &second, Side side,
                                            GridDirection direction) {
    const auto firstType = occupant(first.at, true, side) & 0xf8;
    const auto secondType = occupant(second.at, true, side) & 0xf8;
    std::swap(first.at, second.at);
    first.direction = static_cast<int>(direction);
    second.direction = (first.direction + 4) % 8;
    first.body.successfulStep();
    second.body.successfulStep();
    mark(first.at, true, side, static_cast<std::uint8_t>(firstType | first.direction));
    mark(second.at, true, side, static_cast<std::uint8_t>(secondType | second.direction));
}

bool ColonySimulation::passIdleBreeder(Colony &group, Side side, Worker &outbound) {
    const int depth = group.exits.distance(outbound.at);
    if (depth <= 1 || depth > 4)
        return false;

    const int tint = side == Side::Red ? 0x80 : 0;
    // A blocked worker can pass one idle breeder in the shallow shaft.
    for (const auto direction : clockwiseDirections) {
        const auto next = gridNeighbor(outbound.at, direction);
        if (group.exits.distance(next) != depth - 1 || nest_.flooded(next.y) ||
            nest_.tile(next.x, next.y, side) >= 0x20)
            continue;
        const int marker = occupant(next, true, side) & 0xf8;
        if (marker != tint + static_cast<int>(Nest::Caste::Male) &&
            marker != tint + static_cast<int>(Nest::Caste::NewQueen))
            continue;
        auto resident = std::ranges::find_if(group.ants, [&](const Worker &worker) {
            return worker.inside && worker.nestSide == side && worker.at == next && !worker.migrating &&
                   !worker.carrying && !worker.carryingDirt && worker.raid == RaidPhase::Idle;
        });
        if (resident == group.ants.end())
            continue;
        const auto *combat = battles_.state(resident->id);
        if (combat && (combat->phase == CombatPhase::Fighting || combat->phase == CombatPhase::Recovering))
            continue;

        exchangeTunnelCells(outbound, *resident, side, direction);
        outbound.exitBypassDepth.reset();
        return true;
    }
    return false;
}

void ColonySimulation::yieldEntrance(Colony &g, Side side, Worker &inbound) {
    if (g.exits.distance(inbound.at) != 1)
        return;
    for (const auto direction :
         {GridDirection::South, GridDirection::SouthEast, GridDirection::SouthWest}) {
        const auto position = gridNeighbor(inbound.at, direction);
        if (g.exits.distance(position) != 2)
            continue;
        const auto marker = occupant(position, true, side);
        if (!marker || marker == 0xff || (marker & 8) ||
            ((marker & 0x80) != 0) != (side == Side::Red))
            continue;
        auto outbound = std::ranges::find_if(g.ants, [&](const Worker &worker) {
            return worker.inside && worker.nestSide == side && worker.at == position &&
                   !worker.carrying &&
                   (worker.carryingDirt || worker.migrating ||
                    worker.raid == RaidPhase::Advancing || !worker.dutyTurns);
        });
        if (outbound == g.ants.end())
            continue;
        const auto *status = battles_.state(outbound->id);
        if (status && status->phase == CombatPhase::Fighting)
            continue;

        // Both ants already occupy this single-file passage. Update its two cells together.
        exchangeTunnelCells(inbound, *outbound, side, direction);
        return;
    }
}

void ColonySimulation::surfaceForage(Colony &g, Side side, Worker &ant,
                                     std::optional<Side> entranceSide) {
    auto &rng = surface_.random();
    const bool outbound =
        !entranceSide && !ant.carrying && (ant.caste == 0x10 || ant.caste == 0x30);
    const auto targetSide = entranceSide.value_or(side);
    const auto &navigation = entranceSide ? colonies_[index(targetSide)] : g;
    const auto heading = clockwiseDirections[ant.direction];
    constexpr std::array turnsFromHeading{0, 1, -1, 2, -2, 3, -3, 4};
    std::array<GridDirection, 8> neighbors{};
    std::size_t count = 0;
    for (const int turn : turnsFromHeading) {
        const auto direction = clockwiseDirections[(ant.direction + turn + 8) % 8];
        const auto next = gridNeighbor(ant.at, direction);
        if (next.x < 0 || next.x >= SurfaceWorld::width || next.y < 0 ||
            next.y >= SurfaceWorld::height || !surface_.antWalkable(next.x, next.y) ||
            surface_.life(next.x, next.y))
            continue;
        if (outbound && surface_.takeFood(next.x, next.y)) {
            if (ant.body.wantsFood(Nourishment::urgentHungerThreshold)) {
                ant.body.eatMeal();
                ++g.census.surfaceMeals;
            } else {
                ant.carrying = true;
                ant.scentStrength = 200;
                ++g.census.pickedUp;
            }
            move(ant, side, ant.at, false, static_cast<int>(direction));
            return;
        }
        neighbors[count++] = direction;
    }
    if (count == 0)
        return;

    const auto &grid = navigation.scent[outbound ? 1 : 0];
    const auto origin = SurfaceScentField::cellOf(ant.at);
    const auto strength = [&](GridPoint at) {
        const bool followsAlarm = mode_ == GameMode::Experimental && ant.caste == 0x30;
        return followsAlarm ? std::max(grid.sampleCell(at), alarmScent_.sampleCell(at))
                            : grid.sampleCell(at);
    };
    ScentSample sample{strength(origin), {}};
    for (int i = 0; i < 8; ++i) {
        const auto p = gridNeighbor(origin, clockwiseDirections[i]);
        sample.neighbors[i] = strength(p);
    }
    const auto wander = clockwiseDirections[rng.draw(8)];
    const auto legal = std::span{neighbors}.first(count);
    // Keep the normal wander and fallback draws, and reuse the first draw's high bits.
    const auto exploreSample = static_cast<unsigned>(rng.state()) >> 3;
    const auto holeColumn = surface_.lastEntranceColumn(targetSide == Side::Red);
    const auto home =
        GridPoint{surface_.entranceX(targetSide == Side::Red, holeColumn), holeColumn};
    const auto homeBearing =
        home.x ? std::optional{clockwiseDirections[directionTo(ant.at, home)]} : std::nullopt;
    auto direction = outbound ? forageDirection(heading, sample, wander, turnTable())
                              : homeDirection(heading, sample, wander, turnTable(), homeBearing);
    if (direction && std::ranges::find(legal, *direction) == legal.end())
        direction.reset();
    if (!outbound) {
        const auto &routes = navigation.home;
        const auto from = routes.distance(ant.at);
        if (!direction || routes.distance(gridNeighbor(ant.at, *direction)) != from - 1) {
            if (const auto closer = routes.step(ant.at, legal))
                direction = closer;
        }
    }
    if (!direction)
        direction = legal[rng.draw(static_cast<int>(count))];
    constexpr unsigned scoutBiasEighths = 4;
    if (outbound && (exploreSample >> 10) < scoutBiasEighths &&
        ant.caste == static_cast<int>(Nest::Caste::Worker) &&
        ant.raid == RaidPhase::Idle && !ant.migrating && !ant.carryingDirt) {
        if (const auto lower = exploreDirection(ant.at, g.scent[0], sample, legal, heading, *direction,
                                                exploreSample & 0x3ffu))
            direction = lower;
    }
    move(ant, side, gridNeighbor(ant.at, *direction), false, static_cast<int>(*direction));
}
void ColonySimulation::growNest(Colony &g, Side side, Worker &ant) {
    auto &rng = surface_.random();
    std::array<GridDirection, 8> free{};
    std::size_t n = 0;
    if (ant.carryingDirt && ant.at.y == 1) {
        if (const auto exit = exitTile(side, ant.at.x)) {
            ant.carryingDirt = false;
            ant.dutyTurns = 0;
            ant.nestTask = 0;
            assignWorkerJob(side, ant);
            ant.scentStrength = 200;
            move(ant, side, exit->first, false, static_cast<int>(exit->second));
            return;
        }
    }
    const int start = (ant.direction + rng.draw(3) + 7) % 8;
    for (int i = 0; i < 8; ++i) {
        const auto d = clockwiseDirections[(start + i) % 8];
        const auto p = gridNeighbor(ant.at, d);
        if (p.x < 1 || p.x >= 63 || p.y < 1 || p.y >= 64 || occupant(p, true, side))
            continue;
        if (nest_.tile(p.x, p.y, side) < 0x20)
            free[n++] = d;
    }
    const auto preferred = std::span{free}.first(n);
    auto step = ant.carryingDirt ? g.exits.step(ant.at, preferred)
                                 : nestInwardStep(g.exits, ant.at, preferred);
    if (step) {
        move(ant, side, gridNeighbor(ant.at, *step), true, static_cast<int>(*step));
        return;
    }
    if (!ant.carryingDirt) {
        for (int k = 0; k < 8; ++k) {
            const int d = (start + k) % 8;
            const auto p = gridNeighbor(ant.at, clockwiseDirections[d]);
            if (p.x < 1 || p.x >= 63 || p.y < 0 || p.y >= 63 || occupant(p, true, side))
                continue;
            if (nest_.excavateWorker(p.x, p.y, side)) {
                ++g.census.dugTiles;
                if (p.y <= 1)
                    ++g.census.madeEntrances;
                ant.carryingDirt = true;
                if (p.y > 0)
                    move(ant, side, p, true, d);
                return;
            }
        }
        if (ant.caste != static_cast<int>(Nest::Caste::Worker)) {
            ant.dutyTurns = 0;
            ant.nestTask = 0;
        } else if (expireWorkerJob(side, ant)) {
            return;
        }
    }
    if (n) {
        auto d = free[rng.draw(static_cast<int>(n))];
        move(ant, side, gridNeighbor(ant.at, d), true, static_cast<int>(d));
    }
}
void ColonySimulation::moveQueen(Colony &g, Side side, bool layingBlocked) {
    const auto center = nest_.chamberCenter(side);
    const GridPoint target = center ? GridPoint{center->x, center->y} : g.head;
    ChamberSteps open{};
    for (const auto direction : clockwiseDirections) {
        open[static_cast<std::size_t>(direction)] = queenCanStep(g, side, direction);
    }
    if (layingBlocked) {
        const auto distance = [&](GridPoint at) {
            const int dx = at.x - target.x, dy = at.y - target.y;
            return dx * dx + dy * dy;
        };
        std::optional<GridDirection> best;
        for (const auto direction : clockwiseDirections) {
            const auto i = static_cast<std::size_t>(direction);
            const auto newLaying = gridNeighbor(g.head, clockwiseDirections[(i + 4) % 8]);
            if (open[i] && canLayAt(side, newLaying, g.tail) &&
                (!best || distance(gridNeighbor(g.head, direction)) < distance(gridNeighbor(g.head, *best))))
                best = direction;
        }
        if (best) {
            stepQueen(g, side, *best);
            return;
        }
        // When no immediate site is possible, make only genuine progress toward the chamber.
        const auto towardCenter = chooseChamberStep(g.head, target, g.head.y < 3, open,
                                                     [] { return GridDirection::North; });
        if (towardCenter && distance(gridNeighbor(g.head, *towardCenter)) < distance(g.head))
            stepQueen(g, side, *towardCenter);
        return;
    }
    const auto drawDirection = [&] {
        return clockwiseDirections[surface_.random().draw(static_cast<int>(open.size()))];
    };
    if (const auto heading = chooseChamberStep(g.head, target, g.head.y < 3, open, drawDirection))
        stepQueen(g, side, *heading);
}
} // namespace antcolonysim

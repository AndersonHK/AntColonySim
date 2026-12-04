#include "ColonySimulation.h"

#include <algorithm>
#include <array>
#include <span>
#include <vector>

namespace antcolonysim {
namespace {
using Side = Nest::Colony;
constexpr int queenMealPoints = 10;
constexpr int queenMealThreshold = 90;
constexpr int queenSearchThreshold = 30;

constexpr bool inNest(GridPoint cell) noexcept {
    return cell.x >= 0 && cell.x < Nest::width && cell.y >= 1 && cell.y < Nest::height;
}

bool queenFloor(const Nest &nest, Side side, GridPoint at) {
    return inNest(at) && nest.tile(at.x, at.y, side) < 0x1c;
}

constexpr std::size_t nestSlot(GridPoint cell) noexcept {
    return static_cast<std::size_t>(cell.y * Nest::width + cell.x);
}

template <typename CanEnter, typename IsGoal>
std::optional<GridDirection> findQueenStep(GridPoint head, GridPoint tail,
                                           std::span<const GridDirection> preferred, bool canReverse,
                                           CanEnter canEnter, IsGoal isGoal) {
    constexpr std::size_t cells = Nest::width * Nest::height;
    constexpr std::size_t headings = clockwiseDirections.size();
    struct Step {
        GridPoint head;
        GridDirection arrival, first;
    };
    enum class Floor : std::uint8_t { Unchecked, Blocked, Open };
    std::array<bool, cells * headings> visited{};
    std::array<Floor, cells> floor{};
    std::vector<Step> queue;
    const auto open = [&](GridPoint cell) {
        if (!inNest(cell))
            return false;
        auto &status = floor[nestSlot(cell)];
        if (status == Floor::Unchecked)
            status = canEnter(cell) ? Floor::Open : Floor::Blocked;
        return status == Floor::Open;
    };
    const auto enqueue = [&](GridPoint from, GridPoint abdomen, std::span<const GridDirection> directions,
                             std::optional<GridDirection> first) {
        const auto add = [&](GridPoint next, GridDirection heading) {
            const auto state = nestSlot(next) * headings + static_cast<std::size_t>(heading);
            if (!visited[state]) {
                visited[state] = true;
                queue.push_back({next, heading, first.value_or(heading)});
            }
        };
        std::optional<GridDirection> reversal;
        for (const auto heading : directions) {
            const auto next = gridNeighbor(from, heading);
            if (next == abdomen) {
                reversal = heading;
            } else if (open(next)) {
                add(next, heading);
            }
        }
        // Enqueue the segment swap last so forward steps win ties.
        if (canReverse && reversal && open(abdomen))
            add(abdomen, *reversal);
    };

    // Arrival direction fixes the abdomen's position and the next laying cell.
    enqueue(head, tail, preferred, std::nullopt);
    for (std::size_t i = 0; i < queue.size(); ++i) {
        const auto step = queue[i];
        const auto back = clockwiseDirections[(static_cast<unsigned>(step.arrival) + 4) % headings];
        const auto abdomen = gridNeighbor(step.head, back);
        if (isGoal(step.head, abdomen, back))
            return step.first;
        enqueue(step.head, abdomen, clockwiseDirections, step.first);
    }
    return std::nullopt;
}
} // namespace

void ColonySimulation::setQueenReserve(Colony &group, int reserve) noexcept {
    group.census.queenReserve = static_cast<std::uint16_t>(std::clamp(reserve, 0, queenMaximum));
}

std::optional<CombatantId> ColonySimulation::advanceQueenCare(Colony &group, Side side) {
    if (!group.census.queenAlive || queenCombatLocked(side) ||
        group.census.queenReserve > queenMealThreshold * queenUnit) {
        group.queenCourier.reset();
        return std::nullopt;
    }

    const bool hasStock = nest_.foodUnits(side) > 0;
    if ((hasStock && eatQueenLocalFood(group, side)) || group.ants.empty()) {
        group.queenCourier.reset();
        return std::nullopt;
    }
    const auto available = [&](const Worker &ant) {
        const bool breeder = isBreeder(ant.caste) && (ant.carrying || (ant.inside && !ant.dutyTurns));
        if ((ant.caste != static_cast<int>(Nest::Caste::Worker) && !breeder) ||
            ant.migrating || ant.carryingDirt ||
            ant.raid != RaidPhase::Idle || (ant.inside && ant.nestSide != side) ||
            (!ant.carrying && !hasStock) || !ant.body.alive())
            return false;
        if (hasBroodCargo(group, ant.id))
            return false;
        const auto *state = battles_.state(ant.id);
        return !state || (state->phase != CombatPhase::Fighting && state->phase != CombatPhase::Recovering);
    };

    Worker *courier = nullptr;
    if (group.queenCourier) {
        const auto found = std::ranges::find(group.ants, *group.queenCourier, &Worker::id);
        if (found != group.ants.end() && available(*found))
            courier = &*found;
    }
    if (!courier) {
        // A blocked worker gives another candidate the next attempt.
        for (std::size_t i = 0; i < group.ants.size(); ++i) {
            const auto next = (group.nextQueenCourier + i) % group.ants.size();
            if (available(group.ants[next])) {
                courier = &group.ants[next];
                group.nextQueenCourier = (next + 1) % group.ants.size();
                break;
            }
        }
    }
    if (!courier || !provisionQueen(group, side, *courier)) {
        group.queenCourier.reset();
        return std::nullopt;
    }
    group.queenCourier = courier->id;
    return courier->id;
}

void ColonySimulation::recordQueenMeal(Colony &group) noexcept {
    setQueenReserve(group, group.census.queenReserve + queenMealPoints * queenUnit);
    ++group.census.eaten;
    ++group.census.queenMeals;
}

bool ColonySimulation::offerQueenRation(Colony &group, Side side) {
    if (!group.census.queenAlive || queenCombatLocked(side) ||
        group.census.queenReserve > queenMealThreshold * queenUnit ||
        !nest_.nourishment().dropWholeRation())
        return false;
    recordQueenMeal(group);
    return true;
}

bool ColonySimulation::eatQueenLocalFood(Colony &group, Side side) {
    const auto eat = [&](GridPoint cell) {
        if (!inNest(cell) || !nest_.takeFood(cell.x, cell.y, side))
            return false;
        ++group.census.queenRationsFetched;
        recordQueenMeal(group);
        return true;
    };
    if (eat(group.head) || eat(group.tail))
        return true;
    for (const auto direction : clockwiseDirections) {
        const auto cell = gridNeighbor(group.head, direction);
        if (inNest(cell) && !occupant(cell, true, side) && eat(cell))
            return true;
    }
    return false;
}

bool ColonySimulation::queenCanEnter(const Colony &group, Side side, GridPoint cell) const {
    return queenFloor(nest_, side, cell) &&
           (cell == group.head || cell == group.tail || !occupant(cell, true, side));
}

void ColonySimulation::stepQueen(Colony &group, Side side, GridDirection direction) {
    mark(group.tail, true, side, 0);
    group.tail = group.head;
    group.head = gridNeighbor(group.head, direction);
    group.queenDirection = static_cast<int>(direction);
    const auto color = side == Side::Red ? 0x80 : 0;
    const auto head = color + static_cast<int>(Nest::Caste::Queen) + group.queenDirection;
    mark(group.tail, true, side, static_cast<std::uint8_t>(head + 8));
    mark(group.head, true, side, static_cast<std::uint8_t>(head));
    setQueenReserve(group, group.census.queenReserve - Nourishment::movementCostPerStep);
}

bool ColonySimulation::seekQueenFood(Colony &group, Side side) {
    if (!group.census.queenReserve || group.census.queenReserve > queenSearchThreshold * queenUnit ||
        !nest_.foodUnits(side))
        return false;

    const auto otherAdult = [&](GridPoint cell) {
        return cell != group.head && cell != group.tail && occupant(cell, true, side) != 0;
    };
    const auto stocked = [&](GridPoint cell) {
        if (!inNest(cell) || otherAdult(cell))
            return false;
        const auto tile = nest_.tile(cell.x, cell.y, side);
        return tile >= 0x10 && tile <= 0x13;
    };
    const auto canEat = [&](GridPoint head, GridPoint tail) {
        return stocked(head) || stocked(tail) ||
               std::ranges::any_of(clockwiseDirections, [&](GridDirection heading) {
                   return stocked(gridNeighbor(head, heading));
               });
    };
    if (canEat(group.head, group.tail))
        return true;
    if (!queenFloor(nest_, side, group.head))
        return false;

    const auto step = findQueenStep(group.head, group.tail, clockwiseDirections, false,
                                    [&](GridPoint cell) { return queenCanEnter(group, side, cell); },
                                    [&](GridPoint head, GridPoint tail, GridDirection) {
                                        return canEat(head, tail);
                                    });
    if (!step)
        return false;
    stepQueen(group, side, *step);
    return true;
}

bool ColonySimulation::moveQueenForLaying(Colony &group, Side side) {
    if (!queenFloor(nest_, side, group.head))
        return false;

    const auto center = nest_.chamberCenter(side);
    const GridPoint target = center ? GridPoint{center->x, center->y} : group.head;
    const auto distance = [&](GridDirection direction) {
        const auto at = gridNeighbor(group.head, direction);
        const int dx = at.x - target.x, dy = at.y - target.y;
        return dx * dx + dy * dy;
    };
    auto preferred = clockwiseDirections;
    std::ranges::stable_sort(preferred, {}, distance);

    // Reversing swaps the two occupied cells and lets a queen leave a dead end.
    const auto step = findQueenStep(group.head, group.tail, preferred, true,
                                    [&](GridPoint cell) { return queenCanEnter(group, side, cell); },
                                    [&](GridPoint, GridPoint tail, GridDirection back) {
                                        return canLayAt(side, gridNeighbor(tail, back), &group);
                                    });
    if (!step)
        return false;
    stepQueen(group, side, *step);
    return true;
}

bool ColonySimulation::provisionQueen(Colony &group, Side side, Worker &ant) {
    std::array<std::uint8_t, Nest::width * Nest::height> dry{};
    for (int y = 1; y < Nest::height; ++y)
        for (int x = 0; x < Nest::width; ++x) {
            const GridPoint cell{x, y};
            dry[nestSlot(cell)] = nest_.tile(x, y, side) < 0x20 &&
                ((ant.inside && ant.at == cell) || !occupant(cell, true, side));
        }

    std::array<GridPoint, 16> contacts{};
    std::size_t contactCount = 0;
    for (const auto segment : {group.head, group.tail})
        for (const auto direction : clockwiseDirections) {
            const auto cell = gridNeighbor(segment, direction);
            if (inNest(cell) && dry[nestSlot(cell)])
                contacts[contactCount++] = cell;
        }
    if (!contactCount)
        return false;

    DistanceField queen(Nest::width, Nest::height);
    queen.rebuild(dry, std::span{contacts}.first(contactCount));
    if (ant.inside && queen.distance(ant.at) < 0)
        return false;
    if (ant.inside && ant.carrying && queen.distance(ant.at) == 0) {
        ant.carrying = false;
        move(ant, side, ant.at, true, ant.direction);
        recordQueenMeal(group);
        return true;
    }

    DistanceField pantry(Nest::width, Nest::height);
    if (!ant.carrying) {
        std::vector<GridPoint> stocked;
        for (int y = 1; y < Nest::height; ++y)
            for (int x = 0; x < Nest::width; ++x) {
                const auto tile = nest_.tile(x, y, side);
                if (tile >= 0x10 && tile <= 0x13 && queen.distance({x, y}) >= 0)
                    stocked.push_back({x, y});
            }
        if (stocked.empty())
            return false;
        pantry.rebuild(dry, stocked);
        if (ant.inside && pantry.distance(ant.at) == 0) {
            if (!nest_.takeFood(ant.at.x, ant.at.y, side))
                return false;
            ant.carrying = true;
            move(ant, side, ant.at, true, ant.direction);
            ++group.census.queenRationsFetched;
            return true;
        }
    }

    const auto &destination = ant.carrying ? queen : pantry;
    if (ant.inside) {
        const auto direction = destination.step(ant.at);
        if (!direction)
            return false;
        move(ant, side, gridNeighbor(ant.at, *direction), true, static_cast<int>(*direction));
        return true;
    }

    std::array<GridPoint, Nest::width> mouths{};
    std::size_t mouthCount = 0;
    const bool red = side == Side::Red;
    for (int column = 1; column < Nest::width - 1; ++column) {
        const int x = surface_.entranceX(red, column);
        const GridPoint mouth{x, column};
        if (!x || nest_.tile(column, 0, side) != 0x18 || destination.distance({column, 1}) < 0 ||
            !surface_.isEntrance(x, column) || (mouth != ant.at && occupant(mouth, false, side)))
            continue;
        if (mouth == ant.at) {
            move(ant, side, {column, 1}, true, static_cast<int>(GridDirection::South));
            return true;
        }
        mouths[mouthCount++] = mouth;
    }
    if (!mouthCount)
        return false;
    std::array<std::uint8_t, SurfaceWorld::width * SurfaceWorld::height> outside{};
    for (int y = 0; y < SurfaceWorld::height; ++y)
        for (int x = 0; x < SurfaceWorld::width; ++x) {
            const GridPoint cell{x, y};
            outside[static_cast<std::size_t>(y * SurfaceWorld::width + x)] = surface_.antWalkable(x, y) &&
                (cell == ant.at || !occupant(cell, false, side));
        }
    DistanceField wayHome(SurfaceWorld::width, SurfaceWorld::height);
    wayHome.rebuild(outside, std::span{mouths}.first(mouthCount));
    const auto direction = wayHome.step(ant.at);
    if (!direction)
        return false;
    move(ant, side, gridNeighbor(ant.at, *direction), false, static_cast<int>(*direction));
    return true;
}

} // namespace antcolonysim

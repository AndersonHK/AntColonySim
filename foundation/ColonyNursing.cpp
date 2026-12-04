#include "ColonySimulation.h"

#include <algorithm>
#include <cstdlib>
#include <utility>

namespace antcolonysim {
namespace {
constexpr int searchRadius = 8;
constexpr int searchWidth = 2 * searchRadius + 1;
constexpr int queenBroodRadius = 2;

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

void ColonySimulation::placeDisplacedEgg(GridPoint at, CombatPlane plane, Nest::CarriedEgg egg) {
    displacedBrood_.push_back({at, plane, egg});
    if (plane == CombatPlane::Surface)
        surface_.brood_[at.x][at.y] = egg.marker();
}

Nest::StepResult ColonySimulation::stepPlayer() {
    if (!nest_.command_ || nest_.command_->action != Nest::Action::Brood ||
        !nest_.atGoal({nest_.yellow_.x, nest_.yellow_.y}))
        return nest_.step();

    const auto target = nest_.command_->target;
    const GridPoint cell{target.x, target.y};
    const auto player = nest_.yellow();
    const auto physical = player.colony;
    const auto plane = !player.underground ? CombatPlane::Surface :
        physical == Nest::Colony::Black ? CombatPlane::BlackNest : CombatPlane::RedNest;
    auto &cargo = nest_.carriedEgg_;
    auto &room = colonies_[index(physical)];
    const auto atTarget = [&](const DisplacedEgg &egg) { return egg.plane == plane && egg.at == cell; };
    const auto displaced = std::ranges::find_if(displacedBrood_, atTarget);
    const auto local = std::ranges::find_if(room.brood, [&](const Egg &egg) {
        return player.underground && !egg.carrier && egg.at == cell;
    });
    if (cargo) {
        const auto actor = occupant(cell, player.underground, physical);
        if (!nest_.eggDropFloor(target, player.underground, physical) ||
            (actor && actor != 0xff) || local != room.brood.end() ||
            displaced != displacedBrood_.end()) {
            nest_.stop();
            return Nest::StepResult::Rejected;
        }
        if (nest_.turnToward({player.x, player.y}, target))
            return Nest::StepResult::Turned;
    }
    nest_.stop();
    if (cargo) {
        if (player.underground && physical == cargo->side) {
            room.brood.push_back({cell, cargo->stage});
        } else {
            placeDisplacedEgg(cell, plane, *cargo);
        }
        cargo.reset();
    } else if (nest_.nourishment().hasWholeRation() || nest_.carryingSoil_) {
        return Nest::StepResult::Rejected;
    } else if (displaced != displacedBrood_.end()) {
        cargo = displaced->egg;
        displacedBrood_.erase(displaced);
    } else if (local != room.brood.end()) {
        cargo = Nest::CarriedEgg{physical, local->stage};
        room.brood.erase(local);
    } else {
        return Nest::StepResult::Rejected;
    }
    if (!player.underground && cargo) {
        const auto remaining = std::ranges::find_if(displacedBrood_, atTarget);
        surface_.brood_[cell.x][cell.y] = remaining == displacedBrood_.end() ? 0 :
            remaining->egg.marker();
    }
    count(colonies_[0], Nest::Colony::Black);
    count(colonies_[1], Nest::Colony::Red);
    return Nest::StepResult::BroodHandled;
}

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

bool ColonySimulation::hasBroodCargo(const Colony &group, CombatantId carrier) const {
    return std::ranges::find(group.brood, std::optional{carrier}, &Egg::carrier) != group.brood.end();
}

bool ColonySimulation::unloadForFlight(Colony &group, Nest::Colony side, Worker &ant) {
    const auto egg = std::ranges::find(group.brood, std::optional{ant.id}, &Egg::carrier);
    if (egg == group.brood.end() && !ant.carrying)
        return false;

    const bool hasEgg = egg != group.brood.end();
    const auto room = ant.nestSide;
    const auto plane = !ant.inside ? CombatPlane::Surface :
        room == Nest::Colony::Black ? CombatPlane::BlackNest : CombatPlane::RedNest;
    std::array<bool, Nest::width * Nest::height> restingBrood{};
    if (hasEgg && ant.inside) {
        for (const auto &resting : colonies_[index(room)].brood)
            if (!resting.carrier)
                restingBrood[tileIndex(resting.at)] = true;
        for (const auto &resting : displacedBrood_)
            if (resting.plane == plane)
                restingBrood[tileIndex(resting.at)] = true;
    }
    const auto dropSite = [&](GridPoint at) {
        if (!ant.inside) {
            const int stock = surface_.foodAt(at.x, at.y);
            if (hasEgg)
                return !surface_.broodAt(at.x, at.y) && (surface_.bareFloor(at.x, at.y) || stock > 0);
            return !surface_.sowBugOccupies({at.x, at.y}) &&
                   (surface_.bareFloor(at.x, at.y) || (stock > 0 && stock < 4));
        }
        if (at.y < 2 || nest_.flooded(at.y))
            return false;
        const auto tile = nest_.tile(at.x, at.y, room);
        if (!hasEgg)
            return tile < 8 || (tile >= 0x10 && tile < 0x13);
        return tile < 0x14 && !restingBrood[tileIndex(at)];
    };
    if (dropSite(ant.at)) {
        if (hasEgg) {
            if (ant.inside && room == side) {
                egg->at = ant.at;
                egg->carrier.reset();
                egg->nurseryDrop.reset();
            } else {
                const Nest::CarriedEgg brood{side, egg->stage};
                placeDisplacedEgg(ant.at, plane, brood);
                group.brood.erase(egg);
            }
            ++group.census.broodRelocations;
        } else {
            const bool stored = ant.inside ? nest_.storeFood(ant.at.x, ant.at.y, room) :
                                            surface_.putFood(ant.at.x, ant.at.y);
            if (!stored)
                return true;
            ant.carrying = false;
            if (ant.inside && room == side) {
                ++group.census.delivered;
                group.census.depositDepthSum += ant.at.y;
                group.census.deepestDeposit = std::max(group.census.deepestDeposit,
                                                       static_cast<unsigned>(ant.at.y));
            }
        }
        ant.justDroppedFlightCargo = true;
        return true;
    }

    const int width = ant.inside ? Nest::width : SurfaceWorld::width;
    const int height = ant.inside ? Nest::height : SurfaceWorld::height;
    std::vector<std::uint8_t> passable(static_cast<std::size_t>(width * height));
    std::vector<GridPoint> sites;
    for (int y = ant.inside ? 1 : 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            const GridPoint at{x, y};
            const bool traversable = ant.inside ? !nest_.flooded(y) && nest_.tile(x, y, room) < 0x20 :
                                                  surface_.antWalkable(x, y);
            if (!traversable || (at != ant.at && occupant(at, ant.inside, room)))
                continue;
            passable[static_cast<std::size_t>(y * width + x)] = 1;
            if (dropSite(at))
                sites.push_back(at);
        }
    }
    if (!sites.empty()) {
        DistanceField route(width, height);
        route.rebuild(passable, sites);
        if (const auto step = route.step(ant.at))
            move(ant, side, gridNeighbor(ant.at, *step), ant.inside, static_cast<int>(*step), room);
    }
    return true;
}

ColonySimulation::NurseryOpening ColonySimulation::nurseryVacancy(
        const Colony &group, Nest::Colony side, std::optional<CombatantId> courier) const {
    if (!group.census.queenAlive || group.brood.empty() ||
        (side == Nest::Colony::Black && !taskWeights_[2]))
        return {};
    int foragers = 0;
    bool breeder = false;
    for (const auto &ant : group.ants) {
        if (courier == ant.id || ant.migrating ||
            (ant.inside && ant.nestSide != side) || ant.carryingDirt ||
            ant.raid != RaidPhase::Idle)
            continue;
        const auto *combat = battles_.state(ant.id);
        if (combat && (combat->phase == CombatPhase::Fighting || combat->phase == CombatPhase::Recovering))
            continue;
        if (ant.dutyTurns) {
            if (ant.inside && ant.nestTask == 2 && !ant.carrying &&
                (ant.caste == static_cast<int>(Nest::Caste::Worker) || isBreeder(ant.caste)))
                return {};
            continue;
        }
        foragers += ant.caste == 0x10 || ant.caste == 0x30;
        breeder |= ant.inside && isBreeder(ant.caste) && !ant.carrying;
    }
    const bool spareForager = foragers >= 2;
    if (!spareForager && !breeder)
        return {};

    std::array<std::uint8_t, Nest::width * Nest::height> seen{};
    for (const auto &egg : group.brood) {
        if (egg.carrier) continue;
        if (distance(egg.at, group.tail) <= queenBroodRadius)
            return {true, spareForager};
        auto &cell = seen[tileIndex(egg.at)];
        if (cell && (cell == 2 || egg.stage > 1))
            return {true, spareForager};
        cell = egg.stage > 1 ? 2 : 1;
    }
    return {};
}

bool ColonySimulation::nurseBrood(Colony &group, Nest::Colony side, Worker &ant) {
    const auto laying =
        gridNeighbor(group.tail, clockwiseDirections[(group.queenDirection + 4) % 8]);
    auto cargo = std::ranges::find(group.brood, std::optional{ant.id}, &Egg::carrier);
    const bool carrying = cargo != group.brood.end();
    if (!carrying && ((ant.caste != static_cast<int>(Nest::Caste::Worker) && !isBreeder(ant.caste)) ||
        !group.census.queenAlive ||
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
    const auto plane = side == Nest::Colony::Black ? CombatPlane::BlackNest : CombatPlane::RedNest;
    for (const auto &egg : displacedBrood_)
        if (egg.plane == plane)
            ++restingBrood[tileIndex(egg.at)];
    const auto nearLaying = [&](GridPoint at) {
        return distance(at, group.tail) <= queenBroodRadius;
    };
    const auto nurseryFloor = [&](GridPoint at) {
        return open(at) && nest_.tile(at.x, at.y, side) <= 0x13 && !restingBrood[tileIndex(at)];
    };
    const auto canDrop = [&](GridPoint at, GridPoint source) {
        return !nearLaying(at) && distance(at, source) >= 2 && nurseryFloor(at);
    };
    const auto pendingDrop = carrying ? std::exchange(cargo->nurseryDrop, std::nullopt) : std::nullopt;
    GridPoint nursery{};
    const auto findDrop = [&](GridPoint from, GridPoint source) -> std::optional<NursePath> {
        if (pendingDrop && distance(from, *pendingDrop) == 1 && canDrop(*pendingDrop, source)) {
            nursery = *pendingDrop;
            return NursePath{from, {}};
        }
        return findPath(from, open, [&](GridPoint at) {
            int bestRoom = -1;
            for (const auto heading : clockwiseDirections) {
                const auto point = gridNeighbor(at, heading);
                if (!canDrop(point, source)) continue;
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
            if (!nearLaying(egg.at) && (!stacked || egg.stage == 1))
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
        return true;
    }
    const int direction = Nest::directionTo({ant.at.x, ant.at.y}, {nursery.x, nursery.y});
    if (ant.direction != direction) {
        cargo->nurseryDrop = nursery;
        move(ant, side, ant.at, true, direction);
        return true;
    }
    cargo->at = nursery;
    cargo->carrier.reset();
    ++group.census.broodRelocations;
    assignWorkerJob(side, ant);
    return true;
}

} // namespace antcolonysim

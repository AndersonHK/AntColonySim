#include "ColonySimulation.h"
#include <algorithm>
#include <stdexcept>
#include <utility>

namespace antcolonysim {
namespace {
using Side = Nest::Colony;
constexpr std::array sides{Side::Black, Side::Red};
constexpr unsigned flightCapacity = 50;
constexpr int newQueen = static_cast<int>(Nest::Caste::NewQueen);
constexpr int color(Side side) {
    return side == Side::Red ? 0x80 : 0;
}
bool valid(GridPoint at, bool inside) {
    return at.x >= 0 && at.x < (inside ? Nest::width : SurfaceWorld::width) &&
           at.y >= (inside ? 1 : 0) && at.y < SurfaceWorld::height;
}
CombatPlane antPlane(const Nest::Ant &ant) {
    if (!ant.underground)
        return CombatPlane::Surface;
    return ant.colony == Side::Black ? CombatPlane::BlackNest : CombatPlane::RedNest;
}
} // namespace

bool ColonySimulation::activateQueen(Side side) {
    auto &g = colonies_[index(side)];
    bool head = false, tail = false;
    for (int y = 1; y < Nest::height; ++y)
        for (int x = 0; x < Nest::width; ++x) {
            const int life = nest_.life(x, y, side);
            if (life >= color(side) + 0x60 && life < color(side) + 0x68) {
                g.head = {x, y};
                g.queenDirection = life & 7;
                head = true;
            }
            if (life >= color(side) + 0x68 && life < color(side) + 0x70) {
                g.tail = {x, y};
                tail = true;
            }
        }
    g.census.queenAlive = head && tail;
    setQueenReserve(g, g.census.queenAlive ? queenMaximum : 0);
    return g.census.queenAlive;
}

bool ColonySimulation::settleQueen(Side side, const YardFounder &founder) {
    if (census(side).adults() || !nest_.settleQueen(side))
        return false;
    if (!activateQueen(side))
        throw std::logic_error("Settled queen is missing from its chamber");
    setQueenReserve(colonies_[index(side)], founder.reserve + founder.carriedFood);
    return true;
}

void ColonySimulation::initializeYardPopulation(Side side, int adults) {
    auto &group = colonies_[index(side)];
    if (!group.census.queenAlive || adults < 1 || adults > 255)
        throw std::logic_error("Invalid imported yard population");
    const auto wanted = static_cast<std::size_t>(adults - 1);
    while (group.ants.size() > wanted) {
        clearWorker(group, group.ants.back());
        group.ants.pop_back();
    }

    const int start = side == Side::Black ? 0 : SurfaceWorld::nestColumns;
    const int end = start + SurfaceWorld::nestColumns;
    const int direction = side == Side::Black ? 2 : 6;
    constexpr int worker = static_cast<int>(Nest::Caste::Worker);
    const auto fill = [&](int first, int last, bool inside) {
        for (int y = inside ? 1 : 0; y < SurfaceWorld::height && group.ants.size() < wanted; ++y) {
            for (int x = first; x < last && group.ants.size() < wanted; ++x) {
                const GridPoint at{x, y};
                const bool available = inside ? nest_.tile(x, y, side) < 0x20
                    : surface_.antWalkable(x, y) && !surface_.isEntrance(x, y);
                if (!available || occupant(at, inside, side))
                    continue;
                newWorker(group, side, at, worker, direction, inside);
                mark(at, inside, side, static_cast<std::uint8_t>(color(side) + worker + direction));
            }
        }
    };
    fill(start, end, false);
    fill(0, Nest::width, true);
    const int oppositeStart = side == Side::Black ? SurfaceWorld::nestColumns : 0;
    fill(oppositeStart, oppositeStart + SurfaceWorld::nestColumns, false);
    if (group.ants.size() != wanted)
        throw std::runtime_error("The seeded patch lacks room for its recorded yard population");
    count(group, side);
    group.populationSnapshot = adults;
}

bool ColonySimulation::takePlayerControl() {
    return !nest_.playerActive() && findPlayerBody() != PlayerBody::None;
}

ColonySimulation::PlayerBody ColonySimulation::findPlayerBody() {
    auto &group = colonies_[index(Side::Black)];
    const auto enterBody = [&](Nest::Pose pose, Nest::Caste caste, CombatantId id) {
        nest_.playerActive_ = true;
        nest_.relocatePlayer(pose);
        nest_.stop();
        nest_.controlledCaste_ = caste;
        nest_.controlledEggStage_ = 0;
        nest_.carriedEgg_.reset();
        nest_.carryingSoil_ = false;
        nest_.yellowMealSurplus_ = 0;
        nest_.playerNestMeal_ = false;
        nest_.body_ = Nourishment{};
        playerId_ = id;
        playerFoodScent_ = 0;
        defeatedPlayer_ = false;
        emptyHealthTurns_ = 0;
        interaction_.reset();
        clearCaterpillarTarget();
    };
    const auto hatchAt = [&](GridPoint egg, bool inside, Side physical) -> std::optional<GridPoint> {
        const auto open = [&](GridPoint at) {
            return valid(at, inside) && !occupant(at, inside, physical) &&
                   (inside ? !nest_.flooded(at.y) && nest_.tile(at.x, at.y, physical) < 0x20
                           : surface_.antWalkable(at.x, at.y));
        };
        if (open(egg))
            return egg;
        for (const auto heading : clockwiseDirections) {
            const auto at = gridNeighbor(egg, heading);
            if (open(at))
                return at;
        }
        return std::nullopt;
    };
    const auto hatch = [&](GridPoint at, bool inside, Side physical) {
        enterBody({at.x, at.y, 2, physical, inside}, Nest::Caste::Worker, nextId_++);
        ++group.census.hatched;
        count(group, Side::Black);
        count(colonies_[index(Side::Red)], Side::Red);
        return PlayerBody::Brood;
    };
    for (auto egg = group.brood.begin(); egg != group.brood.end(); ++egg) {
        if (egg->carrier)
            continue;
        if (const auto at = hatchAt(egg->at, true, Side::Black)) {
            group.brood.erase(egg);
            return hatch(*at, true, Side::Black);
        }
    }
    for (auto egg = displacedBrood_.begin(); egg != displacedBrood_.end(); ++egg) {
        if (egg->egg.side != Side::Black)
            continue;
        const bool inside = egg->plane != CombatPlane::Surface;
        const auto physical = egg->plane == CombatPlane::RedNest ? Side::Red : Side::Black;
        if (const auto at = hatchAt(egg->at, inside, physical)) {
            const auto original = egg->at;
            displacedBrood_.erase(egg);
            if (!inside) {
                const auto remaining = std::ranges::find_if(displacedBrood_, [&](const DisplacedEgg &other) {
                    return other.at == original && other.plane == CombatPlane::Surface;
                });
                surface_.brood_[original.x][original.y] = remaining == displacedBrood_.end()
                    ? 0 : remaining->egg.marker();
            }
            return hatch(*at, inside, physical);
        }
    }

    const auto eligible = [&](const Worker &ant) {
        const auto *battle = battles_.state(ant.id);
        const bool mobile = ant.caste == static_cast<int>(Nest::Caste::Worker) ||
                            ant.caste == static_cast<int>(Nest::Caste::Soldier) || isBreeder(ant.caste);
        return mobile && ant.body.alive() && !ant.migrating &&
               (!battle || battle->phase == CombatPhase::Idle);
    };
    auto worker = std::ranges::find_if(group.ants, [&](const Worker &ant) {
        return ant.inside && ant.nestSide == Side::Black && eligible(ant);
    });
    if (worker == group.ants.end())
        worker = std::ranges::find_if(group.ants, eligible);

    if (worker == group.ants.end())
        return PlayerBody::None;
    const auto ant = *worker;
    group.ants.erase(worker);
    if (group.queenCourier == ant.id)
        group.queenCourier.reset();
    mark(ant.at, ant.inside, ant.nestSide, 0);
    enterBody({ant.at.x, ant.at.y, ant.direction, ant.nestSide, ant.inside},
              static_cast<Nest::Caste>(ant.caste), ant.id);
    nest_.body_ = ant.body;
    if (ant.carrying)
        nest_.body_.takeRation();
    nest_.carryingSoil_ = ant.carryingDirt;
    playerFoodScent_ = ant.carrying ? ant.scentStrength : 0;
    for (const auto side : sides) {
        auto &brood = colonies_[index(side)].brood;
        const auto cargo = std::ranges::find(brood, std::optional{ant.id}, &Egg::carrier);
        if (cargo != brood.end()) {
            nest_.carriedEgg_ = Nest::CarriedEgg{side, cargo->stage};
            brood.erase(cargo);
            break;
        }
    }
    count(group, Side::Black);
    count(colonies_[index(Side::Red)], Side::Red);
    return PlayerBody::Living;
}

void ColonySimulation::releasePlayerControl() {
    if (!nest_.playerActive())
        return;
    const auto ant = nest_.yellow();
    const GridPoint at{ant.x, ant.y};
    auto &group = colonies_[index(Side::Black)];
    nest_.clearPlayerMarker();
    if (playerAlive()) {
        const auto caste = nest_.controlledCaste_;
        const auto cargo = nest_.carriedEgg_;
        if (caste == Nest::Caste::Egg) {
            releaseFight(playerId_);
            if (ant.underground && ant.colony == Side::Black)
                group.brood.push_back({at, nest_.controlledEggStage_});
            else
                placeDisplacedEgg(at, antPlane(ant), {Side::Black, nest_.controlledEggStage_});
        } else {
            // This is the same body and combatant, now driven by the colony.
            auto &worker = group.ants.emplace_back();
            worker.at = at;
            worker.caste = static_cast<int>(caste == Nest::Caste::Queen ? Nest::Caste::NewQueen : caste);
            worker.direction = ant.direction;
            worker.inside = ant.underground;
            worker.id = playerId_;
            worker.nestSide = ant.colony;
            worker.body = nest_.body_;
            worker.emptyHealthTurns = emptyHealthTurns_;
            worker.carrying = worker.body.dropWholeRation();
            if (worker.carrying)
                worker.scentStrength = playerFoodScent_;
            else if (!worker.inside && caste == Nest::Caste::Worker)
                worker.scentStrength = trailStartingCharge;
            worker.carryingDirt = nest_.carryingSoil_;
            if (worker.inside && worker.nestSide != Side::Black)
                worker.raid = RaidPhase::Returning;
            if (cargo && cargo->side == Side::Black) {
                group.brood.push_back({at, cargo->stage, playerId_});
                worker.nestTask = 2;
                worker.dutyTurns = 16;
                if (!worker.inside)
                    worker.raid = RaidPhase::Returning;
            }
            mark(at, ant.underground, ant.colony,
                 static_cast<std::uint8_t>(adultBodyType(worker) + ant.direction));
        }
        if (cargo && (cargo->side != Side::Black || caste == Nest::Caste::Egg))
            placeDisplacedEgg(at, antPlane(ant), *cargo);
    } else {
        releaseFight(playerId_);
    }
    nest_.stop();
    nest_.carriedEgg_.reset();
    nest_.carryingSoil_ = false;
    nest_.yellowMealSurplus_ = 0;
    nest_.playerNestMeal_ = false;
    nest_.playerActive_ = false;
    nest_.body_ = Nourishment{0};
    nest_.controlledCaste_ = Nest::Caste::Worker;
    nest_.controlledEggStage_ = 0;
    playerId_ = 0;
    playerFoodScent_ = 0;
    emptyHealthTurns_ = 0;
    defeatedPlayer_ = false;
    interaction_.reset();
    clearCaterpillarTarget();
    count(group, Side::Black);
    count(colonies_[index(Side::Red)], Side::Red);
}

void ColonySimulation::normalizePlayerMarkers() {
    const auto player = nest_.yellow();
    const auto playerPlane = antPlane(player);
    const auto restoreOccupant = [&](GridPoint at, bool inside, Side physical) -> std::uint8_t {
        if (inside) {
            const auto &group = colonies_[index(physical)];
            if (group.census.queenAlive && (at == group.head || at == group.tail))
                return static_cast<std::uint8_t>(color(physical) + group.queenDirection +
                                                 (at == group.head ? 0x60 : 0x68));
        }
        for (const auto side : sides) {
            const auto &ants = colonies_[index(side)].ants;
            const auto ant = std::ranges::find_if(ants, [&](const Worker &worker) {
                return worker.at == at && worker.inside == inside && (!inside || worker.nestSide == physical);
            });
            if (ant != ants.end())
                return static_cast<std::uint8_t>(color(side) + adultBodyType(*ant) + ant->direction);
        }
        return 0;
    };
    const auto scan = [&](auto &grid, CombatPlane plane) {
        const bool inside = plane != CombatPlane::Surface;
        const auto physical = plane == CombatPlane::RedNest ? Side::Red : Side::Black;
        for (int x = 0; x < static_cast<int>(grid.size()); ++x) {
            for (int y = 0; y < static_cast<int>(grid[x].size()); ++y) {
                auto &marker = grid[x][y];
                if (marker == 0xff && !(playerAlive() && playerPlane == plane && player.x == x && player.y == y))
                    marker = restoreOccupant({x, y}, inside, physical);
            }
        }
    };
    scan(surface_.life_, CombatPlane::Surface);
    scan(nest_.black_.life, CombatPlane::BlackNest);
    scan(nest_.red_.life, CombatPlane::RedNest);
}

bool ColonySimulation::addAnt(GridPoint at, bool inside, Side physical, Side side) {
    auto &g = colonies_[index(side)];
    if ((inside && physical != side) || !valid(at, inside) || occupant(at, inside, physical) ||
        g.ants.size() + g.brood.size() >= 498)
        return false;
    const int tile = inside ? nest_.tile(at.x, at.y, physical) : surface_.tile(at.x, at.y);
    if (tile >= (inside ? 0x20 : 0x50))
        return false;
    const int direction = side == Side::Black ? 2 : 6;
    const int caste = mode_ == GameMode::Experimental && (g.ants.size() % 3 == 2) ? 0x30 : 0x10;
    newWorker(g, side, at, caste, direction, inside);
    mark(at, inside, physical, static_cast<std::uint8_t>(color(side) + caste + direction));
    count(g, side);
    return true;
}

bool ColonySimulation::removeAnt(GridPoint at, bool inside, Side physical) {
    if (!valid(at, inside))
        return false;
    for (const auto side : sides) {
        auto &g = colonies_[index(side)];
        const auto grown = std::erase_if(g.ants, [&](const Worker &ant) {
            if (ant.at != at || ant.inside != inside || (inside && ant.nestSide != physical))
                return false;
            clearWorker(g, ant);
            return true;
        });
        if (grown) {
            g.census.casualties += static_cast<unsigned>(grown);
            count(g, side);
            return true;
        }
    }
    if (!inside)
        return false;
    auto &g = colonies_[index(physical)];
    if (g.census.queenAlive && (at == g.head || at == g.tail)) {
        mark(g.head, true, physical, 0);
        mark(g.tail, true, physical, 0);
        g.census.queenAlive = false;
        setQueenReserve(g, 0);
        releaseFight(2 + index(physical));
        ++g.census.casualties;
        return true;
    }
    const auto brood =
        std::erase_if(g.brood, [&](const Egg &egg) { return !egg.carrier && egg.at == at; });
    if (!brood)
        return false;
    g.census.broodLost += static_cast<unsigned>(brood);
    count(g, physical);
    return true;
}

bool ColonySimulation::editScent(GridPoint at, unsigned channel, bool erase) {
    if (!valid(at, false) || channel > 4)
        return false;
    auto &grid = channel == 4 ? alarmScent_ : colonies_[channel / 2].scent[channel % 2];
    constexpr int scentAddition = 192, scentRemoval = 128;
    return grid.dose(at, erase ? -scentRemoval : scentAddition);
}

bool ColonySimulation::breederFlightReady(Side side, unsigned swarm) const {
    const auto &group = colonies_[index(side)];
    if (!group.census.queenAlive || !group.census.breeders || swarm >= flightCapacity)
        return false;
    if (side == Side::Red && (swarm > flightCapacity - 2 || !group.census.maleBreeders || !group.census.newQueens))
        return false;
    std::array<bool, 2> ready{};
    for (const auto &ant : group.ants) {
        if (!isBreeder(ant.caste))
            continue;
        if (ant.migrating)
            return false;
        const auto *battle = battles_.state(ant.id);
        ready[ant.caste == newQueen] |=
            !battle || (battle->phase != CombatPhase::Fighting && battle->phase != CombatPhase::Recovering);
    }
    return side == Side::Red ? ready[0] && ready[1] : ready[0] || ready[1];
}

unsigned ColonySimulation::flyRedBreeders(unsigned recruitmentTurns, unsigned &swarm,
                                         std::vector<YardFounder> *departures) {
    auto &group = colonies_[index(Side::Red)];
    const bool unloading = std::ranges::any_of(group.ants, [&](const Worker &ant) {
        return ant.migrating && (ant.carrying || hasBroodCargo(group, ant.id));
    });
    if (recruitmentTurns || unloading)
        redDepartureGrace_ = YardCampaign::matingTurns;
    else if (redDepartureGrace_)
        --redDepartureGrace_;
    if (!group.census.breeders)
        return 0;
    if (!recruitmentTurns && !redDepartureGrace_) {
        for (auto &ant : group.ants) {
            if (isBreeder(ant.caste))
                ant.migrating = false;
        }
        return 0;
    }

    struct Breeder {
        bool migrating{};
        Worker *available{};
        Worker *atSurface{};
    };
    std::array<Breeder, 2> pair{};
    for (auto &ant : group.ants) {
        if (!isBreeder(ant.caste))
            continue;
        auto &slot = pair[ant.caste == newQueen];
        slot.migrating |= ant.migrating;
        const auto *battle = battles_.state(ant.id);
        if (battle && (battle->phase == CombatPhase::Fighting || battle->phase == CombatPhase::Recovering))
            continue;
        if (ant.migrating) {
            if (!ant.inside && !ant.carrying && !ant.justDroppedFlightCargo && !slot.atSurface &&
                !hasBroodCargo(group, ant.id))
                slot.atSurface = &ant;
        } else if (!slot.available) {
            slot.available = &ant;
        }
    }

    // Saved emigrants can finish an earlier flight or recruit their surviving partner.
    const bool havePair = std::ranges::all_of(pair, [](const Breeder &slot) {
        return slot.migrating || slot.available;
    });
    if (havePair && (recruitmentTurns || pair[0].migrating || pair[1].migrating)) {
        for (auto &slot : pair) {
            if (!slot.migrating && slot.available) {
                auto &ant = *slot.available;
                ant.migrating = true;
                ant.dutyTurns = 0;
                ant.digging.reset();
                if (!ant.inside && !ant.carrying && !ant.justDroppedFlightCargo && !hasBroodCargo(group, ant.id))
                    slot.atSurface = &ant;
            }
        }
    }
    if (!pair[0].atSurface || !pair[1].atSurface || swarm > flightCapacity - 2)
        return 0;

    const auto maleId = pair[0].atSurface->id, queenId = pair[1].atSurface->id;
    if (departures) {
        const auto &queen = *pair[1].atSurface;
        departures->push_back({0, queenId, queen.body.health(),
                               static_cast<std::uint16_t>(queen.body.carriedFood())});
    }
    for (const auto &slot : pair)
        mark(slot.atSurface->at, false, slot.atSurface->nestSide, 0);
    std::erase_if(group.ants, [&](const Worker &ant) { return ant.id == maleId || ant.id == queenId; });
    swarm += 2;
    count(group, Side::Red);
    return 1;
}

unsigned ColonySimulation::flyBreeders(Side side, unsigned recruitmentTurns, unsigned &swarm,
                                      std::vector<YardFounder> *departures) {
    if (side == Side::Red)
        return flyRedBreeders(recruitmentTurns, swarm, departures);
    auto &group = colonies_[index(side)];
    auto &rng = surface_.random();
    unsigned founders = 0;
    auto retained = group.ants.begin();
    // Recruitment changes a surviving ant's duty. Compact the original roster
    // in encounter order so the next breeder sees the updated swarm capacity.
    for (auto current = group.ants.begin(); current != group.ants.end(); ++current) {
        Worker &ant = *current;
        if (isBreeder(ant.caste)) {
            if (recruitmentTurns && !ant.migrating &&
                (recruitmentTurns == 1 || rng.draw(static_cast<int>(recruitmentTurns)) == 0)) {
                ant.migrating = true;
                ant.dutyTurns = 0;
                ant.digging.reset();
            }
            if (ant.migrating && !ant.inside && !ant.carrying && !ant.justDroppedFlightCargo &&
                swarm < flightCapacity && !hasBroodCargo(group, ant.id) && rng.draw(32) == 0) {
                const auto *battle = battles_.state(ant.id);
                if (!battle || (battle->phase != CombatPhase::Fighting &&
                                battle->phase != CombatPhase::Recovering)) {
                    mark(ant.at, false, ant.nestSide, 0);
                    ++swarm;
                    if (rng.draw(16) == 0) {
                        ++founders;
                        if (departures)
                            departures->push_back({0, ant.id, ant.body.health(),
                                                   static_cast<std::uint16_t>(ant.body.carriedFood())});
                    }
                    continue;
                }
            }
        }
        if (retained != current)
            *retained = std::move(ant);
        ++retained;
    }
    if (retained != group.ants.end()) {
        group.ants.erase(retained, group.ants.end());
        count(group, side);
    }
    return founders;
}

} // namespace antcolonysim

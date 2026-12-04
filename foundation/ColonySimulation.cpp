#include "ColonySimulation.h"
#include "LocalTables.h"
#include "NestDepth.h"
#include "ScentNavigation.h"
#include <algorithm>
#include <cmath>
#include <numeric>
#include <stdexcept>

namespace antcolonysim {
namespace {
using Side = Nest::Colony;
constexpr std::array sides{Side::Black, Side::Red};
constexpr int nestCapacity = 500;
constexpr int maleBreeder = 0x20;
constexpr int queenBreeder = 0x40;
constexpr int redBreederHealth = 60;
constexpr int redBreederWorkers = 6;
constexpr int redBreederForagers = 8;
constexpr int redBreederFood = 4;
constexpr int redBreederFractionDivisor = 4;
constexpr int color(Side side) {
    return side == Side::Red ? 0x80 : 0;
}
bool inGrid(GridPoint p, bool inside) {
    return p.x >= 0 && p.x < (inside ? 64 : 128) && p.y >= (inside ? 1 : 0) && p.y < 64;
}
// A lone red breeder cannot collect food. Quick Game reserves an otherwise
// reproductive roll for a worker until red has a worker or soldier again.
int redWorkforceCaste(GameMode mode, int rolledCaste, bool hasForager) {
    if (mode == GameMode::Quick && !hasForager &&
        (rolledCaste == maleBreeder || rolledCaste == queenBreeder))
        return 0x10;
    return rolledCaste;
}

int redHatchCaste(GameMode mode, int rolledCaste, const ColonyCensus &population, bool healthyQueen) {
    if (rolledCaste != maleBreeder && rolledCaste != queenBreeder)
        return rolledCaste;
    if (mode == GameMode::Quick || mode == GameMode::Full) {
        const int foragers = population.workers + population.soldiers;
        const int breedersAfterHatch = population.maleBreeders + population.newQueens + 1;
        const int mobileAfterHatch = foragers + breedersAfterHatch;
        if (!healthyQueen || population.food < redBreederFood ||
            population.workers < redBreederWorkers || foragers < redBreederForagers ||
            breedersAfterHatch * redBreederFractionDivisor > mobileAfterHatch)
            return static_cast<int>(Nest::Caste::Worker);
    }
    if (mode == GameMode::Full && population.maleBreeders != population.newQueens) {
        return population.maleBreeders < population.newQueens ? maleBreeder : queenBreeder;
    }
    return rolledCaste;
}
void tallyAdult(ColonyCensus &census, int caste) {
    if (caste == 0x10) {
        ++census.workers;
    } else if (caste == 0x30) {
        ++census.soldiers;
    } else {
        ++census.breeders;
        if (caste == maleBreeder)
            ++census.maleBreeders;
        else if (caste == queenBreeder)
            ++census.newQueens;
    }
}

int blackHatchCaste(const ColonyCensus &census, bool playerActive,
                    const ColonySimulation::Weights &weights) {
    struct Quota {
        int target, current, caste;
    };
    const int breederTarget = weights[2] / 2;
    const std::array quotas{
        Quota{weights[0], census.workers + playerActive, 0x10},
        Quota{weights[1], census.soldiers, 0x30},
        Quota{breederTarget, census.maleBreeders, maleBreeder},
        Quota{breederTarget, census.newQueens, queenBreeder},
    };
    const int total = census.workers + census.soldiers + census.maleBreeders +
                      census.newQueens + playerActive;
    const auto shortfall = [total](const Quota &quota) {
        return quota.target - (total ? 100 * quota.current / total : 0);
    };
    const auto best = std::ranges::max_element(quotas, {}, shortfall);
    return shortfall(*best) > 0 ? best->caste : quotas.front().caste;
}
} // namespace

ColonySimulation::ColonySimulation(SurfaceWorld &surface, Nest &nest,
                                   std::vector<std::uint8_t> sineTable, GameMode mode,
                                   bool caterpillars, std::optional<RaidPolicy> raidPolicy,
                                   bool redOpening)
    : surface_(surface), nest_(nest), corpses_(surfaceCorpseCells + 2 * nestCorpseCells),
      sine_(std::move(sineTable)), passable_(128 * 64),
      battleRandom_(surface.randomState() ? surface.randomState() : 1), battles_(fightRules()),
      mode_(mode), raidPolicy_(std::move(raidPolicy)) {
    registerWildlife();
    if (mode_ != GameMode::Experimental)
        surface_.placeStartingFood(sine_);
    targets_.reserve(passable_.size());
    spiderActor_->random = GameRandom(surface_.randomState() ? surface_.randomState() : 1);
    for (int x = 0; x < 128; ++x)
        for (int y = 0; y < 64; ++y)
            if (!surface_.house() && surface_.tile(x, y) == 0x38)
                pits_.push_back({x, y});
    for (auto side : sides) {
        auto &group = colonies_[index(side)];
        group.ants.reserve(nestCapacity);
        group.brood.reserve(nestCapacity);
        group.census.queenAlive = activateQueen(side);
    }
    const bool openingRoster = redOpening && (mode_ == GameMode::Quick || mode_ == GameMode::Full);
    for (int x = 0; x < 128; ++x)
        for (int y = 0; y < 64; ++y) {
            const int life = surface_.life(x, y);
            if (life == 0 || life >= 0xfe)
                continue;
            const auto side = (life & 0x80) ? Side::Red : Side::Black;
            const int direction = life & 7;
            int caste = life & 0x70;
            if (openingRoster && mode_ == GameMode::Quick && side == Side::Black &&
                (caste == maleBreeder || caste == queenBreeder)) {
                caste = static_cast<int>(Nest::Caste::Worker);
                mark({x, y}, false, side, static_cast<std::uint8_t>(caste + direction));
            }
            newWorker(colonies_[index(side)], side, {x, y}, caste, direction, false);
        }
    auto &redAdults = colonies_[index(Side::Red)].ants;
    if (!openingRoster && redAdults.size() == 1) {
        auto &starter = redAdults.front();
        const auto caste = redWorkforceCaste(mode_, starter.caste, false);
        if (starter.caste != caste) {
            starter.caste = caste;
            mark(starter.at, false, Side::Red,
                 static_cast<std::uint8_t>(color(Side::Red) + caste + starter.direction));
        }
    }
    rebuildSurfaceRoutes();
    if (openingRoster)
        strengthenRedOpening();
    for (auto side : sides) {
        auto &g = colonies_[index(side)];
        rebuildNestRoutes(g, side);
        count(g, side);
        if (mode_ == GameMode::Full || (openingRoster && side == Side::Red))
            g.populationSnapshot =
                g.census.adults() + (side == Side::Black && nest_.playerActive());
    }
    if (caterpillars)
        spawnCaterpillar();
}

void ColonySimulation::strengthenRedOpening() {
    constexpr auto red = Side::Red;
    auto &group = colonies_[index(red)];
    if (!group.census.queenAlive)
        return;

    // Widen one row of the shaft to make a small connected storage alcove.
    constexpr int chamberRow = 5;
    GridPoint shaft{2, chamberRow};
    while (shaft.x < Nest::width && nest_.terrainTile(shaft.x, shaft.y, red) >= 0x20)
        ++shaft.x;
    constexpr std::array extraFloor{GridPoint{-1, 0}, GridPoint{-2, 0}};
    if (shaft.x < Nest::width) {
        const auto originalRandom = surface_.random();
        for (const auto offset : extraFloor)
            nest_.excavate(shaft.x + offset.x, shaft.y + offset.y, red);
        surface_.random() = originalRandom;
    }

    for (const auto &ant : group.ants)
        mark(ant.at, ant.inside, ant.nestSide, 0);
    group.ants.clear();

    constexpr std::size_t workers = 5, adults = workers + 1;
    constexpr int heading = static_cast<int>(GridDirection::West);
    const auto place = [&](GridPoint at, bool underground) {
        const auto caste = group.ants.size() < workers ? Nest::Caste::Worker : Nest::Caste::Soldier;
        newWorker(group, red, at, static_cast<int>(caste), heading, underground);
        mark(at, underground, red, static_cast<std::uint8_t>(color(red) + static_cast<int>(caste) + heading));
    };

    // Leave the mouth and its adjacent landing cells free for returning traffic.
    struct Site { GridPoint at; int distance; };
    std::vector<Site> sites;
    for (int y = 0; y < SurfaceWorld::height; ++y) {
        for (int x = SurfaceWorld::width / 2; x < SurfaceWorld::width; ++x) {
            const GridPoint at{x, y};
            const int distance = group.home.distance(at);
            if (distance >= 2 && surface_.bareFloor(x, y) && !surface_.life(x, y) &&
                !surface_.sowBugOccupies({x, y}))
                sites.push_back({at, distance});
        }
    }
    const auto outside = std::min(adults, sites.size());
    std::stable_sort(sites.begin(), sites.end(), [](const Site &a, const Site &b) {
        return a.distance < b.distance;
    });
    for (std::size_t i = 0; i < outside; ++i)
        place(sites[i].at, false);
    for (int y = 2; y < Nest::height && group.ants.size() < adults; ++y) {
        for (int x = 0; x < Nest::width && group.ants.size() < adults; ++x) {
            if (nest_.tile(x, y, red) < 0x20 && !occupant({x, y}, true, red))
                place({x, y}, true);
        }
    }
    if (group.ants.size() != adults)
        throw std::runtime_error("The red opening lacks room for its starting workforce");
}
void ColonySimulation::setAllocation(bool caste, Weights weights, bool automatic) {
    if (std::ranges::any_of(weights, [](int v) { return v < 0 || v > 100; }) ||
        std::accumulate(weights.begin(), weights.end(), 0) != 100)
        throw std::invalid_argument("Invalid colony allocation");
    (caste ? casteWeights_ : taskWeights_) = weights;
    if (!caste)
        automaticNursing_ = automatic;
}
void ColonySimulation::depositAlarm(GridPoint at) {
    constexpr int alarmDose = 100;
    constexpr SurfaceScentField::Concentration alarmCeiling = 400;
    alarmScent_.dose(at, alarmDose, alarmCeiling);
}

void ColonySimulation::playerFoodStep(bool fresh) {
    const auto ant = nest_.yellow();
    if (!ant.carryingFood || ant.underground)
        return;

    constexpr SurfaceScentField::Concentration retainedCharge = 20;
    const auto dose = fresh ? trailStartingCharge : playerFoodScent_;
    playerFoodScent_ = dose;
    if (!fresh && dose > retainedCharge) {
        const auto remaining = static_cast<SurfaceScentField::Concentration>(dose - trailStepLoss);
        playerFoodScent_ = std::max(retainedCharge, remaining);
    }
    colonies_[index(Side::Black)].scent[1].raise({ant.x, ant.y}, dose);
}
void ColonySimulation::rebuildSurfaceRoutes() {
    bool passabilityBuilt = false;
    for (const auto side : sides) {
        targets_.clear();
        for (int column = 0; column < Nest::width; ++column) {
            const auto mouth = surface_.entrance(side == Side::Red, column);
            if (mouth && !nest_.flooded(1) && surface_.isEntrance(mouth->x, mouth->y))
                targets_.push_back(*mouth);
        }
        if (!targets_.empty() && !passabilityBuilt) {
            for (int y = 0; y < 64; ++y)
                for (int x = 0; x < 128; ++x)
                    passable_[y * 128 + x] = surface_.antWalkable(x, y);
            passabilityBuilt = true;
        }
        colonies_[index(side)].home.rebuild(passable_, targets_);
    }
    revision_ = surface_.terrainRevision();
}
void ColonySimulation::rebuildNestRoutes(Colony &g, Side side) {
    targets_.clear();
    const auto passable = std::span{passable_}.first(Nest::width * Nest::height);
    if (!nest_.flooded(1)) {
        for (int x = 0; x < Nest::width; ++x)
            if (surface_.entrance(side == Side::Red, x) && nest_.tile(x, 0, side) == 0x18)
                targets_.push_back({x, 0});
    }
    if (targets_.empty()) {
        g.exits.rebuild(passable, targets_);
        g.digExits.rebuild(passable, targets_);
        return;
    }
    for (int y = 0; y < 64; ++y)
        for (int x = 0; x < 64; ++x) {
            const auto t = nest_.tile(x, y, side);
            const bool mouth = y == 0 && !nest_.flooded(1) &&
                               surface_.entrance(side == Side::Red, x) && t == 0x18;
            const auto life = nest_.adultAt(x, y, side);
            const bool stationary = life && (life >= 0xfe || (life & 0x78) == 0x60 ||
                                             (life & 0x78) == 0x68 || (life & 0x70) == 0);
            passable_[y * 64 + x] = !stationary && (mouth || (y > 0 && t < 0x20));
        }
    g.exits.rebuild(passable, targets_);
    for (int y = 1; y < 64; ++y)
        for (int x = 0; x < 64; ++x) {
            const auto t = nest_.tile(x, y, side);
            if (!nest_.life(x, y, side) && t >= 0x20 && t <= 0x2e)
                passable_[y * 64 + x] = 1;
        }
    g.digExits.rebuild(passable, targets_);
}
std::uint8_t ColonySimulation::occupant(GridPoint p, bool inside, Side c) const {
    return inside ? nest_.adultAt(p.x, p.y, c) : surface_.life(p.x, p.y);
}
void ColonySimulation::mark(GridPoint p, bool inside, Side c, std::uint8_t type) {
    if (inside)
        nest_.setAnt(p.x, p.y, c, type);
    else
        surface_.setAnt(p.x, p.y, type);
}
void ColonySimulation::move(Worker &ant, Side c, GridPoint to, bool inside, int direction,
                            std::optional<Side> destinationNest) {
    if (inside && nest_.flooded(to.y))
        return;
    mark(ant.at, ant.inside, ant.nestSide, 0);
    if (to != ant.at || inside != ant.inside) {
        ant.body.successfulStep();
        ant.digging.reset();
    }
    if (!inside || !ant.inside || ant.nestSide != destinationNest.value_or(c))
        ant.exitBypassDepth.reset();
    ant.nestSide = destinationNest.value_or(c);
    ant.at = to;
    ant.inside = inside;
    ant.direction = direction;
    mark(to, inside, ant.nestSide, static_cast<std::uint8_t>(color(c) + adultBodyType(ant) + direction));
    if (!inside && ant.scentStrength > 0) {
        colonies_[index(c)].scent[ant.carrying ? 1 : 0].raise(to, ant.scentStrength);
        ant.scentStrength -= std::min(ant.scentStrength, trailStepLoss);
    }
}
void ColonySimulation::assignWorkerJob(Side side, Worker &ant, bool foodDeposit) {
    if (!foodDeposit && ant.caste != static_cast<int>(Nest::Caste::Worker))
        return;
    const auto weights = side == Side::Black ? taskWeights_ : Weights{60, 20, 20};
    const int roll = surface_.random().draw(100);
    const int task = roll < weights[0] ? 0 : roll < weights[0] + weights[1] ? 1 : 2;
    ant.nestTask = task;
    ant.dutyTurns = task ? 16 : 0;
}

bool ColonySimulation::expireWorkerJob(Side side, Worker &ant) {
    if (ant.dutyTurns <= 0 || --ant.dutyTurns != 0 ||
        ant.caste != static_cast<int>(Nest::Caste::Worker))
        return false;
    assignWorkerJob(side, ant);
    return true;
}

void ColonySimulation::work(Colony &g, Side side, Worker &ant, NurseryOpening &nursery) {
    ant.justDroppedFlightCargo = false;
    if (ant.migrating && unloadForFlight(g, side, ant))
        return;
    auto &rng = surface_.random();
    bool ate = false;
    const auto eat = [&](GridPoint at) {
        if (!ate)
            ate = feed(g, side, ant, at);
        return ate;
    };
    if (ant.inside && ant.nestSide == side && ant.body.wantsFood()) {
        if (ant.body.carriedFood() && !ant.body.hasWholeRation())
            (void)ant.body.eatCarried();
        if (ant.body.wantsFood() && nest_.foodUnits(side) && !eat(ant.at)) {
            for (const auto direction : clockwiseDirections) {
                const auto next = gridNeighbor(ant.at, direction);
                if (inGrid(next, true) && !occupant(next, true, side) && eat(next))
                    break;
            }
        }
    }
    if (ant.digging && continueWorkerDig(g, side, ant))
        return;
    if (ant.inside && ant.carrying) {
        std::array<GridDirection, 8> free{};
        std::size_t count = 0;
        std::optional<GridDirection> backstep;
        const int reverse = (ant.direction + 4) % 8;
        for (int i = 0; i < 8; ++i) {
            const int d = (ant.direction + i) % 8;
            const auto direction = clockwiseDirections[d];
            const auto p = gridNeighbor(ant.at, direction);
            if (!inGrid(p, true) || occupant(p, true, side) || nest_.tile(p.x, p.y, side) >= 0x20)
                continue;
            if (d == reverse)
                backstep = direction;
            else
                free[count++] = direction;
        }
        const auto inward = nestInwardStep(g.exits, ant.at, std::span{free}.first(count));
        if (inward && (ant.at.y <= 2 || rng.draw(16) != 0)) {
            move(ant, side, gridNeighbor(ant.at, *inward), true, static_cast<int>(*inward));
            return;
        }
        if (ant.at.y == 1) {
            // Prefer ordinary lower steps before allowing a carrier to reverse into the shaft.
            if (backstep)
                free[count] = *backstep;
            for (auto d : std::span{free}.first(count + backstep.has_value())) {
                auto p = gridNeighbor(ant.at, d);
                if (p.y > ant.at.y) {
                    move(ant, side, p, true, static_cast<int>(d));
                    return;
                }
            }
            yieldEntrance(g, side, ant);
            return;
        }
        if (nest_.storeFood(ant.at.x, ant.at.y, side)) {
            ant.carrying = false;
            if (ant.raid == RaidPhase::Delivering) {
                ++encounters_.raidDeposits;
                encounters_.lastRaidDeposit = {ant.at, ant.id};
                ant.raid = RaidPhase::Idle;
            }
            ++g.census.delivered;
            g.census.depositDepthSum += ant.at.y;
            g.census.deepestDeposit =
                std::max(g.census.deepestDeposit, static_cast<unsigned>(ant.at.y));
            if (rng.draw(100) * queenUnit > g.census.queenReserve)
                (void)eat(ant.at);
            if (!isBreeder(ant.caste))
                assignWorkerJob(side, ant, /*foodDeposit=*/true);
            if (ant.dutyTurns) nursery.vacant = false;
            move(ant, side, ant.at, true, ant.direction);
            return;
        }
        // A full pile can leave the reverse step as the only way to carry food out of a pocket.
        const auto step = count ? std::optional{free[rng.draw(static_cast<int>(count))]} : backstep;
        if (step)
            move(ant, side, gridNeighbor(ant.at, *step), true, static_cast<int>(*step));
        return;
    }
    if (ant.migrating && !ant.inside)
        return;
    if (ant.inside && ant.nestSide == side) {
        const bool assigned = (ant.nestTask == 2 && ant.dutyTurns) ||
                              (isBreeder(ant.caste) && hasBroodCargo(g, ant.id));
        const bool available = nursery.vacant && !ant.dutyTurns && !ant.carryingDirt &&
            !ant.migrating && ant.raid == RaidPhase::Idle &&
            (isBreeder(ant.caste) || (ant.caste == 0x10 && nursery.spareForager));
        if ((assigned || available) && nurseBrood(g, side, ant)) {
            if (!assigned) {
                nursery.vacant = false;
                ant.nestTask = 2;
                ant.dutyTurns = 16;
            }
            if (g.census.queenReserve < queenMaximum && !(cycle_ & 7))
                (void)eat(ant.at);
            return;
        }
    }
    const bool forager = ant.migrating || ant.caste == 0x10 || ant.caste == 0x30;
    if (ant.inside && (ant.carryingDirt || (ant.dutyTurns && ant.nestTask == 1))) {
        growNest(g, side, ant);
        return;
    }
    if (ant.inside && (ant.dutyTurns > 0 || !forager)) {
        const auto openFloor = [&](GridPoint cell) {
            return inGrid(cell, true) && occupant(cell, true, side) == 0 &&
                   nest_.tile(cell.x, cell.y, side) < 0x20;
        };
        const auto hasFreeOutward = [&](GridPoint at, int depth, GridPoint blocked) {
            return std::ranges::any_of(clockwiseDirections, [&](GridDirection heading) {
                const auto next = gridNeighbor(at, heading);
                const int nextDepth = g.exits.distance(next);
                return next != blocked && nextDepth >= 0 && nextDepth < depth && openFloor(next);
            });
        };
        const auto hasWaitingForager = [&](GridPoint choke) {
            const int depth = g.exits.distance(choke);
            if (depth <= 0)
                return false;
            return std::ranges::any_of(clockwiseDirections, [&](GridDirection heading) {
                const auto at = gridNeighbor(choke, heading);
                const int nextDepth = g.exits.distance(at);
                if (!inGrid(at, true) || nextDepth != depth + 1)
                    return false;
                const int marker = occupant(at, true, side);
                const int type = marker & 0xf8;
                return (type == color(side) + 0x10 || type == color(side) + 0x30) &&
                       !hasFreeOutward(at, nextDepth, choke);
            });
        };
        const auto hasWaitingCarrier = [&](GridPoint choke) {
            if (choke.y != 2)
                return false;
            for (const auto heading :
                 {GridDirection::North, GridDirection::NorthEast, GridDirection::NorthWest}) {
                const auto landing = gridNeighbor(choke, heading);
                if (!inGrid(landing, true) || !surface_.entrance(side == Side::Red, landing.x))
                    continue;
                const int type = occupant(landing, true, side) & 0xf8;
                if (type != color(side) + 0x18 && type != color(side) + 0x38)
                    continue;
                const bool canPass = std::ranges::any_of(clockwiseDirections, [&](GridDirection d) {
                    const auto next = gridNeighbor(landing, d);
                    return next.y > landing.y && openFloor(next);
                });
                if (!canPass)
                    return true;
            }
            return false;
        };
        if (ant.at.y == 1 && surface_.entrance(side == Side::Red, ant.at.x)) {
            // The entrance has one landing. A resident must yield even when the tunnel is crowded.
            for (int d : {2, 6, 3, 5, 4}) {
                const auto next = gridNeighbor(ant.at, clockwiseDirections[d]);
                if (!inGrid(next, true) || occupant(next, true, side))
                    continue;
                if (next.y <= 1 && nest_.tile(next.x, next.y, side) >= 0x20)
                    continue;
                if (nest_.tile(next.x, next.y, side) >= 0x20) {
                    if (digWorkerStep(g, side, ant, clockwiseDirections[d], DigTask::Yield))
                        return;
                } else {
                    move(ant, side, next, true, d);
                    return;
                }
            }
            if (!ant.dutyTurns && !forager) {
                // A resident that yielded into the landing can wait outside the shaft.
                if (const auto exit = exitTile(side, ant.at.x)) {
                    move(ant, side, exit->first, false, static_cast<int>(exit->second));
                    return;
                }
            }
        }
        const int depth = g.exits.distance(ant.at);
        if (ant.at.y >= 2 &&
            ((hasWaitingForager(ant.at) && hasFreeOutward(ant.at, depth, ant.at)) ||
             hasWaitingCarrier(ant.at))) {
            // Keep the mouth approach clear for traffic headed either way.
            constexpr std::array sideSteps{2, 6, 3, 5, 4, 1, 7, 0};
            for (const int d : sideSteps) {
                const auto next = gridNeighbor(ant.at, clockwiseDirections[d]);
                const int nextDepth = g.exits.distance(next);
                if (next.y >= 2 && openFloor(next) && (nextDepth < 0 || nextDepth >= depth) &&
                    !hasWaitingForager(next) && !hasWaitingCarrier(next)) {
                    move(ant, side, next, true, d);
                    return;
                }
            }
            // Only an actual queue with a free exit ahead can request a side cell.
            for (const int d : {2, 6, 3, 5}) {
                const auto next = gridNeighbor(ant.at, clockwiseDirections[d]);
                if (next.y >= 2 && inGrid(next, true) && !occupant(next, true, side) &&
                    digWorkerStep(g, side, ant, clockwiseDirections[d], DigTask::Yield))
                    return;
            }
        }
        if (expireWorkerJob(side, ant))
            return;
        const auto d = clockwiseDirections[rng.draw(8)];
        const auto next = gridNeighbor(ant.at, d);
        if (ant.nestTask == 2 && g.census.queenReserve < queenMaximum && !(cycle_ & 7))
            (void)eat(ant.at);
        if (!inGrid(next, true) || occupant(next, true, side) ||
            (next.y == 1 && surface_.entrance(side == Side::Red, next.x)) ||
            hasWaitingForager(next))
            return;
        const int tile = nest_.tile(next.x, next.y, side);
        if (ant.nestTask == 1 && tile >= 0x20 && tile <= 0x2e)
            digWorkerStep(g, side, ant, d, DigTask::Escape);
        else if (tile < 0x20)
            move(ant, side, next, true, static_cast<int>(d));
        return;
    }
    const bool indoorJob = ant.caste == static_cast<int>(Nest::Caste::Worker) && ant.dutyTurns > 0;
    const bool spentTrail = !ant.inside && ant.caste == static_cast<int>(Nest::Caste::Worker) &&
                            !ant.scentStrength && g.home.distance(ant.at) >= 0;
    const bool homeward = ant.carrying || !forager || indoorJob || spentTrail;
    if (!ant.inside && homeward && g.home.distance(ant.at) == 0) {
        if (const auto column = surface_.entranceColumnAt(side == Side::Red, ant.at)) {
            const GridPoint landing{*column, 1};
            if (!nest_.flooded(landing.y) && !occupant(landing, true, side))
                move(ant, side, landing, true, 4);
            return;
        }
    }
    if (!ant.inside) {
        if (side == Side::Black && ant.caste == 0x30 && !ant.carrying && !ant.carryingDirt &&
            !ant.dutyTurns && patrolForRaid(g, ant))
            return;
        surfaceForage(g, side, ant, indoorJob || spentTrail ? std::optional{side} : std::nullopt);
        return;
    }
    const bool excavating = g.exits.distance(ant.at) < 0;
    const auto &field = excavating ? g.digExits : g.exits;
    const int distance = field.distance(ant.at);
    std::array<GridDirection, 8> candidates{};
    std::size_t n = 0;
    constexpr std::array offsets{0, -1, 1, -2, 2, -3, 3, 4};
    for (int offset : offsets) {
        const auto d = clockwiseDirections[(ant.direction + offset + 8) % 8];
        const auto next = gridNeighbor(ant.at, d);
        if (ant.inside && next.y == 0 && next.x >= 0 && next.x < 64 && field.distance(next) == 0) {
            if (const auto exit = exitTile(side, next.x)) {
                ant.scentStrength = trailStartingCharge;
                move(ant, side, exit->first, false, static_cast<int>(exit->second));
                return;
            }
        }
        if (!inGrid(next, ant.inside) || occupant(next, ant.inside, side))
            continue;
        if (field.distance(next) >= 0)
            candidates[n++] = d;
    }
    std::optional<GridDirection> step;
    if (n) {
        const auto preferred = std::span{candidates}.first(n);
        step = excavating ? field.step(ant.at, preferred) : workerExitStep(g, side, ant, preferred);
    }
    if (!step && !excavating && passIdleBreeder(g, side, ant))
        return;
    if (!n)
        return;
    // Move aside when another ant occupies the preferred route.
    if (!step && (distance < 0 || rng.draw(4) == 0))
        step = candidates[rng.draw(static_cast<int>(n))];
    if (step) {
        const auto next = gridNeighbor(ant.at, *step);
        if (ant.inside && nest_.tile(next.x, next.y, side) >= 0x20) {
            if (excavating)
                digWorkerStep(g, side, ant, *step, DigTask::Escape);
            return;
        }
        move(ant, side, next, ant.inside, static_cast<int>(*step));
    }
}

bool ColonySimulation::feed(Colony &g, Side side, Worker &ant, GridPoint at) {
    if (!nest_.takeFood(at.x, at.y, side))
        return false;
    ant.body.eatMeal();
    ++g.census.eaten;
    g.eatCount += 5;
    if (g.eatCount > ((g.populationSnapshot + g.census.soldiers) >> 4)) {
        g.eatCount = 0;
        setQueenReserve(g, g.census.queenReserve + queenUnit);
    }
    return true;
}
void ColonySimulation::reproduce(Colony &g, Side side) {
    matureBrood(g, side);
    if (queenCombatLocked(side))
        return;
    const auto beforeFoodSearch = g.head;
    if (renewQueen(g, side))
        layBrood(g, side, g.head != beforeFoodSearch);
    else
        g.queenEggReady = false;
}

std::size_t ColonySimulation::corpseCell(CombatPosition at) noexcept {
    if (at.plane == CombatPlane::Surface)
        return static_cast<std::size_t>(at.x * SurfaceWorld::height + at.y);
    const auto offset = surfaceCorpseCells + (at.plane == CombatPlane::RedNest ? nestCorpseCells : 0);
    return offset + static_cast<std::size_t>(at.x * Nest::height + at.y);
}

std::optional<ColonySimulation::CorpseAppearance>
ColonySimulation::corpseAppearanceAt(CombatPosition at) const noexcept {
    const bool surface = at.plane == CombatPlane::Surface;
    if (at.x < 0 || at.x >= (surface ? SurfaceWorld::width : Nest::width) ||
        at.y < 0 || at.y >= (surface ? SurfaceWorld::height : Nest::height))
        return std::nullopt;
    const auto &corpse = corpses_[corpseCell(at)];
    return corpse.remainingTurns ? std::optional{corpse.appearance} : std::nullopt;
}

std::optional<AntCorpse> ColonySimulation::corpseAt(CombatPosition at) const noexcept {
    const auto corpse = corpseAppearanceAt(at);
    return corpse ? std::optional{corpse->color} : std::nullopt;
}

void ColonySimulation::leaveCorpse(CombatPosition at, AntCorpse corpse) {
    leaveCorpse(at, {corpse, static_cast<std::uint8_t>(corpsePoseAt({at.x, at.y}))});
}

void ColonySimulation::leaveCorpse(CombatPosition at, CorpseAppearance appearance) {
    const auto cell = corpseCell(at);
    auto &corpse = corpses_[cell];
    if (!corpse.remainingTurns)
        activeCorpses_.push_back(cell);
    corpse = {appearance, corpseLifetimeTurns};
}

void ColonySimulation::decayCorpses() {
    std::erase_if(activeCorpses_, [&](std::size_t cell) {
        auto &corpse = corpses_[cell];
        return --corpse.remainingTurns == 0;
    });
}

std::optional<GridPoint> ColonySimulation::hatchSite(GridPoint layingSite, Side side) const {
    if ((occupant(layingSite, true, side) & 0x70) == 0)
        return layingSite;
    for (const auto direction : clockwiseDirections) {
        const auto cell = gridNeighbor(layingSite, direction);
        if (inGrid(cell, true) && !occupant(cell, true, side) &&
            nest_.tile(cell.x, cell.y, side) < 0x20)
            return cell;
    }
    return std::nullopt;
}

void ColonySimulation::matureBrood(Colony &g, Side side) {
    constexpr unsigned smallColonyPeriod = 32, matureColonyPeriod = 128;
    constexpr int finalEggStage = 7;
    const bool black = side == Side::Black;
    const int smallPopulation = black ? 2 : 1;
    const auto period = g.populationSnapshot <= smallPopulation ? smallColonyPeriod : matureColonyPeriod;
    if (cycle_ % period != 0 || g.brood.empty())
        return;

    // Black uses one pre-hatch allocation for the batch. Red's gates see each successful hatch.
    count(g, side);
    auto &s = g.census;
    auto &rng = surface_.random();
    const int blackCaste = black ? blackHatchCaste(s, nest_.playerActive(), casteWeights_) : 0;
    const bool manualAdmission = black && !automaticNursing_;
    const int nursingCredit = taskWeights_[2] * 65'535 / (100 * 128);
    const auto &redOptions = localTables().rules.redCastes;
    auto retained = g.brood.begin();
    for (auto egg = g.brood.begin(); egg != g.brood.end(); ++egg) {
        if (!egg->carrier && ++egg->stage > finalEggStage) {
            if (manualAdmission && rng.draw(255) > nursingCredit) {
                ++s.broodLost;
                continue;
            }
            if (const auto cell = hatchSite(egg->at, side)) {
                const int caste = black ? blackCaste : redHatchCaste(
                    mode_, 8 * redOptions[redStrategy_][rng.draw(8)], s,
                    g.census.queenAlive && g.census.queenReserve >= redBreederHealth * queenUnit);
                newWorker(g, side, *cell, caste, 2, true);
                assignWorkerJob(side, g.ants.back());
                tallyAdult(s, caste);
                mark(*cell, true, side, static_cast<std::uint8_t>(color(side) + caste + 2));
                ++s.hatched;
                continue;
            }
            egg->stage = finalEggStage;
        }
        if (retained != egg)
            *retained = std::move(*egg);
        ++retained;
    }
    g.brood.erase(retained, g.brood.end());
}

bool ColonySimulation::renewQueen(Colony &g, Side side) {
    auto &s = g.census;
    if (!s.queenAlive)
        return false;
    const bool renewalTurn = surface_.random().draw(64) == 0;
    if (seekQueenFood(g, side) || !renewalTurn || g.census.queenReserve)
        return true;
    mark(g.head, true, side, 0);
    mark(g.tail, true, side, 0);
    s.queenAlive = false;
    const auto plane = side == Side::Black ? CombatPlane::BlackNest : CombatPlane::RedNest;
    leaveCorpse({g.head.x, g.head.y, plane}, side == Side::Black ? AntCorpse::Black : AntCorpse::Red);
    releaseFight(2 + index(side));
    return false;
}

bool ColonySimulation::hasGroundBrood(Side side, GridPoint at) const {
    if (groundBroodAt(side, at))
        return true;
    const auto plane = side == Side::Black ? CombatPlane::BlackNest : CombatPlane::RedNest;
    return std::ranges::any_of(displacedBrood_, [&](const DisplacedEgg &egg) {
        return egg.plane == plane && egg.at == at;
    });
}

bool ColonySimulation::canLayAt(Side side, GridPoint at, const Colony *movingQueen) const {
    const bool vacated = movingQueen && (at == movingQueen->head || at == movingQueen->tail);
    return inGrid(at, true) && !nest_.flooded(at.y) && nest_.tile(at.x, at.y, side) <= 0x13 &&
           (vacated || !occupant(at, true, side)) && !hasGroundBrood(side, at);
}

void ColonySimulation::layBrood(Colony &g, Side side, bool queenMoved) {
    constexpr unsigned layingPeriod = 16;
    constexpr int eggCost = queenPelletReserve / 8;
    if (!g.census.queenReserve || (g.eatCount <= 0 && g.census.queenReserve < eggCost))
        return;
    const bool playerHasEgg = nest_.carriedEgg_ && nest_.carriedEgg_->side == side;
    const bool atCapacity = g.ants.size() + g.brood.size() + playerHasEgg + 2 >= nestCapacity;
    if (!g.queenEggReady) {
        if (cycle_ % layingPeriod != 0)
            return;
        const int layingRoll = surface_.random().draw(128);
        if (layingRoll * queenUnit > g.census.queenReserve || !g.census.queenReserve || atCapacity)
            return;
        g.queenEggReady = true;
    }
    if (queenMoved || atCapacity)
        return;
    const auto at = gridNeighbor(g.tail, clockwiseDirections[(g.queenDirection + 4) % 8]);
    if (!canLayAt(side, at)) {
        if (g.census.queenReserve > Nourishment::movementCostPerStep)
            moveQueenForLaying(g, side);
        return;
    }
    g.brood.push_back({at, 1});
    g.queenEggReady = false;
    ++g.census.laid;
    if (--g.eatCount < 0) {
        g.eatCount = g.populationSnapshot >> 5;
        setQueenReserve(g, g.census.queenReserve - eggCost);
    }
}
void ColonySimulation::count(Colony &g, Side side) {
    auto &s = g.census;
    s.workers = 0;
    s.soldiers = 0;
    s.breeders = 0;
    s.maleBreeders = 0;
    s.newQueens = 0;
    for (const auto &ant : g.ants)
        tallyAdult(s, ant.caste);
    // The roster owns brood. Rebuild its visual layer independently of mobile
    // markers so a hatch, death, pickup or stacked egg cannot erase a passing ant.
    auto &brood = nest_.layer(side).brood;
    for (auto &column : brood)
        column.fill(0);
    // Lower saved slots take precedence when several ground eggs share a tile.
    for (const auto &egg : g.brood) {
        if (egg.carrier)
            continue;
        auto &visible = brood[egg.at.x][egg.at.y];
        if (!visible)
            visible = static_cast<std::uint8_t>(color(side) + egg.stage);
    }
    s.eggs = static_cast<int>(g.brood.size());
    const auto plane = side == Side::Black ? CombatPlane::BlackNest : CombatPlane::RedNest;
    for (const auto &away : displacedBrood_) {
        if (away.egg.side == side)
            ++s.eggs;
        if (away.plane == plane)
            brood[away.at.x][away.at.y] = away.egg.marker();
    }
    s.carriedBrood = static_cast<int>(
        std::ranges::count_if(g.brood, [](const Egg &egg) { return egg.carrier.has_value(); }));
    if (nest_.carriedEgg_ && nest_.carriedEgg_->side == side) {
        ++s.eggs;
        ++s.carriedBrood;
    }
    s.food = nest_.foodUnits(side);
}
void ColonySimulation::step() {
    ++turns_;
    decayCorpses();
    if (++cycle_ > 0x1000)
        cycle_ = 0;
    for (auto &g : colonies_)
        setQueenReserve(g, g.census.queenReserve - Nourishment::basalCostPerTurn);
    if (!(cycle_ & 63)) {
        if (mode_ != GameMode::Experimental && surface_.foodUnits() < nextFeed_) {
            surface_.replenishFood(sine_);
            nextFeed_ = surface_.random().draw(50) + 1;
        }
    }
    if ((cycle_ & 127) == 32 || (cycle_ & 127) == 96)
        alarmScent_.diffuseAlarm();
    if (revision_ != surface_.terrainRevision() || !(turns_ & 15))
        rebuildSurfaceRoutes();
    advanceEncounters();
    PatchTurn turn{turns_};
    wildlife_.advance(OrganismPhase::Predation, turn);
    if (playerDefeated() && nest_.controlledCaste() == Nest::Caste::NewQueen) {
        nest_.stop();
        nest_.clearPlayerMarker();
        nest_.nourishment() = Nourishment{0};
    }
    wildlife_.advance(OrganismPhase::Ambient, turn);
    if (defeatedPlayer_ && nest_.playerActive() && colonies_[index(Side::Black)].census.queenAlive) {
        const auto replacement = findPlayerBody();
        if (replacement != PlayerBody::None) {
            rebornFromBrood_ = replacement == PlayerBody::Brood;
            ++encounters_.rebirths;
        }
    }
    for (auto side : sides) {
        auto &g = colonies_[index(side)];
        if (turns_ == 1 || !(cycle_ & 63))
            g.populationSnapshot =
                g.census.adults() + (side == Side::Black && nest_.playerActive() ? 1 : 0);
        const unsigned phase = side == Side::Black ? 32 : 96;
        if ((cycle_ & 127) == phase) {
            g.scent[0].fadeHome();
            g.scent[1].fadeFood();
            for (int column = 0; column < Nest::width; ++column) {
                if (const auto mouth = surface_.entrance(side == Side::Red, column))
                    g.scent[0].replace(*mouth, SurfaceScentField::maximum);
            }
        }
        if (!(turns_ & 7) || turns_ == 1)
            rebuildNestRoutes(g, side);
        const auto courier = advanceQueenCare(g, side);
        auto nursery = nurseryVacancy(g, side, courier);
        for (auto &ant : g.ants) {
            ant.body.advanceTurn();
            if (courier == ant.id)
                continue;
            const auto *state = battles_.state(ant.id);
            if (state &&
                (state->phase == CombatPhase::Fighting || state->phase == CombatPhase::Recovering))
                continue;
            if (ant.raid == RaidPhase::Advancing || ant.raid == RaidPhase::Returning)
                advanceRaider(ant, side);
            else
                work(g, side, ant, nursery);
        }
        shareWithHungryNestmates(g, side);
        removeStarvedWorkers(g, side);
        reproduce(g, side);
        count(g, side);
    }
    if (!(turns_ & 15)) {
        const auto &b = colonies_[0].census;
        const auto &r = colonies_[1].census;
        history_[samples_ % history_.size()] = {b.adults(),
                                                r.adults(),
                                                b.food,
                                                r.food,
                                                b.queenReserve,
                                                r.queenReserve,
                                                surface_.foodUnits(),
                                                static_cast<int>(b.eaten + r.eaten),
                                                int(!b.queenAlive) + int(!r.queenAlive),
                                                static_cast<int>(b.casualties + r.casualties)};
        ++samples_;
    }
}
} // namespace antcolonysim

#include "ColonySimulation.h"
#include <algorithm>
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

unsigned ColonySimulation::flyRedBreeders(unsigned recruitmentTurns, unsigned &swarm) {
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
    for (const auto &slot : pair)
        mark(slot.atSurface->at, false, slot.atSurface->nestSide, 0);
    std::erase_if(group.ants, [&](const Worker &ant) { return ant.id == maleId || ant.id == queenId; });
    swarm += 2;
    count(group, Side::Red);
    return 1;
}

unsigned ColonySimulation::flyBreeders(Side side, unsigned recruitmentTurns, unsigned &swarm) {
    if (side == Side::Red)
        return flyRedBreeders(recruitmentTurns, swarm);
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
                    founders += rng.draw(16) == 0;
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

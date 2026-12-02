#include "ColonySimulation.h"
#include <algorithm>
#include <utility>

namespace antcolonysim {
namespace {
using Side = Nest::Colony;
constexpr std::array sides{Side::Black, Side::Red};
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
    g.census.health = g.census.queenAlive ? 100 : 0;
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
            loseCarriedBrood(g, ant.id);
            loseRaidCargo(ant);
            return true;
        });
        if (grown) {
            g.census.casualties += static_cast<unsigned>(grown);
            mark(at, inside, physical, 0);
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
        g.census.health = 0;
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
    return grid.dose(at, erase ? -64 : 96);
}

unsigned ColonySimulation::flyBreeders(Side side, unsigned recruitmentTurns, unsigned &swarm) {
    auto &group = colonies_[index(side)];
    auto &rng = side == Side::Red ? redFlightRandom_ : surface_.random();
    constexpr unsigned capacity = 50;
    unsigned founders = 0;
    auto retained = group.ants.begin();
    // Recruitment changes a surviving ant's duty. Compact the original roster
    // in encounter order so the next breeder sees the updated swarm capacity.
    for (auto current = group.ants.begin(); current != group.ants.end(); ++current) {
        Worker &ant = *current;
        const auto caste = static_cast<Nest::Caste>(ant.caste);
        if (caste == Nest::Caste::Male || caste == Nest::Caste::NewQueen) {
            if (recruitmentTurns && !ant.migrating &&
                (recruitmentTurns == 1 || rng.draw(static_cast<int>(recruitmentTurns)) == 0)) {
                ant.migrating = true;
                ant.dutyTurns = 0;
            }
            if (ant.migrating && !ant.inside && swarm < capacity && rng.draw(32) == 0) {
                const auto *battle = battles_.state(ant.id);
                if (!battle || battle->phase != CombatPhase::Fighting) {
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

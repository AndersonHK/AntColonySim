#include "ColonySimulation.h"
#include "LocalTables.h"
#include "NestDepth.h"
#include "RaidPolicy.h"
#include <algorithm>
#include <limits>
#include <span>
#include <tuple>

namespace antcolonysim {
namespace {
using Side = Nest::Colony;
constexpr std::array sides{Side::Black, Side::Red};
Side opposite(Side side) {
    return side == Side::Black ? Side::Red : Side::Black;
}
CombatSide team(Side side) {
    return side == Side::Black ? CombatSide::Black : CombatSide::Red;
}
CombatPlane plane(bool inside, Side side) {
    return !inside               ? CombatPlane::Surface
           : side == Side::Black ? CombatPlane::BlackNest
                                 : CombatPlane::RedNest;
}
int separation(GridPoint a, GridPoint b) {
    return std::max(std::abs(a.x - b.x), std::abs(a.y - b.y));
}
bool valid(GridPoint p, bool inside) {
    return p.x >= 0 && p.x < (inside ? 64 : 128) && p.y >= (inside ? 1 : 0) && p.y < 64;
}
} // namespace

AntCombatRules ColonySimulation::fightRules() {
    AntCombatRules r;
    r.minimumFightTurns = 1;
    r.maximumFightTurns = std::numeric_limits<unsigned>::max();
    r.recoveryTurns = 1;
    r.firstWins = [](const Combatant &a, const Combatant &b, GameRandom &random) {
        const auto& odds = localTables().rules.combatOdds;
        return random.draw(10) < odds[a.powerClass * 4 + b.powerClass];
    };
    r.shouldFinish = [](unsigned, GameRandom &random) { return random.draw(16) == 0; };
    return r;
}
void ColonySimulation::newWorker(Colony &g, Side c, GridPoint p, int caste, int direction,
                                 bool inside) {
    auto &worker = g.ants.emplace_back();
    worker.at = p;
    worker.caste = caste;
    worker.direction = direction;
    worker.inside = inside;
    worker.nestSide = c;
    worker.id = nextId_++;
}
ColonySimulation::Worker *ColonySimulation::findWorker(CombatantId id, Side &side) {
    for (auto c : sides) {
        for (auto &w : colonies_[index(c)].ants)
            if (w.id == id) {
                side = c;
                return &w;
            }
    }
    return nullptr;
}
bool ColonySimulation::fightingPlayer() const {
    const auto *p = battles_.state(playerId_);
    return defeatedPlayer_ || (p && p->phase == CombatPhase::Fighting);
}
bool ColonySimulation::fightingAt(int x, int y, bool inside, Side side) const {
    return std::ranges::find(fightCells_, CombatPosition{x, y, plane(inside, side)}) !=
           fightCells_.end();
}
std::optional<GridPoint> ColonySimulation::nearestAnt(bool enemy) const {
    const auto a = nest_.yellow();
    std::optional<GridPoint> best;
    int distance = std::numeric_limits<int>::max();
    for (const auto &w : colonies_[enemy ? 1 : 0].ants) {
        if (w.inside != a.underground || (w.inside && w.nestSide != a.colony))
            continue;
        const int d = (a.x - w.at.x) * (a.x - w.at.x) + (a.y - w.at.y) * (a.y - w.at.y);
        if (d < distance) {
            distance = d;
            best = w.at;
        }
    }
    return best;
}
bool ColonySimulation::chooseAnt(int x, int y, bool inside, Side viewed, bool offer) {
    for (auto c : sides)
        for (const auto &w : colonies_[index(c)].ants) {
            if (w.inside == inside && (!inside || w.nestSide == viewed) &&
                w.at == GridPoint{x, y}) {
                interaction_ = Interaction{w.id, offer, {}};
                nest_.stop();
                return true;
            }
        }
    return false;
}
bool ColonySimulation::exchange(Worker &w, bool offer) {
    auto &body = nest_.nourishment();
    const auto a = nest_.yellow();
    const FoodParticipant me{
        1, 0, static_cast<unsigned>(plane(a.underground, a.colony)), {a.x, a.y}, true};
    const FoodParticipant other{static_cast<std::uint32_t>(w.id), 0,
                                static_cast<unsigned>(plane(w.inside, w.nestSide)), w.at, true};
    if (me.plane != other.plane || separation(me.position, w.at) != 1)
        return false;
    auto playerBody = body, otherBody = w.body;
    const bool openedSolid = !offer && w.carrying && otherBody.carriedUnits() == 0;
    if (openedSolid)
        otherBody.takeRation();
    auto units = [](const Nourishment &food) { return food.health() + food.carriedUnits(); };
    const auto donorBefore = units(offer ? playerBody : otherBody),
               receiverBefore = units(offer ? otherBody : playerBody);
    FoodExchangeResult result{};
    if (offer) {
        if (playerBody.carriedUnits())
            result = otherBody.receiveCarried(other, me, playerBody);
        else
            result = playerBody.donate(me, other, otherBody);
    } else {
        if (otherBody.carriedUnits())
            result = playerBody.receiveCarried(me, other, otherBody);
        else
            result = otherBody.donate(other, me, playerBody);
    }
    if (!result.transferred)
        return false;
    encounters_.donorBefore = donorBefore;
    encounters_.receiverBefore = receiverBefore;
    encounters_.donorAfter = units(offer ? playerBody : otherBody);
    encounters_.receiverAfter = units(offer ? otherBody : playerBody);
    body = playerBody;
    w.body = otherBody;
    if (openedSolid) {
        w.carrying = false;
        move(w, Side::Black, w.at, w.inside, w.direction);
    }
    ++colonies_[0].census.shared;
    ++encounters_.shared;
    encounters_.gave = offer;
    encounters_.amount = result.transferred;
    return true;
}
void ColonySimulation::approachActors() {
    const auto p = nest_.yellow();
    if (!nest_.playerActive() || fightingPlayer())
        return;
    if (!interaction_) {
        if (!nest_.wantsFood())
            return;
        for (auto &w : colonies_[0].ants)
            if (w.carrying && exchange(w, false))
                return;
        return;
    }
    Side side{};
    auto *target = findWorker(interaction_->id, side);
    if (!target) {
        interaction_.reset();
        nest_.stop();
        return;
    }
    const auto pPlane = plane(p.underground, p.colony);
    const auto tPlane = plane(target->inside, target->nestSide);
    if (pPlane == tPlane && separation({p.x, p.y}, target->at) <= 1) {
        nest_.stop();
        if (side == Side::Black) {
            bool done = exchange(*target, interaction_->offer);
            if (!done && !interaction_->offer)
                done = exchange(*target, true);
            if (!done)
                ++encounters_.refused;
            interaction_.reset();
        }
        return;
    }
    CombatPosition destination{target->at.x, target->at.y, tPlane};
    if (interaction_->lastDestination == destination && nest_.hasOrder())
        return;
    interaction_->lastDestination = destination;
    std::array<GridDirection, 8> order = clockwiseDirections;
    std::ranges::stable_sort(order, [&](auto a, auto b) {
        return separation(gridNeighbor(target->at, a), {p.x, p.y}) <
               separation(gridNeighbor(target->at, b), {p.x, p.y});
    });
    for (auto d : order) {
        auto to = gridNeighbor(target->at, d);
        if (!valid(to, target->inside) || occupant(to, target->inside, target->nestSide))
            continue;
        const auto t =
            target->inside ? nest_.tile(to.x, to.y, target->nestSide) : surface_.tile(to.x, to.y);
        if (target->inside ? t >= 0x20
                           : (surface_.house() ? !surface_.antWalkable(to.x, to.y) : t >= 0x50))
            continue;
        if (nest_.commandInView(to.x, to.y, false, target->inside, target->nestSide))
            return;
    }
}
void ColonySimulation::selectRedStrategy() {
    auto &red = colonies_[1];
    const auto &black = colonies_[0];
    auto &random = battleRandom_;
    const RaidObservation observation{
        red.populationSnapshot, black.populationSnapshot, red.census.health,
        nest_.excavatedCells(Side::Red), black.census.queenAlive, red.census.queenAlive, attackTurns_,
    };
    const auto decision = assessRaid(observation, raidPolicy_, [&](int range) { return random.draw(range); });
    redStrategy_ = decision.window == RaidWindow::None
        ? static_cast<int>(decision.priority) + 1 : 0;
    attackTurns_ = decision.turns;
    if (decision.window == RaidWindow::Opened)
        ++raidWindow_;
    if (redStrategy_ != 0 || !red.census.queenAlive || !attackTurns_)
        return;
    for (auto &unit : red.ants) {
        if (unit.raid != RaidPhase::Idle || unit.raidWindow == raidWindow_ || unit.carrying ||
            unit.carryingDirt || unit.dutyTurns)
            continue;
        if (unit.caste == 0x30 || (unit.caste == 0x10 && random.draw(8) >= 2)) {
            unit.raid = RaidPhase::Advancing;
            unit.raidWindow = raidWindow_;
            unit.scentStrength = 0;
            ++red.census.raids;
        }
    }
}
void ColonySimulation::advanceEncounters() {
    if (nest_.playerActive()) {
        auto &black = colonies_[0];
        const unsigned surplus = nest_.takeMealSurplus();
        if (black.populationSnapshot > 1 && surplus) {
            black.census.health =
                std::min(100, black.census.health +
                                  static_cast<int>(surplus) / (black.populationSnapshot - 1));
        }
        auto &body = nest_.nourishment();
        body.advanceTurn();
        // An existing physical load stays in the mandibles until dropped or shared.
        if (nest_.wantsFood() && !body.hasWholeRation() && body.carriedUnits())
            (void)body.eatCarried();
        emptyHealthTurns_ = body.health() ? 0 : emptyHealthTurns_ + 1;
        if (emptyHealthTurns_ >= 100 && !defeatedPlayer_) {
            defeatedPlayer_ = true;
            ++encounters_.playerStarvations;
        }
        if (defeatedPlayer_ && colonies_[0].census.queenAlive && nest_.rebirth()) {
            playerId_ = nextId_++;
            defeatedPlayer_ = false;
            emptyHealthTurns_ = 0;
            interaction_.reset();
            ++encounters_.rebirths;
        }
    }
    selectRedStrategy();
    observers_.clear();
    const auto& levels = localTables().rules.combatLevels;
    auto observe = [&](CombatantId id, Side c, bool inside, Side physical, GridPoint at, int type) {
        observers_.push_back({id,
                              team(c),
                              {at.x, at.y, plane(inside, physical)},
                              {100, 10, 10},
                              false,
                              levels[(type & 0x78) >> 3],
                              {}});
    };
    const auto a = nest_.yellow();
    if (nest_.playerActive() && !defeatedPlayer_)
        observe(playerId_, Side::Black, a.underground, a.colony, {a.x, a.y},
                nest_.controlledType());
    for (const auto c : sides) {
        const auto &g = colonies_[index(c)];
        if (g.census.queenAlive)
            observe(2 + index(c), c, true, c, g.head, 0x60);
        for (const auto &w : g.ants)
            observe(w.id, c, w.inside, w.nestSide, w.at, w.caste + (w.carrying ? 8 : 0));
    }
    (void)battles_.step(observers_, battleRandom_);
    fightCells_.clear();
    for (const auto &unit : observers_)
        if (const auto *s = battles_.state(unit.id); s && s->phase == CombatPhase::Fighting)
            fightCells_.push_back(unit.position);
    for (const auto &e : battles_.events()) {
        if (e.kind == CombatEventKind::Engaged) {
            ++encounters_.fights;
            if (e.actor == playerId_ || e.target == playerId_)
                ++encounters_.yellowFights;
        }
        if (e.kind != CombatEventKind::Defeated)
            continue;
        ++encounters_.deaths;
        const auto lost = std::ranges::find(observers_, e.target, &Combatant::id);
        if (lost == observers_.end())
            continue;
        encounters_.lastVictimId = e.target;
        encounters_.lastVictim = lost->position;
        const auto side = lost->side == CombatSide::Red ? Side::Red : Side::Black;
        auto &g = colonies_[index(side)];
        ++g.census.casualties;
        ++colonies_[index(opposite(side))].census.fightsWon;
        if (e.target == playerId_) {
            ++encounters_.playerBattleDeaths;
            defeatedPlayer_ = true;
            interaction_.reset();
            nest_.stop();
            continue;
        }
        if (e.target == 2 + index(side)) {
            g.census.queenAlive = false;
            g.census.health = 0;
            mark(g.head, true, side, 0);
            mark(g.tail, true, side, 0);
            continue;
        }
        const auto it = std::ranges::find(g.ants, e.target, &Worker::id);
        if (it != g.ants.end()) {
            mark(it->at, it->inside, it->nestSide, 0);
            if (!it->inside)
                surface_.leaveRemains(it->at.x, it->at.y, side == Side::Red);
            loseCarriedBrood(g, it->id);
            loseRaidCargo(*it);
            g.ants.erase(it);
        }
    }
    approachActors();
}
std::optional<std::uint32_t> ColonySimulation::huntAtPit() {
    lionState_.resize(pits_.size());
    for (std::size_t i = 0; i < pits_.size(); ++i) {
        auto &state = lionState_[i];
        const auto pit = pits_[i];
        if (state.frame > 0) {
            if (state.closing)
                --state.frame;
            else if (state.frame < 4)
                ++state.frame;
            else if (state.remaining > 0) {
                if (--state.remaining & 1)
                    state.frame = 3 + pitRandom_.draw(4);
            } else {
                state.closing = true;
                state.frame = 4;
            }
            surface_.setPitFrame(pit.x, pit.y, state.frame);
            continue;
        }
        if (surface_.tile(pit.x, pit.y) != 0x38)
            continue;
        const auto nearby = gridNeighbor(pit, clockwiseDirections[pitRandom_.draw(8)]);
        for (const auto cell : {pit, nearby}) {
            const auto victim = std::ranges::find_if(observers_, [&](const Combatant &a) {
                return a.position.plane == CombatPlane::Surface && a.position.x == cell.x &&
                       a.position.y == cell.y;
            });
            if (victim == observers_.end())
                continue;
            state = {1, 50, false};
            surface_.setPitFrame(pit.x, pit.y, 1);
            return static_cast<std::uint32_t>(victim->id);
        }
    }
    return {};
}
void ColonySimulation::hunt() {
    const auto spider = spiderActor_->model.state();
    const auto front = gridNeighbor({0, 0}, spider.heading);
    prey_.clear();
    for (const auto &unit : observers_) {
        if (unit.position.plane != CombatPlane::Surface)
            continue;
        const int dx = unit.position.x - spider.position.x,
                  dy = unit.position.y - spider.position.y;
        // The DOS spider searches along its current heading, not an omnidirectional food map.
        const bool ahead =
            dx * front.x + dy * front.y > 0 && std::abs(dx * front.y - dy * front.x) <= 1;
        if ((ahead && dx * dx + dy * dy <= 400) || std::max(std::abs(dx), std::abs(dy)) <= 1)
            prey_.push_back(
                {static_cast<std::uint32_t>(unit.id), {unit.position.x, unit.position.y}});
    }
    std::optional<std::uint32_t> captured;
    if (spiderActor_->enabled)
        captured = spiderActor_->model.step(
            prey_, [&](GridPoint p) { return valid(p, false) && surface_.walkable(p.x, p.y); },
            spiderActor_->random);
    if (spiderActor_->model.state().position != spider.position) {
        ++encounters_.spiderMoves;
        if (spiderActor_->model.state().target || captured)
            ++encounters_.spiderPursuits;
    }
    if (spider.cooldown && spiderActor_->model.state().cooldown != spider.cooldown &&
        spiderActor_->model.state().cooldown % 10 == 0 && spiderActor_->random.draw(2))
        ++encounters_.spiderEating;
    const bool spiderKill = captured.has_value();
    if (!captured)
        captured = huntAtPit();
    if (!captured)
        return;
    auto seen = std::ranges::find(observers_, *captured, &Combatant::id);
    if (seen == observers_.end())
        return;
    encounters_.lastCapturedId = *captured;
    encounters_.lastCaptured = seen->position;
    if (*captured == playerId_) {
        if (spiderKill)
            ++encounters_.yellowSpiderCaptures;
        else
            ++encounters_.yellowPitCaptures;
        defeatedPlayer_ = true;
        ++encounters_.caught;
        return;
    }
    Side c{};
    if (auto *victim = findWorker(*captured, c)) {
        auto &g = colonies_[index(c)];
        mark(victim->at, victim->inside, victim->nestSide, 0);
        loseCarriedBrood(g, victim->id);
        loseRaidCargo(*victim);
        std::erase_if(g.ants, [&](const Worker &a) { return a.id == *captured; });
        ++g.census.casualties;
        ++encounters_.caught;
    }
}
void ColonySimulation::advanceRaider(Worker &w, Side own) {
    const auto foe = opposite(own);
    auto &home = colonies_[index(own)];
    if (w.raid == RaidPhase::Advancing &&
        (!attackTurns_ || w.raidWindow != raidWindow_ || !home.census.queenAlive)) {
        w.raid = RaidPhase::Returning;
    }

    if (!w.inside) {
        const auto target = w.raid == RaidPhase::Advancing ? foe : own;
        const GridPoint landing{w.at.y, 1};
        const bool atMouth = surface_.isEntrance(w.at.x, w.at.y) &&
                             surface_.entranceX(target == Side::Red, w.at.y) == w.at.x &&
                             nest_.tile(landing.x, 0, target) == 0x18;
        if (atMouth && nest_.tile(landing.x, landing.y, target) < 0x20 &&
            !occupant(landing, true, target)) {
            const auto entrance = w.at;
            move(w, own, landing, true, static_cast<int>(GridDirection::South), target);
            if (target == foe) {
                ++encounters_.raidEntries;
                encounters_.raidHole = entrance;
                encounters_.raidLanding = landing;
            } else {
                ++encounters_.raidReturns;
                encounters_.lastRaidReturn = {entrance, landing, entrance, w.id, w.carrying};
                w.raid = w.carrying ? RaidPhase::Delivering : RaidPhase::Idle;
            }
            return;
        }
        surfaceForage(home, own, w, target);
        return;
    }

    const auto physical = w.nestSide;
    if (physical == own && w.raid == RaidPhase::Returning) {
        w.raid = RaidPhase::Idle;
        return;
    }

    const auto &exits = colonies_[index(physical)].exits;
    std::array<GridDirection, 8> available{};
    std::size_t count = 0;
    for (auto d : clockwiseDirections) {
        const auto next = gridNeighbor(w.at, d);
        if (valid(next, true) && !occupant(next, true, physical) &&
            nest_.tile(next.x, next.y, physical) < 0x20)
            available[count++] = d;
    }
    const auto legal = std::span{available}.first(count);
    if (physical == foe && w.raid == RaidPhase::Advancing) {
        if (nest_.takeFood(w.at.x, w.at.y, physical)) {
            w.carrying = true;
            w.raid = RaidPhase::Returning;
            ++encounters_.raidThefts;
            encounters_.lastRaidTheft = {w.at, w.id};
            synchronizeNestFood(physical);
            move(w, own, w.at, true, w.direction, physical);
            return;
        }
        const auto stocked = std::ranges::find_if(legal, [&](GridDirection d) {
            const auto next = gridNeighbor(w.at, d);
            const int tile = nest_.tile(next.x, next.y, physical);
            return tile >= 0x10 && tile <= 0x13;
        });
        const auto inward =
            stocked == legal.end() ? nestInwardStep(exits, w.at, legal) : std::optional{*stocked};
        if (inward) {
            move(w, own, gridNeighbor(w.at, *inward), true, static_cast<int>(*inward), physical);
            return;
        }
        w.raid = RaidPhase::Returning;
    }

    if (w.at.y == 1) {
        if (const auto exit = exitTile(physical, w.at.x)) {
            if (physical != own) {
                const GridPoint mouth{surface_.entranceX(physical == Side::Red, w.at.x), w.at.x};
                ++encounters_.raidWithdrawals;
                encounters_.lastRaidWithdrawal = {mouth, w.at, exit->first, w.id, w.carrying};
            }
            move(w, own, exit->first, false, static_cast<int>(exit->second));
            return;
        }
        for (const auto direction : legal) {
            const auto next = gridNeighbor(w.at, direction);
            if (next.y == 1 && exitTile(physical, next.x)) {
                move(w, own, next, true, static_cast<int>(direction), physical);
                return;
            }
        }
    }
    if (const auto outward = exits.step(w.at, legal))
        move(w, own, gridNeighbor(w.at, *outward), true, static_cast<int>(*outward), physical);
}

void ColonySimulation::loseRaidCargo(const Worker &ant) {
    if (ant.carrying && ant.raid != RaidPhase::Idle)
        ++encounters_.raidCargoLost;
}
} // namespace antcolonysim

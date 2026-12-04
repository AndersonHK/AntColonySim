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
constexpr unsigned starvationGraceTurns = 100;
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
bool combatLocked(const CombatState *state) {
    return state && (state->phase == CombatPhase::Fighting || state->phase == CombatPhase::Recovering);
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
    if (!inside && caste == static_cast<int>(Nest::Caste::Worker))
        worker.scentStrength = trailStartingCharge;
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
    return defeatedPlayer_ || combatLocked(battles_.state(playerId_));
}
bool ColonySimulation::queenCombatLocked(Side side) const {
    return combatLocked(battles_.state(2 + index(side)));
}
bool ColonySimulation::fightingAt(int x, int y, bool inside, Side side) const {
    return std::ranges::find(fights_, CombatPosition{x, y, plane(inside, side)}, &Fight::at) !=
           fights_.end();
}

void ColonySimulation::joinFight(Combatant &first, Combatant &second, CombatPosition at) {
    const auto &host = (second.position == at || second.queenTail == at) ? second : first;
    auto &guest = host.id == first.id ? second : first;
    fights_.push_back({at, host.id, guest.id, guest.position});
    const bool inside = at.plane != CombatPlane::Surface;
    const auto physical = at.plane == CombatPlane::RedNest ? Side::Red : Side::Black;
    const GridPoint tile{at.x, at.y};
    if (guest.id == playerId_) {
        auto yellow = nest_.yellow_;
        yellow.x = at.x;
        yellow.y = at.y;
        mark(tile, inside, physical, 0);
        nest_.relocatePlayer(yellow);
    } else if (Side owner{}; auto *ant = findWorker(guest.id, owner)) {
        if (ant->at != tile)
            mark(ant->at, inside, ant->nestSide, 0);
        ant->at = tile;
        ant->digging.reset();
    }
    guest.position = at;
    if (host.id == playerId_ || guest.id == playerId_) {
        interaction_.reset();
        nest_.stop();
    }
}

void ColonySimulation::defeatPlayer(PlayerDeathCause cause, CombatPosition at) noexcept {
    latestPlayerDeath_ = PlayerDeath{at, cause, nest_.controlledType()};
    defeatedPlayer_ = true;
    nest_.clearPlayerMarker();
    nest_.stop();
    nest_.nourishment() = Nourishment{0};
    interaction_.reset();
    clearCaterpillarTarget();
    if (nest_.carriedEgg_) {
        ++colonies_[index(nest_.carriedEgg_->side)].census.broodLost;
        nest_.carriedEgg_.reset();
    }
}

void ColonySimulation::releaseFight(CombatantId removed) {
    const auto it = std::ranges::find_if(fights_, [removed](const Fight &fight) {
        return fight.host == removed || fight.guest == removed;
    });
    battles_.discard(removed);
    if (it == fights_.end())
        return;

    const auto fight = *it;
    fights_.erase(it);
    const auto survivor = fight.host == removed ? fight.guest : fight.host;
    const GridPoint tile{fight.at.x, fight.at.y};
    const bool inside = fight.at.plane != CombatPlane::Surface;
    const auto physical = fight.at.plane == CombatPlane::RedNest ? Side::Red : Side::Black;
    if (survivor == playerId_) {
        if (!defeatedPlayer_)
            mark(tile, inside, physical, 0xff);
    } else if (survivor == 2 + index(physical)) {
        const auto &group = colonies_[index(physical)];
        if (group.census.queenAlive) {
            const auto type = (physical == Side::Red ? 0x80 : 0) + group.queenDirection +
                              (tile == group.head ? 0x60 : 0x68);
            mark(tile, true, physical, static_cast<std::uint8_t>(type));
        }
    } else if (Side owner{}; const auto *ant = findWorker(survivor, owner)) {
        const auto type = (owner == Side::Red ? 0x80 : 0) + adultBodyType(*ant) + ant->direction;
        mark(tile, inside, physical, static_cast<std::uint8_t>(type));
    }
}
bool ColonySimulation::canTargetQueen(Side side) const {
    return nest_.playerActive() && colonies_[index(side)].census.queenAlive &&
           (side == Side::Black ? nest_.nourishment().hasWholeRation()
                                : nest_.controlledCaste() == Nest::Caste::Soldier);
}

std::optional<GridPoint> ColonySimulation::nearestAnt(bool enemy, bool offer) const {
    const auto a = nest_.yellow();
    const auto side = enemy ? Side::Red : Side::Black;
    const auto &group = colonies_[index(side)];
    std::optional<GridPoint> best;
    int distance = std::numeric_limits<int>::max();
    const auto consider = [&](GridPoint at) {
        const int dx = a.x - at.x, dy = a.y - at.y;
        const int d = dx * dx + dy * dy;
        if (d < distance) {
            distance = d;
            best = at;
        }
    };
    for (const auto &w : group.ants) {
        if (w.inside == a.underground && (!w.inside || w.nestSide == a.colony))
            consider(w.at);
    }
    if (a.underground && a.colony == side && (enemy || offer) && canTargetQueen(side)) {
        consider(group.head);
        consider(group.tail);
    }
    return best;
}
bool ColonySimulation::chooseAnt(int x, int y, bool inside, Side viewed, bool offer) {
    const GridPoint clicked{x, y};
    if (inside && (!offer || viewed == Side::Black) && canTargetQueen(viewed)) {
        const auto &queen = colonies_[index(viewed)];
        if (clicked == queen.head || clicked == queen.tail) {
            const auto segment = clicked == queen.head ? QueenSegment::Head : QueenSegment::Abdomen;
            interaction_ = Interaction{2 + index(viewed), offer, {}, segment};
            nest_.stop();
            return true;
        }
    }
    for (auto c : sides)
        for (const auto &w : colonies_[index(c)].ants) {
            if (w.inside == inside && (!inside || w.nestSide == viewed) && w.at == clicked) {
                interaction_ = Interaction{w.id, offer, {}, {}};
                nest_.stop();
                return true;
            }
        }
    return false;
}
bool ColonySimulation::exchange(Worker &w, bool offer) {
    if (combatLocked(battles_.state(w.id)))
        return false;
    auto &body = nest_.nourishment();
    const auto a = nest_.yellow();
    const FoodParticipant me{
        1, 0, static_cast<unsigned>(plane(a.underground, a.colony)), {a.x, a.y}, true};
    const FoodParticipant other{static_cast<std::uint32_t>(w.id), 0,
                                static_cast<unsigned>(plane(w.inside, w.nestSide)), w.at, true};
    if (me.plane != other.plane || separation(me.position, w.at) != 1)
        return false;
    auto playerBody = body, otherBody = w.body;
    const bool openedSolid = !offer && w.carrying && !w.migrating && otherBody.carriedFood() == 0;
    if (openedSolid)
        otherBody.takeRation();
    const auto units = [](const Nourishment &food) { return food.health() + food.carriedFood(); };
    const auto donorBefore = units(offer ? playerBody : otherBody),
               receiverBefore = units(offer ? otherBody : playerBody);
    FoodExchangeResult result{};
    if (offer) {
        if (playerBody.carriedFood())
            result = otherBody.receiveCarried(other, me, playerBody);
        else
            result = playerBody.donate(me, other, otherBody);
    } else {
        if (otherBody.carriedFood())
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
    if (openedSolid && !otherBody.hasWholeRation()) {
        w.carrying = false;
        move(w, Side::Black, w.at, w.inside, w.direction, w.nestSide);
    }
    ++colonies_[0].census.shared;
    ++encounters_.shared;
    encounters_.gave = offer;
    encounters_.amount = result.transferred;
    return true;
}

void ColonySimulation::shareWithHungryNestmates(Colony &group, Side side) {
    const auto hungry = [](const Worker &ant) {
        return ant.body.wantsFood(Nourishment::urgentHungerThreshold);
    };
    if (group.ants.size() < 2 || std::ranges::none_of(group.ants, hungry))
        return;

    const auto available = [&](const Worker &ant) {
        return !combatLocked(battles_.state(ant.id));
    };
    constexpr auto surfaceCells = SurfaceWorld::width * SurfaceWorld::height;
    constexpr auto nestCells = Nest::width * Nest::height;
    const auto cell = [&](GridPoint at, const Worker &ant) {
        return ant.inside ? surfaceCells + index(ant.nestSide) * nestCells + at.y * Nest::width + at.x
                          : static_cast<std::size_t>(at.y * SurfaceWorld::width + at.x);
    };
    const auto participant = [&](const Worker &ant) {
        return FoodParticipant{static_cast<std::uint32_t>(ant.id), static_cast<unsigned>(side),
                               static_cast<unsigned>(plane(ant.inside, ant.nestSide)), ant.at, true};
    };
    // A one-based roster index is enough for every distinct cell on the three planes.
    sharingDonors_.assign(surfaceCells + 2 * nestCells, 0);
    for (std::size_t i = 0; i < group.ants.size(); ++i) {
        const auto &donor = group.ants[i];
        if (donor.body.aboveHealth(Nourishment::hungerThreshold) && available(donor))
            sharingDonors_[cell(donor.at, donor)] = static_cast<std::uint16_t>(i + 1);
    }
    for (auto &recipient : group.ants) {
        if (!hungry(recipient) || !available(recipient))
            continue;
        for (const auto direction : clockwiseDirections) {
            const auto next = gridNeighbor(recipient.at, direction);
            if (!valid(next, recipient.inside))
                continue;
            auto &slot = sharingDonors_[cell(next, recipient)];
            if (!slot)
                continue;
            auto &donor = group.ants[slot - 1];
            auto offered = donor.body;
            const bool offerLoad = donor.carrying && !donor.migrating && offered.carriedFood() == 0 &&
                                   donor.raid == RaidPhase::Idle && group.queenCourier != donor.id;
            if (offerLoad)
                offered.takeRation();
            if (!offered.feedHungryNestmate(participant(donor), participant(recipient), recipient.body))
                continue;
            if (offerLoad) {
                donor.carrying = false;
                move(donor, side, donor.at, donor.inside, donor.direction, donor.nestSide);
            }
            donor.body = offered;
            ++group.census.shared;
            slot = 0;
            break;
        }
    }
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
    Worker *target = nullptr;
    Colony *queen = nullptr;
    if (interaction_->queenSegment) {
        side = interaction_->id == 2 ? Side::Black : Side::Red;
        if (canTargetQueen(side))
            queen = &colonies_[index(side)];
    } else {
        target = findWorker(interaction_->id, side);
    }
    if (!target && !queen) {
        interaction_.reset();
        nest_.stop();
        return;
    }
    const bool inside = queen || target->inside;
    const auto nestSide = queen ? side : target->nestSide;
    const auto at = queen ? (*interaction_->queenSegment == QueenSegment::Head ? queen->head : queen->tail)
                          : target->at;
    const GridPoint player{p.x, p.y};
    const auto pPlane = plane(p.underground, p.colony);
    const auto tPlane = plane(inside, nestSide);
    const bool nearTarget = separation(player, at) <= 1;
    const bool nearQueen = queen && (separation(player, queen->head) <= 1 || separation(player, queen->tail) <= 1);
    if (pPlane == tPlane && (nearTarget || nearQueen)) {
        nest_.stop();
        if (queen) {
            if (side == Side::Black && !offerQueenRation(*queen, side))
                ++encounters_.refused;
            interaction_.reset();
        } else if (side == Side::Black) {
            bool done = exchange(*target, interaction_->offer);
            if (!done && !interaction_->offer)
                done = exchange(*target, true);
            if (!done)
                ++encounters_.refused;
            interaction_.reset();
        }
        return;
    }
    CombatPosition destination{at.x, at.y, tPlane};
    if (interaction_->lastDestination == destination && nest_.hasOrder())
        return;
    interaction_->lastDestination = destination;
    std::array<GridDirection, 8> order = clockwiseDirections;
    std::ranges::stable_sort(order, [&](auto a, auto b) {
        return separation(gridNeighbor(at, a), player) < separation(gridNeighbor(at, b), player);
    });
    for (auto d : order) {
        const auto to = gridNeighbor(at, d);
        if (!valid(to, inside) || occupant(to, inside, nestSide))
            continue;
        const auto t = inside ? nest_.tile(to.x, to.y, nestSide) : surface_.tile(to.x, to.y);
        if (inside ? t >= 0x20 : (surface_.house() ? !surface_.antWalkable(to.x, to.y) : t >= 0x50))
            continue;
        if (nest_.commandInView(to.x, to.y, false, inside, nestSide))
            return;
    }
}
void ColonySimulation::selectRedStrategy() {
    auto &red = colonies_[1];
    const auto &black = colonies_[0];
    auto &random = battleRandom_;
    const RaidObservation observation{
        red.populationSnapshot, black.populationSnapshot, red.census.queenReserve,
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
    if (playerAlive()) {
        auto &black = colonies_[0];
        const auto surplus = nest_.takeMealSurplus();
        if (black.populationSnapshot > 1 && surplus) {
            const auto others = static_cast<unsigned>(black.populationSnapshot - 1);
            setQueenReserve(black, black.census.queenReserve + static_cast<int>(surplus / others));
        }
        auto &body = nest_.nourishment();
        body.advanceTurn();
        // An existing physical load stays in the mandibles until dropped or shared.
        if (nest_.wantsFood() && !body.hasWholeRation() && body.carriedFood())
            (void)body.eatCarried();
        emptyHealthTurns_ = body.alive() ? 0 : emptyHealthTurns_ + 1;
        if (emptyHealthTurns_ >= starvationGraceTurns) {
            const auto at = nest_.yellow();
            const CombatPosition deathAt{at.x, at.y, plane(at.underground, at.colony)};
            leaveCorpse(deathAt, AntCorpse::Yellow);
            defeatPlayer(PlayerDeathCause::Starvation, deathAt);
            releaseFight(playerId_);
            ++encounters_.playerStarvations;
        }
    }
    selectRedStrategy();
    observers_.clear();
    const auto& levels = localTables().rules.combatLevels;
    auto observe = [&](CombatantId id, Side c, bool inside, Side physical, GridPoint at, int type,
                       bool soldier = false, std::optional<GridPoint> tail = {}) {
        const auto here = plane(inside, physical);
        observers_.push_back({id,
                              team(c),
                              {at.x, at.y, here},
                              {100, 10, 10},
                              false,
                              levels[(type & 0x78) >> 3],
                              {},
                              soldier,
                              tail ? std::optional{CombatPosition{tail->x, tail->y, here}}
                                   : std::nullopt});
    };
    const auto a = nest_.yellow();
    if (playerAlive())
        observe(playerId_, Side::Black, a.underground, a.colony, {a.x, a.y},
                nest_.controlledType(), nest_.controlledCaste() == Nest::Caste::Soldier);
    for (const auto c : sides) {
        const auto &g = colonies_[index(c)];
        if (g.census.queenAlive)
            observe(2 + index(c), c, true, c, g.head, 0x60, false, g.tail);
        for (const auto &w : g.ants)
            observe(w.id, c, w.inside, w.nestSide, w.at, adultBodyType(w),
                    w.caste == static_cast<int>(Nest::Caste::Soldier));
    }
    (void)battles_.step(observers_, battleRandom_);
    for (const auto &e : battles_.events()) {
        if (e.kind != CombatEventKind::Engaged && e.kind != CombatEventKind::Defeated)
            continue;
        const auto target = std::ranges::find(observers_, e.target, &Combatant::id);
        if (e.kind == CombatEventKind::Engaged) {
            const auto actor = std::ranges::find(observers_, e.actor, &Combatant::id);
            joinFight(*actor, *target, *battles_.state(e.actor)->fightAt);
            ++encounters_.fights;
            if (e.actor == playerId_ || e.target == playerId_)
                ++encounters_.yellowFights;
            continue;
        }
        ++encounters_.deaths;
        encounters_.lastVictimId = e.target;
        const auto at = *battles_.state(e.target)->fightAt;
        encounters_.lastVictim = at;
        const auto side = target->side == CombatSide::Red ? Side::Red : Side::Black;
        auto &g = colonies_[index(side)];
        ++g.census.casualties;
        ++colonies_[index(opposite(side))].census.fightsWon;
        leaveCorpse(at, e.target == playerId_ ? AntCorpse::Yellow
                        : side == Side::Red   ? AntCorpse::Red
                                              : AntCorpse::Black);
        if (e.target == playerId_) {
            ++encounters_.playerBattleDeaths;
            defeatPlayer(PlayerDeathCause::Battle, at);
            releaseFight(e.target);
        } else if (e.target == 2 + index(side)) {
            g.census.queenAlive = false;
            setQueenReserve(g, 0);
            mark(g.head, true, side, 0);
            mark(g.tail, true, side, 0);
            releaseFight(e.target);
        } else {
            const auto it = std::ranges::find(g.ants, e.target, &Worker::id);
            clearWorker(g, *it);
            g.ants.erase(it);
        }
        observers_.erase(target);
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
        defeatPlayer(spiderKill ? PlayerDeathCause::Spider : PlayerDeathCause::Pit,
                     seen->position);
        releaseFight(playerId_);
        ++encounters_.caught;
        return;
    }
    Side c{};
    if (auto *victim = findWorker(*captured, c)) {
        auto &g = colonies_[index(c)];
        clearWorker(g, *victim);
        std::erase_if(g.ants, [&](const Worker &a) { return a.id == *captured; });
        ++g.census.casualties;
        ++encounters_.caught;
    }
}
std::optional<GridPoint> ColonySimulation::raidLanding(GridPoint at, Side target) const {
    if (!valid(at, false) || !surface_.isEntrance(at.x, at.y) || nest_.flooded(1))
        return std::nullopt;
    const auto column = surface_.entranceColumnAt(target == Side::Red, at);
    if (!column || nest_.tile(*column, 0, target) != 0x18 || nest_.tile(*column, 1, target) >= 0x20)
        return std::nullopt;
    return GridPoint{*column, 1};
}

bool ColonySimulation::patrolForRaid(Colony &home, Worker &soldier) {
    const auto &red = colonies_[index(Side::Red)];
    if ((mode_ != GameMode::Quick && mode_ != GameMode::Full) || !home.census.queenAlive ||
        !red.census.adults())
        return false;

    const auto &scent = red.scent[0];
    const auto canEnter = [&](GridPoint at) {
        return raidLanding(at, Side::Red) && scent.sample(at);
    };
    const auto recruit = [&] {
        soldier.raid = RaidPhase::Advancing;
        soldier.scentStrength = 0;
        ++home.census.raids;
    };
    if (canEnter(soldier.at)) {
        recruit();
        return true;
    }

    std::array<GridDirection, 8> available{};
    std::size_t count = 0;
    auto strongest = scent.sample(soldier.at);
    std::optional<GridDirection> follows;
    for (const int turn : {0, -1, 1, -2, 2, -3, 3, 4}) {
        const auto direction = clockwiseDirections[(soldier.direction + turn + 8) % 8];
        const auto next = gridNeighbor(soldier.at, direction);
        if (!valid(next, false) || !surface_.antWalkable(next.x, next.y) || surface_.life(next.x, next.y))
            continue;
        if (canEnter(next)) {
            recruit();
            move(soldier, Side::Black, next, false, static_cast<int>(direction));
            return true;
        }
        available[count++] = direction;
        if (const auto strength = scent.sample(next); strength > strongest) {
            follows = direction;
            strongest = strength;
        }
    }
    if (!follows && mode_ != GameMode::Full)
        return false;
    if (count) {
        const auto direction = follows ? *follows : available[surface_.random().draw(static_cast<int>(count))];
        move(soldier, Side::Black, gridNeighbor(soldier.at, direction), false, static_cast<int>(direction));
    }
    return true;
}

void ColonySimulation::rebuildBlackRaidRoute() {
    constexpr int width = Nest::width, height = Nest::height;
    const auto &red = colonies_[index(Side::Red)];
    targets_.clear();
    const auto passable = [&](GridPoint at) {
        return valid(at, true) && !nest_.flooded(at.y) && nest_.tile(at.x, at.y, Side::Red) < 0x20;
    };
    for (int y = 0; y < height; ++y)
        for (int x = 0; x < width; ++x)
            passable_[y * width + x] = passable({x, y});
    const auto approach = [&](GridPoint at) {
        for (const auto direction : clockwiseDirections) {
            const auto next = gridNeighbor(at, direction);
            if (passable(next))
                targets_.push_back(next);
        }
    };
    if (red.census.queenAlive) {
        approach(red.head);
        approach(red.tail);
    }
    for (const auto &defender : red.ants)
        if (defender.inside && defender.nestSide == Side::Red)
            approach(defender.at);
    blackRaidRoute_.rebuild(std::span{passable_}.first(width * height), targets_);
    refreshBlackRaidRoute_ = turns_ + 8;
}

void ColonySimulation::advanceRaider(Worker &w, Side own) {
    const auto foe = opposite(own);
    auto &home = colonies_[index(own)];
    const bool blackSoldier = own == Side::Black && w.caste == 0x30;
    if (w.raid == RaidPhase::Advancing &&
        (!home.census.queenAlive || (!blackSoldier && (!attackTurns_ || w.raidWindow != raidWindow_)))) {
        w.raid = RaidPhase::Returning;
    }

    if (!w.inside) {
        const auto target = w.raid == RaidPhase::Advancing ? foe : own;
        const auto landing = raidLanding(w.at, target);
        if (landing && !occupant(*landing, true, target)) {
            const auto entrance = w.at;
            move(w, own, *landing, true, static_cast<int>(GridDirection::South), target);
            if (target == foe) {
                ++encounters_.raidEntries;
                if (blackSoldier) {
                    ++encounters_.blackRaidEntries;
                    encounters_.lastBlackRaidEntry = {entrance, *landing, entrance, w.id, false};
                    refreshBlackRaidRoute_ = turns_;
                } else {
                    encounters_.raidHole = entrance;
                    encounters_.raidLanding = *landing;
                }
            } else {
                ++encounters_.raidReturns;
                encounters_.lastRaidReturn = {entrance, *landing, entrance, w.id, w.carrying};
                w.raid = w.carrying ? RaidPhase::Delivering : RaidPhase::Idle;
            }
            return;
        }
        if (blackSoldier && w.raid == RaidPhase::Advancing) {
            if (landing)
                return;
            w.raid = RaidPhase::Returning;
            surfaceForage(home, own, w, own);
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
            nest_.tile(next.x, next.y, physical) < 0x20 && (!blackSoldier || !nest_.flooded(next.y)))
            available[count++] = d;
    }
    const auto legal = std::span{available}.first(count);
    if (physical == foe && w.raid == RaidPhase::Advancing && blackSoldier) {
        if (turns_ >= refreshBlackRaidRoute_)
            rebuildBlackRaidRoute();
        if (const auto closer = blackRaidRoute_.step(w.at, legal)) {
            move(w, own, gridNeighbor(w.at, *closer), true, static_cast<int>(*closer), physical);
            return;
        }
        if (blackRaidRoute_.distance(w.at) >= 0)
            return;
        w.raid = RaidPhase::Returning;
    } else if (physical == foe && w.raid == RaidPhase::Advancing) {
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
                const auto mouth = surface_.entrance(physical == Side::Red, w.at.x).value();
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

void ColonySimulation::clearWorker(Colony &group, const Worker &ant) {
    mark(ant.at, ant.inside, ant.nestSide, 0);
    loseCarriedBrood(group, ant.id);
    loseRaidCargo(ant);
    if (interaction_ && interaction_->id == ant.id) {
        interaction_.reset();
        nest_.stop();
    }
    releaseFight(ant.id);
}

void ColonySimulation::removeStarvedWorkers(Colony &group, Side side) {
    bool hasStarvedAnt = false;
    for (auto &ant : group.ants) {
        if (ant.body.alive()) {
            ant.emptyHealthTurns = 0;
            continue;
        }
        if (++ant.emptyHealthTurns < starvationGraceTurns)
            continue;
        // Give delivery and food sharing their turn before consuming cargo.
        (void)ant.body.eatCarried();
        if (ant.body.alive()) {
            ant.emptyHealthTurns = 0;
            continue;
        }
        if (ant.carrying && !ant.migrating) {
            loseRaidCargo(ant);
            if (ant.raid == RaidPhase::Delivering)
                ant.raid = RaidPhase::Idle;
            ant.carrying = false;
            ant.body.eatMeal();
            ant.emptyHealthTurns = 0;
            ++encounters_.mobileCargoMeals;
            const int marker = (side == Side::Red ? 0x80 : 0) + ant.caste + ant.direction;
            mark(ant.at, ant.inside, ant.nestSide,
                 static_cast<std::uint8_t>(marker));
            continue;
        }
        hasStarvedAnt = true;
    }
    if (!hasStarvedAnt)
        return;
    const auto lost = std::erase_if(group.ants, [&](const Worker &ant) {
        if (ant.emptyHealthTurns < starvationGraceTurns)
            return false;
        clearWorker(group, ant);
        const CombatPosition at{ant.at.x, ant.at.y, plane(ant.inside, ant.nestSide)};
        leaveCorpse(at, side == Side::Black ? AntCorpse::Black : AntCorpse::Red);
        recordHazardDeath(ant.id, at);
        return true;
    });
    group.census.casualties += static_cast<unsigned>(lost);
    encounters_.mobileAntStarvations += static_cast<unsigned>(lost);
}
} // namespace antcolonysim

#include "AntCombat.h"

#include "GameRandom.h"

#include <algorithm>
#include <bit>
#include <cstdlib>
#include <stdexcept>
#include <utility>

namespace antcolonysim {
namespace {

bool valid(CombatPlane plane) noexcept {
    return plane == CombatPlane::Surface || plane == CombatPlane::BlackNest ||
           plane == CombatPlane::RedNest;
}

bool valid(CombatSide side) noexcept {
    return side == CombatSide::Black || side == CombatSide::Red;
}

std::size_t sideIndex(CombatSide side) noexcept {
    return side == CombatSide::Black ? 0 : 1;
}

std::size_t spatialIndex(CombatPlane plane, std::size_t side) noexcept {
    return static_cast<std::size_t>(plane) * 2 + side;
}

std::int64_t distance(CombatPosition first, CombatPosition second) noexcept {
    return std::max(std::abs(std::int64_t{first.x} - second.x),
                    std::abs(std::int64_t{first.y} - second.y));
}

CombatPosition nearestSegment(const Combatant &queen, CombatPosition at) noexcept {
    if (queen.queenTail && distance(*queen.queenTail, at) < distance(queen.position, at))
        return *queen.queenTail;
    return queen.position;
}

double strength(const Combatant &unit, int health) noexcept {
    return (static_cast<double>(unit.stats.attack) + unit.stats.defense + 1) * health;
}

} // namespace

AntCombat::AntCombat(AntCombatRules rules) : rules_(std::move(rules)) {
    if (rules_.minimumFightTurns == 0 || rules_.maximumFightTurns < rules_.minimumFightTurns ||
        rules_.healingPerTurn < 0 || rules_.sightRange < 0) {
        throw std::invalid_argument("Invalid combat timing, healing or sight range.");
    }
    // Each cell is wider than either query radius. Signed shifts give floor division at zero.
    cellShift_ = std::bit_width(static_cast<unsigned>(std::max(1, rules_.sightRange)));
}

void AntCombat::setRaidOrder(CombatSide side, std::optional<CombatPosition> target) {
    if (!valid(side) || (target && !valid(target->plane))) {
        throw std::invalid_argument("Invalid raid side or destination plane.");
    }
    raids_[sideIndex(side)] = target;
}

AntCombat::Entry *AntCombat::find(std::vector<Entry> &entries, CombatantId id) noexcept {
    const auto found =
        std::ranges::lower_bound(entries, id, {}, [](const Entry &entry) { return entry.unit.id; });
    return found != entries.end() && found->unit.id == id ? &*found : nullptr;
}

const CombatState *AntCombat::state(CombatantId id) const noexcept {
    const auto found = std::ranges::lower_bound(states_, id, {}, &CombatState::id);
    return found != states_.end() && found->id == id ? &*found : nullptr;
}

void AntCombat::discard(CombatantId id) noexcept {
    const auto release = [id](CombatState &state) {
        if (state.opponent == id) {
            state.opponent.reset();
            state.fightAt.reset();
            if (state.phase == CombatPhase::Fighting)
                state.phase = CombatPhase::Idle;
        }
    };
    std::erase_if(entries_, [id](const Entry &entry) { return entry.unit.id == id; });
    std::erase_if(states_, [id](const CombatState &state) { return state.id == id; });
    for (auto &entry : entries_)
        release(entry.result);
    for (auto &state : states_)
        release(state);
    for (auto &group : spatial_)
        group.clear();
}

std::span<const CombatState> AntCombat::step(std::span<const Combatant> units, GameRandom &random) {
    next_.clear();
    next_.reserve(units.size());
    nextEvents_.clear();
    for (const auto &unit : units) {
        const auto &stats = unit.stats;
        if (!unit.id || !valid(unit.side) || !valid(unit.position.plane) || stats.maxHealth <= 0 ||
            stats.attack < 0 || stats.defense < 0 ||
            (unit.queenTail &&
             (unit.soldier || unit.queenTail->plane != unit.position.plane ||
              distance(*unit.queenTail, unit.position) != 1)) ||
            (unit.initialHealth &&
             (*unit.initialHealth < 0 || *unit.initialHealth > stats.maxHealth))) {
            throw std::invalid_argument("Invalid combatant description.");
        }

        const auto *previous = find(entries_, unit.id);
        auto &entry =
            next_.emplace_back(previous ? *previous
                                        : Entry{unit,
                                                {
                                                    unit.id,
                                                    unit.initialHealth.value_or(stats.maxHealth),
                                                    CombatPhase::Idle,
                                                    {},
                                                    {},
                                                    {},
                                                }});
        entry.unit = unit;
        auto &result = entry.result;
        result.health = std::min(result.health, stats.maxHealth);
        result.phase = result.health > 0 ? CombatPhase::Idle : CombatPhase::Defeated;
        result.destination.reset();
        if (!result.opponent)
            result.fightAt.reset();
        entry.engaged = false;
        entry.resting = entry.recovery != 0;
    }

    std::ranges::sort(next_, {}, [](const Entry &entry) { return entry.unit.id; });
    if (std::ranges::adjacent_find(next_, {}, [](const Entry &entry) { return entry.unit.id; }) !=
        next_.end()) {
        throw std::invalid_argument("Combatant IDs must be unique.");
    }

    // A rejected observation or policy exception leaves the public state and random stream intact.
    auto nextRandom = random;
    for (auto &entry : next_) {
        if (entry.resting && entry.result.health > 0) {
            entry.result.phase = CombatPhase::Recovering;
            const int healed =
                std::min(rules_.healingPerTurn, entry.unit.stats.maxHealth - entry.result.health);
            entry.result.health += healed;
            if (--entry.recovery == 0) {
                nextEvents_.push_back({CombatEventKind::Recovered, entry.unit.id, 0, healed});
            }
        }
    }
    advanceFights(nextRandom);
    indexPositions();
    startFights(nextRandom);
    assignDestinations();

    states_.reserve(next_.size());
    entries_.swap(next_);
    events_.swap(nextEvents_);
    states_.clear();
    for (const auto &entry : entries_) {
        states_.push_back(entry.result);
    }
    random = nextRandom;
    return states_;
}

std::optional<CombatPosition> AntCombat::contact(const Entry &first, const Entry &second) noexcept {
    const auto &a = first.unit;
    const auto &b = second.unit;
    if (first.result.health == 0 || second.result.health == 0 || first.resting || second.resting ||
        a.side == b.side || a.position.plane != b.position.plane ||
        (a.stats.attack == 0 && b.stats.attack == 0) ||
        (a.queenTail && !b.soldier) || (b.queenTail && !a.soldier))
        return {};

    const auto firstPosition = nearestSegment(a, b.position);
    const auto secondPosition = nearestSegment(b, a.position);
    if (distance(firstPosition, secondPosition) > 1)
        return {};
    return b.queenTail ? secondPosition : firstPosition;
}

void AntCombat::indexPositions() {
    for (auto &group : spatial_)
        group.clear();
    for (auto &entry : next_) {
        if (entry.result.health == 0)
            continue;
        const auto [x, y, plane] = entry.unit.position;
        auto &group = spatial_[spatialIndex(plane, sideIndex(entry.unit.side))];
        group.push_back({{x >> cellShift_, y >> cellShift_}, &entry});
    }
    for (auto &group : spatial_)
        std::ranges::sort(group, {}, &LocatedEntry::cell);
}

AntCombat::Entry *AntCombat::nearest(const Entry &seeker, int range, bool contactOnly) const {
    const auto position = seeker.unit.position;
    const auto &group = spatial_[spatialIndex(position.plane, 1 - sideIndex(seeker.unit.side))];
    if (group.empty())
        return nullptr;
    // Queens are indexed by their heads. An adjacent tail can be one cell farther out.
    const auto extent = std::int64_t{range} + contactOnly;
    const auto minX = (std::int64_t{position.x} - extent) >> cellShift_;
    const auto maxX = (std::int64_t{position.x} + extent) >> cellShift_;
    const auto minY = (std::int64_t{position.y} - extent) >> cellShift_;
    const auto maxY = (std::int64_t{position.y} + extent) >> cellShift_;
    auto bestDistance = std::int64_t{range} + 1;
    Entry *best = nullptr;
    for (auto x = minX; x <= maxX; ++x) {
        const auto first =
            std::ranges::lower_bound(group, std::pair{x, minY}, {}, &LocatedEntry::cell);
        for (auto it = first; it != group.end() && it->cell.first == x && it->cell.second <= maxY;
             ++it) {
            auto &candidate = *it->entry;
            if (contactOnly && (candidate.engaged || !contact(seeker, candidate)))
                continue;
            const auto separation =
                contactOnly ? distance(nearestSegment(seeker.unit, candidate.unit.position),
                                       nearestSegment(candidate.unit, position))
                            : distance(position, candidate.unit.position);
            if (separation < bestDistance ||
                (best && separation == bestDistance && candidate.unit.id < best->unit.id)) {
                best = &candidate;
                bestDistance = separation;
            }
        }
    }
    return best;
}

void AntCombat::advanceFights(GameRandom &random) {
    for (auto &first : next_) {
        if (!first.result.opponent || first.engaged)
            continue;
        auto *second = find(next_, *first.result.opponent);
        if (!second || second->result.opponent != first.unit.id || !contact(first, *second)) {
            first.result.opponent.reset();
            first.result.fightAt.reset();
            continue;
        }
        if (first.unit.id > second->unit.id)
            continue;

        first.engaged = second->engaged = true;
        first.result.phase = second->result.phase = CombatPhase::Fighting;
        const unsigned elapsed = ++first.elapsed;
        if (elapsed >= rules_.maximumFightTurns ||
            (elapsed >= rules_.minimumFightTurns &&
             (!rules_.shouldFinish || rules_.shouldFinish(elapsed, random)))) {
            if (first.winner == first.unit.id)
                finish(first, *second);
            else
                finish(*second, first);
        }
    }
}

void AntCombat::startFights(GameRandom &random) {
    for (auto &first : next_) {
        if (first.engaged || first.result.health == 0 || first.resting)
            continue;
        auto *second = nearest(first, 1, true);
        if (!second)
            continue;

        auto &a = first.unit.id < second->unit.id ? first : *second;
        auto &b = first.unit.id < second->unit.id ? *second : first;
        bool firstWins;
        if (rules_.firstWins) {
            firstWins = rules_.firstWins(a.unit, b.unit, random);
        } else {
            const auto aStrength = strength(a.unit, a.result.health);
            const auto total = aStrength + strength(b.unit, b.result.health);
            firstWins = random.draw(10'000) * total < 10'000 * aStrength;
        }
        a.winner = b.winner = firstWins ? a.unit.id : b.unit.id;
        a.elapsed = b.elapsed = 0;
        a.engaged = b.engaged = true;
        a.result.phase = b.result.phase = CombatPhase::Fighting;
        a.result.opponent = b.unit.id;
        b.result.opponent = a.unit.id;
        a.result.fightAt = b.result.fightAt = contact(a, b);
        nextEvents_.push_back({CombatEventKind::Engaged, a.unit.id, b.unit.id});
    }
}

void AntCombat::finish(Entry &winner, Entry &loser) {
    const int injury =
        std::min(winner.result.health - 1,
                 std::max(0, loser.unit.stats.attack - winner.unit.stats.defense) / 2);
    winner.result.health -= injury;
    if (injury != 0)
        nextEvents_.push_back({CombatEventKind::Injured, loser.unit.id, winner.unit.id, injury});
    nextEvents_.push_back(
        {CombatEventKind::Defeated, winner.unit.id, loser.unit.id, loser.result.health});
    loser.result.health = 0;
    loser.result.phase = CombatPhase::Defeated;
    winner.result.phase = rules_.recoveryTurns ? CombatPhase::Recovering : CombatPhase::Idle;
    winner.recovery = rules_.recoveryTurns;
    loser.result.opponent.reset();
    winner.result.opponent.reset();
}

void AntCombat::assignDestinations() {
    for (auto &entry : next_) {
        if (!entry.unit.raider || entry.engaged || entry.result.phase != CombatPhase::Idle)
            continue;
        auto target = raids_[sideIndex(entry.unit.side)];
        if (const auto *candidate = nearest(entry, rules_.sightRange, false))
            target = candidate->unit.position;
        if (target) {
            entry.result.phase = CombatPhase::Raiding;
            entry.result.destination = target;
        }
    }
}

} // namespace antcolonysim

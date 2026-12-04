#include "Predator.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <stdexcept>
#include <utility>

namespace antcolonysim {
void Predator::restoreState(PredatorState state) {
    if (state.heading > GridDirection::NorthWest ||
        state.animationFrame >= config_.animationFrames || state.cooldown > config_.captureCooldown)
        throw std::invalid_argument("Invalid restored predator state");
    state_ = state;
    movePhase_ = 0;
    lastPosition_.reset();
}

void Predator::restoreSnapshot(const Snapshot &snapshot) {
    if (snapshot.movePhase >= config_.moveInterval)
        throw std::invalid_argument("Invalid predator movement phase");
    restoreState(snapshot.state);
    movePhase_ = snapshot.movePhase;
    lastPosition_ = snapshot.lastPosition;
}
namespace {

auto separation(GridPoint a, GridPoint b) noexcept {
    const auto dx = a.x < b.x ? std::int64_t{b.x} - a.x : std::int64_t{a.x} - b.x;
    const auto dy = a.y < b.y ? std::int64_t{b.y} - a.y : std::int64_t{a.y} - b.y;
    return std::pair{std::max(dx, dy), dx + dy};
}

const PredatorPrey *nearestPrey(GridPoint position, unsigned radius,
                                std::span<const PredatorPrey> prey) noexcept {
    const PredatorPrey *selected = nullptr;
    auto best = std::pair<std::int64_t, std::int64_t>{radius, std::int64_t{radius} * 2};
    for (const auto &actor : prey) {
        const auto distance = separation(position, actor.position);
        if (distance < best ||
            (distance == best && (selected == nullptr || actor.id < selected->id))) {
            selected = &actor;
            best = distance;
        }
    }
    return selected;
}

} // namespace

Predator::Predator(GridPoint spawn, GridDirection heading, PredatorConfig config)
    : state_{spawn, heading, 0, 0, {}}, config_(config) {
    if (static_cast<std::size_t>(heading) >= clockwiseDirections.size() ||
        config_.moveInterval == 0 || config_.animationFrames == 0 ||
        config_.wanderChance > 0xffffU) {
        throw std::invalid_argument("Invalid predator configuration or heading");
    }
}

std::optional<GridDirection> Predator::chase(GridPoint target, const Passable &passable) const {
    constexpr std::array offsets{0, 1, -1, 2, -2, 3, -3, 4};
    auto best = separation(state_.position, target);
    std::optional<GridDirection> chosen;
    for (const int offset : offsets) {
        const auto heading =
            clockwiseDirections[(static_cast<int>(state_.heading) + offset + 8) % 8];
        const auto next = gridNeighbor(state_.position, heading);
        const auto distance = separation(next, target);
        if (distance < best && passable(next)) {
            chosen = heading;
            best = distance;
        }
    }
    return chosen;
}

std::optional<GridDirection> Predator::wander(const Passable &passable, GameRandom &random) const {
    // The preceding wander gate constrains the shift register's low bits.
    const int start = random.next() >> 13;
    std::optional<GridDirection> backwards;
    for (int offset = 0; offset < static_cast<int>(clockwiseDirections.size()); ++offset) {
        const auto direction = clockwiseDirections[(start + offset) % 8];
        const auto next = gridNeighbor(state_.position, direction);
        if (next == state_.position || !passable(next)) {
            continue;
        }
        if (lastPosition_ == next) {
            backwards = direction;
        } else {
            return direction;
        }
    }
    return backwards;
}

std::optional<std::uint32_t> Predator::captureAt(std::span<const PredatorPrey> prey) noexcept {
    const auto *preyHere = nearestPrey(state_.position, 0, prey);
    if (preyHere == nullptr) {
        return std::nullopt;
    }
    state_.target.reset();
    state_.cooldown = config_.captureCooldown;
    movePhase_ = 0;
    return preyHere->id;
}

std::optional<std::uint32_t> Predator::step(std::span<const PredatorPrey> prey,
                                            const Passable &passable, GameRandom &random) {
    if (state_.cooldown != 0) {
        --state_.cooldown;
        return std::nullopt;
    }
    if (const auto captured = captureAt(prey)) {
        return captured;
    }

    const auto *target = nearestPrey(state_.position, config_.detectionRadius, prey);
    state_.target = target ? std::optional{target->id} : std::nullopt;
    if (++movePhase_ < config_.moveInterval) {
        return std::nullopt;
    }
    movePhase_ = 0;
    auto heading = target ? chase(target->position, passable) : std::nullopt;
    if (!heading && (target || (config_.wanderChance != 0 &&
                                random.draw(static_cast<int>(config_.wanderChance)) == 0))) {
        heading = wander(passable, random);
    }
    if (heading) {
        lastPosition_ = state_.position;
        state_.position = gridNeighbor(state_.position, *heading);
        state_.heading = *heading;
        if (++state_.animationFrame == config_.animationFrames) {
            state_.animationFrame = 0;
        }
        return captureAt(prey);
    }
    return std::nullopt;
}

std::optional<std::uint32_t> pitCapture(std::span<const GridPoint> pits,
                                        std::span<const PredatorPrey> prey) noexcept {
    std::optional<std::uint32_t> captured;
    for (const auto &actor : prey) {
        if ((!captured || actor.id < *captured) &&
            std::ranges::find(pits, actor.position) != pits.end()) {
            captured = actor.id;
        }
    }
    return captured;
}

} // namespace antcolonysim

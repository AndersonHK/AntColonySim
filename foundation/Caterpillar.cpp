#include "Caterpillar.h"
#include <algorithm>
#include <cstdlib>
#include <stdexcept>
#include <utility>

namespace antcolonysim {

Caterpillar::Caterpillar(Body body, GridDirection direction)
    : body_(std::move(body)), direction_(direction) {
    if (body_.empty() || body_.size() > maximumSegments || direction_ > GridDirection::NorthWest)
        throw std::invalid_argument("Invalid caterpillar body or heading");
}

bool Caterpillar::occupies(GridPoint at) const noexcept {
    return alive() && std::ranges::find(body_, at) != body_.end();
}

bool Caterpillar::inReach(GridPoint attacker) const noexcept {
    return alive() && std::ranges::any_of(body_, [&](GridPoint at) {
               return std::max(std::abs(at.x - attacker.x), std::abs(at.y - attacker.y)) <= 1;
           });
}

bool Caterpillar::move(const Clear &clear, GameRandom &random) {
    if (!alive())
        return false;
    const int sway = random.draw(2) ? 1 : -1;
    for (const int offset : {0, sway, -sway, sway * 2, -sway * 2, sway * 3, -sway * 3}) {
        const auto direction = clockwiseDirections[(static_cast<int>(direction_) + offset + 8) % 8];
        const auto next = gridNeighbor(body_.front(), direction);
        if ((occupies(next) && next != body_.back()) || !clear(next))
            continue;
        std::move_backward(body_.begin(), body_.end() - 1, body_.end());
        body_.front() = next;
        direction_ = direction;
        return true;
    }
    return false;
}

bool Caterpillar::strike() noexcept {
    if (!alive())
        return false;
    --health_;
    return true;
}

} // namespace antcolonysim

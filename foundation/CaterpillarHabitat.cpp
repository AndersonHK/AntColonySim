#include "ColonySimulation.h"
#include <algorithm>
#include <cstdlib>
#include <limits>

namespace antcolonysim {
namespace {
bool clearSoil(const SurfaceWorld &world, GridPoint at) {
    return at.x >= 0 && at.x < SurfaceWorld::width && at.y >= 0 && at.y < SurfaceWorld::height &&
           world.tile(at.x, at.y) < 0x10 &&
           (world.life(at.x, at.y) == 0 ||
            world.life(at.x, at.y) == ColonySimulation::caterpillarMarker);
}

int distance(GridPoint a, GridPoint b) {
    return std::max(std::abs(a.x - b.x), std::abs(a.y - b.y));
}
} // namespace

void ColonySimulation::spawnCaterpillar() {
    caterpillarActor_->random = GameRandom(surface_.randomState() ? surface_.randomState() : 1);
    for (int attempt = 0; attempt < 180; ++attempt) {
        const int x = 32 + caterpillarActor_->random.draw(64);
        const int y = 4 + caterpillarActor_->random.draw(56);
        const int stride = caterpillarActor_->random.draw(2) ? 1 : -1;
        Caterpillar::Body body(Caterpillar::segments);
        for (unsigned i = 0; i < body.size(); ++i)
            body[i] = {x - static_cast<int>(i) * stride, y};
        if (!std::ranges::all_of(body, [&](GridPoint point) { return clearSoil(surface_, point); }))
            continue;
        caterpillarActor_->body.emplace(body, stride > 0 ? GridDirection::East : GridDirection::West);
        markCaterpillar(true);
        return;
    }
}

void ColonySimulation::markCaterpillar(bool placed) {
    for (const auto [x, y] : caterpillarActor_->body->body()) {
        if (placed || surface_.life(x, y) == caterpillarMarker)
            surface_.setAnt(x, y, placed ? caterpillarMarker : 0);
    }
}

bool ColonySimulation::targetCaterpillar(GridPoint target) {
    if (!nest_.playerActive() || !caterpillarActor_->body || !caterpillarActor_->body->occupies(target))
        return false;
    interaction_.reset();
    nest_.stop();
    caterpillarActor_->hunted = true;
    return true;
}

bool ColonySimulation::strikeCaterpillar(GridPoint target) {
    if (!caterpillarActor_->body || !caterpillarActor_->body->occupies(target) || !caterpillarActor_->body->strike())
        return false;
    if (caterpillarActor_->body->alive())
        return true;
    markCaterpillar(false);
    for (const auto [x, y] : caterpillarActor_->body->body())
        for (int piece = 0; piece < 4; ++piece) {
            if (!surface_.putFood(x, y))
                break;
        }
    if (caterpillarActor_->hunted)
        nest_.stop();
    caterpillarActor_->hunted = false;
    return true;
}

void ColonySimulation::advanceCaterpillar() {
    // A regenerated Full Game patch first gets a caterpillar during the outdoor creature update.
    if (!caterpillarActor_->body && mode_ == GameMode::Full && !surface_.house())
        spawnCaterpillar();
    if (!caterpillar())
        return;
    auto &animal = *caterpillarActor_->body;
    if (caterpillarActor_->hunted && !fightingPlayer()) {
        const auto ant = nest_.yellow();
        const GridPoint from{ant.x, ant.y};
        if (!ant.underground && animal.inReach(from)) {
            nest_.stop();
            if (!(turns_ & 7))
                strikeCaterpillar(animal.body().front());
        } else if (!nest_.hasOrder() || !(turns_ & 7)) {
            std::optional<GridPoint> target;
            int best = std::numeric_limits<int>::max();
            for (const auto cell : animal.body())
                for (const auto direction : clockwiseDirections) {
                    const auto at = gridNeighbor(cell, direction);
                    if (at.x < 0 || at.x >= SurfaceWorld::width || at.y < 0 ||
                        at.y >= SurfaceWorld::height || surface_.life(at.x, at.y) ||
                        surface_.tile(at.x, at.y) >= 0x50)
                        continue;
                    const auto travel = distance(from, at);
                    if (travel < best) {
                        best = travel;
                        target = at;
                    }
                }
            if (target)
                nest_.commandInView(target->x, target->y, false, false, ant.colony);
        }
    }
    if (!animal.alive())
        return;
    if (!(turns_ & 15)) {
        for (const auto &group : colonies_) {
            if (std::ranges::any_of(group.ants, [&](const Worker &ant) {
                    return !ant.inside && ant.caste == 0x30 && animal.inReach(ant.at);
                }))
                strikeCaterpillar(animal.body().front());
            if (!animal.alive())
                return;
        }
    }
    if (turns_ % 6 != 0)
        return;
    const auto oldBody = animal.body();
    if (animal.move([&](GridPoint point) { return clearSoil(surface_, point); },
                    caterpillarActor_->random)) {
        for (const auto [x, y] : oldBody)
            if (surface_.life(x, y) == caterpillarMarker)
                surface_.setAnt(x, y, 0);
        markCaterpillar(true);
    }
}

} // namespace antcolonysim

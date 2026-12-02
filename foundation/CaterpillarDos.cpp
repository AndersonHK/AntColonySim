#include "ColonySimulation.h"
#include "CaterpillarTiles.h"
#include "DosSimSave.h"

#include <algorithm>
#include <cstdlib>
#include <stdexcept>
#include <utility>

namespace antcolonysim {
namespace {
constexpr std::array headings{GridDirection::North, GridDirection::East, GridDirection::South,
                              GridDirection::West};

bool inYard(GridPoint at) {
    return at.x >= 0 && at.x < SurfaceWorld::width && at.y >= 0 && at.y < SurfaceWorld::height;
}

GridPoint trailStep(GridPoint at, int direction) {
    return gridNeighbor(at, headings[(direction + 2) % 4]);
}

std::size_t backupSlot(GridPoint at, int direction) {
    return static_cast<std::size_t>(((direction & 1) ? at.x : at.y) % 6);
}

std::size_t mapSlot(GridPoint at) {
    return static_cast<std::size_t>(at.x * SurfaceWorld::height + at.y);
}
} // namespace

void ColonySimulation::readDosCaterpillar(const DosSimSave &save) {
    caterpillarActor_->body.reset();
    caterpillarActor_->hunted = false;
    const int active = save.get("PillarState");
    if (!active)
        return;
    const int direction = save.get("PillDir");
    const int phase = save.get("PillarSeg");
    const GridPoint head{save.get("PillarX"), save.get("PillarY")};
    if (active != 1 || direction < 0 || direction >= 4 || phase < 1 || phase > 5 || head.x < -6 ||
        head.x > SurfaceWorld::width + 6 || head.y < -6 || head.y > SurfaceWorld::height + 6)
        throw std::runtime_error("The DOS caterpillar state is outside its saved bounds");

    Caterpillar::Body longest, run;
    const auto player = nest_.yellow();
    auto at = head;
    for (unsigned segment = 0; segment < Caterpillar::maximumSegments;
         ++segment, at = trailStep(at, direction)) {
        if (!inYard(at) || !caterpillarTiles::decode(surface_.tile(at.x, at.y))) {
            run.clear();
            continue;
        }
        const auto backing = save.get("PillarMap", backupSlot(at, direction));
        if (backing < 0 || backing > 255 || caterpillarTiles::decode(backing))
            throw std::runtime_error("The DOS caterpillar has invalid backing terrain");
        surface_.restoreDosGround(at.x, at.y, static_cast<std::uint8_t>(backing));
        const bool controlled =
            nest_.playerActive() && !player.underground && at == GridPoint{player.x, player.y};
        if (controlled || surface_.life(at.x, at.y)) {
            run.clear();
            continue;
        }
        run.push_back(at);
        if (run.size() > longest.size())
            longest = run;
    }
    if (!save.get("TERRAINset"))
        for (int x = 0; x < SurfaceWorld::width; ++x)
            for (int y = 0; y < SurfaceWorld::height; ++y)
                if (caterpillarTiles::decode(surface_.tile(x, y)))
                    throw std::runtime_error("The DOS caterpillar has disconnected map art");
    if (!longest.empty()) {
        caterpillarActor_->body.emplace(std::move(longest), headings[direction]);
        markCaterpillar(true);
    }
}

void ColonySimulation::writeDosCaterpillar(DosSimSave &save) const {
    const auto *animal = caterpillar();
    Caterpillar::Body body;
    int selected = 0;
    if (animal) {
        const auto head = animal->body().front();
        const auto heading = static_cast<int>(animal->heading());
        int bestOverlap = 0, bestTurn = 9;
        for (int direction = 0; direction < 4; ++direction) {
            Caterpillar::Body candidate;
            int overlap = 0;
            auto at = head;
            for (std::size_t i = 0; i < animal->body().size(); ++i, at = trailStep(at, direction)) {
                if (!inYard(at))
                    break;
                const bool onBody = animal->occupies(at);
                const auto occupant = surface_.life(at.x, at.y);
                if ((occupant && occupant != caterpillarMarker) ||
                    (!onBody && surface_.tile(at.x, at.y) >= 0x10))
                    break;
                candidate.push_back(at);
                overlap += onBody;
            }
            const int difference = std::abs(heading - static_cast<int>(headings[direction]));
            const int turn = std::min(difference, 8 - difference);
            if (candidate.size() > body.size() ||
                (candidate.size() == body.size() &&
                 (overlap > bestOverlap || (overlap == bestOverlap && turn < bestTurn)))) {
                body = std::move(candidate);
                selected = direction;
                bestOverlap = overlap;
                bestTurn = turn;
            }
        }
    }
    if (body.empty()) {
        for (const auto field : {"PillarState", "PillarX", "PillarY", "PillarSeg", "PillDir"})
            save.set(field, 0);
        std::ranges::fill(save.record("PillarMap"), std::uint8_t{0});
        return;
    }

    const auto map = save.record("MapA");
    const auto head = body.front();
    const int priorPhase = save.get("PillarSeg");
    const bool unchangedHead = save.get("PillarState") == 1 && save.get("PillDir") == selected &&
                               save.get("PillarX") == head.x && save.get("PillarY") == head.y;
    int phase = 4;
    if (body.size() == Caterpillar::maximumSegments)
        phase = 5;
    else if (unchangedHead && priorPhase >= 1 && priorPhase <= 4)
        phase = priorPhase;
    save.set("PillarState", 1);
    save.set("PillarX", head.x);
    save.set("PillarY", head.y);
    save.set("PillDir", selected);
    save.set("PillarSeg", phase);
    std::ranges::fill(save.record("PillarMap"), std::uint8_t{0});
    auto at = head;
    for (unsigned i = 0; i < Caterpillar::maximumSegments; ++i, at = trailStep(at, selected)) {
        if (!inYard(at))
            continue;
        auto &tile = map[mapSlot(at)];
        save.set("PillarMap", tile, backupSlot(at, selected));
        if (i < body.size()) {
            // Phase five follows a head advance and has body art along the trail.
            const bool tip = phase < 5 && i == static_cast<unsigned>(phase);
            tile = caterpillarTiles::encode(caterpillarTiles::segment(body, headings[selected], i, tip));
        }
    }
}

} // namespace antcolonysim

#include "YardLife.h"
#include "LocalTables.h"
#include "ColonySimulation.h"
#include <algorithm>
#include <cstdlib>
namespace antcolonysim {
namespace {
GridPoint yardPatch(GridPoint p) {
    return {std::clamp((p.x + p.y - 200) / 28, 0, 11), std::clamp((p.y - 38) / 10, 0, 15)};
}
void move(GridPoint &p, GridPoint d) {
    p.x += d.x;
    p.y += d.y;
}

YardActorData fallbackActorData() {
    YardActorData data{};
    data.start = {{154, 70}, {256, 140}, {268, 30}, 1, 8, 0, 4, 2, 1};
    data.route = {{4, 11}, {4, 6}, {150, 154}, {4, 12}, 0, 0, 160, 12,
                  {YardActivity::Walk, YardActivity::SeekShelter, YardActivity::Walk,
                   YardActivity::SeekShelter, YardActivity::Walk, YardActivity::Walk,
                   YardActivity::SeekShelter}};
    data.doors = {38, -1, 0, -1, 0, {-1, -1, -1, -1}};
    data.art.parkedMower = {112, 178};
    data.art.saleSign = {160, 178};
    data.art.mowerPicture = 8800;
    data.art.salePicture = 1260;
    data.childStride = {{{3, -3}, {5, 0}, {-3, 3}, {-5, 0}}};
    data.dogStride = {{{2, -2}, {3, 0}, {-2, 2}, {-3, 0}, {}, {}}};
    return data;
}
} // namespace

YardLife::YardLife(std::uint16_t seed, std::optional<YardActorData> data,
                   std::optional<GridPoint> swarmAnchor)
    : actorData_(data ? *data : fallbackActorData()),
      swarmAnchor_(swarmAnchor.value_or(GridPoint{172, 44})), importedActors_(data.has_value()),
      random_(seed), weather_(seed ? seed : 1), rainLocations_(seed),
      human_(actorData_.start.child), humanDir_(actorData_.start.childFacing),
      humanTurn_(actorData_.start.childDelay), lastMow_{-1, -1} {
    dog_.at = actorData_.start.dog;
    dog_.direction = actorData_.start.dogFacing;
    dog_.turnDelay = actorData_.start.dogDelay;
    cat_.at = actorData_.start.cat;
    cat_.direction = actorData_.start.catFacing;
    bird_.frame = actorData_.start.birdFrame;
}

void YardLife::resetPatch() noexcept {
    waterTable_ = 64;
    wetTiles_.fill(0);
    drops_.fill({});
    clearImportedRain_ = false;
    foot_.reset();
    footPatch_.reset();
}

int YardLife::surfaceTile(int x, int y, int original) const noexcept {
    if (original >= 14 || x < 0 || x >= 128 || y < 0 || y >= 64)
        return original;
    const auto tile = wetTiles_[y * 128 + x];
    return tile ? tile : original;
}

bool YardLife::advanceRain(bool indoor, SurfaceWorld *surface, ColonySimulation *colony) {
    if (clearImportedRain_) {
        clearImportedRain_ = false;
        wetTiles_.fill(0);
        drops_.fill({});
    }
    if (indoor) {
        if (rainTurns_ || waterTable_ != 64) {
            rainTurns_ = 0;
            resetPatch();
            colony->setFloodDepth(64);
        }
        return false;
    }
    if (!rainTurns_ && rainLocations_.next() % 32 == 0 && rainLocations_.next() % 128 == 0)
        rainTurns_ = 150 + weather_.draw(150);
    if (rainTurns_) {
        if (weather_.draw(50) == 0)
            ++rainSounds_;
        if (weather_.draw(10) == 0 && waterTable_ > 4) {
            --waterTable_;
            if (colony)
                colony->setFloodDepth(waterTable_);
        }
        const auto clearGround = [&](const Drop &at) { return !surface || surface->tile(at.x, at.y) < 14; };
        for (auto &d : drops_) {
            if (d.frame >= 0 && d.frame < 3 && clearGround(d))
                ++d.frame;
            else {
                if (d.frame >= 0)
                    wetTiles_[d.y * 128 + d.x] = 0;
                d = {rainLocations_.next() % 128, rainLocations_.next() % 64, -1};
                if (!clearGround(d))
                    continue;
                d.frame = 0;
                if (colony)
                    colony->wetSurfaceCell({d.x, d.y});
            }
            wetTiles_[d.y * 128 + d.x] = static_cast<std::uint8_t>(0x74 + d.frame);
        }
        if (!--rainTurns_) {
            wetTiles_.fill(0);
            drops_.fill({});
        }
        return true;
    }
    if (waterTable_ < 64 && weather_.draw(10) == 0) {
        ++waterTable_;
        if (colony)
            colony->setFloodDepth(waterTable_);
    }
    return false;
}

int YardLife::mowDirection(GridPoint p) {
    constexpr std::array<GridPoint, 4> adjacent{{{0, -1}, {1, 0}, {0, 1}, {-1, 0}}};
    for (int d = 3; d >= 0; --d) {
        auto q = p;
        move(q, adjacent[d]);
        if (!YardCampaign::contains(q.x, q.y))
            continue;
        const unsigned bit = 1u << q.y;
        if (grass_[q.x] & bit) {
            grass_[q.x] &= ~bit;
            return d;
        }
    }
    if (p.x == YardCampaign::width - 1)
        return 0;
    if (p.y == YardCampaign::height - 1)
        return 1;
    if (p.y == 0) {
        outdoor_ = actorData_.route.next.lawnEdge;
        return 2;
    }
    return turn_ & 3;
}

void YardLife::advanceOutdoorItinerary(GridPoint at, GameMode mode) {
    const auto &route = actorData_.route;
    const auto starts = [&](int chance) { return chance > 0 && random_.draw(chance) == 0; };
    switch (outdoor_) {
    case Outdoor::Hidden:
        return;
    case Outdoor::Walk:
        if (starts(route.mowChance))
            outdoor_ = route.next.mowRequested;
        else if (starts(route.shelterChance) || raining() || mode == GameMode::Tutorial ||
                 mode == GameMode::Experimental)
            outdoor_ = route.next.shelterRequested;
        return;
    case Outdoor::CutGrass:
        if (starts(route.parkChance))
            outdoor_ = route.next.lawnFinished;
        lastMow_ = at;
        return;
    case Outdoor::FetchMower:
    case Outdoor::ParkMower:
    case Outdoor::SeekShelter:
        break;
    }

    const auto destination = outdoor_ == Outdoor::SeekShelter ? route.porch : route.garage;
    if (at.y != destination.y) {
        humanDir_ = at.y < destination.y ? 2 : 0;
        return;
    }
    if (at.x > destination.x) {
        humanDir_ = 3;
        return;
    }
    if (outdoor_ == Outdoor::FetchMower) {
        outdoor_ = route.next.mowerReached;
        mowing_ = outdoor_ == Outdoor::CutGrass;
        if (!mowing_) return;
        grass_.fill(65535);
        std::fill_n(grass_.begin(), route.garage.x, 0);
        humanDir_ = 2;
        human_ = route.mowingStart;
        lastMow_ = route.firstCut;
        return;
    }
    outdoor_ = outdoor_ == Outdoor::ParkMower ? route.next.garageReached : route.next.porchReached;
    mowing_ = false;
}

bool YardLife::advanceHuman(std::optional<GridPoint> current, GameMode mode) {
    const auto &art = localTables().yard;
    if (sold_) {
        foot_.reset();
        footPatch_.reset();
        return false;
    }
    const auto &doors = actorData_.doors;
    const bool inside = node_ < doors.yardNode;
    if (inside) {
        const int sequenceCount = static_cast<int>(art.sequences.size());
        if (node_ < sequenceCount && ++nodeFrame_ >= art.sequences[node_].count) {
            const auto branch = random_.draw(3);
            node_ = (branch == 0 ? art.nodeNext0 : branch == 1 ? art.nodeNext1 : art.nodeNext2)[node_];
            nodeFrame_ = 0;
        }
        if (node_ < sequenceCount) {
            const auto p = art.poses[art.sequences[node_].first + nodeFrame_];
            human_ = {p.x, p.y};
            humanFrame_ = p.frame;
        } else if (const int i = node_ - 30; i >= 0 && i < static_cast<int>(art.outF.size())) {
            human_ = {art.outX[i], art.outY[i]};
            humanFrame_ = art.outF[i];
            if (art.outChance[i] && !random_.draw(art.outChance[i])) {
                node_ = art.outNext[i];
                nodeFrame_ = 0;
            }
        }
        const bool outside = node_ >= doors.yardNode ||
                             (node_ == doors.exitNode && nodeFrame_ >= doors.exitVisibleFrom) ||
                             (node_ == doors.entranceNode && nodeFrame_ < doors.entranceVisibleUntil);
        outdoor_ = outside ? Outdoor::Walk : Outdoor::Hidden;
        if (node_ >= doors.yardNode)
            humanDir_ = 1;
        else
            humanDir_ = humanFrame_ >= 0 && humanFrame_ < 12 ? art.frameDir[humanFrame_] : 2;
    } else {
        if (foot_ && (turn_ & 3))
            return false;
        const auto p = yardPatch(human_);
        if (mowing_ && p != lastMow_)
            humanDir_ = mowDirection(p);
        else if (!mowing_ && --humanTurn_ < 0) {
            humanDir_ = (humanDir_ + 3 + random_.draw(3)) & 3;
            humanTurn_ = 4;
        }
        advanceOutdoorItinerary(p, mode);
        humanFrame_ = 3 * humanDir_ + art.stepAnim[turn_ & 3];
        if (mowing_ || !stand_) {
            if (mowing_)
                humanFrame_ += 100;
            else if (!random_.draw(32))
                stand_ = actorData_.route.standDelay;
            move(human_, actorData_.childStride[humanDir_]);
        } else {
            --stand_;
            humanFrame_ = 20 + humanDir_;
        }
        const auto at = yardPatch(human_);
        if (!mowing_) {
            if (at.y < 1)
                humanDir_ = 2;
            else if (at.y > 14)
                humanDir_ = 0;
            const auto porch = actorData_.route.porch;
            if (at.x >= YardCampaign::width - 1)
                humanDir_ = 3;
            else if (at.y < porch.y && at.x <= porch.x)
                humanDir_ = 1;
            else if (at.y >= porch.y && at.x < porch.x) {
                humanDir_ = 0;
                if (at.y == porch.y && doors.entranceNode >= 0)
                    node_ = doors.entranceNode;
            }
        }
    }
    foot_.reset();
    footPatch_.reset();
    leftFoot_ = !leftFoot_;
    if (!importedActors_)
        return false;
    const auto at = yardPatch(human_);
    if (current && at != *current)
        return false;
    const int room = at.x * YardCampaign::height + at.y;
    if (inside && (humanFrame_ < 0 ||
                   std::ranges::find(doors.safeRooms, room) != doors.safeRooms.end()))
        return false;
    const int x = (((human_.x + human_.y - 200) % 28) * 4 + 6) & 127,
              y = (((human_.y - 38) % 10 + 1) * 6) & 63;
    foot_ = GridPoint{x + (humanDir_ % 2 ? 0
                           : leftFoot_   ? 6
                                         : -6),
                      y + (humanDir_ % 2 ? (leftFoot_ ? 6 : -6) : 0)};
    footPatch_ = at;
    if (mowing_)
        mowerAt_ = {x + art.footDx[humanDir_], y + art.footDy[humanDir_]};
    return mode != GameMode::Tutorial;
}

void YardLife::applyFoot(GridPoint patch, ColonySimulation &colony) const {
    if (const auto foot = this->foot(patch)) {
        const int width = humanDir_ % 2 ? 16 : 6, height = humanDir_ % 2 ? 6 : 16;
        colony.strikeSurface({foot->x, foot->y, width, height}, HazardCause::Foot);
        if (mowing_)
            colony.strikeSurface({mowerAt_.x, mowerAt_.y, width, height}, HazardCause::Mower);
    }
}

void YardLife::Cat::step(unsigned turn, const Dog &dog, bool humanOutside, GameRandom &random,
                        const YardActorData::Start &start) {
    switch (motion) {
    case Motion::Absent:
        if (turn >= nextArrival) {
            if (!random.draw(16)) {
                *this = Cat{};
                at = start.cat;
                direction = start.catFacing;
                motion = Motion::Patrol;
            }
            nextArrival = turn + 29;
        }
        return;
    case Motion::Watch:
        cycle += 2;
        frame = frame == 11 ? 12 : 11;
        if (cycle > 30) {
            motion = Motion::Patrol;
            cycle = 0;
            frame = direction == 2 ? 0 : 3;
        }
        return;
    case Motion::Flee:
        ++cycle;
        if (++frame >= 30) {
            motion = Motion::Absent;
            nextArrival = turn + 88;
        }
        return;
    case Motion::Patrol:
        break;
    }

    ++cycle;
    const int targetX = at.x + (direction == 2 ? 4 : -4);
    const bool turned = !random.draw(16) || targetX < start.cat.x || targetX > 495;
    if (turned)
        direction = 8 - direction;
    else
        at.x = targetX;
    const int firstFrame = direction == 2 ? 1 : 4;
    frame = firstFrame + int(!turned && frame == firstFrame);

    if (cycle > 100 && dog.direction == 2 && !humanOutside && !random.draw(16)) {
        motion = Motion::Watch;
        frame = 10;
        cycle = 0;
        return;
    }
    const std::int64_t dx = at.x - dog.at.x;
    const std::int64_t dy = at.y - dog.at.y;
    if (cycle > 50 && dx * dx + dy * dy <= 2400) {
        motion = Motion::Flee;
        frame = 20;
    }
}

void YardLife::Dog::step(unsigned turn, GridPoint human, bool humanInside, bool catActive,
                        GameRandom &random, const YardTables &art,
                        const std::array<GridPoint, 6> &stride) {
    if (--turnDelay < 0) {
        const auto p = yardPatch(at);
        const auto target = yardPatch(human);
        if (catActive) {
            direction = p.x < 5 ? 1 : p.x > 8 ? 3 : p.y > 0 ? 0 : turn & 3;
        } else if (humanInside) {
            direction = (direction + 3 + random.draw(3)) & 3;
        } else {
            const GridPoint distance{target.x - p.x, target.y - p.y};
            if (std::abs(distance.x) < 2 && std::abs(distance.y) < 2)
                direction = turn & 3;
            else
                direction = distance.y > 0 ? 2 : distance.y < -1 ? 0 : distance.x > 0 ? 1 : 3;
        }
        turnDelay = 4;
    }
    if (direction == 1 && !random.draw(10)) {
        direction = 4 + random.draw(2);
        turnDelay = 6;
    }
    frame = direction < 4 ? 3 * direction + art.stepAnim[turn & 3]
                          : 100 + (direction - 4) * 2 + int(turn & 1);
    move(at, stride[direction]);
    const auto landing = yardPatch(at);
    if (landing.x < 4 || landing.x > 10)
        direction = landing.x < 4 ? 1 : 3;
    else if (landing.y < 1 || landing.y > 14)
        direction = landing.y < 1 ? 2 : 0;
}

void YardLife::Bird::locateTarget(GridPoint swarmAnchor, std::optional<GridPoint> fallback) noexcept {
    const int vertical = goal.y - swarmAnchor.y;
    const int row = vertical / 10;
    const int horizontal = goal.x - swarmAnchor.x + row * 10;
    const int column = horizontal / 28;
    const bool namedPatch = vertical % 10 == 0 && horizontal % 28 == 0 &&
                            YardCampaign::contains(column, row);
    targetPatch = namedPatch ? std::optional{GridPoint{column, row}} : fallback;
}

void YardLife::Bird::step(unsigned turn, std::optional<GridPoint> swarmSite, GridPoint swarmAnchor,
                         YardCampaign &yard, GameRandom &random) {
    if (!active()) {
        if (turn >= nextArrival) {
            nextArrival = turn + 20;
            if (swarmSite && !random.draw(2)) {
                at = {0, random.draw(64) + 4};
                goal = {swarmSite->x * 28 - swarmSite->y * 10 + swarmAnchor.x,
                        swarmSite->y * 10 + swarmAnchor.y};
                targetPatch = swarmSite;
                flight = Flight::Approach;
            }
        }
        return;
    }
    const bool approaching = flight == Flight::Approach;
    const GridPoint stride = approaching ? GridPoint{16, std::clamp(goal.y - at.y, -4, 4)}
                                         : GridPoint{8, -8};
    move(at, stride);
    frame ^= 1;
    if (at.x > 511 || at.y < 0 || at.y > 255) {
        flight = Flight::Absent;
        nextArrival = turn + 30;
        targetPatch.reset();
    } else if (approaching && at.x >= goal.x && std::abs(at.y - goal.y) <= 4) {
        yard.birdTakesQueens(targetPatch.value_or(yard.current()));
        flight = Flight::Depart;
    }
}

void YardLife::advancePets(std::optional<GridPoint> swarmSite, YardCampaign &yard) {
    cat_.step(turn_, dog_, outdoor_ != Outdoor::Hidden, random_, actorData_.start);
    if (!sold_)
        dog_.step(turn_, human_, node_ < actorData_.doors.yardNode, cat_.active(), random_,
                  localTables().yard, actorData_.dogStride);
    bird_.step(turn_, swarmSite, swarmAnchor_, yard, random_);
}

void YardLife::step(GridPoint patch, GameMode mode, bool sold, bool indoor, SurfaceWorld &world,
                    ColonySimulation &colony, YardCampaign &yard) {
    sold_ = sold;
    if (advanceHuman(patch, mode))
        applyFoot(patch, colony);
    advancePets(patch.x >= 5 && yard.hasSwarm() ? std::optional{patch} : std::nullopt, yard);
    advanceRain(indoor, &world, &colony);
    ++turn_;
}

YardLife::TurnEffects YardLife::stepFull(YardCampaign &yard) {
    sold_ = yard.houseSold();
    const bool footStrike = advanceHuman(std::nullopt, GameMode::Full);
    advancePets(yard.firstSwarmSite(), yard);
    const bool fallingRain = advanceRain(false, nullptr, nullptr);
    ++turn_;
    return {fallingRain, footStrike};
}

void YardLife::applyPatchEffects(GridPoint patch, TurnEffects effects, SurfaceWorld &surface,
                                ColonySimulation &colony) const {
    if (effects.footStrike)
        applyFoot(patch, colony);
    if (surface.house())
        return;
    colony.setFloodDepth(waterTable_);
    if (effects.fallingRain)
        for (const auto &drop : drops_)
            if (drop.frame == 0 && surface.tile(drop.x, drop.y) < 14)
                colony.wetSurfaceCell({drop.x, drop.y});
}
std::array<YardSprite, 6> YardLife::sprites(bool house) const {
    std::array<YardSprite, 6> out{};
    const auto offset = [](GridPoint p, int dx, int dy) { return GridPoint{p.x + dx, p.y + dy}; };
    const auto &o = localTables().yard.offsets;
    if (!sold_ && humanFrame_ >= 0 && (house || outdoor_ != Outdoor::Hidden)) {
        auto at = human_;
        if (humanFrame_ < 12)
            at = offset(at, o[humanFrame_], o[12 + humanFrame_]);
        else if (humanFrame_ < 24)
            at = offset(at, o[humanFrame_ + 4], o[12 + humanFrame_ - 4]);
        else if (humanFrame_ >= 100 && humanFrame_ < 112)
            at = offset(at, o[humanFrame_ - 68], o[12 + humanFrame_ - 68]);
        out[0] = {at, 8000 + humanFrame_};
    }
    if (!sold_) {
        const int frame = dog_.frame;
        auto at = dog_.at;
        if (frame < 12)
            at = offset(at, o[56 + frame], o[68 + frame]);
        else
            at = offset(at, o[frame - 20], o[frame - 16]);
        out[1] = {at, 8500 + frame};
    }
    if (cat_.active()) {
        const int frame = cat_.frame;
        auto at = cat_.at;
        if (frame >= 10 && frame < 20)
            at = offset(at, o[78 + frame], o[82 + frame]);
        else if (frame >= 20)
            at = offset(at, o[76 + frame], o[86 + frame]);
        out[2] = {at, 1300 + frame};
    }
    if (bird_.active())
        out[3] = {bird_.at, 1250 + bird_.frame};
    const auto &appearance = actorData_.art;
    if (!mowing_) {
        out[4] = {appearance.parkedMower, appearance.mowerPicture};
    } else {
        for (std::size_t i = 0; i < appearance.workingMower.size(); ++i) {
            const auto &pose = appearance.workingMower[i];
            if (humanFrame_ >= pose.firstFrame && humanFrame_ < pose.firstFrame + pose.count) {
                out[4] = {offset(human_, pose.offset.x, pose.offset.y),
                          appearance.mowerPicture + static_cast<int>(i) + 1};
                break;
            }
        }
    }
    if (!house && sold_)
        out[5] = {appearance.saleSign, appearance.salePicture};
    return out;
}
} // namespace antcolonysim

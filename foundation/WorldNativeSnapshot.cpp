#include "NativeSnapshot.h"

#include "LocalTables.h"
#include "Nest.h"
#include "Scenario.h"
#include "SimulationClock.h"
#include "SurfaceWorld.h"
#include "YardLife.h"

#include <algorithm>

namespace antcolonysim {
namespace {

template <class Grid> void writeGrid(SnapshotWriter &writer, const Grid &grid) {
    for (const auto &column : grid)
        writer.bytes(column);
}

template <class Grid> void readGrid(SnapshotReader &reader, Grid &grid) {
    for (auto &column : grid)
        std::ranges::copy(reader.bytes(column.size()), column.begin());
}

bool onGrid(GridPoint point, int width, int height) noexcept {
    return point.x >= 0 && point.x < width && point.y >= 0 && point.y < height;
}

int readBounded(SnapshotReader &reader, int minimum, int maximum, const char *error) {
    const int value = reader.i32();
    if (value < minimum || value > maximum)
        throw SnapshotError(error);
    return value;
}

void writeOptionalPoint(SnapshotWriter &writer, const std::optional<GridPoint> &point) {
    writer.boolean(point.has_value());
    if (point)
        writer.point(*point);
}

std::optional<GridPoint> readOptionalPoint(SnapshotReader &reader) {
    if (reader.boolean())
        return reader.point();
    return std::nullopt;
}

void writeYardActorData(SnapshotWriter &writer, const YardActorData &data) {
    const auto &start = data.start;
    writer.point(start.child);
    writer.point(start.dog);
    writer.point(start.cat);
    for (int value : {start.childFacing, start.childDelay, start.dogFacing, start.dogDelay,
                      start.catFacing, start.birdFrame})
        writer.i32(value);

    const auto &route = data.route;
    writer.point(route.garage);
    writer.point(route.porch);
    writer.point(route.mowingStart);
    writer.point(route.firstCut);
    for (int value : {route.mowChance, route.shelterChance, route.parkChance, route.standDelay})
        writer.i32(value);
    const auto &next = route.next;
    for (auto activity : {next.mowRequested, next.shelterRequested, next.mowerReached, next.lawnFinished,
                          next.garageReached, next.porchReached, next.lawnEdge})
        writer.enumeration(activity);

    const auto &doors = data.doors;
    for (int value : {doors.yardNode, doors.exitNode, doors.exitVisibleFrom, doors.entranceNode,
                      doors.entranceVisibleUntil})
        writer.i32(value);
    for (int room : doors.safeRooms)
        writer.i32(room);

    const auto &art = data.art;
    writer.point(art.parkedMower);
    writer.point(art.saleSign);
    writer.i32(art.mowerPicture);
    writer.i32(art.salePicture);
    for (const auto &pose : art.workingMower) {
        writer.i32(pose.firstFrame);
        writer.i32(pose.count);
        writer.point(pose.offset);
    }
    for (const auto &stride : data.childStride)
        writer.point(stride);
    for (const auto &stride : data.dogStride)
        writer.point(stride);
}

YardActorData readYardActorData(SnapshotReader &reader) {
    YardActorData data{};
    data.start = {reader.point(), reader.point(), reader.point(), reader.i32(), reader.i32(), reader.i32(),
                  reader.i32(), reader.i32(), reader.i32()};
    const auto activity = [&] { return reader.enumeration(YardActivity::SeekShelter); };
    data.route = {reader.point(), reader.point(), reader.point(), reader.point(), reader.i32(), reader.i32(),
                  reader.i32(), reader.i32(), {activity(), activity(), activity(), activity(), activity(),
                                               activity(), activity()}};
    data.doors = {reader.i32(), reader.i32(), reader.i32(), reader.i32(), reader.i32(),
                  {reader.i32(), reader.i32(), reader.i32(), reader.i32()}};
    auto &art = data.art;
    art.parkedMower = reader.point();
    art.saleSign = reader.point();
    art.mowerPicture = reader.i32();
    art.salePicture = reader.i32();
    for (auto &pose : art.workingMower)
        pose = {reader.i32(), reader.i32(), reader.point()};
    for (auto &stride : data.childStride)
        stride = reader.point();
    for (auto &stride : data.dogStride)
        stride = reader.point();

    // The built-in fallback has no doorway poses or working mower art.
    if (!validYardActorData(data, true))
        throw SnapshotError("Invalid native yard actor rules");
    return data;
}

// Actor sprites can move past the yard boundaries. Leave headroom for stride,
// projection and relative-distance arithmetic when loading their positions.
GridPoint readActorPosition(SnapshotReader &reader) {
    constexpr int limit = 1 << 28;
    const auto point = reader.point();
    if (point.x < -limit || point.x > limit || point.y < -limit || point.y > limit)
        throw SnapshotError("Invalid native yard actor position");
    return point;
}

} // namespace

void SurfaceWorld::writeSnapshot(SnapshotWriter &writer) const {
    writeGrid(writer, ground_);
    writeGrid(writer, life_);
    writeGrid(writer, brood_);
    writeGrid(writer, barrierUnderlay_);
    for (const auto &bug : bugs_) {
        writer.point({bug.position.x, bug.position.y});
        writer.i32(bug.direction);
        writer.u8(bug.ground);
    }
    for (const auto &side : entrances_) {
        for (const auto &entrance : side)
            writer.point(entrance);
    }
    for (const int column : lastEntranceColumns_)
        writer.i32(column);
    writer.u16(random_.state());
    writer.i32(foodUnits_);
    writer.u32(terrainRevision_);
    writer.boolean(house_);
    writer.i32(dropDirection_);
}

void SurfaceWorld::readSnapshot(SnapshotReader &reader) {
    readGrid(reader, ground_);
    readGrid(reader, life_);
    readGrid(reader, brood_);
    readGrid(reader, barrierUnderlay_);
    for (auto &bug : bugs_) {
        const auto point = reader.point();
        if (!onGrid(point, width, height))
            throw SnapshotError("Invalid native sow bug position");
        bug.position = {point.x, point.y};
        bug.direction = readBounded(reader, 0, 7, "Invalid native sow bug direction");
        bug.ground = reader.u8();
    }
    for (auto &side : entrances_) {
        for (auto &entrance : side) {
            entrance = reader.point();
            if (!onGrid(entrance, width, height))
                throw SnapshotError("Invalid native surface entrance");
        }
    }
    for (auto &column : lastEntranceColumns_)
        column = readBounded(reader, 0, nestColumns - 1, "Invalid native surface entrance column");
    random_ = GameRandom(reader.u16());
    foodUnits_ = reader.i32();
    terrainRevision_ = reader.u32();
    house_ = reader.boolean();
    dropDirection_ = readBounded(reader, 0, 3, "Invalid native food drop direction");
}

void Nest::writeSnapshot(SnapshotWriter &writer) const {
    for (const auto *room : {&black_, &red_}) {
        writeGrid(writer, room->ground);
        writeGrid(writer, room->life);
        writeGrid(writer, room->brood);
        writeGrid(writer, room->foodUnderlay);
        writeGrid(writer, room->firstDig);
        writer.i32(room->foodUnits);
        writer.i32(room->excavated);
    }
    for (const auto *pose : {&yellow_, &birthplace_}) {
        writer.point({pose->x, pose->y});
        writer.i32(pose->direction);
        writer.enumeration(pose->colony);
        writer.boolean(pose->underground);
    }
    writer.enumeration(controlledCaste_);
    writer.boolean(carryingSoil_);
    writer.boolean(carriedEgg_.has_value());
    if (carriedEgg_) {
        writer.enumeration(carriedEgg_->side);
        writer.i32(carriedEgg_->stage);
    }
    writer.i32(controlledEggStage_);
    body_.writeSnapshot(writer);
    writer.u32(yellowMealSurplus_);
    writer.u32(hungerSetpoint_);
    writer.boolean(playerNestMeal_);
    writer.boolean(playerActive_);
    writer.i32(waterTable_);

    writer.boolean(command_.has_value());
    if (command_) {
        const auto &command = *command_;
        writer.point({command.target.x, command.target.y});
        writer.enumeration(command.action);
        writer.point({command.last.x, command.last.y});
        writer.i32(command.stepsAround);
        writer.i32(command.searchDirection);
        writer.i32(command.rotation);
        writer.u32(command.blockedTicks);
        writer.boolean(command.diggingTarget.has_value());
        if (command.diggingTarget)
            writer.point({command.diggingTarget->x, command.diggingTarget->y});
        writer.boolean(command.holdArrival);
    }
    writer.boolean(travel_.has_value());
    if (travel_) {
        const auto &travel = *travel_;
        writer.point({travel.destination.x, travel.destination.y});
        writer.enumeration(travel.colony);
        writer.boolean(travel.underground);
        writer.boolean(travel.alternate);
        writer.boolean(travel.destinationAction.has_value());
        if (travel.destinationAction)
            writer.enumeration(*travel.destinationAction);
        writer.boolean(travel.holdArrival);
    }
}

void Nest::readSnapshot(SnapshotReader &reader) {
    for (auto *room : {&black_, &red_}) {
        readGrid(reader, room->ground);
        readGrid(reader, room->life);
        readGrid(reader, room->brood);
        readGrid(reader, room->foodUnderlay);
        readGrid(reader, room->firstDig);
        room->foodUnits = reader.i32();
        room->excavated = reader.i32();
    }
    const auto readPosition = [&](GridPoint point, bool underground) {
        if (!onGrid(point, underground ? width : SurfaceWorld::width, height))
            throw SnapshotError("Invalid native nest position");
        return Position{point.x, point.y};
    };
    for (auto *pose : {&yellow_, &birthplace_}) {
        const auto point = reader.point();
        pose->direction = readBounded(reader, 0, 7, "Invalid native player direction");
        pose->colony = reader.enumeration(Colony::Red);
        pose->underground = reader.boolean();
        const auto position = readPosition(point, pose->underground);
        pose->x = position.x;
        pose->y = position.y;
    }
    controlledCaste_ = reader.enumeration(Caste::Queen);
    switch (controlledCaste_) {
    case Caste::Egg:
    case Caste::Worker:
    case Caste::Male:
    case Caste::Soldier:
    case Caste::NewQueen:
    case Caste::Queen:
        break;
    default:
        throw SnapshotError("Invalid native player caste");
    }
    carryingSoil_ = reader.boolean();
    carriedEgg_.reset();
    if (reader.boolean())
        carriedEgg_ = CarriedEgg{reader.enumeration(Colony::Red),
                                 readBounded(reader, 1, 7, "Invalid native carried egg stage")};
    controlledEggStage_ = readBounded(reader, 0, 7, "Invalid native controlled egg stage");
    body_.readSnapshot(reader);
    yellowMealSurplus_ = reader.u32();
    hungerSetpoint_ = reader.u32();
    if (hungerSetpoint_ > Nourishment::maximumHealth)
        throw SnapshotError("Invalid native player hunger setpoint");
    playerNestMeal_ = reader.boolean();
    playerActive_ = reader.boolean();
    waterTable_ = readBounded(reader, 1, height, "Invalid native nest water table");

    command_.reset();
    if (reader.boolean()) {
        const auto position = [&] { return readPosition(reader.point(), yellow_.underground); };
        Command command{position(), reader.enumeration(Action::Brood), position()};
        command.stepsAround = readBounded(reader, -2, 16, "Invalid native nest order step count");
        command.searchDirection = readBounded(reader, 0, 7, "Invalid native nest order heading");
        command.rotation = readBounded(reader, -1, 1, "Invalid native nest order rotation");
        command.blockedTicks = reader.u32();
        if (reader.boolean())
            command.diggingTarget = position();
        command.holdArrival = reader.boolean();
        command_ = command;
    }
    travel_.reset();
    if (reader.boolean()) {
        const auto point = reader.point();
        const auto side = reader.enumeration(Colony::Red);
        const bool underground = reader.boolean();
        TravelOrder travel{readPosition(point, underground), side, underground, reader.boolean()};
        if (reader.boolean())
            travel.destinationAction = reader.enumeration(Action::Brood);
        travel.holdArrival = reader.boolean();
        travel_ = travel;
    }
}

void YardLife::writeSnapshot(SnapshotWriter &writer) const {
    writeYardActorData(writer, actorData_);
    writer.point(swarmAnchor_);
    writer.boolean(importedActors_);
    writer.u16(random_.state());
    writer.u16(weather_.state());
    writer.u32(rainLocations_.state());
    writer.u32(turn_);
    writer.u32(rainSounds_);
    writer.i32(rainTurns_);
    writer.i32(waterTable_);
    for (const auto &drop : drops_) {
        writer.point({drop.x, drop.y});
        writer.i32(drop.frame);
    }
    writer.bytes(wetTiles_);

    writer.point(dog_.at);
    writer.i32(dog_.direction);
    writer.i32(dog_.turnDelay);
    writer.i32(dog_.frame);
    writer.point(cat_.at);
    writer.i32(cat_.direction);
    writer.i32(cat_.cycle);
    writer.i32(cat_.frame);
    writer.u32(cat_.nextArrival);
    writer.enumeration(cat_.motion);
    writer.point(bird_.at);
    writer.point(bird_.goal);
    writer.i32(bird_.frame);
    writer.u32(bird_.nextArrival);
    writer.enumeration(bird_.flight);
    writeOptionalPoint(writer, bird_.targetPatch);

    writer.point(human_);
    for (const int value : {node_, nodeFrame_, humanFrame_, humanDir_, humanTurn_, stand_})
        writer.i32(value);
    writer.enumeration(outdoor_);
    writer.boolean(mowing_);
    writer.boolean(leftFoot_);
    writer.boolean(sold_);
    writer.boolean(clearImportedRain_);
    writer.point(lastMow_);
    writer.point(mowerAt_);
    for (const unsigned lane : grass_)
        writer.u32(lane);
    writeOptionalPoint(writer, foot_);
    writeOptionalPoint(writer, footPatch_);
}

void YardLife::readSnapshot(SnapshotReader &reader) {
    actorData_ = readYardActorData(reader);
    swarmAnchor_ = readActorPosition(reader);
    importedActors_ = reader.boolean();
    random_ = GameRandom(reader.u16());
    weather_ = GameRandom(reader.u16());
    rainLocations_.reset(reader.u32());
    turn_ = reader.u32();
    rainSounds_ = reader.u32();
    rainTurns_ = readBounded(reader, 0, 300, "Invalid native rain duration");
    waterTable_ = readBounded(reader, 1, SurfaceWorld::height, "Invalid native yard water table");
    for (auto &drop : drops_) {
        const auto point = reader.point();
        if (!onGrid(point, SurfaceWorld::width, SurfaceWorld::height))
            throw SnapshotError("Invalid native rain drop position");
        drop = {point.x, point.y, readBounded(reader, -1, 3, "Invalid native rain drop frame")};
    }
    std::ranges::copy(reader.bytes(wetTiles_.size()), wetTiles_.begin());
    if (std::ranges::any_of(wetTiles_, [](int tile) { return tile && (tile < 0x74 || tile > 0x77); }))
        throw SnapshotError("Invalid native wet ground tile");

    dog_.at = readActorPosition(reader);
    dog_.direction = readBounded(reader, 0, 5, "Invalid native dog direction");
    dog_.turnDelay = reader.i32();
    dog_.frame = readBounded(reader, 0, 103, "Invalid native dog frame");
    if (dog_.frame >= 12 && dog_.frame < 100)
        throw SnapshotError("Invalid native dog frame");
    cat_.at = readActorPosition(reader);
    cat_.direction = readBounded(reader, 0, 8, "Invalid native cat direction");
    cat_.cycle = reader.i32();
    cat_.frame = reader.i32();
    cat_.nextArrival = reader.u32();
    cat_.motion = reader.enumeration(Cat::Motion::Flee);
    if (cat_.active() && (cat_.frame < 0 || cat_.frame >= 30 || (cat_.frame >= 6 && cat_.frame < 10) ||
                          (cat_.frame >= 13 && cat_.frame < 20)))
        throw SnapshotError("Invalid native cat frame");
    bird_.at = readActorPosition(reader);
    bird_.goal = readActorPosition(reader);
    bird_.frame = readBounded(reader, 0, 1, "Invalid native bird frame");
    bird_.nextArrival = reader.u32();
    bird_.flight = reader.enumeration(Bird::Flight::Depart);
    bird_.targetPatch = readOptionalPoint(reader);
    if (bird_.targetPatch && !YardCampaign::contains(bird_.targetPatch->x, bird_.targetPatch->y))
        throw SnapshotError("Invalid native bird target patch");

    human_ = readActorPosition(reader);
    node_ = readBounded(reader, 0, 38, "Invalid native human animation node");
    nodeFrame_ = readBounded(reader, 0, 0x7fff, "Invalid native human animation position");
    const auto &sequences = localTables().yard.sequences;
    if (node_ < static_cast<int>(sequences.size()) && nodeFrame_ >= std::max(1, sequences[node_].count))
        throw SnapshotError("Invalid native human animation position");
    humanFrame_ = reader.i32();
    if (humanFrame_ > 32767 - 8000)
        throw SnapshotError("Invalid native human animation frame");
    humanDir_ = readBounded(reader, 0, 3, "Invalid native human direction");
    humanTurn_ = reader.i32();
    stand_ = reader.i32();
    outdoor_ = reader.enumeration(Outdoor::SeekShelter);
    mowing_ = reader.boolean();
    leftFoot_ = reader.boolean();
    sold_ = reader.boolean();
    clearImportedRain_ = reader.boolean();
    lastMow_ = readActorPosition(reader);
    mowerAt_ = readActorPosition(reader);
    for (auto &lane : grass_)
        lane = reader.u32();
    foot_.reset();
    if (reader.boolean())
        foot_ = readActorPosition(reader);
    footPatch_ = readOptionalPoint(reader);
    if (footPatch_ && !YardCampaign::contains(footPatch_->x, footPatch_->y))
        throw SnapshotError("Invalid native foot yard patch");
}

void YardCampaign::writeSnapshot(SnapshotWriter &writer) const {
    for (const auto &patch : patches_) {
        writer.i32(patch.black);
        writer.i32(patch.red);
        writer.boolean(patch.house);
    }
    writer.u32(history_.blackStarted);
    writer.u32(history_.redStarted);
    writer.u32(history_.blackLost);
    writer.u32(history_.redLost);
    for (const auto seed : seeds_)
        writer.u16(seed);
    writer.point(current_);
    writer.u16(random_.state());
    writer.u16(redPlacementRandom_.state());
    writer.boolean(houseForSale_);
    writer.boolean(automatic_);
    for (const auto &patch : flights_) {
        for (const auto &flight : patch) {
            writer.u32(flight.swarm);
            writer.u32(flight.turns);
            writer.u32(flight.delay);
            writer.u64(flight.nextFounder);
            writer.count(flight.founders.size());
            for (const auto &founder : flight.founders) {
                writer.u64(founder.sequence);
                writer.u64(founder.sourceActor);
                writer.u16(founder.reserve);
                writer.u16(founder.carriedFood);
            }
        }
    }
    writer.u32(turns_);
    writer.enumeration(outcome_);
    writer.boolean(foundingQueen_);
}

void YardCampaign::readSnapshot(SnapshotReader &reader) {
    for (auto &patch : patches_) {
        // DOS imports can supply any population represented by one byte.
        patch.black = readBounded(reader, 0, maxAdultPopulation, "Invalid native black yard population");
        patch.red = readBounded(reader, 0, maxAdultPopulation, "Invalid native red yard population");
        patch.house = reader.boolean();
    }
    history_ = {reader.u32(), reader.u32(), reader.u32(), reader.u32()};
    for (auto &seed : seeds_)
        seed = reader.u16();
    current_ = reader.point();
    if (!contains(current_.x, current_.y))
        throw SnapshotError("Invalid native current yard patch");
    random_ = GameRandom(reader.u16());
    redPlacementRandom_ = GameRandom(reader.u16());
    houseForSale_ = reader.boolean();
    automatic_ = reader.boolean();
    for (auto &patch : flights_) {
        for (auto &flight : patch) {
            flight.swarm = reader.u32();
            flight.turns = reader.u32();
            flight.delay = reader.u32();
            flight.nextFounder = reader.u64();
            if (flight.swarm > 50 || flight.turns > matingTurns || !flight.nextFounder)
                throw SnapshotError("Invalid native yard swarm timing");
            constexpr std::size_t founderSize = 20;
            const auto count = reader.count(reader.remaining() / founderSize);
            flight.founders.clear();
            flight.founders.reserve(count);
            std::uint64_t previous = 0;
            for (std::size_t i = 0; i < count; ++i) {
                const YardFounder founder{reader.u64(), reader.u64(), reader.u16(), reader.u16()};
                if (founder.sequence <= previous || founder.sequence >= flight.nextFounder ||
                    founder.reserve > Nourishment::maximumReserve ||
                    founder.carriedFood >= 2 * Nourishment::rationUnits * Nourishment::unitsPerPoint)
                    throw SnapshotError("Invalid native yard founder identity or nourishment");
                flight.founders.push_back(founder);
                previous = founder.sequence;
            }
        }
    }
    turns_ = reader.u32();
    outcome_ = reader.enumeration(CampaignOutcome::Lost);
    foundingQueen_ = reader.boolean();
}

void TutorialProgress::writeSnapshot(SnapshotWriter &writer) const {
    writer.enumeration(lesson_);
    writeOptionalPoint(writer, food_);
}

void TutorialProgress::readSnapshot(SnapshotReader &reader) {
    lesson_ = reader.enumeration(TutorialLesson::Complete);
    food_ = readOptionalPoint(reader);
    if (food_ && !onGrid(*food_, SurfaceWorld::width, SurfaceWorld::height))
        throw SnapshotError("Invalid native tutorial food target");
}

void SimulationClock::writeSnapshot(SnapshotWriter &writer) const {
    writer.u64(turns_);
    writer.i64(pending_.count());
}

void SimulationClock::readSnapshot(SnapshotReader &reader) {
    turns_ = reader.u64();
    const auto count = reader.i64();
    // The host only snapshots between updates, when the clock has a partial tick.
    if (count < 0 || count >= interval.count())
        throw SnapshotError("Invalid native simulation clock remainder");
    pending_ = std::chrono::milliseconds(count);
}

} // namespace antcolonysim

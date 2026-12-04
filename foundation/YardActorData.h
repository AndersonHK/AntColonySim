#pragma once

#include "DistanceField.h"

#include <array>
#include <bit>
#include <cstdint>
#include <span>
#include <stdexcept>

namespace antcolonysim {

enum class YardActivity : std::uint16_t {
    Hidden = 0, Walk = 1, FetchMower = 2, CutGrass = 3, ParkMower = 4, SeekShelter = 5
};

struct YardActorData {
    struct Start {
        GridPoint child, dog, cat;
        int childFacing, childDelay, dogFacing, dogDelay, catFacing, birdFrame;
    } start;
    struct Route {
        GridPoint garage, porch, mowingStart, firstCut;
        int mowChance, shelterChance, parkChance, standDelay;
        struct Transitions {
            YardActivity mowRequested, shelterRequested, mowerReached, lawnFinished;
            YardActivity garageReached, porchReached, lawnEdge;
        } next;
    } route;
    struct Doorways {
        int yardNode, exitNode, exitVisibleFrom, entranceNode, entranceVisibleUntil;
        std::array<int, 4> safeRooms;
    } doors;
    struct MowerPose {
        int firstFrame, count;
        GridPoint offset;
    };
    struct Artwork {
        GridPoint parkedMower, saleSign;
        int mowerPicture, salePicture;
        std::array<MowerPose, 2> workingMower;
    } art;
    std::array<GridPoint, 4> childStride;
    std::array<GridPoint, 6> dogStride;
};

inline constexpr std::size_t yardActorBytes = 148;

[[nodiscard]] inline bool validYardActorData(const YardActorData &data, bool allowInactiveRules = false) noexcept {
    const auto bounded = [](GridPoint point, int columns, int rows) {
        return point.x >= 0 && point.x < columns && point.y >= 0 && point.y < rows;
    };
    const auto offset = [](GridPoint point, int limit) {
        return point.x >= -limit && point.x <= limit && point.y >= -limit && point.y <= limit;
    };
    const auto inRange = [](int value, int minimum, int maximum) {
        return value >= minimum && value <= maximum;
    };
    for (const auto point : {data.start.child, data.start.dog, data.start.cat, data.route.mowingStart,
                             data.art.parkedMower, data.art.saleSign}) {
        if (!bounded(point, 512, 256))
            return false;
    }
    for (const auto point : {data.route.garage, data.route.porch, data.route.firstCut}) {
        if (!bounded(point, 12, 16))
            return false;
    }
    const auto &start = data.start;
    const auto &route = data.route;
    const auto &doors = data.doors;
    const auto &art = data.art;
    const int inactive = allowInactiveRules ? -1 : 0;
    if (!inRange(start.childFacing, 0, 3) || !inRange(start.dogFacing, 0, 5) ||
        !inRange(start.catFacing, 0, 7) || !inRange(start.birdFrame, 0, 1) ||
        !inRange(start.childDelay, 0, 256) || !inRange(start.dogDelay, 0, 256) ||
        !inRange(route.standDelay, 0, 256) || !inRange(route.mowChance, 0, 0xffff) ||
        !inRange(route.shelterChance, 0, 0xffff) || !inRange(route.parkChance, 0, 0xffff) ||
        !inRange(doors.yardNode, 30, 38) || !inRange(doors.exitNode, inactive, 21) ||
        !inRange(doors.entranceNode, inactive, 21) || !inRange(doors.exitVisibleFrom, 0, 31) ||
        !inRange(doors.entranceVisibleUntil, 0, 31) || !inRange(art.mowerPicture, 1, 32765) ||
        !inRange(art.salePicture, 1, 32767))
        return false;
    for (const int room : doors.safeRooms) {
        if (!inRange(room, inactive, 191))
            return false;
    }
    for (const auto &pose : art.workingMower) {
        if (!inRange(pose.count, allowInactiveRules ? 0 : 1, 12) ||
            (pose.count && !inRange(pose.firstFrame, 100, 112 - pose.count)) || !offset(pose.offset, 64))
            return false;
    }
    for (const auto point : data.childStride) {
        if (!offset(point, 16))
            return false;
    }
    for (const auto point : data.dogStride) {
        if (!offset(point, 16))
            return false;
    }
    return true;
}

[[nodiscard]] inline YardActorData decodeYardActorData(std::span<const std::uint8_t> bytes) {
    const auto invalid = [] { throw std::runtime_error("Invalid private Yard actor data"); };
    if (bytes.size() != yardActorBytes) invalid();
    std::size_t cursor = 0;
    const auto word = [&]() -> std::uint16_t {
        if (bytes.size() - cursor < 2) invalid();
        const auto low = bytes[cursor++];
        return static_cast<std::uint16_t>(low | (static_cast<unsigned>(bytes[cursor++]) << 8));
    };
    const auto point = [&] { return GridPoint{word(), word()}; };
    const auto signedPoint = [&] {
        return GridPoint{std::bit_cast<std::int16_t>(word()), std::bit_cast<std::int16_t>(word())};
    };
    YardActorData data{};
    data.start = {point(), point(), point(), word(), word(), word(), word(), word(), word()};
    data.route = {point(), point(), point(), point(), word(), word(), word(), word(), {}};
    data.doors = {word(), word(), word(), word(), word(), {word(), word(), word(), word()}};
    data.art = {point(), point(), word(), word(),
                {{{word(), word(), signedPoint()}, {word(), word(), signedPoint()}}}};
    for (auto &stride : data.childStride) stride = signedPoint();
    for (auto &stride : data.dogStride) stride = signedPoint();
    const auto activity = [&] {
        const auto value = word();
        if (value > static_cast<unsigned>(YardActivity::SeekShelter)) invalid();
        return static_cast<YardActivity>(value);
    };
    data.route.next = {activity(), activity(), activity(), activity(),
                       activity(), activity(), activity()};
    if (cursor != bytes.size() || !validYardActorData(data)) invalid();
    return data;
}

} // namespace antcolonysim

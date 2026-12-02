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
    if (cursor != bytes.size()) invalid();

    const auto bounded = [](GridPoint p, int columns, int rows) {
        return p.x >= 0 && p.x < columns && p.y >= 0 && p.y < rows;
    };
    for (const auto p : {data.start.child, data.start.dog, data.start.cat, data.route.mowingStart,
                         data.art.parkedMower, data.art.saleSign})
        if (!bounded(p, 512, 256)) invalid();
    for (const auto p : {data.route.garage, data.route.porch, data.route.firstCut})
        if (!bounded(p, 12, 16)) invalid();
    if (data.start.childFacing > 3 || data.start.dogFacing > 5 || data.start.catFacing > 7 ||
        data.start.childDelay > 256 || data.start.dogDelay > 256 || data.start.birdFrame > 1 ||
        data.route.standDelay > 256 || data.doors.yardNode < 30 || data.doors.yardNode > 38 ||
        data.doors.exitNode >= 22 || data.doors.entranceNode >= 22 ||
        data.doors.exitVisibleFrom >= 32 || data.doors.entranceVisibleUntil >= 32 ||
        data.art.mowerPicture < 1 || data.art.mowerPicture > 32765 ||
        data.art.salePicture < 1 || data.art.salePicture > 32767) invalid();
    for (const auto room : data.doors.safeRooms)
        if (room >= 192) invalid();
    for (const auto &pose : data.art.workingMower)
        if (pose.firstFrame < 100 || pose.count == 0 || pose.firstFrame + pose.count > 112 ||
            !bounded({pose.offset.x + 64, pose.offset.y + 64}, 129, 129)) invalid();
    for (const auto p : data.childStride)
        if (!bounded({p.x + 16, p.y + 16}, 33, 33)) invalid();
    for (const auto p : data.dogStride)
        if (!bounded({p.x + 16, p.y + 16}, 33, 33)) invalid();
    return data;
}

} // namespace antcolonysim

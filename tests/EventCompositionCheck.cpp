#include "EditionProfile.h"

#include <array>
#include <stdexcept>

namespace {
using Bytes = std::vector<std::uint8_t>;
using namespace std::chrono_literals;

void rejects(const Bytes &bytes) {
    try {
        static_cast<void>(antcolonysim::decodeEditionProfile(bytes));
    } catch (const std::runtime_error &) {
        return;
    }
    throw std::runtime_error("Event composition reader accepted a malformed fixture");
}
} // namespace

void checkEventComposition() {
    const Bytes bytes{'S', 'A', 'E', 'V', 'E', 'N', 'T', 'S', 1, 0, 1, 0,
                      41, 0, 2, 0, 2, 0,
                      17, 0, 255, 255, 0, 0, 0, 0,
                      93, 0, 53, 1, 249, 255, 13, 0};
    const auto data = antcolonysim::decodeEditionProfile(bytes);
    const auto &clip = data.events.at(41);
    const auto &first = clip.frames.at(0);
    const auto &next = clip.frames.at(1);
    if (data.yard || data.score || data.yardActors || data.raidPolicy ||
        clip.playback != antcolonysim::EventCompositionPlayback::Loop ||
        clip.frames.size() != 2 || first.duration != 17ms || first.overlay ||
        next.duration != 93ms || next.overlay != 309 || next.x != -7 || next.y != 13) {
        throw std::runtime_error("Event composition lost a synthetic frame field");
    }

    auto withYard = bytes;
    withYard.insert(withYard.end(), {'Y', 'A', 'R', 'D', 38, 0});
    const auto word = [](Bytes &output, std::uint16_t value) {
        output.push_back(static_cast<std::uint8_t>(value));
        output.push_back(static_cast<std::uint8_t>(value >> 8));
    };
    constexpr std::array yardFields{3, 4, 8, 4, 11, 9, 0, 9, 70, 16, 50, 56, 90, 3, 4, 2, 5, 100, 60};
    for (const int field : yardFields) word(withYard, static_cast<std::uint16_t>(field));
    const auto extended = antcolonysim::decodeEditionProfile(withYard);
    if (!extended.yard || extended.score || extended.yardActors || extended.raidPolicy ||
        extended.yard->swarm.x != 70 || extended.yard->rainHeight != 60 ||
        extended.events.at(41).frames.at(1).overlay != 309) {
        throw std::runtime_error("Local Yard metadata changed event composition decoding");
    }

    auto complete = withYard;
    complete.insert(complete.end(), {'S', 'C', 'O', 'R', 42, 0});
    complete.insert(complete.end(), 8, 6);
    for (std::uint16_t i = 1; i <= 15; ++i) word(complete, i);
    word(complete, 0x2345);
    word(complete, 1);
    complete.insert(complete.end(), {'A', 'C', 'T', 'R'});
    word(complete, static_cast<std::uint16_t>(antcolonysim::yardActorBytes));
    std::array<std::uint16_t, antcolonysim::yardActorBytes / 2> actors{};
    actors[24] = 30;
    actors[37] = 42;
    actors[38] = 43;
    actors[39] = 100;
    actors[40] = 1;
    actors[41] = 0xfffb;
    actors[43] = 101;
    actors[44] = 1;
    for (const auto field : actors) word(complete, field);
    complete.insert(complete.end(), {'R', 'S', 'T', 'R', 24, 0});
    constexpr std::array raidFields{11, 29, 61, 5, 3, 87, 7, 24, 17, 31, 91, 27};
    for (const int field : raidFields) word(complete, static_cast<std::uint16_t>(field));
    const auto all = antcolonysim::decodeEditionProfile(complete);
    if (!all.yard || !all.score || all.score->ratingStride != 0x12345 || !all.yardActors ||
        all.yardActors->art.workingMower[0].offset.x != -5 ||
        !all.raidPolicy || all.raidPolicy->timing.minimumTurns != 91 ||
        all.events.at(41).frames.at(1).duration != 93ms) {
        throw std::runtime_error("Local presentation lost a typed optional section or frame");
    }

    const auto mutate = [&](std::size_t offset, std::uint8_t value) {
        auto invalid = bytes;
        invalid[offset] = value;
        rejects(invalid);
    };
    mutate(8, 2);   // version
    mutate(14, 7);  // playback
    mutate(15, 1);  // reserved
    mutate(16, 0);  // frame count
    mutate(18, 0);  // duration
    mutate(22, 1);  // offset without an overlay
    mutate(29, 128); // overlay outside the signed resource range
    auto duplicate = bytes;
    duplicate[10] = 2;
    duplicate.insert(duplicate.end(), bytes.begin() + 12, bytes.end());
    rejects(duplicate);
    auto duplicateYard = withYard;
    duplicateYard.insert(duplicateYard.end(), withYard.begin() + bytes.size(), withYard.end());
    rejects(duplicateYard);
    complete.pop_back();
    rejects(complete);
    withYard.pop_back();
    rejects(withYard);
}

#include "EditionProfile.h"
#include "../platform/SaveFiles.h"

#include <algorithm>
#include <array>
#include <bit>
#include <stdexcept>

namespace antcolonysim {
namespace {

constexpr std::array<std::uint8_t, 8> magic{'S', 'A', 'E', 'V', 'E', 'N', 'T', 'S'};
constexpr std::array<std::uint8_t, 4> yardTag{'Y', 'A', 'R', 'D'};
constexpr std::array<std::uint8_t, 4> scoreTag{'S', 'C', 'O', 'R'};
constexpr std::array<std::uint8_t, 4> actorTag{'A', 'C', 'T', 'R'};
constexpr std::array<std::uint8_t, 4> raidTag{'R', 'S', 'T', 'R'};
constexpr unsigned recordLimit = 32;
constexpr unsigned frameLimit = 256;
constexpr std::size_t maximumBytes = 12 + recordLimit * (6 + frameLimit * 8) +
                                     24 + yardArtWords * 2 + scoreRuleBytes + yardActorBytes +
                                     raidPolicyBytes;
constexpr std::uint16_t noOverlay = 0xffff;

[[noreturn]] void invalid() {
    throw std::runtime_error("Invalid private edition profile NATIVE-PROFILE.BIN.");
}

} // namespace

EditionProfile decodeEditionProfile(std::span<const std::uint8_t> bytes) {
    if (bytes.size() > maximumBytes) invalid();
    std::size_t cursor = 0;
    const auto byte = [&] {
        if (cursor == bytes.size()) invalid();
        return bytes[cursor++];
    };
    const auto word = [&] {
        const auto low = byte();
        return static_cast<std::uint16_t>(low | (static_cast<unsigned>(byte()) << 8));
    };
    for (const auto expected : magic) {
        if (byte() != expected) invalid();
    }
    if (word() != 1) invalid();
    const unsigned records = word();
    if (records == 0 || records > recordLimit) invalid();

    EditionProfile result;
    for (unsigned i = 0; i < records; ++i) {
        const auto key = word();
        const auto playback = byte();
        const auto reserved = byte();
        const unsigned frames = word();
        if (key == 0 || playback > static_cast<unsigned>(EventCompositionPlayback::Loop) ||
            reserved != 0 || frames == 0 || frames > frameLimit) invalid();
        auto [entry, inserted] = result.events.emplace(
            key, EventComposition{static_cast<EventCompositionPlayback>(playback), {}});
        if (!inserted) invalid();
        auto &scene = entry->second.frames;
        scene.reserve(frames);
        for (unsigned frame = 0; frame < frames; ++frame) {
            const auto duration = word();
            const auto overlay = word();
            const auto x = std::bit_cast<std::int16_t>(word());
            const auto y = std::bit_cast<std::int16_t>(word());
            if (duration == 0 || (overlay > 0x7fff && overlay != noOverlay) ||
                (overlay == noOverlay && (x != 0 || y != 0))) invalid();
            std::optional<std::int16_t> picture;
            if (overlay != noOverlay) picture = static_cast<std::int16_t>(overlay);
            scene.push_back({std::chrono::milliseconds{duration}, picture, x, y});
        }
    }
    while (cursor != bytes.size()) {
        if (bytes.size() - cursor < yardTag.size() + 2) invalid();
        const auto tag = bytes.subspan(cursor, yardTag.size());
        cursor += tag.size();
        const auto length = word();
        if (length > bytes.size() - cursor) invalid();
        const auto payload = bytes.subspan(cursor, length);
        cursor += length;
        if (std::ranges::equal(tag, yardTag) && !result.yard) {
            result.yard = decodeYardArtLayout(payload);
        } else if (std::ranges::equal(tag, scoreTag) && !result.score) {
            result.score = decodeScoreRules(payload);
        } else if (std::ranges::equal(tag, actorTag) && !result.yardActors) {
            result.yardActors = decodeYardActorData(payload);
        } else if (std::ranges::equal(tag, raidTag) && !result.raidPolicy) {
            result.raidPolicy = decodeRaidPolicy(payload);
        } else {
            invalid();
        }
    }
    return result;
}

EditionProfile readEditionProfile(const std::filesystem::path &file) {
    const auto kind = storage::kind(file);
    if (kind == storage::PathKind::Missing) return {};
    if (kind != storage::PathKind::File) invalid();
    std::vector<std::uint8_t> bytes(maximumBytes);
    std::uintmax_t length{};
    const auto received = storage::read(file, bytes, &length);
    if (length != received) invalid();
    bytes.resize(received);
    return decodeEditionProfile(bytes);
}

} // namespace antcolonysim

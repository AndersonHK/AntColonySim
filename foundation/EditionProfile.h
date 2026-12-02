#pragma once

#include "RaidPolicy.h"
#include "ScoreRules.h"
#include "YardActorData.h"
#include "YardArtLayout.h"

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <span>
#include <vector>

namespace antcolonysim {

inline constexpr char editionProfileFilename[] = "NATIVE-PROFILE.BIN";

enum class EventCompositionPlayback : std::uint8_t { Timed, Hold, Loop };

struct EventCompositionFrame {
    std::chrono::milliseconds duration;
    std::optional<std::int16_t> overlay;
    std::int16_t x;
    std::int16_t y;
};

struct EventComposition {
    EventCompositionPlayback playback;
    std::vector<EventCompositionFrame> frames;
};

using EventCompositions = std::map<std::uint16_t, EventComposition>;

struct EditionProfile {
    EventCompositions events;
    std::optional<YardArtLayout> yard;
    std::optional<ScoreRules> score;
    std::optional<YardActorData> yardActors;
    std::optional<RaidPolicy> raidPolicy;
};

[[nodiscard]] EditionProfile decodeEditionProfile(std::span<const std::uint8_t> bytes);
[[nodiscard]] EditionProfile readEditionProfile(const std::filesystem::path &file);

} // namespace antcolonysim

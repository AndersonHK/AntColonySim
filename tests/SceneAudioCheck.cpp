#include "../foundation/SceneAudio.h"

#include <array>
#include <stdexcept>

namespace {

using namespace antcolonysim;
using namespace std::chrono_literals;

void require(bool condition, const char *reason) {
    if (!condition)
        throw std::runtime_error(reason);
}

} // namespace

void checkSceneAudio() {
    SceneAudio scheduler({std::int16_t{10}, {20, 30}, 5s});
    constexpr std::array opening{SceneMusicEvent::PlayOpening};
    constexpr std::array start{SceneMusicEvent::SessionStarted};
    constexpr std::array travel{SceneMusicEvent::Travel};
    const auto update = [&](std::chrono::milliseconds clock,
                            std::span<const SceneMusicEvent> events = {}, bool music = true,
                            bool ambience = true, bool idle = true,
                            std::optional<std::size_t> cue = {}) {
        return scheduler.update({clock, music, ambience, idle, events, cue});
    };

    require(!update(0ms).song, "Clock-only updates started music");
    require(update(100ms, opening).song == 10, "Explicit opening cue did not start");
    const auto session = update(300ms, start);
    require(!session.song && !session.stopMusic,
            "Session entry interrupted the current opening track");
    require(!update(4s, travel).song, "Ineligible crossing started a score");
    require(!update(5s).song, "Clock expiry alone started the travel score");
    require(update(5s, travel).song == 20 && !update(6s, travel).song,
            "Travel cue cooldown differs");
    require(update(10s, travel).song == 30,
            "Next eligible trip did not select the next configured cue");
    require(update(11s, opening).song == 10, "Explicit opening restart did not restart the cue");
    require(!update(12s, start).song && update(12s, travel).song == 20,
            "New-session travel reset differs");

    const auto stopped = update(13s, {}, false, false);
    require(stopped.stopMusic && stopped.stopAmbient,
            "Changing audio options did not stop active channels");
    const auto muted = update(17s, travel, false, false, true, 77);
    require(!muted.song && !muted.ambientSample, "Disabled scene emitted an audio cue");
    const auto reenabled = update(18s);
    require(reenabled.stopMusic && !reenabled.song,
            "Toggling music on synthesized an unrelated cue");
    require(!update(19s, {}, true, true, false, 77).ambientSample,
            "Busy ambience was replaced by another cue");
    require(!update(20s).ambientSample && update(21s, {}, true, true, true, 77).ambientSample == 77,
            "The scheduler failed to use only explicit realized ambient events");
    require(update(22s, travel).song == 20,
            "The muted travel event did not advance the configured sequence");
    try {
        static_cast<void>(update(21s));
        throw std::runtime_error("Backward scene time was accepted");
    } catch (const std::invalid_argument &) {
    }
}

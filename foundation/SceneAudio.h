#pragma once

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace antcolonysim {

enum class SceneMusicEvent { PlayOpening, SessionStarted, Travel };

struct SceneAudioCues {
    std::optional<std::int16_t> openingSong;
    std::vector<std::int16_t> travelSongs;
    std::chrono::milliseconds minimumTravelInterval{};
};

struct SceneAudioInput {
    std::chrono::milliseconds clock{}; // Monotonic time since the application started.
    bool musicEnabled = true;
    bool ambientEnabled = true;
    bool ambientIdle = true;
    std::span<const SceneMusicEvent> musicEvents;
    std::optional<std::size_t> ambientSample;
};

struct SceneAudioActions {
    std::optional<std::int16_t> song;
    std::optional<std::size_t> ambientSample;
    bool stopMusic{};
    bool stopAmbient{};
};

class SceneAudio {
  public:
    explicit SceneAudio(SceneAudioCues cues = {});

    // Cue starts require events. Advancing the clock alone never starts a clip.
    [[nodiscard]] SceneAudioActions update(SceneAudioInput input);

  private:
    SceneAudioCues cues_;
    std::chrono::milliseconds clock_{};
    std::chrono::milliseconds lastTravel_{};
    std::size_t nextTravelSong_{};
    bool musicEnabled_ = true;
    bool ambientEnabled_ = true;
};

} // namespace antcolonysim

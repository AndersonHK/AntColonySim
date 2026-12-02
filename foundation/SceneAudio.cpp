#include "SceneAudio.h"

#include <stdexcept>
#include <utility>

namespace antcolonysim {

SceneAudio::SceneAudio(SceneAudioCues cues) : cues_(std::move(cues)) {
    if (cues_.minimumTravelInterval.count() < 0)
        throw std::invalid_argument("Scene audio travel interval must be nonnegative.");
}

SceneAudioActions SceneAudio::update(SceneAudioInput input) {
    if (input.clock < clock_)
        throw std::invalid_argument("Scene audio clock moved backward.");
    clock_ = input.clock;

    SceneAudioActions actions{};
    actions.stopMusic = musicEnabled_ != input.musicEnabled;
    actions.stopAmbient = ambientEnabled_ && !input.ambientEnabled;
    musicEnabled_ = input.musicEnabled;
    ambientEnabled_ = input.ambientEnabled;

    for (const auto event : input.musicEvents) {
        switch (event) {
        case SceneMusicEvent::PlayOpening:
            if (musicEnabled_ && cues_.openingSong)
                actions.song = cues_.openingSong;
            break;
        case SceneMusicEvent::SessionStarted:
            lastTravel_ = {};
            nextTravelSong_ = 0;
            break;
        case SceneMusicEvent::Travel:
            if (!cues_.travelSongs.empty() && clock_ - lastTravel_ >= cues_.minimumTravelInterval) {
                if (musicEnabled_)
                    actions.song = cues_.travelSongs[nextTravelSong_];
                lastTravel_ = clock_;
                nextTravelSong_ = (nextTravelSong_ + 1) % cues_.travelSongs.size();
            }
            break;
        }
    }

    if (ambientEnabled_ && input.ambientIdle)
        actions.ambientSample = input.ambientSample;
    return actions;
}

} // namespace antcolonysim

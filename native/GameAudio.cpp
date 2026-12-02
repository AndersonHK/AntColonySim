#include "GameAudio.h"

#include "GameDesktop.h"
#include "QuickGame.h"

#include <algorithm>
#include <numeric>
#include <ratio>
#include <stdexcept>
#include <utility>

namespace antcolonysim {
namespace {

SceneAudioCues sceneCues() {
    constexpr std::int16_t openingSong = 10001;
    constexpr std::int16_t travelSongBase = 10003;
    constexpr std::size_t travelSongCount = 3;
    using DosTimerTicks = std::chrono::duration<std::int64_t, std::ratio<65'536, 1'193'182>>;
    constexpr auto interval = std::chrono::ceil<std::chrono::milliseconds>(DosTimerTicks{7'200});

    std::vector<std::int16_t> travelSongs(travelSongCount);
    std::iota(travelSongs.begin(), travelSongs.end(), travelSongBase);
    // The travel index starts at zero and advances before its first lookup.
    std::ranges::rotate(travelSongs, travelSongs.begin() + 1);
    return {openingSong, std::move(travelSongs), interval};
}

} // namespace

GameAudio::GameAudio(const Resources &resources, AudioOutput output)
    : player_(output), scene_(sceneCues()) {
    if (resources.hasSoundArchive()) {
        effects_.emplace(resources);
        soundtrack_.emplace(resources, *effects_);
        queue_.emplace(*effects_, *soundtrack_, player_);
    }
}

void GameAudio::beginSession(const QuickGame &game) {
    if (inSession_) {
        if (queue_)
            queue_->reset();
        pending_.clear();
        musicEvents_.clear();
    }
    inSession_ = true;
    const auto &events = game.simulation().encounters();
    spiderEating_ = events.spiderEating;
    spiderPursuits_ = events.spiderPursuits;
    rainSounds_ = game.yardLife().rainSounds();
    battles_ = events.yellowFights;
    rebirths_ = events.rebirths;
    musicEvents_.push_back(SceneMusicEvent::SessionStarted);
}

void GameAudio::leaveSession() {
    inSession_ = false;
    if (queue_)
        queue_->reset();
    pending_.clear();
    musicEvents_.clear();
    musicEvents_.push_back(SceneMusicEvent::PlayOpening);
}

void GameAudio::travel() {
    musicEvents_.push_back(SceneMusicEvent::Travel);
}

void GameAudio::effect(SoundEffect sound, bool enabled) {
    if (sound == SoundEffect::Dig)
        ++digEvents_;
    if (queue_ && enabled)
        pending_.emplace_back(sound);
}

void GameAudio::observe(const QuickGame &game, bool effects, bool music, bool handoff) {
    const auto &events = game.simulation().encounters();
    if (!handoff && events.rebirths > rebirths_) {
        if (effects)
            pending_.emplace_back(AudioSample{AudioChannel::Effects, 28});
        if (music)
            pending_.emplace_back(AudioSong{11005});
    } else if (!handoff && events.yellowFights > battles_ && effects) {
        pending_.emplace_back(AudioSample{AudioChannel::Effects, 37});
    }
    const auto rain = game.yardLife().rainSounds();
    if (events.spiderEating > spiderEating_)
        ambient_ = 44;
    else if (rain > rainSounds_)
        ambient_ = 41;
    else if (events.spiderPursuits > spiderPursuits_)
        ambient_ = 47;
    spiderEating_ = events.spiderEating;
    spiderPursuits_ = events.spiderPursuits;
    rainSounds_ = rain;
    battles_ = events.yellowFights;
    rebirths_ = events.rebirths;
}

void GameAudio::update(std::chrono::milliseconds elapsed, std::chrono::milliseconds wallTime,
                       const QuickGame *game, GameDesktop &desktop, bool intro) {
    const auto cues = desktop.takeCues();
    if (!queue_) {
        musicEvents_.clear();
        return;
    }
    queue_->rethrowFailure();
    elapsed = std::max(elapsed, std::chrono::milliseconds{});
    const auto updateStart = samples_;
    constexpr auto samplesPerMs = PcmPlayer::sampleClockRate / 1000;
    samples_ += static_cast<std::uint64_t>(elapsed.count()) * samplesPerMs;
    const bool music = desktop.musicEnabled(), effects = desktop.soundEnabled();
    if (intro && !introQueued_) {
        musicEvents_.push_back(SceneMusicEvent::PlayOpening);
        introQueued_ = true;
    }
    const auto tick = game ? game->turns() : 0;
    const auto submit = [&](std::uint64_t sample, std::vector<AudioCue> batch) {
        if (!queue_->submit({++sequence_, tick, sample, std::move(batch)}))
            throw std::logic_error("Audio batches must commit in timeline order.");
    };
    for (const auto &cue : cues) {
        const bool egg = cue.cue == DesktopCue::FirstWorkerEgg;
        std::vector<AudioCue> stage;
        if (effects)
            stage.emplace_back(AudioSample{AudioChannel::Effects, egg ? 28u : 49u});
        if (music)
            stage.emplace_back(AudioSong{egg ? std::int16_t{20000} : std::int16_t{20001}});
        if (!stage.empty()) {
            const auto offset = std::clamp(cue.withinUpdate, std::chrono::milliseconds{}, elapsed);
            submit(updateStart + static_cast<std::uint64_t>(offset.count()) * samplesPerMs,
                   std::move(stage));
        }
    }
    if (game)
        observe(*game, effects, music, !cues.empty());
    const auto actions = scene_.update({wallTime, music, effects, true, musicEvents_, ambient_});
    ambient_.reset();
    musicEvents_.clear();
    if (actions.stopMusic)
        pending_.emplace_back(AudioStop{AudioChannel::Music});
    if (actions.stopAmbient)
        pending_.emplace_back(AudioStop{AudioChannel::Ambient});
    if (actions.song)
        pending_.emplace_back(AudioSong{*actions.song});
    if (actions.ambientSample)
        pending_.emplace_back(AudioSample{AudioChannel::Ambient, *actions.ambientSample, true});
    submit(samples_, std::exchange(pending_, {}));
}

} // namespace antcolonysim

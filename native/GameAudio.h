#pragma once

#include "AudioCueQueue.h"
#include "../foundation/SceneAudio.h"
#include "../foundation/Soundtrack.h"

#include <optional>

namespace antcolonysim {
class GameDesktop;
class QuickGame;
class Resources;

class GameAudio {
  public:
    GameAudio(const Resources &resources, AudioOutput output);
    void beginSession(const QuickGame &game);
    void leaveSession();
    void travel();
    void effect(SoundEffect effect, bool enabled);
    void update(std::chrono::milliseconds elapsed, std::chrono::milliseconds wallTime,
                const QuickGame *game, GameDesktop &desktop, bool intro);
    PcmPlayer &player() noexcept { return player_; }
    const PcmPlayer &player() const noexcept { return player_; }
    [[nodiscard]] std::uint64_t digEvents() const noexcept { return digEvents_; }
    [[nodiscard]] std::uint64_t digStarts() const { return queue_ ? queue_->digStarts() : 0; }
    [[nodiscard]] std::uint64_t mixedFrames() const { return queue_ ? queue_->mixedFrames() : 0; }
    [[nodiscard]] bool waitIdle(std::chrono::milliseconds timeout) {
        if (!queue_)
            return true;
        if (!queue_->waitIdle(timeout))
            return false;
        queue_->rethrowFailure();
        return true;
    }

  private:
    void observe(const QuickGame &game, bool effects, bool music, bool handoff);
    PcmPlayer player_;
    std::optional<SoundEffects> effects_;
    std::optional<Soundtrack> soundtrack_;
    std::optional<AudioCueQueue> queue_;
    SceneAudio scene_;
    std::vector<SceneMusicEvent> musicEvents_;
    std::vector<AudioCue> pending_;
    unsigned spiderEating_{}, spiderPursuits_{}, rainSounds_{}, battles_{}, rebirths_{};
    std::optional<std::size_t> ambient_;
    std::uint64_t sequence_{}, samples_{}, digEvents_{};
    bool inSession_{}, introQueued_{};
};

} // namespace antcolonysim

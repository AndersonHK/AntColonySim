#pragma once

#include "Audio.h"
#include "../foundation/SoundEffects.h"

#include <condition_variable>
#include <deque>
#include <exception>
#include <thread>
#include <variant>

namespace antcolonysim {
class Soundtrack;

struct AudioSong { std::int16_t id; };
struct AudioSample { AudioChannel channel; std::size_t id; bool idleOnly{}; };
struct AudioStop { AudioChannel channel; };
using AudioCue = std::variant<SoundEffect, AudioSample, AudioSong, AudioStop>;

struct AudioBatch {
    std::uint64_t sequence, gameTick, sample;
    std::vector<AudioCue> cues;
};

class AudioCueQueue {
  public:
    AudioCueQueue(const SoundEffects &effects, Soundtrack &soundtrack, PcmPlayer &player);
    ~AudioCueQueue();
    [[nodiscard]] bool submit(AudioBatch batch);
    void reset();
    void rethrowFailure();
    [[nodiscard]] bool waitIdle(std::chrono::milliseconds timeout);
    [[nodiscard]] std::uint64_t digStarts() const;
    [[nodiscard]] std::uint64_t mixedFrames() const;

  private:
    struct Clip {
        AudioChannel channel;
        std::uint32_t rate;
        std::span<const std::uint8_t> samples;
        bool idleOnly{}, dig{};
    };
    Clip resolve(const AudioCue &cue);
    void advanceMixer(std::uint64_t frames);
    void run();
    const SoundEffects &effects_;
    Soundtrack &soundtrack_;
    PcmPlayer &player_;
    mutable std::mutex mutex_;
    std::condition_variable changed_;
    std::deque<AudioBatch> pending_;
    std::uint64_t lastSequence_{}, lastTick_{}, lastSample_{}, generation_{}, digStarts_{},
        mixedFrames_{};
    bool stopping_{}, busy_{};
    std::exception_ptr failure_;
    std::thread thread_;
};

} // namespace antcolonysim

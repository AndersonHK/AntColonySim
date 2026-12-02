#include "AudioCueQueue.h"

#include "../foundation/Soundtrack.h"

#include <algorithm>
#include <utility>

namespace antcolonysim {

AudioCueQueue::AudioCueQueue(const SoundEffects &effects, Soundtrack &soundtrack, PcmPlayer &player)
    : effects_(effects), soundtrack_(soundtrack), player_(player), thread_([this] { run(); }) {}

AudioCueQueue::~AudioCueQueue() {
    {
        const std::scoped_lock lock(mutex_);
        stopping_ = true;
        pending_.clear();
    }
    changed_.notify_all();
    thread_.join();
}

bool AudioCueQueue::submit(AudioBatch batch) {
    {
        const std::scoped_lock lock(mutex_);
        if (batch.sequence <= lastSequence_ || batch.gameTick < lastTick_ ||
            batch.sample < lastSample_)
            return false;
        const auto sequence = batch.sequence, tick = batch.gameTick, sample = batch.sample;
        if (!pending_.empty() && pending_.back().cues.empty() && batch.cues.empty())
            pending_.back() = std::move(batch);
        else
            pending_.push_back(std::move(batch));
        lastSequence_ = sequence;
        lastTick_ = tick;
        lastSample_ = sample;
    }
    changed_.notify_all();
    return true;
}

void AudioCueQueue::reset() {
    {
        const std::scoped_lock lock(mutex_);
        ++generation_;
        lastTick_ = 0;
        pending_.clear();
        failure_ = {};
        player_.stop();
    }
    changed_.notify_all();
}

void AudioCueQueue::rethrowFailure() {
    const std::scoped_lock lock(mutex_);
    if (auto failure = std::exchange(failure_, {}))
        std::rethrow_exception(failure);
}

bool AudioCueQueue::waitIdle(std::chrono::milliseconds timeout) {
    std::unique_lock lock(mutex_);
    return changed_.wait_for(lock, timeout, [&] { return !busy_ && pending_.empty(); });
}

std::uint64_t AudioCueQueue::digStarts() const {
    const std::scoped_lock lock(mutex_);
    return digStarts_;
}

std::uint64_t AudioCueQueue::mixedFrames() const {
    const std::scoped_lock lock(mutex_);
    return mixedFrames_;
}

AudioCueQueue::Clip AudioCueQueue::resolve(const AudioCue &cue) {
    if (const auto *effect = std::get_if<SoundEffect>(&cue)) {
        const auto &clip = effects_.effect(*effect);
        return {AudioChannel::Effects, clip.sampleRate, clip.samples, false,
                *effect == SoundEffect::Dig};
    }
    if (const auto *sample = std::get_if<AudioSample>(&cue)) {
        const auto &clip = effects_.sample(sample->id);
        return {sample->channel, clip.sampleRate, clip.samples, sample->idleOnly};
    }
    const auto &clip = soundtrack_.song(std::get<AudioSong>(cue).id);
    return {AudioChannel::Music, clip.sampleRate, clip.samples};
}

void AudioCueQueue::advanceMixer(std::uint64_t frames) {
    if (!player_.offline())
        return;
    std::array<std::int16_t, 256> block{};
    while (frames && (!player_.idle(AudioChannel::Music) ||
                      !player_.idle(AudioChannel::Ambient) ||
                      !player_.idle(AudioChannel::Effects))) {
        const auto count = std::min<std::uint64_t>(frames, block.size());
        player_.mixOffline(std::span{block}.first(static_cast<std::size_t>(count)));
        mixedFrames_ += count;
        frames -= count;
    }
    player_.advanceOfflineSamples(frames);
}

void AudioCueQueue::run() {
    std::unique_lock lock(mutex_);
    std::uint64_t cursor = player_.offlineSampleCursor();
    while (!stopping_) {
        changed_.wait(lock, [&] { return stopping_ || !pending_.empty(); });
        if (stopping_)
            break;
        auto batch = std::move(pending_.front());
        pending_.pop_front();
        const auto generation = generation_;
        busy_ = true;
        if (batch.sample > cursor) {
            advanceMixer(batch.sample - cursor);
            cursor = batch.sample;
        }
        for (const auto &cue : batch.cues) {
            if (stopping_ || generation != generation_)
                break;
            if (const auto *stop = std::get_if<AudioStop>(&cue)) {
                player_.stop(stop->channel);
                continue;
            }
            lock.unlock();
            Clip clip{};
            std::exception_ptr failure;
            try {
                clip = resolve(cue);
            } catch (...) {
                failure = std::current_exception();
            }
            lock.lock();
            if (stopping_ || generation != generation_)
                break;
            if (failure) {
                failure_ = std::move(failure);
                continue;
            }
            if ((!clip.idleOnly || player_.idle(clip.channel)) &&
                player_.play(clip.channel, clip.rate, clip.samples) && clip.dig)
                ++digStarts_;
        }
        busy_ = false;
        changed_.notify_all();
    }
}

} // namespace antcolonysim

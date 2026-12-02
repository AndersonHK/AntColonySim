#include "Audio.h"

#if defined(ANTCOLONYSIM_AUDIO_SDL)
#include <SDL3/SDL.h>
#elif defined(_WIN32) && !defined(ANTCOLONYSIM_AUDIO_OFFLINE)
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <Windows.h>
#include <combaseapi.h>
#include <xaudio2.h>
#endif

#include <algorithm>
#include <cmath>
#include <limits>
#include <utility>
#include <vector>

namespace antcolonysim {
namespace {

enum class StartResult { Played, Failed, DeviceLost };
constexpr std::uint32_t minimumSampleRate = 1'000;
constexpr std::uint32_t maximumSampleRate = 200'000;
constexpr std::size_t maximumClipBytes = 0x80000000ULL;

struct SampleEvidence {
    std::uint64_t checksum;
    double rms;
};

SampleEvidence inspectSamples(std::span<const std::uint8_t> samples) noexcept {
    std::uint64_t hash = 14695981039346656037ULL;
    std::uint64_t sumSquares = 0;
    for (const auto sample : samples) {
        hash ^= sample;
        hash *= 1099511628211ULL;
        const int amplitude = static_cast<int>(sample) - 128;
        sumSquares += static_cast<unsigned>(amplitude * amplitude);
    }
    return {hash, std::sqrt(static_cast<double>(sumSquares) / static_cast<double>(samples.size())) / 128.0};
}

} // namespace

#if defined(ANTCOLONYSIM_AUDIO_SDL)
#include "../platform/sdl/PcmOutput.inc"
#elif defined(_WIN32) && !defined(ANTCOLONYSIM_AUDIO_OFFLINE)
#include "../platform/win32/PcmOutput.inc"
#else
#include "../platform/OfflinePcmOutput.inc"
#endif

PcmPlayer::PcmPlayer(AudioOutput output) noexcept
    : outputKind_(output == AudioOutput::DefaultDevice ? AudioOutput::DefaultDevice : AudioOutput::Offline) {}
PcmPlayer::~PcmPlayer() = default;

bool PcmPlayer::play(std::uint32_t sampleRate, std::span<const std::uint8_t> samples) noexcept {
    return play(AudioChannel::Effects, sampleRate, samples);
}

bool PcmPlayer::play(AudioChannel channel, std::uint32_t sampleRate, std::span<const std::uint8_t> samples) noexcept {
    const auto index = static_cast<std::size_t>(channel);
    if (index >= channelCount || sampleRate < minimumSampleRate || sampleRate > maximumSampleRate ||
        samples.empty() || samples.size() > maximumClipBytes) {
        return false;
    }

    const auto statistics = inspectSamples(samples);
    try {
        if (outputKind_ == AudioOutput::Offline) {
            std::vector<std::uint8_t> clip(samples.begin(), samples.end());
            const std::scoped_lock lock(mutex_);
            recordSubmission(index, sampleRate, samples.size(), statistics.checksum, statistics.rms);
            auto &voice = channels_[index];
            voice.startSample = offlineSampleCursor_;
            voice.latest.offlineStartSample = voice.startSample;
            const auto duration = (samples.size() * sampleClockRate + sampleRate - 1) / sampleRate;
            voice.endSample = voice.startSample + std::min(duration,
                std::numeric_limits<std::uint64_t>::max() - voice.startSample);
            voice.offlineClip = std::move(clip);
            return true;
        }

        std::vector<std::uint8_t> clip(samples.begin(), samples.end());
        const std::scoped_lock lock(mutex_);
        if (!output_) {
            auto output = std::make_unique<Output>();
            ++deviceOpenAttempts_;
            if (!output->open(volumePercent_)) return false;
            output_ = std::move(output);
        }
        const auto started = output_->start(index, sampleRate, std::move(clip));
        if (started != StartResult::Played) {
            if (started == StartResult::DeviceLost) output_.reset();
            return false;
        }
        recordSubmission(index, sampleRate, samples.size(), statistics.checksum, statistics.rms);
        return true;
    } catch (...) {
        return false;
    }
}

void PcmPlayer::recordSubmission(std::size_t index, std::uint32_t sampleRate, std::size_t samples,
                                 std::uint64_t checksum, double sourceRms) noexcept {
    auto& latest = channels_[index].latest;
    latest = {latest.acceptedClips + 1, sampleRate, samples, checksum, volumePercent_, false, sourceRms};
}

void PcmPlayer::stop() noexcept {
    const std::scoped_lock lock(mutex_);
    output_.reset();
    for (auto &channel : channels_)
        channel.endSample = channel.startSample = offlineSampleCursor_;
}

void PcmPlayer::stop(AudioChannel channel) noexcept {
    const auto index = static_cast<std::size_t>(channel);
    if (index >= channelCount) return;
    const std::scoped_lock lock(mutex_);
    if (output_) output_->voices[index].stop();
    channels_[index].endSample = channels_[index].startSample = offlineSampleCursor_;
}

bool PcmPlayer::active(std::size_t index) const noexcept {
    if (outputKind_ == AudioOutput::Offline) return channels_[index].endSample > offlineSampleCursor_;
    return output_ && output_->voices[index].active();
}

bool PcmPlayer::idle(AudioChannel channel) const noexcept {
    const auto index = static_cast<std::size_t>(channel);
    if (index >= channelCount) return true;
    const std::scoped_lock lock(mutex_);
    return !active(index);
}

void PcmPlayer::advanceOffline(std::chrono::milliseconds elapsed) noexcept {
    if (elapsed.count() <= 0) return;
    constexpr auto samplesPerMs = sampleClockRate / 1000;
    const auto milliseconds = static_cast<std::uint64_t>(elapsed.count());
    advanceOfflineSamples(std::min(milliseconds,
        std::numeric_limits<std::uint64_t>::max() / samplesPerMs) * samplesPerMs);
}

void PcmPlayer::advanceOfflineSamples(std::uint64_t samples) noexcept {
    if (outputKind_ != AudioOutput::Offline || !samples) return;
    const std::scoped_lock lock(mutex_);
    offlineSampleCursor_ += std::min(samples, std::numeric_limits<std::uint64_t>::max() -
                                              offlineSampleCursor_);
}

void PcmPlayer::mixOffline(std::span<std::int16_t> frames) noexcept {
    if (outputKind_ != AudioOutput::Offline) {
        std::ranges::fill(frames, std::int16_t{});
        return;
    }
    const std::scoped_lock lock(mutex_);
    for (auto &frame : frames) {
        int amplitude = 0;
        for (const auto &voice : channels_) {
            if (voice.endSample <= offlineSampleCursor_)
                continue;
            const auto position = (offlineSampleCursor_ - voice.startSample) *
                                  voice.latest.sampleRate / sampleClockRate;
            amplitude += static_cast<int>(voice.offlineClip[static_cast<std::size_t>(position)]) - 128;
        }
        const int scaled = amplitude * 256 * static_cast<int>(volumePercent_) / 100;
        frame = static_cast<std::int16_t>(std::clamp(scaled, -32768, 32767));
        if (offlineSampleCursor_ < std::numeric_limits<std::uint64_t>::max())
            ++offlineSampleCursor_;
    }
}

std::uint64_t PcmPlayer::offlineSampleCursor() const noexcept {
    const std::scoped_lock lock(mutex_);
    return offlineSampleCursor_;
}

AudioChannelEvidence PcmPlayer::evidence(AudioChannel channel) const noexcept {
    const auto index = static_cast<std::size_t>(channel);
    if (index >= channelCount) return {};
    const std::scoped_lock lock(mutex_);
    auto latest = channels_[index].latest;
    latest.active = active(index);
    latest.gainAdjustedRms = latest.sourceRms * currentMasterGain();
    return latest;
}

std::uint64_t PcmPlayer::deviceOpenAttempts() const noexcept {
    const std::scoped_lock lock(mutex_);
    return deviceOpenAttempts_;
}

void PcmPlayer::setVolumePercent(unsigned percent) noexcept {
    const std::scoped_lock lock(mutex_);
    const auto clamped = std::min(percent, maxVolumePercent);
    if (clamped == volumePercent_) return;
    volumePercent_ = clamped;
    if (output_ && !output_->setVolumePercent(volumePercent_)) output_.reset();
}

unsigned PcmPlayer::volumePercent() const noexcept {
    const std::scoped_lock lock(mutex_);
    return volumePercent_;
}

float PcmPlayer::currentMasterGain() const noexcept {
    return output_ ? output_->appliedGain : audio_detail::linearMasterGain(volumePercent_);
}

float PcmPlayer::masterGain() const noexcept {
    const std::scoped_lock lock(mutex_);
    return currentMasterGain();
}

} // namespace antcolonysim

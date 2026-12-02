#pragma once

#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <span>
#include <vector>

namespace antcolonysim {

enum class AudioChannel { Music, Ambient, Effects };
enum class AudioOutput { Offline, DefaultDevice };

struct AudioChannelEvidence {
    std::uint64_t acceptedClips{};
    std::uint32_t sampleRate{};
    std::size_t sampleCount{};
    std::uint64_t checksum{};
    unsigned volumePercentAtStart{};
    bool active{};
    double sourceRms{};
    double gainAdjustedRms{};
    std::uint64_t offlineStartSample{};
};

class PcmPlayer final {
public:
    static constexpr unsigned defaultVolumePercent = 30;
    static constexpr unsigned maxVolumePercent = 100;
    static constexpr std::uint64_t sampleClockRate = 48'000;

    explicit PcmPlayer(AudioOutput output) noexcept;
    ~PcmPlayer();

    PcmPlayer(const PcmPlayer&) = delete;
    PcmPlayer& operator=(const PcmPlayer&) = delete;

    // A new unsigned 8-bit mono clip replaces a previous clip on the same channel.
    // The offline backend records accepted clips and completes them on the explicit clock.
    [[nodiscard]] bool play(std::uint32_t sampleRate, std::span<const std::uint8_t> samples) noexcept;
    [[nodiscard]] bool play(AudioChannel channel, std::uint32_t sampleRate,
                            std::span<const std::uint8_t> samples) noexcept;
    void stop() noexcept;
    void stop(AudioChannel channel) noexcept;
    [[nodiscard]] bool idle(AudioChannel channel) const noexcept;
    void advanceOffline(std::chrono::milliseconds elapsed) noexcept;
    void advanceOfflineSamples(std::uint64_t samples) noexcept;
    // Advances the same offline cursor and returns a block of mixed mono signed PCM.
    void mixOffline(std::span<std::int16_t> frames) noexcept;
    [[nodiscard]] std::uint64_t offlineSampleCursor() const noexcept;
    [[nodiscard]] bool offline() const noexcept { return outputKind_ == AudioOutput::Offline; }
    [[nodiscard]] AudioChannelEvidence evidence(AudioChannel channel) const noexcept;
    [[nodiscard]] std::uint64_t deviceOpenAttempts() const noexcept;
    void setVolumePercent(unsigned percent) noexcept;
    [[nodiscard]] unsigned volumePercent() const noexcept;
    [[nodiscard]] float masterGain() const noexcept;

private:
    static constexpr std::size_t channelCount = static_cast<std::size_t>(AudioChannel::Effects) + 1;
    struct Output;
    struct Channel {
        AudioChannelEvidence latest;
        std::vector<std::uint8_t> offlineClip;
        std::uint64_t startSample{}, endSample{};
    };

    [[nodiscard]] bool active(std::size_t index) const noexcept;
    void recordSubmission(std::size_t index, std::uint32_t sampleRate, std::size_t samples,
                          std::uint64_t checksum, double sourceRms) noexcept;
    [[nodiscard]] float currentMasterGain() const noexcept;

    const AudioOutput outputKind_;
    mutable std::mutex mutex_;
    std::unique_ptr<Output> output_;
    std::array<Channel, channelCount> channels_{};
    std::uint64_t deviceOpenAttempts_{};
    std::uint64_t offlineSampleCursor_{};
    unsigned volumePercent_ = defaultVolumePercent;
};

namespace audio_detail {

[[nodiscard]] constexpr float linearMasterGain(unsigned percent) noexcept {
    const auto max = PcmPlayer::maxVolumePercent;
    return static_cast<float>(percent < max ? percent : max) / static_cast<float>(max);
}

// Share the live mastering register protocol with a device-free test double.
template <class MasteringVoice>
[[nodiscard]] bool applyMasterGain(MasteringVoice& voice, float target,
                                   std::uint32_t operationSet, float& applied) noexcept {
    if (voice.SetVolume(target, operationSet) < 0) return false;
    float reported{};
    voice.GetVolume(&reported);
    if (reported != target) return false;
    applied = reported;
    return true;
}

} // namespace audio_detail

} // namespace antcolonysim

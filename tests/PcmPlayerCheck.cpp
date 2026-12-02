#include "../native/Audio.h"

#include <array>
#include <cmath>
#include <cstdint>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <thread>

namespace {

void require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

struct MasterVoice {
    float gain = 1.0f;
    unsigned operationSet = 99;
    int writes{};
    int reads{};
    bool reject{};
    bool ignore{};

    int SetVolume(float value, unsigned operation) noexcept {
        ++writes;
        operationSet = operation;
        if (reject) return -1;
        if (!ignore) gain = value;
        return 0;
    }

    void GetVolume(float* value) noexcept {
        ++reads;
        *value = gain;
    }
};

void checkMasteringAdapter() {
    using antcolonysim::audio_detail::applyMasterGain;
    using antcolonysim::audio_detail::linearMasterGain;
    constexpr unsigned commitNow = 0;
    MasterVoice voice;
    float applied = 1.0f;
    require(applyMasterGain(voice, linearMasterGain(30), commitNow, applied) &&
            voice.operationSet == commitNow && voice.gain == 0.3f && applied == 0.3f &&
            voice.writes == 1 && voice.reads == 1,
            "The mastering adapter did not apply and verify the 0.3 linear gain");
    require(applyMasterGain(voice, linearMasterGain(80), commitNow, applied) &&
            voice.gain == 0.8f && applied == 0.8f,
            "The mastering adapter did not replace the previous gain");

    voice.reject = true;
    require(!applyMasterGain(voice, 0.0f, commitNow, applied) && applied == 0.8f && voice.reads == 2,
            "The mastering adapter reported a rejected gain as applied");
    voice.reject = false;
    voice.ignore = true;
    require(!applyMasterGain(voice, 0.0f, commitNow, applied) && applied == 0.8f && voice.reads == 3,
            "The mastering adapter did not detect a mismatched readback");
}

void checkLiveGainModel() {
    using antcolonysim::AudioChannel;
    using antcolonysim::AudioOutput;
    using antcolonysim::PcmPlayer;

    constexpr std::array channels{AudioChannel::Music, AudioChannel::Ambient, AudioChannel::Effects};
    constexpr std::array<std::uint8_t, 4> wave{64, 192, 64, 192};
    PcmPlayer player(AudioOutput::Offline);
    require(player.masterGain() == 0.3f, "The offline sink did not use the live default gain");
    for (const auto channel : channels) {
        require(player.play(channel, 8'000, wave), "Could not submit gain fixture");
        const auto state = player.evidence(channel);
        require(state.active && state.sourceRms == 0.5 &&
                std::abs(state.gainAdjustedRms - 0.15) < 1e-7,
                "The default gain was missing or applied more than once");
    }

    const auto originalChecksum = player.evidence(AudioChannel::Music).checksum;
    for (const unsigned volume : {100u, 0u, 30u}) {
        player.setVolumePercent(volume);
        for (const auto channel : channels) {
            const auto state = player.evidence(channel);
            require(state.active && state.acceptedClips == 1 && state.volumePercentAtStart == 30 &&
                    state.checksum == originalChecksum && state.sourceRms == 0.5 &&
                    std::abs(state.gainAdjustedRms - static_cast<double>(volume) / 200.0) < 1e-7,
                    "Changing master gain did not adjust an in-flight channel exactly once");
        }
    }
    require(player.deviceOpenAttempts() == 0, "Gain calculations opened a live endpoint");
}

void checkOfflinePlayer() {
    using antcolonysim::AudioChannel;
    using antcolonysim::AudioOutput;
    using antcolonysim::PcmPlayer;
    using namespace std::chrono_literals;

    PcmPlayer player(AudioOutput::Offline);
    require(player.volumePercent() == 30 && player.deviceOpenAttempts() == 0,
            "Offline PCM did not start idle at 30 percent");
    player.setVolumePercent(180);
    require(player.volumePercent() == 100, "PCM player did not clamp the master volume");

    constexpr std::array<std::uint8_t, 4> effect{0, 32, 128, 255};
    const std::array<std::uint8_t, 8'000> music{};
    const std::array<std::uint8_t, 4'000> ambient{};
    constexpr auto invalid = static_cast<AudioChannel>(-1);
    require(!player.play(8'000, {}) && !player.play(0, effect) &&
            !player.play(std::numeric_limits<std::uint32_t>::max(), effect) &&
            !player.play(invalid, 8'000, effect) && player.idle(invalid) &&
            player.evidence(AudioChannel::Effects).acceptedClips == 0,
            "Offline sink accepted malformed PCM");

    require(player.play(AudioChannel::Music, 8'000, music) &&
            player.play(AudioChannel::Ambient, 8'000, ambient) && player.play(8'000, effect),
            "Offline sink rejected valid clips");
    player.advanceOffline(-1ms);
    const auto submitted = player.evidence(AudioChannel::Effects);
    require(submitted.acceptedClips == 1 && submitted.sampleRate == 8'000 &&
            submitted.sampleCount == effect.size() && submitted.checksum == 0x640827803c400778ULL &&
            submitted.volumePercentAtStart == 100 && submitted.active &&
            !player.idle(AudioChannel::Music) && !player.idle(AudioChannel::Ambient),
            "Per-channel PCM evidence or simultaneous playback was lost");
    require(!player.play(AudioChannel::Effects, 0, effect) && !player.idle(AudioChannel::Effects) &&
            player.evidence(AudioChannel::Effects).checksum == submitted.checksum,
            "An invalid replacement damaged the active clip");

    player.setVolumePercent(0);
    const std::array<std::uint8_t, 160> replacement{};
    require(player.play(AudioChannel::Effects, 8'000, replacement), "Effect replacement failed");
    player.advanceOffline(19ms);
    require(player.volumePercent() == 0 && player.evidence(AudioChannel::Effects).volumePercentAtStart == 0 &&
            !player.idle(AudioChannel::Effects), "Mute or the replacement duration did not persist");
    player.advanceOffline(1ms);
    const auto completed = player.evidence(AudioChannel::Effects);
    require(!completed.active && completed.acceptedClips == 2 && completed.sampleCount == 160 &&
            !player.idle(AudioChannel::Music) && !player.idle(AudioChannel::Ambient),
            "Virtual completion did not leave the other channels active");

    player.stop(AudioChannel::Ambient);
    require(player.idle(AudioChannel::Ambient) && !player.idle(AudioChannel::Music) &&
            player.evidence(AudioChannel::Ambient).acceptedClips == 1,
            "Stopping one channel affected a different channel or erased evidence");

    bool restarted = false;
    {
        const std::jthread play([&] { restarted = player.play(AudioChannel::Ambient, 16'000, ambient); });
        const std::jthread stop([&] { player.stop(AudioChannel::Music); });
        const std::jthread volume([&] { player.setVolumePercent(47); });
    }
    require(restarted && player.volumePercent() == 47 && !player.idle(AudioChannel::Ambient) &&
            player.idle(AudioChannel::Music) && player.evidence(AudioChannel::Ambient).acceptedClips == 2,
            "Concurrent offline playback, stop or master volume failed");

    player.stop();
    player.stop();
    require(player.idle(AudioChannel::Music) && player.idle(AudioChannel::Ambient) &&
            player.idle(AudioChannel::Effects) && player.play(44'100, effect),
            "Stopping all channels prevented a later submission");
    player.advanceOffline(1ms);
    require(player.idle(AudioChannel::Effects) && player.evidence(AudioChannel::Effects).volumePercentAtStart == 47 &&
            player.evidence(AudioChannel::Effects).acceptedClips == 3 && player.deviceOpenAttempts() == 0,
            "Offline sink lost retained evidence or attempted a device open");
}

} // namespace

static void checkSustainedOfflineMix() {
    using namespace antcolonysim;
    constexpr std::array<std::uint8_t, 2> music{192, 64};
    constexpr std::array<std::uint8_t, 3> ambient{144, 144, 144};
    constexpr std::array<std::uint8_t, 4> effects{160, 128, 96, 128};
    PcmPlayer together(AudioOutput::Offline), split(AudioOutput::Offline);
    for (auto *player : {&together, &split}) {
        player->setVolumePercent(50);
        require(player->play(AudioChannel::Music, 24'000, music) &&
                    player->play(AudioChannel::Ambient, 24'000, ambient) &&
                    player->play(AudioChannel::Effects, 24'000, effects),
                "Could not prepare three independent offline channels");
    }
    std::array<std::int16_t, 10> whole{}, partitioned{};
    together.mixOffline(whole);
    split.mixOffline(std::span{partitioned}.first(3));
    require(split.offlineSampleCursor() == 3 && !split.idle(AudioChannel::Music),
            "An offline partial block ended a clip early");
    split.mixOffline(std::span{partitioned}.subspan(3));
    require(whole == partitioned && whole == std::array<std::int16_t, 10>{
                14336, 14336, -6144, -6144, -2048, -2048, 0, 0, 0, 0} &&
                split.offlineSampleCursor() == 10 && split.idle(AudioChannel::Effects) &&
                split.deviceOpenAttempts() == 0,
            "Sustained offline PCM mix diverged across block boundaries");
}

void checkOfflinePcm() {
    checkMasteringAdapter();
    checkLiveGainModel();
    checkOfflinePlayer();
    checkSustainedOfflineMix();
    std::cout << "Offline PCM routing, timing and master gain passed with zero device opens.\n";
}

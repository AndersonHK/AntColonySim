#pragma once

#include <cstdint>
#include <array>
#include <vector>

namespace antcolonysim {

class Resources;

enum class SoundEffect { Dig, Reject, Food };

struct PcmEffect {
    std::uint32_t sampleRate;
    std::vector<std::uint8_t> samples; // Unsigned 8-bit mono PCM, centered at 128.
};

class SoundEffects {
public:
    explicit SoundEffects(const Resources& resources);
    [[nodiscard]] const PcmEffect& effect(SoundEffect id) const;
    [[nodiscard]] const PcmEffect& sample(std::size_t id) const { return samples_.at(id); }

private:
    std::array<PcmEffect,55> samples_;
};

} // namespace antcolonysim

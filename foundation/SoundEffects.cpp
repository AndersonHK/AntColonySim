#include "SoundEffects.h"

#include "Resources.h"

#include <cstddef>
#include <stdexcept>
#include <string>

namespace antcolonysim {
namespace {

// These sampled effects use one source sample per fast timer period.
constexpr std::uint32_t PitFrequency = 1'193'182;
constexpr std::uint32_t FastDivisor = 214;
constexpr std::uint32_t SampleRate = (PitFrequency + FastDivisor / 2) / FastDivisor;
constexpr std::size_t DeltaTableSize = 16;

PcmEffect loadEffect(const Resources& resources, std::int16_t object)
{
    const auto record = resources.record(ResourceKind::Sample, object);
    if (!record || record->size() <= DeltaTableSize + 1) {
        throw std::runtime_error("Missing or truncated SimAnt sound sample " + std::to_string(object));
    }

    PcmEffect clip{SampleRate, {}};
    clip.samples.reserve(2 * (record->size() - DeltaTableSize));
    unsigned accumulator = 128;
    for (std::size_t position = DeltaTableSize; position < record->size(); ++position) {
        const unsigned packed = (*record)[position];
        accumulator = (accumulator + (*record)[packed >> 4]) & 0xff;
        clip.samples.push_back(static_cast<std::uint8_t>(accumulator));
        accumulator = (accumulator + (*record)[packed & 0x0f]) & 0xff;
        clip.samples.push_back(static_cast<std::uint8_t>(accumulator));
    }

    // The original non-looping voice advances before reading and stops past length minus two.
    clip.samples.erase(clip.samples.begin());
    clip.samples.pop_back();
    return clip;
}

} // namespace

SoundEffects::SoundEffects(const Resources& resources) {
    for (std::size_t id=0;id<samples_.size();++id)
        samples_[id]=loadEffect(resources,static_cast<std::int16_t>(id));
}

const PcmEffect& SoundEffects::effect(SoundEffect id) const
{
    switch (id) {
    case SoundEffect::Dig:
        return sample(19);
    case SoundEffect::Reject:
        return sample(1);
    case SoundEffect::Food:
        return sample(29);
    }
    throw std::invalid_argument("Unknown SimAnt sound effect");
}

} // namespace antcolonysim

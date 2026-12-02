#include "../foundation/Resources.h"
#include "../foundation/SoundEffects.h"

#include <cstddef>
#include <cstdint>
#include <stdexcept>

namespace antcolonysim {
namespace {

void verify(const PcmEffect& clip, std::size_t length, std::uint64_t expected, const char* label)
{
    std::uint64_t hash = 14695981039346656037ull;
    for (const auto sample : clip.samples) {
        hash = (hash ^ sample) * 1099511628211ull;
    }
    if (clip.sampleRate != 5576 || clip.samples.size() != length || hash != expected) {
        throw std::runtime_error(label);
    }
}

} // namespace

void checkSoundEffects(const Resources& resources)
{
    const SoundEffects effects(resources);
    verify(effects.effect(SoundEffect::Dig), 146, 0xf458f71f704160c6ull, "DOS Dig sample or rate differs");
    verify(effects.effect(SoundEffect::Reject), 750, 0x77ecec1cce5dc397ull, "DOS Reject sample or rate differs");
    verify(effects.effect(SoundEffect::Food), 170, 0x90fbf3c1792f6bbdull, "DOS food sample or rate differs");
}

} // namespace antcolonysim

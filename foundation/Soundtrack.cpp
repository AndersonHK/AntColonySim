#include "Soundtrack.h"
#include "LocalTables.h"
#include "Resources.h"
#include "SoundEffects.h"
#include <algorithm>
#include <bit>
#include <stdexcept>

namespace antcolonysim {
Soundtrack::Soundtrack(const Resources &res, const SoundEffects &effects) : resources_(res) {
    // The all-sampled DOS instrument table (55B3:0EE2) maps program N to sample N.
    // Its per-instrument octave and tuning are applied by snd_start_sample_note.
    const auto& rules = localTables().rules;
    for (std::size_t i = 0; i < rules.sampleNotes.size(); ++i) {
        const auto &clip = effects.sample(i);
        const auto note = rules.sampleNotes[i];
        instruments_.programs[i] =
            MidiInstrument{clip.samples, clip.sampleRate, 12 * note.octave, note.tuning,
                           std::nullopt};
    }
    std::ranges::copy(rules.initialPrograms, instruments_.initialPrograms.begin());
}
const MidiPcm &Soundtrack::song(std::int16_t id) {
    if (auto it = songs_.find(id); it != songs_.end())
        return it->second;
    const auto descriptor = resources_.record(ResourceKind::Song, id);
    if (!descriptor || descriptor->size() < 8)
        throw std::runtime_error("Missing song descriptor " + std::to_string(id));
    const auto word = [&](int i) {
        return std::bit_cast<std::int16_t>(
            static_cast<std::uint16_t>(((*descriptor)[i] << 8) | (*descriptor)[i + 1]));
    };
    const auto midi = resources_.record(ResourceKind::Midi, word(0));
    if (!midi)
        throw std::runtime_error("Missing MIDI data for song " + std::to_string(id));
    return songs_.emplace(id, renderMidiMusic(*midi, instruments_, {22050, word(6)})).first->second;
}
} // namespace antcolonysim

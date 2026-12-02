#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace antcolonysim {

struct MidiInstrument {
    std::span<const std::uint8_t> samples; // Unsigned eight-bit mono PCM centered on 128.
    std::uint32_t sampleRate{};
    int rootNote = 60;
    int tuneSemitones{};
    std::optional<std::size_t> loopStart;
};

struct MidiSampleBank {
    std::array<std::optional<MidiInstrument>, 128> programs{};
    std::array<std::uint8_t, 16> initialPrograms{};
};

struct MidiRenderOptions {
    std::uint32_t sampleRate = 22'050;
    int transpose{};
};

struct MidiPcm {
    std::uint32_t sampleRate{};
    std::vector<std::uint8_t> samples;
};

// Renders a format 0 or 1 Standard MIDI File into PCM through its final track-end tick.
// The caller owns the sample spans for the duration of this call. Unmapped programs are silent.
[[nodiscard]] MidiPcm renderMidiMusic(std::span<const std::uint8_t> score,
                                      const MidiSampleBank &bank, MidiRenderOptions options = {});

} // namespace antcolonysim

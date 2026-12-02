#include "../foundation/MidiMusic.h"

#include <algorithm>
#include <initializer_list>
#include <stdexcept>
#include <string_view>

namespace {

using antcolonysim::MidiInstrument;
using antcolonysim::MidiPcm;
using antcolonysim::MidiRenderOptions;
using antcolonysim::MidiSampleBank;
using antcolonysim::renderMidiMusic;
using Bytes = std::vector<std::uint8_t>;

Bytes score(std::uint16_t format, std::uint16_t division, std::initializer_list<Bytes> tracks) {
    const auto high = [](std::uint16_t value) { return static_cast<std::uint8_t>(value >> 8); };
    const auto low = [](std::uint16_t value) { return static_cast<std::uint8_t>(value); };
    Bytes bytes{'M',
                'T',
                'h',
                'd',
                0,
                0,
                0,
                6,
                high(format),
                low(format),
                0,
                static_cast<std::uint8_t>(tracks.size()),
                high(division),
                low(division)};
    for (const auto &track : tracks) {
        bytes.insert(bytes.end(),
                     {'M', 'T', 'r', 'k', 0, 0, 0, static_cast<std::uint8_t>(track.size())});
        bytes.insert(bytes.end(), track.begin(), track.end());
    }
    return bytes;
}

void require(bool condition, const char *message) {
    if (!condition)
        throw std::runtime_error(message);
}

void expectLevel(const MidiPcm &pcm, std::size_t from, std::size_t to, std::uint8_t expected,
                 const char *message) {
    require(from <= to && to <= pcm.samples.size(), "Test range exceeds MIDI clip duration");
    require(std::ranges::all_of(std::span{pcm.samples}.subspan(from, to - from),
                                [expected](std::uint8_t value) { return value == expected; }),
            message);
}

void rejects(const Bytes &malformed, const MidiSampleBank &bank, std::string_view message) {
    try {
        static_cast<void>(renderMidiMusic(malformed, bank, {1000, 0}));
    } catch (const std::runtime_error &error) {
        if (std::string_view(error.what()).find(message) != std::string_view::npos)
            return;
        throw;
    }
    throw std::runtime_error("Malformed MIDI score was accepted");
}

} // namespace

void checkMidiMusic() {
    constexpr std::array<std::uint8_t, 1> strong{192};
    constexpr std::array<std::uint8_t, 1> mild{160};
    constexpr std::array<std::uint8_t, 1> negative{96};
    constexpr std::array<std::uint8_t, 6> ramp{128, 144, 160, 176, 192, 208};
    constexpr MidiRenderOptions output{1000, 0};
    MidiSampleBank bank;
    bank.programs[0] = MidiInstrument{strong, 1000, 60, 0, 0};
    bank.programs[1] = MidiInstrument{mild, 1000, 60, 0, 0};
    bank.programs[2] = MidiInstrument{negative, 1000, 60, 0, 0};
    bank.programs[7] = bank.programs[0];

    const auto single = score(0, 128,
                              {{
                                  0,
                                  0xb0,
                                  7,
                                  127,
                                  0,
                                  0x90,
                                  60,
                                  127,
                                  0x81,
                                  0,
                                  60,
                                  0,
                                  64,
                                  0xff,
                                  0x2f,
                                  0,
                              }});
    const auto mono = renderMidiMusic(single, bank, output);
    require(mono.sampleRate == 1000 && mono.samples.size() == 750,
            "Format 0 MIDI duration differs");
    expectLevel(mono, 0, 500, 192, "Default tempo note timing or source value differs");
    expectLevel(mono, 500, 750, 128, "Running-status velocity-zero note off failed");

    bank.initialPrograms[0] = 7;
    bank.initialPrograms[1] = 1;
    bank.programs[0].reset();
    const auto multiple =
        score(1, 96,
              {{
                   0,
                   0xff,
                   0x51,
                   3,
                   0x07,
                   0xa1,
                   0x20,
                   96,
                   0xff,
                   0x51,
                   3,
                   0x03,
                   0xd0,
                   0x90,
                   96,
                   0xff,
                   0x2f,
                   0,
               },
               {
                   0,  0xb0, 7, 127,  0,  0x90, 60, 127, 72, 0xc0, 2,    24,   0x80,
                   60, 0,    0, 0x90, 64, 127,  96, 64,  0,  0,    0xff, 0x2f, 0,
               },
               {
                   0,
                   0xb1,
                   7,
                   127,
                   48,
                   0x91,
                   60,
                   127,
                   96,
                   60,
                   0,
                   48,
                   0xff,
                   0x2f,
                   0,
               }});
    const auto poly = renderMidiMusic(multiple, bank, output);
    require(poly.samples.size() == 750, "Format 1 tempo map or track-end alignment differs");
    expectLevel(poly, 0, 250, 192, "Initial program assignment differs");
    expectLevel(poly, 250, 500, 224, "Concurrent track voices or program-change lifecycle differs");
    expectLevel(poly, 500, 625, 128, "Second-tempo program mix differs");
    expectLevel(poly, 625, 750, 96, "Track-specific note-off timing differs");
    require(renderMidiMusic(multiple, bank, output).samples == poly.samples,
            "MIDI rendering is nondeterministic");

    bank.initialPrograms[0] = 0;
    bank.programs[0] = MidiInstrument{ramp, 1000, 60, 0, std::nullopt};
    const auto pitch = score(0, 500,
                             {{
                                 0,
                                 0xb0,
                                 7,
                                 127,
                                 0,
                                 0x90,
                                 60,
                                 127,
                                 8,
                                 0x80,
                                 60,
                                 0,
                                 0,
                                 0xff,
                                 0x2f,
                                 0,
                             }});
    require(renderMidiMusic(pitch, bank, {1000, 12}).samples ==
                Bytes{128, 160, 192, 128, 128, 128, 128, 128},
            "Octave transpose or one-shot source exhaustion differs");
    bank.programs[0] = MidiInstrument{ramp, 500, 62, 2, std::nullopt};
    require(renderMidiMusic(pitch, bank, output).samples ==
                Bytes{128, 136, 144, 152, 160, 168, 176, 184},
            "Sample-rate conversion, instrument tuning, or interpolation differs");

    bank.programs[0] = MidiInstrument{strong, 1000, 60, 0, std::nullopt};
    const auto repeatedKey =
        score(0, 500,
              {{
                  0,  0xb0, 7, 127,  0,  0x90, 60, 127, 2, 0xc0, 7,    0,    0x90,
                  60, 127,  1, 0x80, 60, 0,    2,  60,  0, 1,    0xff, 0x2f, 0,
              }});
    require(renderMidiMusic(repeatedKey, bank, output).samples ==
                Bytes{192, 128, 192, 192, 192, 128},
            "A finished one-shot's note-off incorrectly muted a newer voice");
    bank.programs[0].reset();
    require(renderMidiMusic(repeatedKey, bank, output).samples ==
                Bytes{128, 128, 192, 192, 192, 128},
            "An unmapped note's note-off incorrectly muted a newer voice");

    bank.programs[0] = MidiInstrument{strong, 1000, 60, 0, 0};
    const auto sustain = score(0, 0xe728,
                               {{
                                   0,    0xb0, 7, 127, 0,    64, 127, 0, 0x90, 60,   64, 4,
                                   0x80, 60,   0, 3,   0xb0, 64, 0,   1, 0xff, 0x2f, 0,
                               }});
    const auto pedal = renderMidiMusic(sustain, bank, output);
    require(pedal.samples.size() == 8, "SMPTE division did not yield one tick per frame");
    expectLevel(pedal, 0, 7, 160, "Velocity level or sustain pedal differs");
    expectLevel(pedal, 7, 8, 128, "Pedal release failed to end the note");

    const auto fractional = score(0, 1000,
                                  {{
                                      0,
                                      0x90,
                                      60,
                                      127,
                                      1,
                                      0xb0,
                                      11,
                                      127,
                                      1,
                                      11,
                                      127,
                                      1,
                                      0xff,
                                      0x2f,
                                      0,
                                  }});
    require(renderMidiMusic(fractional, bank, output).samples.size() == 1,
            "Fractional frame remainder was lost across events");

    auto truncated = single;
    truncated.pop_back();
    rejects(truncated, bank, "truncated chunk");
    rejects(score(2, 96, {{0, 0xff, 0x2f, 0}}), bank, "format 0");
    rejects(score(0, 0, {{0, 0xff, 0x2f, 0}}), bank, "zero ticks");
    rejects(score(0, 96, {{0, 0x90, 60, 127}}), bank, "missing end-of-track");
    rejects(score(0, 96, {{0, 0xff, 0x2f, 0, 0}}), bank, "end-of-track must be the last");
    rejects(score(0, 96, {{0x80, 0x80, 0x80, 0x80, 0, 0xff, 0x2f, 0}}), bank, "exceeds four bytes");
    rejects(score(0, 96, {{0, 0x90, 60, 128, 0, 0xff, 0x2f, 0}}), bank, "unexpected status byte");
    rejects(score(0, 96, {{0, 0xff, 0x51, 3, 0, 0, 0, 0, 0xff, 0x2f, 0}}), bank, "invalid tempo");
    rejects(score(0, 96, {{0, 0x90, 60, 127, 0, 0xf7, 0, 0, 60, 0, 0, 0xff, 0x2f, 0}}), bank,
            "missing running status");
    rejects(score(0, 1, {{0xff, 0xff, 0xff, 0x7f, 0xff, 0x2f, 0}}), bank, "duration exceeds");
}

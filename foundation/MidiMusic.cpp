#include "MidiMusic.h"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <string>
#include <string_view>

namespace antcolonysim {
namespace {

using Bytes = std::span<const std::uint8_t>;

constexpr std::size_t maximumScoreBytes = 16 * 1024 * 1024;
constexpr std::size_t maximumEvents = 1'000'000;
constexpr std::size_t maximumVoices = 64;
constexpr std::uint64_t maximumSeconds = 600;
constexpr std::uint64_t maximumVoiceFrames = 500'000'000;
constexpr std::uint32_t defaultTempo = 500'000;
constexpr std::uint8_t tempoStatus = 0xff;

[[noreturn]] void invalid(std::string_view reason) {
    throw std::runtime_error("Invalid MIDI score: " + std::string(reason));
}

class Reader {
  public:
    explicit Reader(Bytes bytes) : bytes_(bytes) {}
    [[nodiscard]] bool empty() const noexcept {
        return bytes_.empty();
    }

    Bytes take(std::size_t count) {
        if (count > bytes_.size())
            invalid("truncated chunk or event");
        const auto result = bytes_.first(count);
        bytes_ = bytes_.subspan(count);
        return result;
    }

    [[nodiscard]] std::uint8_t peek() const {
        if (empty())
            invalid("truncated track event");
        return bytes_.front();
    }

    std::uint8_t byte() {
        return take(1).front();
    }

    std::uint8_t dataByte() {
        const auto data = byte();
        if (data >= 0x80)
            invalid("unexpected status byte in event data");
        return data;
    }

    std::uint32_t bigEndian(std::size_t count) {
        std::uint32_t result = 0;
        for (const auto part : take(count))
            result = (result << 8) | part;
        return result;
    }

    std::uint32_t variable() {
        std::uint32_t result = 0;
        for (int i = 0; i < 4; ++i) {
            const auto part = byte();
            result = (result << 7) | (part & 0x7fU);
            if ((part & 0x80) == 0)
                return result;
        }
        invalid("variable-length value exceeds four bytes");
    }

  private:
    Bytes bytes_;
};

struct Event {
    std::uint64_t tick;
    std::uint8_t status;
    std::uint8_t first;
    std::uint8_t second;
    std::uint32_t tempo{};
};

struct Score {
    std::uint16_t division;
    std::uint64_t end{};
    std::vector<Event> events;

    void append(Event event) {
        if (events.size() == maximumEvents)
            invalid("too many renderable events");
        events.push_back(event);
    }
};

void readTrack(Bytes bytes, Score &score) {
    Reader track(bytes);
    std::uint64_t tick = 0;
    std::uint8_t running = 0;
    while (!track.empty()) {
        tick += track.variable();
        const auto status = track.peek() >= 0x80 ? track.byte() : running;
        if (status >= 0x80 && status < 0xf0) {
            running = status;
            const auto kind = status >> 4;
            const auto first = track.dataByte();
            const auto second = kind == 0xc || kind == 0xd ? std::uint8_t{} : track.dataByte();
            if (kind == 0x8 || kind == 0x9 || kind == 0xb || kind == 0xc || kind == 0xe) {
                score.append({tick, status, first, second});
            }
            continue;
        }
        running = 0;
        if (status == 0xff) {
            const auto type = track.dataByte();
            Reader data(track.take(track.variable()));
            if (type == 0x2f) {
                if (!data.empty() || !track.empty())
                    invalid("end-of-track must be the last event and have no data");
                score.end = std::max(score.end, tick);
                return;
            }
            if (type == 0x51) {
                const auto tempo = data.bigEndian(3);
                if (!data.empty() || tempo == 0)
                    invalid("invalid tempo event");
                score.append({tick, tempoStatus, 0, 0, tempo});
            }
        } else if (status == 0xf0 || status == 0xf7) {
            track.take(track.variable());
        } else {
            invalid("unsupported status or missing running status");
        }
    }
    invalid("missing end-of-track event");
}

Score readScore(Bytes bytes) {
    if (bytes.size() > maximumScoreBytes)
        invalid("file exceeds the renderer's size limit");
    constexpr std::array<std::uint8_t, 4> headerTag{'M', 'T', 'h', 'd'};
    constexpr std::array<std::uint8_t, 4> trackTag{'M', 'T', 'r', 'k'};
    Reader file(bytes);
    if (!std::ranges::equal(file.take(4), headerTag))
        invalid("missing Standard MIDI File header");
    Reader header(file.take(file.bigEndian(4)));
    const auto format = header.bigEndian(2);
    const auto tracks = header.bigEndian(2);
    const auto division = static_cast<std::uint16_t>(header.bigEndian(2));
    if (format > 1 || tracks == 0 || (format == 0 && tracks != 1)) {
        invalid("expected format 0 or synchronous format 1 with a valid track count");
    }

    Score score{division, 0, {}};
    std::uint32_t loaded = 0;
    while (!file.empty()) {
        const auto tag = file.take(4);
        const auto chunk = file.take(file.bigEndian(4));
        if (std::ranges::equal(tag, trackTag)) {
            if (++loaded > tracks)
                invalid("more track chunks than declared");
            readTrack(chunk, score);
        }
    }
    if (loaded != tracks)
        invalid("missing declared track chunks");

    std::stable_sort(score.events.begin(), score.events.end(),
                     [](const Event &a, const Event &b) { return a.tick < b.tick; });
    return score;
}

class FrameClock {
  public:
    FrameClock(std::uint16_t division, std::uint32_t sampleRate)
        : rate_(sampleRate), maximumFrames_(sampleRate * maximumSeconds),
          smpte_((division & 0x8000) != 0) {
        if (!smpte_) {
            if (division == 0)
                invalid("zero ticks per quarter note");
            denominator_ = static_cast<std::uint64_t>(division) * 1'000'000;
            setTempo(defaultTempo);
            return;
        }

        const auto encodedRate = 256U - (division >> 8);
        const auto ticksPerFrame = division & 0xffU;
        if ((encodedRate != 24 && encodedRate != 25 && encodedRate != 29 && encodedRate != 30) ||
            ticksPerFrame == 0) {
            invalid("invalid SMPTE time division");
        }
        denominator_ = (encodedRate == 29 ? 30'000U : encodedRate) * ticksPerFrame;
        numerator_ = static_cast<std::uint64_t>(rate_) * (encodedRate == 29 ? 1001U : 1U);
    }

    void setTempo(std::uint32_t microseconds) noexcept {
        if (!smpte_)
            numerator_ = static_cast<std::uint64_t>(microseconds) * rate_;
    }

    std::size_t advance(std::uint64_t tick) {
        const auto delta = tick - tick_;
        // Keep the fractional frame remainder across event and tempo boundaries.
        const auto remainingUnits = (maximumFrames_ - frame_ + 1) * denominator_ - 1 - remainder_;
        if (delta > remainingUnits / numerator_)
            invalid("rendered duration exceeds ten minutes");
        const auto units = delta * numerator_ + remainder_;
        frame_ += units / denominator_;
        remainder_ = units % denominator_;
        tick_ = tick;
        return static_cast<std::size_t>(frame_);
    }

  private:
    std::uint32_t rate_;
    std::uint64_t maximumFrames_;
    bool smpte_;
    std::uint64_t denominator_{};
    std::uint64_t numerator_{};
    std::uint64_t tick_{};
    std::uint64_t frame_{};
    std::uint64_t remainder_{};
};

struct Channel {
    std::uint8_t program{};
    std::uint8_t volume = 100;
    std::uint8_t expression = 127;
    bool sustain{};
    double bend{};
};

struct Voice {
    const MidiInstrument *instrument;
    std::uint8_t channel;
    std::uint8_t note;
    std::uint8_t velocity;
    bool held = true;
    bool finished{};
    double phase{};
    double step{};
};

class Mixer {
  public:
    Mixer(const MidiSampleBank &bank, MidiRenderOptions options) : bank_(bank), options_(options) {
        voices_.reserve(maximumVoices);
        for (std::size_t channel = 0; channel < channels_.size(); ++channel) {
            channels_[channel].program = bank.initialPrograms[channel];
        }
    }

    void event(const Event &event) {
        const auto channel = static_cast<std::uint8_t>(event.status & 0x0f);
        auto &state = channels_[channel];
        switch (event.status >> 4) {
        case 0x8:
        case 0x9:
            if ((event.status >> 4) == 0x9 && event.second != 0) {
                const auto &instrument = bank_.programs[state.program];
                if (voices_.size() == maximumVoices)
                    voices_.erase(voices_.begin());
                auto &voice = voices_.emplace_back(Voice{
                    instrument ? &*instrument : nullptr,
                    channel,
                    event.first,
                    event.second,
                });
                voice.finished = !instrument;
                if (instrument)
                    updatePitch(voice);
            } else {
                const auto voice = std::ranges::find_if(voices_, [&](const Voice &candidate) {
                    return candidate.channel == channel && candidate.note == event.first &&
                           candidate.held;
                });
                if (voice != voices_.end()) {
                    if (state.sustain)
                        voice->held = false;
                    else
                        voices_.erase(voice);
                }
            }
            break;
        case 0xb:
            control(channel, event.first, event.second);
            break;
        case 0xc:
            state.program = event.first;
            break;
        case 0xe:
            state.bend = (event.first + 128 * event.second - 8192) / 4096.0;
            for (auto &voice : voices_) {
                if (voice.channel == channel && !voice.finished)
                    updatePitch(voice);
            }
            break;
        }
    }

    void render(std::span<std::uint8_t> output) {
        std::array<double, 1024> mix;
        while (!output.empty()) {
            const auto count = std::min(output.size(), mix.size());
            const auto sounding =
                std::ranges::count_if(voices_, [](const Voice &voice) { return !voice.finished; });
            const auto work = count * static_cast<std::size_t>(sounding);
            if (work > remainingVoiceFrames_)
                invalid("rendering workload is too large");
            remainingVoiceFrames_ -= work;
            if (sounding == 0) {
                std::ranges::fill(output, std::uint8_t{128});
                return;
            }
            const auto block = std::span{mix}.first(count);
            std::ranges::fill(block, 0.0);
            for (auto &voice : voices_) {
                if (!voice.finished)
                    mixVoice(voice, block);
            }
            // A finished one-shot still owns its key until its matching note-off.
            std::erase_if(voices_,
                          [](const Voice &voice) { return voice.finished && !voice.held; });
            for (std::size_t i = 0; i < count; ++i) {
                output[i] =
                    static_cast<std::uint8_t>(std::clamp(128L + std::lround(block[i]), 0L, 255L));
            }
            output = output.subspan(count);
        }
    }

  private:
    void updatePitch(Voice &voice) const {
        const auto &sample = *voice.instrument;
        const auto displacement =
            voice.note + options_.transpose + sample.tuneSemitones - sample.rootNote;
        const auto semitones = displacement + channels_[voice.channel].bend;
        voice.step = static_cast<double>(sample.sampleRate) / options_.sampleRate *
                     std::exp2(semitones / 12);
    }

    void control(std::uint8_t channel, std::uint8_t controller, std::uint8_t value) {
        auto &state = channels_[channel];
        switch (controller) {
        case 7:
            state.volume = value;
            break;
        case 11:
            state.expression = value;
            break;
        case 64:
            state.sustain = value >= 64;
            if (!state.sustain) {
                std::erase_if(voices_, [channel](const Voice &voice) {
                    return voice.channel == channel && !voice.held;
                });
            }
            break;
        case 120:
            std::erase_if(voices_,
                          [channel](const Voice &voice) { return voice.channel == channel; });
            break;
        case 121:
            state.expression = 127;
            state.bend = 0;
            state.sustain = false;
            std::erase_if(voices_, [channel](const Voice &voice) {
                return voice.channel == channel && !voice.held;
            });
            for (auto &voice : voices_) {
                if (voice.channel == channel && !voice.finished)
                    updatePitch(voice);
            }
            break;
        case 123:
            if (state.sustain) {
                for (auto &voice : voices_) {
                    if (voice.channel == channel)
                        voice.held = false;
                }
            } else {
                std::erase_if(voices_,
                              [channel](const Voice &voice) { return voice.channel == channel; });
            }
            break;
        }
    }

    void mixVoice(Voice &voice, std::span<double> output) const {
        const auto &state = channels_[voice.channel];
        const auto &instrument = *voice.instrument;
        const auto samples = instrument.samples;
        const auto end = static_cast<double>(samples.size());
        const double level =
            (voice.velocity * state.volume * state.expression) / (127.0 * 127 * 127);
        for (auto &sample : output) {
            if (voice.phase >= end) {
                if (!instrument.loopStart) {
                    voice.finished = true;
                    return;
                }
                const auto start = static_cast<double>(*instrument.loopStart);
                voice.phase = start + std::fmod(voice.phase - start, end - start);
                if (voice.phase >= end)
                    voice.phase = start;
            }
            const auto first = static_cast<std::size_t>(voice.phase);
            const auto next =
                first + 1 < samples.size() ? first + 1 : instrument.loopStart.value_or(first);
            const auto fraction = voice.phase - static_cast<double>(first);
            const auto amplitude = static_cast<int>(samples[first]) - 128 +
                                   (samples[next] - samples[first]) * fraction;
            sample += amplitude * level;
            voice.phase += voice.step;
        }
    }

    const MidiSampleBank &bank_;
    MidiRenderOptions options_;
    std::array<Channel, 16> channels_{};
    std::vector<Voice> voices_;
    std::uint64_t remainingVoiceFrames_ = maximumVoiceFrames;
};

} // namespace

MidiPcm renderMidiMusic(Bytes bytes, const MidiSampleBank &bank, MidiRenderOptions options) {
    if (options.sampleRate < 1000 || options.sampleRate > 96'000 || options.transpose < -128 ||
        options.transpose > 127) {
        throw std::invalid_argument(
            "MIDI output requires a rate of 1000 to 96000 Hz and a signed-byte transpose.");
    }
    if (std::ranges::any_of(bank.initialPrograms,
                            [](std::uint8_t program) { return program > 127; })) {
        throw std::invalid_argument("Invalid initial MIDI program number.");
    }
    for (const auto &instrument : bank.programs) {
        if (instrument &&
            (instrument->sampleRate == 0 || instrument->sampleRate > 192'000 ||
             instrument->samples.empty() || instrument->samples.size() > maximumScoreBytes ||
             instrument->rootNote < 0 || instrument->rootNote > 127 ||
             instrument->tuneSemitones < -128 || instrument->tuneSemitones > 127 ||
             (instrument->loopStart && *instrument->loopStart >= instrument->samples.size()))) {
            throw std::invalid_argument("Invalid MIDI sample-bank instrument.");
        }
    }

    const auto score = readScore(bytes);
    FrameClock clock(score.division, options.sampleRate);
    std::vector<std::size_t> positions;
    positions.reserve(score.events.size());
    for (const auto &event : score.events) {
        positions.push_back(clock.advance(event.tick));
        if (event.status == tempoStatus)
            clock.setTempo(event.tempo);
    }

    MidiPcm result{options.sampleRate, std::vector<std::uint8_t>(clock.advance(score.end))};
    Mixer mixer(bank, options);
    const auto pcm = std::span{result.samples};
    std::size_t previous = 0;
    for (std::size_t i = 0; i < score.events.size(); ++i) {
        const auto end = positions[i];
        mixer.render(pcm.subspan(previous, end - previous));
        if (score.events[i].status != tempoStatus)
            mixer.event(score.events[i]);
        previous = end;
    }
    mixer.render(pcm.subspan(previous));
    return result;
}

} // namespace antcolonysim

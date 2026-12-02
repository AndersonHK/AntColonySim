#pragma once

#include <cstdint>
#include <span>
#include <stdexcept>
#include <vector>

namespace event_import {
// Physical operands and data addresses in the fingerprinted English VGA
// edition. Event images, coordinates and animation tables belong to the
// caller's installation. Only the resulting local file names their frames.
class EventFields {
  public:
    explicit EventFields(std::span<const std::uint8_t> exe) : exe_(exe) {}
    std::uint8_t byte(std::size_t address) const {
        if (address >= exe_.size())
            throw std::runtime_error("Missing DOS event field");
        return exe_[address];
    }
    unsigned word(std::size_t address) const {
        return byte(address) | (static_cast<unsigned>(byte(address + 1)) << 8);
    }

  private:
    std::span<const std::uint8_t> exe_;
};

class ClipWriter {
  public:
    void clip(unsigned key, bool repeat, unsigned count) {
        if (!count || count > 256)
            throw std::runtime_error("Invalid DOS event frame count");
        word(key);
        bytes.push_back(repeat ? 2 : 0);
        bytes.push_back(0);
        word(count);
    }
    void frame(unsigned ticks, unsigned picture = 0xffff, unsigned x = 0, unsigned y = 0) {
        // The host timeline has historically rounded picture intervals to an
        // even millisecond. The DOS event clock advances three times per BIOS tick.
        constexpr std::uint64_t denominator = 2ull * 3 * 1193182;
        const auto ms = 2 * ((std::uint64_t{ticks} * 65536 * 1000 + denominator / 2) / denominator);
        if (!ms || ms > 65535 || (picture > 32767 && picture != 0xffff))
            throw std::runtime_error("Unsupported DOS event frame");
        word(static_cast<unsigned>(ms));
        word(picture);
        word(x);
        word(y);
    }
    std::vector<std::uint8_t> bytes{'S', 'A', 'E', 'V', 'E', 'N', 'T', 'S', 1, 0, 3, 0};

  private:
    void word(unsigned value) {
        if (value > 65535)
            throw std::runtime_error("DOS event value outside its wire format");
        bytes.push_back(static_cast<std::uint8_t>(value));
        bytes.push_back(static_cast<std::uint8_t>(value >> 8));
    }
};

inline std::vector<std::uint8_t> composition(std::span<const std::uint8_t> verifiedExe) {
    EventFields fields(verifiedExe);
    ClipWriter out;
    out.clip(1, false, 2);
    out.frame(fields.word(328239));
    out.frame(fields.word(328335), fields.word(328308), fields.word(373588), fields.word(373590));

    const auto interval = fields.word(327855);
    if (!interval)
        throw std::runtime_error("Missing DOS event interval");
    const auto length = fields.word(327838) / interval;
    auto pose = fields.word(327830);
    const unsigned lastPose = fields.byte(328032), repeatFrom = fields.word(328036);
    if (lastPose > 255 || pose > lastPose || repeatFrom > lastPose)
        throw std::runtime_error("Invalid DOS event pose range");
    out.clip(2, false, length);
    out.frame(interval);
    for (unsigned index = 1; index < length; ++index) {
        const auto point = 373572 + pose * 4;
        out.frame(interval, fields.word(327759) + pose, fields.word(point), fields.word(point + 2));
        pose = pose == lastPose ? repeatFrom : pose + 1;
    }

    const unsigned count = 1u + fields.byte(306669);
    out.clip(3, true, count);
    for (unsigned i = 0; i < count; ++i)
        out.frame(fields.word(306655), fields.word(306706) + fields.word(373220 + i * 2),
                  fields.byte(306616), fields.byte(306620));
    return out.bytes;
}
} // namespace event_import

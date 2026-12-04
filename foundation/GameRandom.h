#pragma once
#include <cstdint>
#include <stdexcept>

namespace antcolonysim {
// Private 16-bit shift register used by the SRand family in the resident image.
class GameRandom {
public:
    explicit constexpr GameRandom(std::uint16_t seed) : state_(seed) {}
    [[nodiscard]] constexpr std::uint16_t state() const { return state_; }
    constexpr std::uint16_t next() {
        const auto feedback = (state_ & 0x8000u) ? 0x1bf5u : 0u;
        state_ = static_cast<std::uint16_t>((static_cast<unsigned>(state_) << 1) ^ feedback);
        return state_;
    }
    constexpr int draw(int limit) {
        if (limit < 1 || limit > 0xffff) throw std::invalid_argument("SRand range must fit a nonzero DOS word");
        return next() % limit;
    }
private:
    std::uint16_t state_;
};
}


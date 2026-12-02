#include "PatchSeeds.h"

#include "GameRandom.h"

namespace antcolonysim {
namespace {

constexpr std::uint32_t multiplier = 214013;
constexpr std::uint32_t increment = 2531011;

CrtRandom15 warmedYardRandom(std::chrono::milliseconds elapsed) noexcept {
    constexpr std::uint64_t timerHz = 1'193'182;
    constexpr std::uint64_t counterRange = 1ULL << 16;
    constexpr auto timerDivisorMs = counterRange * 1'000;
    const auto milliseconds = elapsed.count() > 0 ? static_cast<std::uint64_t>(elapsed.count()) : 0;
    // Removing a whole counter period preserves the low word and bounds the product.
    const auto phase = milliseconds % (timerDivisorMs * counterRange);
    const auto tick = static_cast<std::uint16_t>(phase * timerHz / timerDivisorMs);

    GameRandom warmup(static_cast<std::uint16_t>(tick ^ 0x3751u));
    CrtRandom15 stream(tick);
    stream.discard(static_cast<std::uint64_t>(warmup.draw(128)));
    return stream;
}

} // namespace

CrtRandom15::CrtRandom15(std::uint32_t seed) noexcept : state_(seed) {}

void CrtRandom15::reset(std::uint32_t seed) noexcept {
    state_ = seed;
}

std::uint16_t CrtRandom15::next() noexcept {
    state_ = state_ * multiplier + increment;
    return static_cast<std::uint16_t>((state_ >> 16) & 0x7fffu);
}

void CrtRandom15::discard(std::uint64_t draws) noexcept {
    auto factor = multiplier;
    auto bias = increment;
    // Squaring an affine step x -> factor*x + bias doubles the number of draws it skips.
    while (draws) {
        if (draws & 1)
            state_ = factor * state_ + bias;
        bias = factor * bias + bias;
        factor *= factor;
        draws >>= 1;
    }
}

YardSeedSequence::YardSeedSequence(std::chrono::milliseconds elapsed) noexcept
    : random_(warmedYardRandom(elapsed)) {}

void YardSeedSequence::fillNext(std::span<std::uint16_t> patchSeeds) noexcept {
    constexpr std::uint16_t lastDraw = 0x7fff;
    constexpr std::uint16_t halfRange = 0x4000;
    for (auto &seed : patchSeeds) {
        const auto draw = random_.next();
        // The maximum draw wraps to zero. Adding half the 15-bit range wraps by toggling its top bit.
        seed = static_cast<std::uint16_t>((draw == lastDraw ? 0 : draw) ^ halfRange);
    }
}

bool fillPatchSeeds(std::span<std::uint16_t> output, std::uint32_t seed, std::uint64_t warmup,
                    PatchSeedScale scale) noexcept {
    if (scale.modulus == 0)
        return false;

    CrtRandom15 random(seed);
    random.discard(warmup);
    for (auto &patchSeed : output) {
        const auto adjusted = std::int64_t{random.next() % scale.modulus} + scale.offset;
        patchSeed = static_cast<std::uint16_t>(static_cast<std::uint32_t>(adjusted) & scale.mask);
    }
    return true;
}

std::optional<std::uint16_t> patchSeedAt(std::span<const std::uint16_t> table, std::size_t row,
                                         std::size_t column, std::size_t stride) noexcept {
    if (column >= stride || column >= table.size() || row > (table.size() - 1 - column) / stride) {
        return std::nullopt;
    }
    return table[row * stride + column];
}

} // namespace antcolonysim

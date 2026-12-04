#pragma once

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>

namespace antcolonysim {

// An instance-local copy of the Microsoft CRT's 32-bit linear congruential sequence.
class CrtRandom15 final {
  public:
    explicit CrtRandom15(std::uint32_t seed) noexcept;

    void reset(std::uint32_t seed) noexcept;
    [[nodiscard]] std::uint32_t state() const noexcept { return state_; }
    [[nodiscard]] std::uint16_t next() noexcept;
    void discard(std::uint64_t draws) noexcept;

  private:
    std::uint32_t state_;
};

// Seeded when the host first starts a yard. Consecutive calls consume the
// same stream and write patch seeds in the destination's order.
class YardSeedSequence final {
  public:
    explicit YardSeedSequence(std::chrono::milliseconds elapsed) noexcept;
    void fillNext(std::span<std::uint16_t> patchSeeds) noexcept;

  private:
    CrtRandom15 random_;
};

struct PatchSeedScale {
    std::uint32_t modulus = 32'768;
    std::int32_t offset{};
    std::uint16_t mask = 0xffff;
};

// Fills in storage order with ((draw % modulus) + offset) & mask. A zero modulus
// leaves the destination intact. Zero seeds and zero output values are valid.
[[nodiscard]] bool fillPatchSeeds(std::span<std::uint16_t> output, std::uint32_t seed,
                                  std::uint64_t warmup, PatchSeedScale scale = {}) noexcept;

// Selects a row-major entry and returns empty when its coordinates fall outside storage.
[[nodiscard]] std::optional<std::uint16_t> patchSeedAt(std::span<const std::uint16_t> table,
                                                       std::size_t row, std::size_t column,
                                                       std::size_t stride) noexcept;

} // namespace antcolonysim

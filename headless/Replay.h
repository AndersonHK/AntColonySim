#pragma once

#include <filesystem>
#include <cstdint>
#include <span>

namespace antcolonysim::headless {

template <class Integer>
std::uint64_t replayHash(std::span<const Integer> values) {
    std::uint64_t hash = 14'695'981'039'346'656'037ULL;
    for (const auto value : values) {
        for (std::size_t byte = 0; byte < sizeof(Integer); ++byte) {
            hash ^= (value >> (8 * byte)) & 255;
            hash *= 1'099'511'628'211ULL;
        }
    }
    return hash;
}

inline std::uint64_t snapshotHash(std::span<const std::uint8_t> bytes) {
    return replayHash(bytes);
}

} // namespace antcolonysim::headless

void runReplay(const std::filesystem::path &script, const std::filesystem::path &data);

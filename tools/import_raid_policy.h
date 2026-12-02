#pragma once

#include "../foundation/RaidPolicy.h"

#include <cstddef>
#include <cstdint>
#include <span>
#include <stdexcept>
#include <vector>

namespace raid_policy_import {

// The caller verifies the full supported executable's SHA-256. Read only
// numerical operands, and validate their individual encoding at each site.
[[nodiscard]] inline std::vector<std::uint8_t> composition(std::span<const std::uint8_t> exe) {
    const auto byte = [&](std::size_t offset) {
        if (offset >= exe.size())
            throw std::runtime_error("Truncated raid policy operand");
        return exe[offset];
    };
    const auto validate = [&](std::size_t offset, unsigned opcode) {
        if (byte(offset) != opcode)
            throw std::runtime_error("Unsupported raid policy operand");
    };
    const auto imm8 = [&](std::size_t offset, unsigned leadingOpcode) -> unsigned {
        validate(offset, leadingOpcode);
        return byte(offset + 1);
    };
    const auto imm16 = [&](std::size_t offset, unsigned leadingOpcode) -> unsigned {
        validate(offset, leadingOpcode);
        return byte(offset + 1) | (static_cast<unsigned>(byte(offset + 2)) << 8);
    };
    const auto implicitShiftFactor = [&](std::size_t offset, unsigned operation) {
        validate(offset, 0xd1);
        validate(offset + 1, operation);
        return 1u << 1;
    };
    std::vector<std::uint8_t> bytes;
    bytes.reserve(antcolonysim::raidPolicyBytes);
    const auto word = [&](unsigned value) {
        bytes.push_back(static_cast<std::uint8_t>(value));
        bytes.push_back(static_cast<std::uint8_t>(value >> 8));
    };

    word(imm16(95800, 0x3d));                 // Critical health
    word(imm8(95855, 0xfe));                  // Urgent health
    word(imm8(95872, 0xfe));                  // Recovery health
    word(implicitShiftFactor(95813, 0xf8));   // Emergency population divisor
    word(implicitShiftFactor(95920, 0xe0));   // Expansion floor multiplier
    word(imm8(95937, 0x3f));                  // Mature population
    word(imm16(95976, 0xb9));                 // Mature population divisor
    word(imm8(96014, 0x3f));                  // Opportunistic population
    word(imm16(17719, 0x25) + 1);             // First probe's random mask
    word(imm16(17785, 0x25) + 1);             // Second probe's random mask
    word(imm16(96070, 0x05));                 // Minimum attack window
    word(imm16(96060, 0xb8));                 // Additional attack window range
    static_cast<void>(antcolonysim::decodeRaidPolicy(bytes));
    return bytes;
}

} // namespace raid_policy_import

#pragma once

#include "../foundation/YardArtLayout.h"
#include "x86_16_decoder.h"

#include <span>
#include <vector>

namespace yard_presentation_import {

// Offsets identify initialized data and selected instruction operands in the
// supported, digest-verified English VGA executable.
inline std::vector<std::uint8_t> composition(std::span<const std::uint8_t> exe) {
    using namespace x86_16;
    constexpr std::size_t markerOffset = 481330;
    constexpr std::size_t yardCode = 295712;
    constexpr std::size_t markerBytes = 16;
    if (exe.size() < markerOffset + markerBytes)
        throw std::runtime_error("Missing DOS Yard presentation data");
    const auto immediate = [&](unsigned pc, Opcode opcode, Register target) -> unsigned {
        const auto result = decode(exe, yardCode + pc);
        if (result && result.instruction.opcode == opcode) {
            const auto *reg = std::get_if<Register>(&result.instruction.first);
            const auto *value = std::get_if<Immediate>(&result.instruction.second);
            if (reg && *reg == target && value) return value->value;
        }
        throw std::runtime_error("Invalid DOS Yard presentation operand");
    };
    const auto marker = exe.subspan(markerOffset, markerBytes);
    std::vector<std::uint8_t> out(marker.begin(), marker.end());
    const auto write = [&](unsigned value) {
        out.push_back(static_cast<std::uint8_t>(value));
        out.push_back(static_cast<std::uint8_t>(value >> 8));
    };
    write(immediate(0x0f2b, Opcode::Add, Register::AX)); // flock x
    write(immediate(0x0f0a, Opcode::Add, Register::AX)); // flock y

    // LEA AX,SS:[DI+disp8] adds the column offset before the column pitch multiply.
    constexpr std::size_t blackBar = yardCode + 0x15aa;
    if (exe[blackBar] != 0x36 || exe[blackBar + 1] != 0x8d || exe[blackBar + 2] != 0x45)
        throw std::runtime_error("Invalid DOS Yard population column operand");
    write(exe[blackBar + 3] * immediate(0x15ae, Opcode::Move, Register::CX));
    write(immediate(0x16a2, Opcode::Add, Register::AX)); // red bar x
    const auto barBottom = immediate(0x15cf, Opcode::Add, Register::AX);
    if (barBottom != immediate(0x16ad, Opcode::Add, Register::CX))
        throw std::runtime_error("DOS Yard population bars have inconsistent baselines");
    write(barBottom);
    write(immediate(0x15db, Opcode::Add, Register::CX)); // black bar width
    write(immediate(0x16b9, Opcode::Add, Register::AX)); // red bar width

    const auto drops = decode(exe, yardCode + 0x0e1e);
    const auto *wakeCount = std::get_if<Immediate>(&drops.instruction.second);
    const auto *loopCounter = std::get_if<Memory>(&drops.instruction.first);
    if (!drops || drops.instruction.opcode != Opcode::Move || !wakeCount || !loopCounter ||
        loopCounter->base != Register::BP || loopCounter->displacement != 0xfffe)
        throw std::runtime_error("Invalid DOS Yard rain count operand");
    write(wakeCount->value);
    write(immediate(0x0e32, Opcode::Add, Register::SI)); // rain left
    write(immediate(0x0e26, Opcode::Move, Register::AX)); // rain width
    write(immediate(0x0e35, Opcode::Move, Register::AX)); // rain height
    (void)antcolonysim::decodeYardArtLayout(out);
    return out;
}

} // namespace yard_presentation_import

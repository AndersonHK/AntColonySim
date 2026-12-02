#pragma once

#include "../foundation/YardActorData.h"
#include "x86_16_decoder.h"

#include <bit>
#include <vector>

namespace yard_actor_import {

// The caller verifies the complete executable digest before reading these records.
inline std::vector<std::uint8_t> composition(std::span<const std::uint8_t> exe) {
    using namespace x86_16;
    constexpr std::size_t simulation = 263280; // S06:35F5
    constexpr std::size_t presentation = 295712; // S13:384C
    constexpr std::size_t resident = 370736; // installed initialized data at segment 3D57
    constexpr std::size_t yardData = 470512; // initialized static data addressed by S06
    const auto invalid = [] { throw std::runtime_error("Invalid DOS Yard actor operand"); };
    const auto isRegister = [](const Operand &operand, Register reg) {
        const auto *value = std::get_if<Register>(&operand);
        return value && *value == reg;
    };
    const auto instruction = [&](std::size_t pc, Opcode opcode) {
        const auto decoded = decode(exe, pc);
        if (!decoded || decoded.instruction.opcode != opcode) invalid();
        return decoded.instruction;
    };
    const auto immediate = [&](std::size_t pc, Opcode opcode, Register reg) {
        const auto op = instruction(pc, opcode);
        const auto *target = std::get_if<Register>(&op.first);
        const auto *value = std::get_if<Immediate>(&op.second);
        if (!target || *target != reg || !value) invalid();
        return static_cast<int>(std::bit_cast<std::int16_t>(value->value));
    };
    const auto memoryImmediate = [&](std::size_t pc, Opcode opcode, std::uint16_t address,
                                     Register base = Register::None) {
        const auto op = instruction(pc, opcode);
        const auto *target = std::get_if<Memory>(&op.first);
        const auto *value = std::get_if<Immediate>(&op.second);
        if (!target || target->width != Width::Word || target->base != base ||
            target->index != Register::None || target->displacement != address || !value)
            invalid();
        return static_cast<int>(value->value);
    };
    const auto store = [&](std::size_t offset, std::uint16_t field) {
        return memoryImmediate(simulation + offset, Opcode::Move, field);
    };
    const auto compare = [&](std::size_t offset, std::uint16_t field,
                             Register base = Register::None) {
        return memoryImmediate(simulation + offset, Opcode::Compare, field, base);
    };
    const auto ax = [&](std::size_t offset) {
        return immediate(simulation + offset, Opcode::Move, Register::AX);
    };

    std::vector<std::uint8_t> out;
    out.reserve(antcolonysim::yardActorBytes);
    const auto write = [&](int value) {
        const auto word = static_cast<std::uint16_t>(value);
        out.push_back(static_cast<std::uint8_t>(word));
        out.push_back(static_cast<std::uint8_t>(word >> 8));
    };
    // Startup position records and spawn pose for the first cat visit.
    for (const int value : {store(0x0019, 0x0c2c), store(0x0024, 0x0c2e),
                            store(0x005d, 0x04be), store(0x0068, 0x04c6),
                            store(0x17ce, 0x02be), store(0x17d9, 0x032c)})
        write(value);
    const auto zeroAx = instruction(simulation + 0x0082, Opcode::Subtract);
    const auto dogFacing = instruction(simulation + 0x00f0, Opcode::Move);
    const auto *direction = std::get_if<Memory>(&dogFacing.first);
    if (!isRegister(zeroAx.first, Register::AX) || !isRegister(zeroAx.second, Register::AX) ||
        !direction || direction->displacement != 0x0506 ||
        !isRegister(dogFacing.second, Register::AX)) invalid();
    for (const int value : {ax(0x006f), store(0x002f, 0x0c34), 0, ax(0x006f),
                            store(0x17e4, 0x0240), ax(0x0144)})
        write(value);

    // Exterior destinations, initialized mowing pose and the walk/shelter pacing operands.
    const int garageX = compare(0x046c, 0x0246);
    const int garageY = compare(0x043d, 0, Register::BX);
    if (garageX != compare(0x056e, 0x0246) ||
        garageY != compare(0x0541, 0, Register::BX)) invalid();
    for (const int value : {garageX, garageY, compare(0x05d2, 0x0246),
                            compare(0x05c0, 0, Register::BX), store(0x04b9, 0x0c2c),
                            store(0x04c4, 0x0c2e), ax(0x0482), store(0x0497, 0x0492),
                            ax(0x03a6), ax(0x03c8), ax(0x04ef),
                            memoryImmediate(simulation + 0x067c, Opcode::Move, 0, Register::BX)})
        write(value);

    // Indoor exposure uses two intervals from the installed node animation.
    for (const int value : {compare(0x0197, 0x0c48), compare(0x0e79, 0, Register::BX),
                            compare(0x0e83, 0x0c46) + 1, compare(0x0e96, 0, Register::BX),
                            compare(0x0ea0, 0x0c46)})
        write(value);
    const auto firstRoom = instruction(simulation + 0x1011, Opcode::Or);
    if (!isRegister(firstRoom.first, Register::BX) || !isRegister(firstRoom.second, Register::BX))
        invalid();
    write(0);
    for (const auto pc : {0x1015, 0x101a, 0x101f})
        write(immediate(simulation + pc, Opcode::Compare, Register::BX));

    // Read VGA anchors and picture bindings. Mower dispatch normalizes each pose interval.
    for (const int value : {
             immediate(presentation + 0x0a50, Opcode::Move, Register::BX),
             immediate(presentation + 0x0a53, Opcode::Move, Register::SI),
             immediate(presentation + 0x093f, Opcode::Move, Register::DI),
             immediate(presentation + 0x0942, Opcode::Move, Register::SI),
             immediate(presentation + 0x0acc, Opcode::Add, Register::AX),
             immediate(presentation + 0x097e, Opcode::Move, Register::AX)})
        write(value);
    const auto normalizedCount = [&](std::size_t pc) {
        int count = 1;
        for (; count <= 6 && pc < exe.size() && exe[pc] == 0x48; ++pc) ++count;
        const auto bound = instruction(pc, Opcode::JumpIf);
        if (count <= 1 || count > 6 || bound.condition != Condition::LessOrEqual) invalid();
        return count;
    };
    const int firstPose = immediate(presentation + 0x09ff, Opcode::Subtract, Register::AX);
    const int firstCount = normalizedCount(presentation + 0x0a04);
    const int vertical = immediate(presentation + 0x0a81, Opcode::Add, Register::SI);
    const int secondPose = firstPose + firstCount - 1 +
                           immediate(presentation + 0x0a08, Opcode::Subtract, Register::AX);
    for (const int value : {firstPose, firstCount,
                            immediate(presentation + 0x0a67, Opcode::Add, Register::BX), vertical,
                            secondPose, normalizedCount(presentation + 0x0a0d),
                            -immediate(presentation + 0x0a75, Opcode::Subtract, Register::BX),
                            vertical})
        write(value);

    const auto strides = [&](std::size_t xPc, std::size_t yPc, std::size_t data, unsigned count) {
        const auto axis = [&](std::size_t pc) {
            const auto op = instruction(simulation + pc, Opcode::Move);
            const auto *at = std::get_if<Memory>(&op.second);
            if (!isRegister(op.first, Register::AL) || !at || at->base != Register::BX ||
                at->index != Register::None ||
                at->width != Width::Byte || data + at->displacement + count > exe.size())
                invalid();
            return data + at->displacement;
        };
        const auto x = axis(xPc);
        const auto y = axis(yPc);
        for (unsigned i = 0; i < count; ++i) {
            write(std::bit_cast<std::int8_t>(exe[x + i]));
            write(std::bit_cast<std::int8_t>(exe[y + i]));
        }
    };
    strides(0x0639, 0x064c, resident, 4);
    strides(0x192a, 0x1904, yardData, 6);
    // Each write targets the same activity field through its direct or saved pointer.
    for (const auto pc : {0x03c0, 0x041d})
        write(memoryImmediate(simulation + pc, Opcode::Move, 0, Register::BX));
    write(ax(0x0482)); // a shared register value starts mowing and marks the first cut
    for (const auto pc : {0x0509, 0x0586, 0x05e0})
        write(memoryImmediate(simulation + pc, Opcode::Move, 0, Register::BX));
    write(store(0x09da, 0x0c28));
    (void)antcolonysim::decodeYardActorData(out);
    return out;
}

} // namespace yard_actor_import

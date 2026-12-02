#pragma once

#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <span>
#include <variant>

namespace x86_16 {

enum class Error { None, Truncated, Unsupported };
enum class Width { Byte, Word };
enum class Register {
    AX, CX, DX, BX, SP, BP, SI, DI,
    AL, CL, DL, BL, AH, CH, DH, BH,
    ES, CS, SS, DS, None,
};
enum class Opcode {
    Move, Push, Pop, Add, Or, AddCarry, SubtractBorrow, And, Subtract, Xor, Compare,
    Test, Increment, Shift, Call, CallFar, Jump, JumpIf, Return, ReturnFar, Nop,
};
enum class Condition {
    Overflow, NoOverflow, Below, AboveOrEqual, Equal, NotEqual, BelowOrEqual, Above,
    Sign, NotSign, Parity, NoParity, Less, GreaterOrEqual, LessOrEqual, Greater, None,
};

struct Immediate { Width width; std::uint16_t value; };
struct Memory {
    Width width;
    Register base, index;
    // With both registers absent this is a direct offset. Otherwise it is an
    // addend in the 16-bit effective address, including sign-extended disp8.
    std::uint16_t displacement;
};
struct Relative { std::int16_t displacement; };
struct FarPointer { std::uint16_t segment, offset; };
using Operand = std::variant<std::monostate, Register, Immediate, Memory, Relative, FarPointer>;

struct Instruction {
    Opcode opcode{};
    Operand first, second;
    Condition condition = Condition::None;
    Register segmentOverride = Register::None;
    std::size_t length{};
};

struct DecodeResult {
    Error error;
    Instruction instruction{};
    explicit operator bool() const noexcept { return error == Error::None; }
};

namespace detail {
constexpr std::array wordRegisters{Register::AX, Register::CX, Register::DX, Register::BX,
                                   Register::SP, Register::BP, Register::SI, Register::DI};
constexpr std::array byteRegisters{Register::AL, Register::CL, Register::DL, Register::BL,
                                   Register::AH, Register::CH, Register::DH, Register::BH};
constexpr std::array segmentRegisters{Register::ES, Register::CS, Register::SS, Register::DS};
constexpr std::array bases{Register::BX, Register::BX, Register::BP, Register::BP,
                           Register::SI, Register::DI, Register::BP, Register::BX};
constexpr std::array indices{Register::SI, Register::DI, Register::SI, Register::DI,
                             Register::None, Register::None, Register::None, Register::None};
constexpr std::array arithmetic{Opcode::Add, Opcode::Or, Opcode::AddCarry, Opcode::SubtractBorrow,
                                 Opcode::And, Opcode::Subtract, Opcode::Xor, Opcode::Compare};

inline Register reg(Width width, unsigned number) noexcept {
    return width == Width::Byte ? byteRegisters[number] : wordRegisters[number];
}

class Cursor {
public:
    explicit Cursor(std::span<const std::uint8_t> code) noexcept : code_(code) {}

    std::uint8_t byte() noexcept {
        if (position_ == 15) {
            error_ = Error::Unsupported;
            return 0;
        }
        if (position_ == code_.size()) {
            error_ = Error::Truncated;
            return 0;
        }
        return code_[position_++];
    }

    std::uint16_t word() noexcept {
        const auto low = byte();
        const auto high = byte();
        return static_cast<std::uint16_t>(low | (high << 8));
    }

    std::int16_t signedByte() noexcept { return std::bit_cast<std::int8_t>(byte()); }

    Immediate immediate(Width width) noexcept {
        return {width, width == Width::Byte ? static_cast<std::uint16_t>(byte()) : word()};
    }

    Operand rm(std::uint8_t modrm, Width width) noexcept {
        const unsigned mode = modrm >> 6;
        const unsigned number = modrm & 7;
        if (mode == 3) return reg(width, number);
        if (mode == 0 && number == 6) return Memory{width, Register::None, Register::None, word()};

        std::uint16_t displacement{};
        if (mode == 1) displacement = static_cast<std::uint16_t>(signedByte());
        if (mode == 2) displacement = word();
        return Memory{width, bases[number], indices[number], displacement};
    }

    DecodeResult finish(Opcode code, Operand first = {}, Operand second = {},
                        Condition condition = Condition::None) const noexcept {
        if (error_ != Error::None) return {error_};
        return {Error::None, {code, first, second, condition, segment_, position_}};
    }

    DecodeResult unsupported() const noexcept {
        return {error_ == Error::None ? Error::Unsupported : error_};
    }

    void segment(Register value) noexcept { segment_ = value; }

private:
    std::span<const std::uint8_t> code_;
    std::size_t position_{};
    Error error_ = Error::None;
    Register segment_ = Register::None;
};
} // namespace detail

// Decode one instruction up to 15 bytes, including any segment overrides. The
// caller owns traversal and bounds each branch target to its accepted code span.
inline DecodeResult decode(std::span<const std::uint8_t> bytes, std::size_t offset = 0) noexcept {
    using namespace detail;
    if (offset >= bytes.size()) return {Error::Truncated};
    Cursor cursor(bytes.subspan(offset));
    auto opcode = cursor.byte();
    while ((opcode & 0xe7) == 0x26) {
        cursor.segment(segmentRegisters[(opcode >> 3) & 3]);
        opcode = cursor.byte();
    }

    if (opcode < 0x40 && (opcode & 7) <= 5) {
        const auto kind = arithmetic[opcode >> 3];
        const auto width = opcode & 1 ? Width::Word : Width::Byte;
        if (opcode & 4) {
            const auto value = cursor.immediate(width);
            return cursor.finish(kind, reg(width, 0), value);
        }
        const auto modrm = cursor.byte();
        const auto other = cursor.rm(modrm, width);
        const auto selected = Operand{reg(width, (modrm >> 3) & 7)};
        return opcode & 2 ? cursor.finish(kind, selected, other) : cursor.finish(kind, other, selected);
    }
    if (opcode >= 0x40 && opcode <= 0x47)
        return cursor.finish(Opcode::Increment, wordRegisters[opcode & 7]);
    if (opcode >= 0x50 && opcode <= 0x5f)
        return cursor.finish(opcode & 8 ? Opcode::Pop : Opcode::Push, wordRegisters[opcode & 7]);
    if (opcode >= 0x70 && opcode <= 0x7f) {
        const auto displacement = cursor.signedByte();
        return cursor.finish(Opcode::JumpIf, Relative{displacement}, {}, static_cast<Condition>(opcode & 15));
    }
    if (opcode >= 0xb0 && opcode <= 0xbf) {
        const auto width = opcode & 8 ? Width::Word : Width::Byte;
        const auto value = cursor.immediate(width);
        return cursor.finish(Opcode::Move, reg(width, opcode & 7), value);
    }

    switch (opcode) {
    case 0x06: case 0x0e: case 0x16: case 0x1e:
        return cursor.finish(Opcode::Push, segmentRegisters[(opcode >> 3) & 3]);
    case 0x07: case 0x17: case 0x1f:
        return cursor.finish(Opcode::Pop, segmentRegisters[(opcode >> 3) & 3]);
    case 0x80: case 0x81: case 0x83: {
        const auto width = opcode == 0x80 ? Width::Byte : Width::Word;
        const auto modrm = cursor.byte();
        const auto destination = cursor.rm(modrm, width);
        const auto value = opcode == 0x83
            ? Immediate{width, static_cast<std::uint16_t>(cursor.signedByte())}
            : cursor.immediate(width);
        return cursor.finish(arithmetic[(modrm >> 3) & 7], destination, value);
    }
    case 0x84: case 0x85: {
        const auto width = opcode & 1 ? Width::Word : Width::Byte;
        const auto modrm = cursor.byte();
        const auto other = cursor.rm(modrm, width);
        return cursor.finish(Opcode::Test, other, reg(width, (modrm >> 3) & 7));
    }
    case 0x88: case 0x89: case 0x8a: case 0x8b: {
        const auto width = opcode & 1 ? Width::Word : Width::Byte;
        const auto modrm = cursor.byte();
        const auto other = cursor.rm(modrm, width);
        const auto selected = Operand{reg(width, (modrm >> 3) & 7)};
        return opcode & 2 ? cursor.finish(Opcode::Move, selected, other)
                          : cursor.finish(Opcode::Move, other, selected);
    }
    case 0x8c: case 0x8e: {
        const auto modrm = cursor.byte();
        const unsigned segment = (modrm >> 3) & 7;
        if (segment >= segmentRegisters.size() || (opcode == 0x8e && segment == 1))
            return cursor.unsupported();
        const auto other = cursor.rm(modrm, Width::Word);
        return opcode == 0x8e ? cursor.finish(Opcode::Move, segmentRegisters[segment], other)
                              : cursor.finish(Opcode::Move, other, segmentRegisters[segment]);
    }
    case 0x90:
        return cursor.finish(Opcode::Nop);
    case 0x9a: {
        const auto destination = cursor.word();
        const auto segment = cursor.word();
        return cursor.finish(Opcode::CallFar, FarPointer{segment, destination});
    }
    case 0xa0: case 0xa1: case 0xa2: case 0xa3: {
        const auto width = opcode & 1 ? Width::Word : Width::Byte;
        const auto memory = Memory{width, Register::None, Register::None, cursor.word()};
        const auto accumulator = reg(width, 0);
        return opcode & 2 ? cursor.finish(Opcode::Move, memory, accumulator)
                          : cursor.finish(Opcode::Move, accumulator, memory);
    }
    case 0xa8: case 0xa9: {
        const auto width = opcode & 1 ? Width::Word : Width::Byte;
        const auto value = cursor.immediate(width);
        return cursor.finish(Opcode::Test, reg(width, 0), value);
    }
    case 0xc2: case 0xca: {
        const auto value = cursor.immediate(Width::Word);
        return cursor.finish(opcode == 0xc2 ? Opcode::Return : Opcode::ReturnFar, value);
    }
    case 0xc3:
        return cursor.finish(Opcode::Return);
    case 0xcb:
        return cursor.finish(Opcode::ReturnFar);
    case 0xc6: case 0xc7: {
        const auto width = opcode & 1 ? Width::Word : Width::Byte;
        const auto modrm = cursor.byte();
        if (modrm & 0x38) return cursor.unsupported();
        const auto destination = cursor.rm(modrm, width);
        const auto value = cursor.immediate(width);
        return cursor.finish(Opcode::Move, destination, value);
    }
    case 0xd1: case 0xd3: {
        const auto modrm = cursor.byte();
        const auto destination = cursor.rm(modrm, Width::Word);
        const auto count = opcode == 0xd1 ? Operand{Immediate{Width::Byte, 1}} : Operand{Register::CL};
        return cursor.finish(Opcode::Shift, destination, count);
    }
    case 0xe8: case 0xe9: {
        const auto displacement = std::bit_cast<std::int16_t>(cursor.word());
        return cursor.finish(opcode == 0xe8 ? Opcode::Call : Opcode::Jump, Relative{displacement});
    }
    case 0xeb: {
        const auto displacement = cursor.signedByte();
        return cursor.finish(Opcode::Jump, Relative{displacement});
    }
    case 0xf6: case 0xf7: {
        const auto width = opcode & 1 ? Width::Word : Width::Byte;
        const auto modrm = cursor.byte();
        if (modrm & 0x38) return cursor.unsupported();
        const auto other = cursor.rm(modrm, width);
        const auto value = cursor.immediate(width);
        return cursor.finish(Opcode::Test, other, value);
    }
    default:
        return cursor.unsupported();
    }
}

} // namespace x86_16

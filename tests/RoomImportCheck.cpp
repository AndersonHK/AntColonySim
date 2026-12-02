#include "../tools/x86_16_decoder.h"
#include "../tools/import_rooms.h"

#include <iostream>
#include <stdexcept>

namespace {
using namespace x86_16;

void require(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}

template<std::size_t size>
Instruction decodeComplete(const std::array<std::uint8_t, size>& bytes) {
    const auto result = decode(bytes);
    require(result && result.instruction.length == size, "Expected complete instruction");
    for (std::size_t length = 0; length < size; ++length)
        require(decode(std::span{bytes}.first(length)).error == Error::Truncated, "Expected truncated instruction");
    return result.instruction;
}

void registersAndAddresses() {
    const auto load = decodeComplete(std::to_array<std::uint8_t>({0xba, 0x19, 0xef}));
    const auto immediate = std::get<Immediate>(load.second);
    require(load.opcode == Opcode::Move && std::get<Register>(load.first) == Register::DX &&
        immediate.width == Width::Word && immediate.value == 0xef19, "Wrong word-immediate load");

    const auto write = decodeComplete(std::to_array<std::uint8_t>({0xc6, 0x06, 0x00, 0xff, 0x24}));
    const auto direct = std::get<Memory>(write.first);
    require(write.opcode == Opcode::Move && direct.base == Register::None && direct.index == Register::None &&
        direct.width == Width::Byte && direct.displacement == 0xff00 &&
        std::get<Immediate>(write.second).value == 0x24, "Wrong direct byte store");

    const auto indexed = decodeComplete(std::to_array<std::uint8_t>({0x8b, 0x42, 0xfe}));
    const auto address = std::get<Memory>(indexed.second);
    require(indexed.opcode == Opcode::Move && std::get<Register>(indexed.first) == Register::AX &&
        address.base == Register::BP && address.index == Register::SI &&
        address.width == Width::Word && address.displacement == 0xfffe, "Wrong sign-extended indexing");

    const auto highByte = decodeComplete(std::to_array<std::uint8_t>({0x88, 0xe5}));
    require(std::get<Register>(highByte.first) == Register::CH &&
        std::get<Register>(highByte.second) == Register::AH, "Wrong high-byte register mapping");

    const auto moffs = decodeComplete(std::to_array<std::uint8_t>({0xa3, 0x05, 0x10}));
    require(std::get<Memory>(moffs.first).displacement == 0x1005 &&
        std::get<Register>(moffs.second) == Register::AX, "Wrong accumulator memory store");
}

void arithmeticAndControlFlow() {
    const auto add = decodeComplete(std::to_array<std::uint8_t>({0x83, 0xc4, 0xfa}));
    require(add.opcode == Opcode::Add && std::get<Register>(add.first) == Register::SP &&
        std::get<Immediate>(add.second).value == 0xfffa, "Wrong arithmetic sign extension");

    const auto clear = decodeComplete(std::to_array<std::uint8_t>({0x31, 0xd2}));
    require(clear.opcode == Opcode::Xor && std::get<Register>(clear.first) == Register::DX &&
        std::get<Register>(clear.second) == Register::DX, "Wrong register arithmetic");

    const auto test = decodeComplete(std::to_array<std::uint8_t>({0x84, 0xd2}));
    require(test.opcode == Opcode::Test && std::get<Register>(test.first) == Register::DL &&
        std::get<Register>(test.second) == Register::DL, "Wrong register TEST");
    const auto testImmediate = decodeComplete(std::to_array<std::uint8_t>({0xf7, 0x40, 0x12, 0x45, 0x23}));
    require(testImmediate.opcode == Opcode::Test && std::get<Memory>(testImmediate.first).displacement == 0x12 &&
        std::get<Immediate>(testImmediate.second).value == 0x2345, "Wrong memory TEST");
    const auto testAccumulator = decodeComplete(std::to_array<std::uint8_t>({0xa8, 0x12}));
    require(testAccumulator.opcode == Opcode::Test && std::get<Register>(testAccumulator.first) == Register::AL &&
        std::get<Immediate>(testAccumulator.second).value == 0x12, "Wrong accumulator TEST");

    const auto push = decodeComplete(std::to_array<std::uint8_t>({0x0e}));
    require(push.opcode == Opcode::Push && std::get<Register>(push.first) == Register::CS, "Wrong segment push");
    const auto pop = decodeComplete(std::to_array<std::uint8_t>({0x5f}));
    require(pop.opcode == Opcode::Pop && std::get<Register>(pop.first) == Register::DI, "Wrong register pop");

    const auto call = decodeComplete(std::to_array<std::uint8_t>({0xe8, 0xfc, 0xff}));
    require(call.opcode == Opcode::Call && std::get<Relative>(call.first).displacement == -4,
        "Wrong relative call displacement");
    const auto jump = decodeComplete(std::to_array<std::uint8_t>({0x75, 0xf0}));
    require(jump.opcode == Opcode::JumpIf && jump.condition == Condition::NotEqual &&
        std::get<Relative>(jump.first).displacement == -16, "Wrong conditional jump");
    const auto end = decodeComplete(std::to_array<std::uint8_t>({0xca, 0x04, 0x00}));
    require(end.opcode == Opcode::ReturnFar && std::get<Immediate>(end.first).value == 4, "Wrong far return");
}

void segmentsAndShifts() {
    const auto prefixed = decodeComplete(std::to_array<std::uint8_t>({0x36, 0x26, 0xc6, 0x06, 0x79, 0x43, 0x05}));
    require(prefixed.opcode == Opcode::Move && prefixed.segmentOverride == Register::ES &&
        std::get<Memory>(prefixed.first).displacement == 0x4379, "Wrong last segment override");

    const auto load = decodeComplete(std::to_array<std::uint8_t>({0x8e, 0xda}));
    require(load.opcode == Opcode::Move && std::get<Register>(load.first) == Register::DS &&
        std::get<Register>(load.second) == Register::DX, "Wrong segment load");
    const auto store = decodeComplete(std::to_array<std::uint8_t>({0x8c, 0x06, 0x72, 0x12}));
    require(store.opcode == Opcode::Move && std::get<Memory>(store.first).displacement == 0x1272 &&
        std::get<Register>(store.second) == Register::ES, "Wrong segment store");

    const auto call = decodeComplete(std::to_array<std::uint8_t>({0x9a, 0x1f, 0x0f, 0xd2, 0x84}));
    const auto target = std::get<FarPointer>(call.first);
    require(call.opcode == Opcode::CallFar && target.offset == 0x0f1f && target.segment == 0x84d2,
        "Wrong far address");

    const auto increment = decodeComplete(std::to_array<std::uint8_t>({0x46}));
    require(increment.opcode == Opcode::Increment && std::get<Register>(increment.first) == Register::SI,
        "Wrong register increment");
    const auto once = decodeComplete(std::to_array<std::uint8_t>({0xd1, 0xe4}));
    require(once.opcode == Opcode::Shift && std::get<Register>(once.first) == Register::SP &&
        std::get<Immediate>(once.second).value == 1, "Wrong constant shift");
    const auto variable = decodeComplete(std::to_array<std::uint8_t>({0xd3, 0x6b, 0xfe}));
    const auto address = std::get<Memory>(variable.first);
    require(variable.opcode == Opcode::Shift && address.base == Register::BP && address.index == Register::DI &&
        address.displacement == 0xfffe && std::get<Register>(variable.second) == Register::CL, "Wrong indexed shift");
}

void boundaryChecks() {
    constexpr auto code = std::to_array<std::uint8_t>({0x90, 0xeb, 0xfd});
    require(decode(code).instruction.opcode == Opcode::Nop, "Wrong first instruction");
    const auto jump = decode(code, 1);
    require(jump && jump.instruction.length == 2 && jump.instruction.opcode == Opcode::Jump &&
        std::get<Relative>(jump.instruction.first).displacement == -3, "Wrong instruction at nonzero offset");
    require(decode(code, code.size()).error == Error::Truncated &&
        decode(code, static_cast<std::size_t>(-1)).error == Error::Truncated, "Offset escaped input view");
    require(decode(std::to_array<std::uint8_t>({0x66, 0x90})).error == Error::Unsupported,
        "Unrecognized prefix entered the accepted grammar");
    require(decode(std::to_array<std::uint8_t>({0xc6, 0xc8, 0x42})).error == Error::Unsupported,
        "Invalid move extension entered the accepted grammar");
    require(decode(std::to_array<std::uint8_t>({0x8e, 0xc8})).error == Error::Unsupported,
        "Invalid move to CS entered the accepted grammar");
    std::array<std::uint8_t, 16> prefixed{};
    prefixed.fill(0x26);
    prefixed.back() = 0x90;
    require(decode(prefixed).error == Error::Unsupported, "Overlong instruction entered the accepted grammar");
    require(decode(prefixed, 1).instruction.length == 15, "Maximum length instruction was not decoded");
}
} // namespace

void checkRoomImport() {
    registersAndAddresses();
    arithmeticAndControlFlow();
    segmentsAndShifts();
    boundaryChecks();
    // A synthetic scene emits one tile from constant data and terminates.
    // Only a write to the map segment may produce the tile.
    constexpr std::array<std::uint8_t, 7> scene{0x26, 0xc6, 0x06, 0x81, 0x01, 0x25, 0xcb};
    const auto imported = room_import::SceneReader(scene).read(0);
    require(imported.commands.size() == 1, "Expected a single imported tile");
    const auto &tile = imported.commands.front();
    require(tile.drawing == antcolonysim::RoomDraw::Pixel && tile.left == 0 && tile.top == 1 &&
            tile.value == 0x25, "Incorrect imported tile");
    for (auto invalid : {std::span{scene}.subspan(1), std::span{scene}.first(4)}) {
        bool rejected = false;
        try { static_cast<void>(room_import::SceneReader(invalid).read(0)); }
        catch (const std::runtime_error &) { rejected = true; }
        require(rejected, "Accepted a truncated or wrong-segment room fixture");
    }
}

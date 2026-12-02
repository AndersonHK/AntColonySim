#pragma once

#include "x86_16_decoder.h"
#include "../foundation/RoomScenes.h"

#include <array>
#include <optional>
#include <stdexcept>
#include <string>

namespace room_import {
using Data = std::span<const std::uint8_t>;
using antcolonysim::RoomDraw;
using antcolonysim::RoomScene;
using x86_16::Immediate;
using x86_16::Instruction;
using x86_16::Memory;
using x86_16::Opcode;
using x86_16::Operand;
using x86_16::Register;

// The supported edition calls a small drawing interface. These addresses
// identify operations; the installation supplies the scenes and their order.
enum class DrawingEntry : unsigned {
    Checker = 0x216,
    LeftCarpet = 0x330,
    RightCarpet = 0x41d,
    Kitchen = 0x4b3,
    Sink = 0x5b5,
    OuterFrame = 0x757,
    InnerFrame = 0x7f7,
    WallOutlet = 0x897,
    FloorOutlet = 0x95a,
    Knob = 0xa1a,
    Penny = 0xa63,
    Clip = 0xaab,
    Fill = 0xaf7,
    Table = 0xb34
};

// At draw calls we need only constant operands. Unknown values are never
// guessed. The collector does not execute the DOS program or access host memory.
class CallArguments {
    using Value = std::optional<std::uint16_t>;
    std::array<Value, static_cast<unsigned>(Register::None)> registers_{};
    std::vector<Value> words_;

    Value value(const Operand &operand) const {
        if (const auto *literal = std::get_if<Immediate>(&operand))
            return literal->value;
        if (const auto *reg = std::get_if<Register>(&operand))
            return registers_.at(static_cast<unsigned>(*reg));
        return {};
    }

  public:
    void finishCall() {
        for (auto reg : {Register::AX, Register::CX, Register::DX})
            registers_[static_cast<unsigned>(reg)].reset();
    }
    void observe(const Instruction &op) {
        if (op.opcode == Opcode::Test || op.opcode == Opcode::Compare) return;
        if (op.opcode == Opcode::CallFar) {
            finishCall();
            return;
        }
        const auto *reg = std::get_if<Register>(&op.first);
        if (op.opcode == Opcode::Push && (!reg || *reg != Register::CS)) {
            words_.push_back(value(op.first));
            return;
        }
        if (!reg)
            return;
        // Drawing arguments use full words. A write through a byte alias makes
        // the corresponding word unknown until another full-word assignment.
        if (*reg >= Register::AL && *reg <= Register::BH) {
            registers_[(static_cast<unsigned>(*reg) - static_cast<unsigned>(Register::AL)) % 4].reset();
            return;
        }
        auto &destination = registers_.at(static_cast<unsigned>(*reg));
        if (op.opcode == Opcode::Move) {
            destination = value(op.second);
        } else if (op.opcode == Opcode::Pop) {
            destination = words_.empty() ? Value{} : words_.back();
            if (!words_.empty())
                words_.pop_back();
        } else if (op.opcode == Opcode::Add && *reg == Register::SP) {
            const auto amount = value(op.second);
            if (amount && *amount % 2 == 0 && *amount / 2 <= words_.size())
                words_.resize(words_.size() - *amount / 2);
            else
                words_.clear();
        } else if (op.opcode == Opcode::Subtract || op.opcode == Opcode::Xor) {
            const auto *other = std::get_if<Register>(&op.second);
            destination = other && *other == *reg ? Value{std::uint16_t{0}} : Value{};
        } else if (op.opcode != Opcode::Compare && op.opcode != Opcode::Push) {
            destination.reset();
        }
    }

    std::uint8_t byte(std::size_t index) const {
        if (index >= words_.size())
            throw std::runtime_error("Missing DOS drawing argument");
        const auto word = words_[words_.size() - 1 - index];
        if (!word || *word > 255)
            throw std::runtime_error("Invalid DOS drawing argument");
        return static_cast<std::uint8_t>(*word);
    }
};

class SceneReader {
    Data section_;
    enum class Pass { Scene, AttachedFixtures };

    static void store(RoomScene &scene, const Instruction &op, Pass pass) {
        const auto *memory = std::get_if<Memory>(&op.first);
        const auto *v = std::get_if<Immediate>(&op.second);
        if (!memory || !v || op.segmentOverride != Register::ES ||
            memory->base != Register::None || memory->index != Register::None)
            return;
        if (memory->width == x86_16::Width::Word && memory->displacement == 0xf3a) {
            if (v->value > 3)
                throw std::runtime_error("Invalid DOS room orientation");
            scene.dropDirection = v->value;
        } else if (pass == Pass::Scene && memory->width == x86_16::Width::Byte) {
            const int cell = memory->displacement - 0x180;
            if (cell < 0 || cell >= 128 * 64)
                throw std::runtime_error("Invalid DOS room tile");
            scene.commands.push_back({RoomDraw::Pixel, static_cast<std::uint8_t>(cell / 64),
                                      static_cast<std::uint8_t>(cell % 64), 0, 0,
                                      static_cast<std::uint8_t>(v->value)});
        }
    }

    void drawing(unsigned pc, const CallArguments &args, RoomScene &scene, Pass pass,
                 unsigned nesting) const {
        const auto entry = static_cast<DrawingEntry>(pc);
        const auto point = [&](RoomDraw kind) {
            scene.commands.push_back({kind, args.byte(0), args.byte(1), 0, 0, 0});
        };
        if (entry == DrawingEntry::WallOutlet || entry == DrawingEntry::FloorOutlet) {
            point(entry == DrawingEntry::WallOutlet ? RoomDraw::OutletV : RoomDraw::OutletH);
            return;
        }
        // Procedural floor/wall drawing is already a native primitive. Only
        // its attached outlet calls and the orientation belong in the scene.
        if (pass == Pass::AttachedFixtures)
            return;
        const auto surface = [&](RoomDraw kind) {
            scene.commands.push_back({kind, 0, 0, 0, 0, 0});
            collect(pc, scene, Pass::AttachedFixtures, nesting + 1);
        };
        const auto rectangle = [&](RoomDraw kind, std::uint8_t tile = 0) {
            scene.commands.push_back(
                {kind, args.byte(0), args.byte(2), args.byte(1), args.byte(3), tile});
        };
        switch (entry) {
        case DrawingEntry::Checker:
            surface(RoomDraw::Checker);
            break;
        case DrawingEntry::LeftCarpet:
            surface(RoomDraw::CarpetLeft);
            break;
        case DrawingEntry::RightCarpet:
            surface(RoomDraw::CarpetRight);
            break;
        case DrawingEntry::Kitchen:
            surface(RoomDraw::KitchenWall);
            break;
        case DrawingEntry::Sink:
            collect(pc, scene, Pass::Scene, nesting + 1);
            break;
        case DrawingEntry::OuterFrame:
            rectangle(RoomDraw::OuterFrame);
            break;
        case DrawingEntry::InnerFrame:
            rectangle(RoomDraw::InnerFrame);
            break;
        case DrawingEntry::Fill:
            rectangle(RoomDraw::Fill, args.byte(4));
            break;
        case DrawingEntry::Table:
            rectangle(RoomDraw::Table, args.byte(4));
            break;
        case DrawingEntry::Knob:
            point(RoomDraw::Knob);
            break;
        case DrawingEntry::Penny:
            point(RoomDraw::Penny);
            break;
        case DrawingEntry::Clip:
            point(RoomDraw::PaperClip);
            break;
        default:
            throw std::runtime_error("Unrecognized DOS room primitive");
        }
    }

    void collect(unsigned pc, RoomScene &scene, Pass pass, unsigned nesting) const {
        if (nesting > 2)
            throw std::runtime_error("Recursive DOS scene reference");
        CallArguments args;
        // Scene programs can share tails. The procedural drawing bodies are
        // scanned once for attachments; their pixel loops are never followed.
        for (unsigned steps = 0; steps < section_.size(); ++steps) {
            const auto decoded = x86_16::decode(section_, pc);
            if (!decoded)
                throw std::runtime_error("Invalid DOS room operand at " + std::to_string(pc));
            const auto &op = decoded.instruction;
            pc += static_cast<unsigned>(op.length);
            if (op.opcode == Opcode::Return || op.opcode == Opcode::ReturnFar)
                return;
            if (op.opcode == Opcode::Move)
                store(scene, op, pass);
            if (op.opcode == Opcode::Call || (op.opcode == Opcode::Jump && pass == Pass::Scene)) {
                const auto target =
                    static_cast<int>(pc) + std::get<x86_16::Relative>(op.first).displacement;
                if (target < 0 || static_cast<std::size_t>(target) >= section_.size())
                    throw std::runtime_error("DOS room reference is outside the map section");
                if (op.opcode == Opcode::Call) {
                    drawing(static_cast<unsigned>(target), args, scene, pass, nesting);
                    args.finishCall();
                } else
                    pc = static_cast<unsigned>(target);
            } else {
                if (op.opcode == Opcode::JumpIf && pass == Pass::Scene)
                    throw std::runtime_error("Unsupported conditional DOS scene");
                args.observe(op);
            }
            if (scene.commands.size() > 255)
                throw std::runtime_error("Too many DOS room commands");
        }
        throw std::runtime_error("Unterminated DOS room program");
    }

  public:
    explicit SceneReader(Data section) : section_(section) {}
    RoomScene read(unsigned entry) const {
        RoomScene scene{2, {}};
        collect(entry, scene, Pass::Scene, 0);
        if (scene.commands.empty())
            throw std::runtime_error("Empty DOS room program");
        return scene;
    }
};

inline std::vector<std::uint8_t> unpack(Data executable) {
    constexpr std::size_t begin = 311648, length = 4368, sceneIndex = 0x75, scenes = 38;
    if (executable.size() < begin + length)
        throw std::runtime_error("Missing DOS map section");
    const auto section = executable.subspan(begin, length);
    const SceneReader reader(section);
    std::vector<std::uint8_t> out{'S', 'A', 'R', 'O', 'O', 'M', '0', '1', scenes, 0};
    for (unsigned i = 0; i < scenes; ++i) {
        const auto offset = sceneIndex + 2 * i;
        const auto scene =
            reader.read(section[offset] | static_cast<unsigned>(section[offset + 1]) << 8);
        out.push_back(static_cast<std::uint8_t>(scene.dropDirection));
        out.push_back(static_cast<std::uint8_t>(scene.commands.size()));
        for (const auto &c : scene.commands)
            out.insert(out.end(), {static_cast<std::uint8_t>(c.drawing), c.left, c.top, c.right,
                                   c.bottom, c.value});
    }
    return out;
}
} // namespace room_import

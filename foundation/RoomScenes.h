#pragma once

#include <array>
#include <cstdint>
#include <filesystem>
#include <vector>

namespace antcolonysim {

enum class RoomDraw : std::uint8_t {
    KitchenWall, Checker, CarpetLeft, CarpetRight, Fill, Table, OuterFrame, InnerFrame,
    Knob, Penny, PaperClip, Pixel, OutletV, OutletH, Lint,
};

struct RoomCommand {
    RoomDraw drawing;
    std::uint8_t left, top, right, bottom, value;
};

struct RoomScene {
    int dropDirection;
    std::vector<RoomCommand> commands;
};

using RoomScenes = std::array<RoomScene, 38>;
inline constexpr wchar_t localRoomFilename[] = L"NATIVE-ROOMS.BIN";

[[nodiscard]] RoomScenes readRoomScenes(const std::filesystem::path& file);
[[nodiscard]] const RoomScenes& localRoomScenes();

} // namespace antcolonysim

#include "RoomScenes.h"
#include "SurfaceWorld.h"

#include <fstream>
#include <span>
#include <stdexcept>
#include <string_view>

namespace antcolonysim {
namespace {

constexpr std::string_view magic = "SAROOM01";
constexpr std::size_t sceneCount = std::tuple_size_v<RoomScenes>;
constexpr std::size_t commandBytes = 6;
constexpr std::size_t minimumFileSize = magic.size() + 2 + sceneCount * 2;
constexpr std::size_t maximumFileSize = minimumFileSize + sceneCount * 255 * commandBytes;

[[noreturn]] void invalid()
{
    throw std::runtime_error("Invalid native room scenes NATIVE-ROOMS.BIN. Prepare the local data directory again.");
}

class Reader {
public:
    explicit Reader(std::span<const std::uint8_t> bytes) : bytes_(bytes) {}

    std::span<const std::uint8_t> take(std::size_t size)
    {
        if (size > bytes_.size()) invalid();
        const auto result = bytes_.first(size);
        bytes_ = bytes_.subspan(size);
        return result;
    }

    [[nodiscard]] bool empty() const noexcept { return bytes_.empty(); }

private:
    std::span<const std::uint8_t> bytes_;
};

bool valid(const RoomCommand& command)
{
    const int left = command.left;
    const int top = command.top;
    const int right = command.right;
    const int bottom = command.bottom;
    const auto anchorFits = [=](int width, int height) {
        return left + width <= SurfaceWorld::width && top + height <= SurfaceWorld::height;
    };
    const bool areaFits = right >= left && bottom >= top &&
        right < SurfaceWorld::width && bottom < SurfaceWorld::height;

    switch (command.drawing) {
    case RoomDraw::KitchenWall:
    case RoomDraw::Checker:
    case RoomDraw::CarpetLeft:
    case RoomDraw::CarpetRight:
        return true;
    case RoomDraw::Fill:
    case RoomDraw::OuterFrame:
    case RoomDraw::InnerFrame:
        return areaFits;
    case RoomDraw::Lint:
        return areaFits && command.value < 255;
    case RoomDraw::Table:
        return areaFits && right - left >= 3 && bottom - top >= 3;
    case RoomDraw::Knob:
        return anchorFits(5, 5);
    case RoomDraw::Penny:
    case RoomDraw::PaperClip:
        return anchorFits(3, 3);
    case RoomDraw::Pixel:
        return anchorFits(1, 1);
    case RoomDraw::OutletV:
        return anchorFits(9, 13);
    case RoomDraw::OutletH:
        return anchorFits(13, 9);
    }
    return false;
}

} // namespace

RoomScenes readRoomScenes(const std::filesystem::path& file)
{
    std::ifstream input(file, std::ios::binary | std::ios::ate);
    if (!input) {
        throw std::runtime_error("Missing native room scenes NATIVE-ROOMS.BIN. Prepare the local data directory first.");
    }
    const auto length = input.tellg();
    if (length < static_cast<std::streamoff>(minimumFileSize) ||
        length > static_cast<std::streamoff>(maximumFileSize)) invalid();
    std::vector<std::uint8_t> bytes(static_cast<std::size_t>(length));
    input.seekg(0);
    if (!input.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()))) invalid();

    Reader reader(bytes);
    const auto header = reader.take(magic.size());
    const auto count = reader.take(2);
    if (std::string_view(reinterpret_cast<const char*>(header.data()), header.size()) != magic ||
        count[0] != sceneCount || count[1] != 0) invalid();

    RoomScenes scenes{};
    for (auto& scene : scenes) {
        const auto fields = reader.take(2);
        if (fields[0] > 3) invalid();
        scene.dropDirection = fields[0];
        scene.commands.reserve(fields[1]);
        for (unsigned i = 0; i < fields[1]; ++i) {
            const auto record = reader.take(commandBytes);
            const RoomCommand command{static_cast<RoomDraw>(record[0]), record[1], record[2], record[3], record[4],
                                      record[5]};
            if (!valid(command)) invalid();
            scene.commands.push_back(command);
        }
    }
    if (!reader.empty()) invalid();
    return scenes;
}

} // namespace antcolonysim

#include "RoomScenes.h"

#include <chrono>
#include <fstream>
#include <stdexcept>
#include <string>
#include <string_view>

namespace {

using Bytes = std::vector<std::uint8_t>;

class RoomFixture {
public:
    RoomFixture()
    {
        const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
        directory_ = std::filesystem::temp_directory_path() / ("room-scene-check-" + std::to_string(stamp));
        if (!std::filesystem::create_directory(directory_)) throw std::runtime_error("Cannot create room check folder.");
    }

    ~RoomFixture()
    {
        std::error_code error;
        std::filesystem::remove(file(), error);
        std::filesystem::remove(directory_, error);
    }

    [[nodiscard]] std::filesystem::path file() const { return directory_ / antcolonysim::localRoomFilename; }

    void write(const Bytes& bytes) const
    {
        std::ofstream output(file(), std::ios::binary | std::ios::trunc);
        output.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
        output.close();
        if (!output) throw std::runtime_error("Cannot write the synthetic room fixture.");
    }

private:
    std::filesystem::path directory_;
};

void rejects(const RoomFixture& fixture, std::string_view diagnostic)
{
    try {
        static_cast<void>(antcolonysim::readRoomScenes(fixture.file()));
    } catch (const std::runtime_error& error) {
        if (std::string_view(error.what()).find(diagnostic) != std::string_view::npos) return;
        throw;
    }
    throw std::runtime_error("Room reader accepted a missing or malformed fixture.");
}

} // namespace

void checkRoomScenes()
{
    constexpr std::size_t first = 10;
    constexpr std::size_t fill = first + 2;
    constexpr std::size_t knob = fill + 6;
    constexpr std::size_t outlet = knob + 6;
    constexpr std::size_t last = outlet + 6;
    const RoomFixture fixture;
    rejects(fixture, "Missing native room scenes");
    Bytes bytes{'S', 'A', 'R', 'O', 'O', 'M', '0', '1', 38, 0,
                3, 3,                       // first scene, drop direction + command count
                4, 2, 3, 8, 10, 19,       // fill
                8, 30, 31, 0, 0, 0,       // knob
                13, 100, 40, 0, 0, 0};    // horizontal outlet
    bytes.resize(last + 37 * 2);
    fixture.write(bytes);
    const auto scenes = antcolonysim::readRoomScenes(fixture.file());
    if (scenes[0].dropDirection != 3 || scenes[0].commands.size() != 3 ||
        scenes[0].commands[0].drawing != antcolonysim::RoomDraw::Fill ||
        scenes[0].commands[0].value != 19 ||
        scenes[0].commands[1].drawing != antcolonysim::RoomDraw::Knob ||
        scenes[0].commands[2].left != 100 || !scenes.back().commands.empty()) {
        throw std::runtime_error("Decoded room commands did not preserve types or order.");
    }

    const auto malformed = [&](std::size_t field, std::uint8_t value) {
        auto invalid = bytes;
        invalid[field] = value;
        fixture.write(invalid);
        rejects(fixture, "Invalid native room scenes");
    };
    malformed(8, 37);
    malformed(first, 4);
    malformed(first + 1, 4);
    malformed(fill, 15);
    malformed(fill + 3, 1);
    malformed(knob + 1, 124);
    malformed(outlet + 2, 56);
    auto truncated = bytes;
    truncated.pop_back();
    fixture.write(truncated);
    rejects(fixture, "Invalid native room scenes");
    bytes.push_back(0);
    fixture.write(bytes);
    rejects(fixture, "Invalid native room scenes");
}

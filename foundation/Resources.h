#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace antcolonysim {

enum class ResourceKind : std::uint8_t {
    Window = 0,
    WindowLabel = 1,
    Bitmap = 2,
    String = 3,
    Strings = 4,
    Sample = 5,
    Menu = 6,
    CursorMask = 7,
    CursorPicture = 8,
    TileSet = 9,
    WindowOffsets = 9,
    Text = 10,
    Font = 11,
    Animation = 12,
    AnimationDelta = 13,
    Screen = 14,
    Palette = 15,
    Instrument = 16,
    Card = 17,
    Song = 18,
    CardTitle = 19,
    Midi = 20,
    Style = 21,
    Patterns = 22,
};

// VGA DAC colors expanded to 8-bit channels, packed as 0x00RRGGBB.
using Palette = std::array<std::uint32_t, 256>;

struct IndexedPicture {
    int width;
    int height;
    std::vector<std::uint8_t> pixels;
    // Empty for opaque pictures. A set mask pixel replaces the destination.
    std::vector<std::uint8_t> opaque;
};

class Resources {
public:
    explicit Resources(const std::filesystem::path& gameDirectory);
    [[nodiscard]] static std::optional<std::string>
    preparedDataProblem(const std::filesystem::path &gameDirectory);

    [[nodiscard]] std::optional<std::vector<std::uint8_t>> record(ResourceKind kind, std::int16_t id) const;
    [[nodiscard]] IndexedPicture picture(std::int16_t id) const;
    [[nodiscard]] Palette palette(std::int16_t id = 0) const;
    [[nodiscard]] bool hasSoundArchive() const noexcept { return sound_.has_value(); }
    [[nodiscard]] const std::filesystem::path &dataDirectory() const noexcept { return gameDirectory_; }
    [[nodiscard]] std::vector<std::uint8_t> fontFile(int font) const;

private:
    Resources(const std::filesystem::path &gameDirectory, bool bindTables);

    struct Entry {
        ResourceKind kind;
        std::int16_t id;
        std::uint8_t flags;
        std::size_t payloadOffset;
        std::size_t payloadSize;
    };

    class Archive {
    public:
        explicit Archive(const std::filesystem::path& stem);

        [[nodiscard]] std::optional<std::vector<std::uint8_t>> record(ResourceKind kind, std::int16_t id) const;

    private:
        std::filesystem::path stem_;
        std::vector<std::uint8_t> data_;
        std::vector<Entry> entries_;
        std::size_t trailerOffset_;
    };

    std::filesystem::path gameDirectory_;
    std::optional<Archive> language_;
    Archive shared_;
    Archive graphics_;
    std::optional<Archive> sound_;
};

} // namespace antcolonysim

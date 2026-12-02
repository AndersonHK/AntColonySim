#include "Resources.h"
#include "EditionProfile.h"
#include "LocalTables.h"
#include "RoomScenes.h"

#include <algorithm>
#include <bit>
#include <fstream>
#include <initializer_list>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>

namespace antcolonysim {
namespace {

using Bytes = std::vector<std::uint8_t>;
using ByteView = std::span<const std::uint8_t>;

constexpr std::size_t IndexHeaderSize = 20;
constexpr std::size_t IndexEntrySize = 8;
constexpr std::size_t DataHeaderSize = 14;
constexpr std::size_t RecordHeaderSize = 10;
constexpr std::size_t PictureHeaderSize = 12;
constexpr std::uint32_t DataMagic = 0x12345678;
constexpr std::uint8_t CompressedFlag = 0x01;
constexpr std::uint8_t DeferredPictureFlag = 0x04;
constexpr std::uint16_t DeferredPicture = 0xffff;

std::uint16_t read16(ByteView bytes, std::size_t offset)
{
    return static_cast<std::uint16_t>(bytes[offset] | (static_cast<unsigned>(bytes[offset + 1]) << 8));
}

std::uint32_t read32(ByteView bytes, std::size_t offset)
{
    return read16(bytes, offset) | (static_cast<std::uint32_t>(read16(bytes, offset + 2)) << 16);
}

Bytes readFile(const std::filesystem::path& path)
{
    std::ifstream input(path, std::ios::binary | std::ios::ate);
    const auto end = input.tellg();
    if (end < std::streampos{0}) {
        throw std::runtime_error("Cannot open SimAnt resource file " + path.string());
    }
    const auto size = static_cast<std::streamsize>(end);
    Bytes result(static_cast<std::size_t>(size));
    input.seekg(0);
    if (!input.read(reinterpret_cast<char*>(result.data()), size)) {
        throw std::runtime_error("Cannot read SimAnt resource file " + path.string());
    }
    return result;
}

std::filesystem::path withExtension(const std::filesystem::path& stem, std::string_view extension)
{
    auto path = stem;
    path += extension;
    return path;
}

bool hasArchive(const std::filesystem::path& stem)
{
    return std::filesystem::exists(withExtension(stem, ".DAT")) ||
        std::filesystem::exists(withExtension(stem, ".NDX"));
}

std::string resourceName(ResourceKind kind, std::int16_t id)
{
    return "SimAnt resource " + std::to_string(static_cast<unsigned>(kind)) + "/" + std::to_string(id);
}

Bytes unpack(ByteView packed, std::size_t outputSize, const std::string& name)
{
    constexpr std::size_t RingSize = 4096;
    constexpr std::size_t RingMask = RingSize - 1;
    constexpr std::size_t RingStart = RingSize - 18;
    std::array<std::uint8_t, RingSize> ring{};
    std::fill_n(ring.begin(), RingStart, std::uint8_t{0x20});
    std::size_t write = RingStart;
    std::size_t cursor = 0;
    Bytes output;
    output.reserve(outputSize);

    const auto nextByte = [&]() {
        if (cursor == packed.size()) {
            throw std::runtime_error("Truncated LZSS stream in " + name);
        }
        return packed[cursor++];
    };
    const auto writeByte = [&](std::uint8_t value) {
        output.push_back(value);
        ring[write] = value;
        write = (write + 1) & RingMask;
    };

    while (output.size() < outputSize) {
        unsigned flags = nextByte();
        for (unsigned bit = 0; bit < 8 && output.size() < outputSize; ++bit, flags >>= 1) {
            if ((flags & 1) != 0) {
                writeByte(nextByte());
                continue;
            }
            const std::size_t low = nextByte();
            const std::size_t high = nextByte();
            auto read = low | ((high & 0xf0) << 4);
            const auto count = std::min((high & 0x0f) + 3, outputSize - output.size());
            for (std::size_t index = 0; index < count; ++index) {
                writeByte(ring[read]);
                read = (read + 1) & RingMask;
            }
        }
    }
    return output;
}

IndexedPicture decodePicture(ByteView data, const std::string& name)
{
    if (data.size() < PictureHeaderSize) {
        throw std::runtime_error("Truncated picture header in " + name);
    }
    const auto type = read16(data, 0);
    const auto depth = data[2];
    const int width = read16(data, 8);
    const int height = read16(data, 10);
    const bool masked = type == 3;
    if ((type != 0 && !masked) || (depth != 1 && depth != 4) || (masked && depth != 4)) {
        throw std::runtime_error("Unsupported VGA picture format in " + name);
    }
    const auto planeBytes = (static_cast<std::size_t>(width) + 7) / 8;
    const auto rowBytes = planeBytes * (static_cast<std::size_t>(depth) + (masked ? 1u : 0u));
    if (width <= 0 || height <= 0 || data.size() - PictureHeaderSize != rowBytes * static_cast<std::size_t>(height)) {
        throw std::runtime_error("Invalid picture dimensions or payload size in " + name);
    }

    const auto pixelCount = static_cast<std::size_t>(width) * static_cast<std::size_t>(height);
    IndexedPicture picture{width, height, Bytes(pixelCount), masked ? Bytes(pixelCount) : Bytes{}};
    const auto bitmap = data.subspan(PictureHeaderSize);
    for (std::size_t y = 0; y < static_cast<std::size_t>(height); ++y) {
        const auto row = bitmap.subspan(y * rowBytes, rowBytes);
        const auto firstPlane = masked ? planeBytes : 0;
        for (std::size_t x = 0; x < static_cast<std::size_t>(width); ++x) {
            const auto pixel = y * static_cast<std::size_t>(width) + x;
            const auto byte = x / 8;
            const auto mask = 0x80u >> (x % 8);
            unsigned color = 0;
            for (unsigned plane = 0; plane < depth; ++plane) {
                if ((row[firstPlane + plane * planeBytes + byte] & mask) != 0) {
                    color |= 1u << plane;
                }
            }
            picture.pixels[pixel] = static_cast<std::uint8_t>(color);
            if (masked) {
                picture.opaque[pixel] = static_cast<std::uint8_t>((row[byte] & mask) != 0);
            }
        }
    }
    return picture;
}

std::uint32_t rgb(std::uint32_t red, std::uint32_t green, std::uint32_t blue)
{
    return (red << 16) | (green << 8) | blue;
}

std::uint32_t egaColor(unsigned index)
{
    const auto channel = [index](unsigned highBit, unsigned lowBit) {
        return ((index & highBit) != 0 ? 170u : 0u) + ((index & lowBit) != 0 ? 85u : 0u);
    };
    return rgb(channel(4, 32), channel(2, 16), channel(1, 8));
}

std::uint32_t vgaChannel(std::uint8_t value)
{
    const unsigned dac = value >> 2;
    return (dac << 2) | (dac >> 4);
}

} // namespace

Resources::Archive::Archive(const std::filesystem::path& stem)
    : stem_(stem),
      data_(readFile(withExtension(stem, ".DAT"))),
      trailerOffset_(0)
{
    const auto index = readFile(withExtension(stem, ".NDX"));
    const auto invalid = [&](const char* reason) {
        return std::runtime_error("Invalid SimAnt archive " + stem_.string() + " (" + reason + ")");
    };
    if (index.size() < IndexHeaderSize || data_.size() < DataHeaderSize || read32(data_, 0) != DataMagic) {
        throw invalid("header");
    }

    const auto count = read16(index, 0);
    if (index.size() - IndexHeaderSize < IndexEntrySize * count || read16(data_, 4) != count) {
        throw invalid("record count");
    }
    const std::size_t recordsSize = read32(data_, 6);
    if (recordsSize > data_.size() - DataHeaderSize) {
        throw invalid("record area size");
    }
    trailerOffset_ = DataHeaderSize + recordsSize;

    entries_.reserve(count);
    for (std::size_t row = 0; row < count; ++row) {
        const auto indexOffset = IndexHeaderSize + row * IndexEntrySize;
        const auto recordOffset = DataHeaderSize + static_cast<std::size_t>(read32(index, indexOffset));
        if (recordOffset > trailerOffset_ || trailerOffset_ - recordOffset < RecordHeaderSize ||
            read32(data_, recordOffset) != DataMagic) {
            throw invalid("record header");
        }
        const auto payloadOffset = recordOffset + RecordHeaderSize;
        const auto payloadSize = read16(data_, recordOffset + 6);
        if (payloadSize > trailerOffset_ - payloadOffset) {
            throw invalid("record payload");
        }
        const auto kind = static_cast<ResourceKind>(index[indexOffset + 6]);
        const auto id = std::bit_cast<std::int16_t>(read16(index, indexOffset + 4));
        if (!entries_.empty() && std::pair{entries_.back().kind, entries_.back().id} >= std::pair{kind, id}) {
            throw invalid("index order");
        }
        entries_.push_back({kind, id, index[indexOffset + 7], payloadOffset, payloadSize});
    }
}

std::optional<Bytes> Resources::Archive::record(ResourceKind kind, std::int16_t id) const
{
    const auto key = std::pair{kind, id};
    const auto entry = std::lower_bound(entries_.begin(), entries_.end(), key, [](const Entry& candidate, auto wanted) {
        return std::pair{candidate.kind, candidate.id} < wanted;
    });
    if (entry == entries_.end() || entry->kind != kind || entry->id != id) {
        return std::nullopt;
    }
    const auto data = ByteView{data_}.subspan(entry->payloadOffset, entry->payloadSize);
    if (data.empty() || (entry->flags & CompressedFlag) == 0) {
        return Bytes(data.begin(), data.end());
    }
    if ((entry->flags & DeferredPictureFlag) != 0) {
        Bytes result{0xff, 0xff};
        result.insert(result.end(), data.begin(), data.end());
        return result;
    }
    const auto name = resourceName(kind, id) + " in " + stem_.filename().string();
    if (data.size() < 2) {
        throw std::runtime_error("Missing LZSS size in " + name);
    }
    return unpack(data.subspan(2), read16(data, 0), name);
}

Resources::Resources(const std::filesystem::path& gameDirectory)
    : Resources(gameDirectory, true) {}

Resources::Resources(const std::filesystem::path &gameDirectory, bool bindTables)
    : gameDirectory_(gameDirectory),
      shared_(gameDirectory / "SHARED"),
      graphics_(gameDirectory / "HCEGANT")
{
    const auto language = gameDirectory / "LANGUAGE";
    if (hasArchive(language)) {
        language_.emplace(language);
    }
    const auto sound = gameDirectory / "SOUND";
    if (hasArchive(sound)) {
        sound_.emplace(sound);
    }
    if (bindTables) configureLocalTables(gameDirectory);
}

std::optional<std::string> Resources::preparedDataProblem(const std::filesystem::path &directory) {
    try {
        if (directory.empty() || !std::filesystem::is_directory(directory))
            return "The game data directory is missing or inaccessible.";
        const auto profile = readEditionProfile(directory / editionProfileFilename);
        if (profile.events.empty())
            return "The edition profile is missing. Import the original DOS installation to update this folder.";
        if (!profile.yard || !profile.yardActors || !profile.score || !profile.raidPolicy ||
            profile.events.size() != 3)
            return "The edition profile is incomplete.";
        constexpr std::array counts{2U, 10U, 4U};
        for (std::uint16_t id = 1; id <= counts.size(); ++id) {
            const auto clip = profile.events.find(id);
            const auto mode = id == 3 ? EventCompositionPlayback::Loop : EventCompositionPlayback::Timed;
            if (clip == profile.events.end() || clip->second.frames.size() != counts[id - 1] ||
                clip->second.playback != mode)
                return "The edition profile is missing a complete event sequence.";
        }

        const Resources resources(directory, false);
        static_cast<void>(readLocalTables(directory / localTableFilename));
        static_cast<void>(readRoomScenes(directory / localRoomFilename));
        for (int font = 1; font <= 4; ++font) {
            if (resources.fontFile(font).size() < 26)
                return "A DOS bitmap font file is truncated.";
        }
        for (const auto &[id, clip] : profile.events) {
            static_cast<void>(id);
            for (const auto &frame : clip.frames) {
                if (frame.overlay) static_cast<void>(resources.picture(*frame.overlay));
            }
        }
        return std::nullopt;
    } catch (const std::exception &error) {
        return error.what();
    }
}

std::optional<Bytes> Resources::record(ResourceKind kind, std::int16_t id) const
{
    const auto archives = {language_ ? &*language_ : nullptr, &shared_, &graphics_, sound_ ? &*sound_ : nullptr};
    for (const auto* archive : archives) {
        if (archive) {
            if (auto bytes = archive->record(kind, id)) {
                return bytes;
            }
        }
    }
    return std::nullopt;
}

IndexedPicture Resources::picture(std::int16_t id) const
{
    const auto name = resourceName(ResourceKind::Bitmap, id);
    const auto data = record(ResourceKind::Bitmap, id);
    if (!data) {
        throw std::runtime_error("Missing " + name);
    }
    const ByteView bytes{*data};
    if (bytes.size() >= 2 && (read16(bytes, 0) == DeferredPicture || read16(bytes, 0) == 0x8000)) {
        if (bytes.size() < 4) {
            throw std::runtime_error("Truncated packed picture prefix in " + name);
        }
        return decodePicture(unpack(bytes.subspan(4), read16(bytes, 2), name), name);
    }
    return decodePicture(bytes, name);
}

Palette Resources::palette(std::int16_t id) const
{
    const auto name = resourceName(ResourceKind::Palette, id);
    const auto data = record(ResourceKind::Palette, id);
    if (!data || data->size() < 2) {
        throw std::runtime_error("Missing or truncated " + name);
    }
    const auto count = data->front() == 0 ? 256u : static_cast<unsigned>(data->front());
    Palette colors{};
    for (std::size_t index = 0; index < 64; ++index) {
        colors[index] = egaColor(static_cast<unsigned>(index));
    }
    switch ((*data)[1]) {
    case 0:
        if (data->size() < 2 + 3 * count) {
            throw std::runtime_error("Truncated VGA palette in " + name);
        }
        for (std::size_t index = 0; index < count; ++index) {
            const auto value = 2 + 3 * index;
            colors[index] = rgb(vgaChannel((*data)[value]), vgaChannel((*data)[value + 1]),
                                vgaChannel((*data)[value + 2]));
        }
        break;
    case 1:
        if (count != 16 || data->size() < 2 + count) {
            throw std::runtime_error("Invalid EGA attribute palette in " + name);
        }
        for (std::size_t index = 0; index < count; ++index) {
            colors[index] = egaColor((*data)[2 + index] & 0x3fu);
        }
        break;
    default:
        throw std::runtime_error("Unsupported palette format in " + name);
    }
    return colors;
}

Bytes Resources::fontFile(int font) const
{
    if (font < 1 || font > 4) {
        throw std::out_of_range("SimAnt font number must be 1 through 4");
    }
    return readFile(gameDirectory_ / ("FONT" + std::to_string(font)));
}

} // namespace antcolonysim

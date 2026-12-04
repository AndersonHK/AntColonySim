#include "NativeSnapshot.h"

#include <algorithm>
#include <array>

namespace antcolonysim {
namespace {

constexpr std::array<std::uint8_t, 8> magic{'A', 'C', 'S', 'N', 'A', 'P', '\r', '\n'};
constexpr std::size_t headerSize = 24;
constexpr std::size_t entrySize = 16;
constexpr std::uint16_t yardSection = 1;
constexpr std::uint16_t patchSection = 2;

constexpr auto crcTable = [] {
    std::array<std::uint32_t, 256> table{};
    for (std::uint32_t value = 0; value < table.size(); ++value) {
        auto crc = value;
        for (unsigned bit = 0; bit < 8; ++bit)
            crc = (crc >> 1) ^ ((crc & 1u) ? 0xedb88320u : 0u);
        table[value] = crc;
    }
    return table;
}();

std::uint32_t checksum(std::span<const std::uint8_t> bytes) {
    std::uint32_t crc = 0xffffffffu;
    for (const auto byte : bytes)
        crc = (crc >> 8) ^ crcTable[(crc ^ byte) & 0xffu];
    return ~crc;
}

void checkSectionSize(std::size_t size) {
    if (!size || size > NativeSnapshot::maxSectionSize)
        throw SnapshotError("Invalid native snapshot section size");
}

} // namespace

bool NativeSnapshot::recognizes(std::span<const std::uint8_t> bytes) noexcept {
    return bytes.size() >= magic.size() && std::ranges::equal(bytes.first(magic.size()), magic);
}

std::vector<std::uint8_t> NativeSnapshot::write(std::span<const std::uint8_t> yard,
                                                std::span<const Section> patches) {
    if (patches.empty() || patches.size() > maxPatchSections)
        throw SnapshotError("Invalid native snapshot patch count");

    const auto length = patches.size() + 1;
    SnapshotWriter directory;
    directory.reserve(length * entrySize);
    std::size_t offset = headerSize + length * entrySize;
    const auto entry = [&](std::uint16_t type, std::uint16_t index, std::span<const std::uint8_t> bytes) {
        checkSectionSize(bytes.size());
        directory.u16(type);
        directory.u16(index);
        directory.count(offset);
        directory.count(bytes.size());
        directory.u32(checksum(bytes));
        offset += bytes.size();
    };
    entry(yardSection, 0, yard);
    int previous = -1;
    for (const auto &patch : patches) {
        if (patch.index >= maxPatchSections || patch.index <= previous)
            throw SnapshotError("Invalid native snapshot patch index");
        entry(patchSection, patch.index, patch.bytes);
        previous = patch.index;
    }

    SnapshotWriter writer;
    writer.reserve(offset);
    writer.bytes(magic);
    writer.u16(schemaVersion);
    writer.u16(rulesVersion);
    writer.count(length);
    writer.count(offset);
    writer.u32(checksum(directory.data()));
    writer.bytes(directory.data());
    writer.bytes(yard);
    for (const auto &patch : patches)
        writer.bytes(patch.bytes);
    return std::move(writer).take();
}

NativeSnapshot NativeSnapshot::read(std::span<const std::uint8_t> bytes) {
    if (!recognizes(bytes))
        throw SnapshotError("File is not an Ant Colony Sim native snapshot");
    if (bytes.size() > maxFileSize)
        throw SnapshotError("Native snapshot file is too large");

    SnapshotReader reader(bytes.subspan(magic.size()));
    const auto schema = reader.u16();
    const auto rules = reader.u16();
    // Dispatch by the stored schema and rules together. A future decoder can migrate an old
    // section layout or explicitly reject gameplay rules it can no longer reproduce.
    switch (schema) {
    case 1: {
        // The yellow-ant handoff rules change subsequent actions; both use
        // the same stored patch and colony fields.
        if (rules != 1 && rules != rulesVersion)
            throw UnsupportedSnapshotVersion("Unsupported native snapshot rules version");
        auto result = readV1(reader, bytes);
        result.storedRules_ = rules;
        return result;
    }
    default:
        throw UnsupportedSnapshotVersion("Unsupported native snapshot schema version");
    }
}

NativeSnapshot NativeSnapshot::readV1(SnapshotReader reader, std::span<const std::uint8_t> file) {
    const auto sections = reader.count(maxPatchSections + 1);
    const auto fileSize = reader.count(maxFileSize);
    const auto directoryChecksum = reader.u32();
    if (sections < 2 || fileSize != file.size())
        throw SnapshotError("Invalid native snapshot directory or file size");
    const auto entries = reader.bytes(sections * entrySize);
    if (checksum(entries) != directoryChecksum)
        throw SnapshotError("Native snapshot directory checksum mismatch");

    SnapshotReader directory(entries);
    NativeSnapshot result;
    result.patches_.reserve(sections - 1);
    std::size_t expectedOffset = headerSize + entries.size();
    int previous = -1;
    for (std::size_t section = 0; section < sections; ++section) {
        const auto type = directory.u16();
        const auto index = directory.u16();
        const auto offset = directory.count(fileSize);
        const auto size = directory.count(maxSectionSize);
        const auto expectedChecksum = directory.u32();
        checkSectionSize(size);
        if (offset != expectedOffset || size > fileSize - offset)
            throw SnapshotError("Invalid native snapshot section extent");
        const auto bytes = file.subspan(offset, size);
        if (checksum(bytes) != expectedChecksum)
            throw SnapshotError("Native snapshot section checksum mismatch");
        if (section == 0) {
            if (type != yardSection || index != 0)
                throw SnapshotError("Native snapshot yard section is missing");
            result.yard_ = bytes;
        } else {
            if (type != patchSection || index >= maxPatchSections || index <= previous)
                throw SnapshotError("Invalid native snapshot patch section");
            result.patches_.push_back({index, bytes});
            previous = index;
        }
        expectedOffset += size;
    }
    if (expectedOffset != fileSize)
        throw SnapshotError("Unexpected trailing bytes in native snapshot file");
    return result;
}

} // namespace antcolonysim

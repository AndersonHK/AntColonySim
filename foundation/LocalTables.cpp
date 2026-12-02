#include "LocalTables.h"
#include "RoomScenes.h"

#include <algorithm>
#include <atomic>
#include <bit>
#include <fstream>
#include <mutex>
#include <optional>
#include <span>
#include <stdexcept>
#include <string_view>
#include <utility>

namespace antcolonysim {
namespace {

constexpr std::string_view magic = "SATBLPK1";
constexpr std::array sectionTags{std::string_view{"MAPS"}, std::string_view{"ROCK"},
                                  std::string_view{"YARD"}, std::string_view{"SPDR"},
                                  std::string_view{"ROOM"}, std::string_view{"RULE"}};
constexpr std::array<std::size_t, sectionTags.size()> sectionSizes{504, 204, 1360, 800, 83, 323};
constexpr std::size_t packSize = 12 + 6 * 8 + 504 + 204 + 1360 + 800 + 83 + 323;

std::mutex configuration;
std::filesystem::path configuredFile;
struct LocalContent {
    LocalTables tables;
    RoomScenes rooms;
};
std::optional<LocalContent> activeStorage;
std::atomic<const LocalContent*> active;

[[noreturn]] void invalid()
{
    throw std::runtime_error("Invalid native table pack NATIVE-TABLES.BIN. Prepare the local data directory again.");
}

class Reader {
public:
    explicit Reader(std::span<const std::uint8_t> bytes) : bytes_(bytes) {}

    std::span<const std::uint8_t> take(std::size_t length)
    {
        if (length > bytes_.size()) invalid();
        const auto result = bytes_.first(length);
        bytes_ = bytes_.subspan(length);
        return result;
    }

    std::string_view tag(std::size_t length)
    {
        const auto bytes = take(length);
        return {reinterpret_cast<const char*>(bytes.data()), length};
    }

    std::uint32_t littleEndian(std::size_t count)
    {
        const auto bytes = take(count);
        std::uint32_t word = 0;
        for (std::size_t i = 0; i < count; ++i) {
            word |= static_cast<std::uint32_t>(bytes[i]) << (i * 8);
        }
        return word;
    }

    int signedWord()
    {
        return std::bit_cast<std::int16_t>(static_cast<std::uint16_t>(littleEndian(2)));
    }

    template<std::size_t Count>
    void read(std::array<std::uint8_t, Count>& destination)
    {
        std::ranges::copy(take(Count), destination.begin());
    }

    template<std::size_t Count>
    void read(std::array<int, Count>& destination)
    {
        for (auto& value : destination) value = signedWord();
    }

    template<std::size_t Rows, std::size_t Columns>
    void read(std::array<std::array<std::uint8_t, Columns>, Rows>& destination)
    {
        for (auto& row : destination) read(row);
    }

    [[nodiscard]] bool empty() const noexcept { return bytes_.empty(); }

private:
    std::span<const std::uint8_t> bytes_;
};

void readMap(Reader& reader, MapTables& table)
{
    reader.read(table.CTab);
    reader.read(table.HTab);
    reader.read(table.LTab);
    reader.read(table.CTabR);
    reader.read(table.TurnTab);
    if (std::ranges::any_of(table.TurnTab, [](auto value) { return value >= 8; })) invalid();
}

void readYard(Reader& reader, YardTables& table)
{
    for (auto& pose : table.poses) pose = {reader.signedWord(), reader.signedWord(), reader.signedWord()};
    for (auto& sequence : table.sequences) {
        sequence = {reader.signedWord(), reader.signedWord()};
        if (sequence.first < 0 || sequence.count < 0 ||
            sequence.first + std::max(1, sequence.count) > static_cast<int>(table.poses.size())) invalid();
    }
    reader.read(table.nodeNext0);
    reader.read(table.nodeNext1);
    reader.read(table.nodeNext2);
    reader.read(table.outF);
    reader.read(table.outX);
    reader.read(table.outY);
    reader.read(table.outChance);
    reader.read(table.outNext);
    reader.read(table.frameDir);
    reader.read(table.stepAnim);
    reader.read(table.footDx);
    reader.read(table.footDy);
    reader.read(table.offsets);

    const auto negative = [](auto value) { return value < 0; };
    if (std::ranges::any_of(table.nodeNext0, negative) ||
        std::ranges::any_of(table.nodeNext1, negative) ||
        std::ranges::any_of(table.nodeNext2, negative) ||
        std::ranges::any_of(table.outChance, negative) ||
        std::ranges::any_of(table.outNext, negative) ||
        std::ranges::any_of(table.frameDir, [](auto value) { return value < 0 || value > 3; })) invalid();
}

void readSpider(Reader& reader, SpiderTables& table)
{
    const auto point = [&] { return SpiderTables::Point{reader.signedWord(), reader.signedWord()}; };
    for (auto& offset : table.bodyOffset) offset = point();
    for (auto& pose : table.northLegs) {
        for (auto& leg : pose) leg = {point(), point(), point()};
    }
}

void readRoom(Reader& reader, RoomTables& table)
{
    reader.read(table.verticalPlug);
    reader.read(table.horizontalPlug);
    reader.read(table.knob);
    reader.read(table.penny);
    reader.read(table.paperClip);
}

void readRules(Reader& reader, RuleTables& table)
{
    reader.read(table.combatOdds);
    reader.read(table.combatLevels);
    reader.read(table.redCastes);
    reader.read(table.sowTiles);
    reader.read(table.pitRing);
    reader.read(table.holeBorder);
    reader.read(table.wallShapes);
    reader.read(table.initialPrograms);
    for (auto& sample : table.sampleNotes) {
        sample = {static_cast<std::uint8_t>(reader.littleEndian(1)), reader.signedWord()};
        if (sample.octave > 10 || sample.tuning < -120 || sample.tuning > 120) invalid();
    }
    for (auto& position : table.payoffPositions) {
        const int row = reader.signedWord();
        position = {reader.signedWord(), row};
    }
    const auto validCaste = [](int caste) { return caste == 2 || caste == 4 || caste == 6 || caste == 8; };
    if (std::ranges::any_of(table.combatOdds, [](int value) { return value > 10; }) ||
        std::ranges::any_of(table.combatLevels, [](int value) { return value >= 4; }) ||
        std::ranges::any_of(table.pitRing, [](int value) { return value >= 8; }) ||
        std::ranges::any_of(table.initialPrograms, [&](std::size_t program) {
            return program >= table.sampleNotes.size();
        }) ||
        std::ranges::any_of(table.redCastes, [&](const auto& row) {
            return !std::ranges::all_of(row, validCaste);
        })) invalid();
}

} // namespace

LocalTables readLocalTables(const std::filesystem::path& file)
{
    std::ifstream input(file, std::ios::binary | std::ios::ate);
    if (!input) {
        throw std::runtime_error("Missing local table pack NATIVE-TABLES.BIN. Prepare the local data directory first.");
    }
    if (input.tellg() != static_cast<std::streamoff>(packSize)) invalid();
    std::array<std::uint8_t, packSize> bytes{};
    input.seekg(0);
    if (!input.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()))) invalid();

    Reader reader(bytes);
    if (reader.tag(magic.size()) != magic || reader.littleEndian(2) != 3 ||
        reader.littleEndian(2) != sectionTags.size()) invalid();
    LocalTables tables{};
    std::array<bool, sectionTags.size()> seen{};
    for (std::size_t i = 0; i < sectionTags.size(); ++i) {
        const auto tag = reader.tag(4);
        const auto match = std::ranges::find(sectionTags, tag);
        if (match == sectionTags.end()) invalid();
        const auto index = static_cast<std::size_t>(match - sectionTags.begin());
        const auto length = reader.littleEndian(4);
        if (length != sectionSizes[index] || seen[index]) invalid();
        seen[index] = true;
        Reader section(reader.take(length));
        switch (index) {
        case 0: readMap(section, tables.map); break;
        case 1: section.read(tables.rock.large); section.read(tables.rock.small); break;
        case 2: readYard(section, tables.yard); break;
        case 3: readSpider(section, tables.spider); break;
        case 4: readRoom(section, tables.room); break;
        case 5: readRules(section, tables.rules); break;
        default: invalid();
        }
        if (!section.empty()) invalid();
    }
    if (!reader.empty()) invalid();
    return tables;
}

void configureLocalTables(const std::filesystem::path& dataDirectory)
{
    const auto file = std::filesystem::absolute(dataDirectory / localTableFilename).lexically_normal();
    const std::scoped_lock lock(configuration);
    if (activeStorage) {
        if (file != configuredFile) throw std::runtime_error("This process already uses a different local table pack.");
        return;
    }
    LocalContent content{readLocalTables(file), readRoomScenes(file.parent_path() / localRoomFilename)};
    configuredFile = file;
    activeStorage.emplace(std::move(content));
    active.store(&*activeStorage, std::memory_order_release);
}

const LocalTables& localTables()
{
    const auto* content = active.load(std::memory_order_acquire);
    if (!content) throw std::logic_error("Local tables must be loaded before creating a session.");
    return content->tables;
}

const RoomScenes& localRoomScenes()
{
    const auto* content = active.load(std::memory_order_acquire);
    if (!content) throw std::logic_error("Local room scenes must be loaded before creating a house patch.");
    return content->rooms;
}

} // namespace antcolonysim

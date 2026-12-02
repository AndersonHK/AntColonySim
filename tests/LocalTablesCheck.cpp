#include "LocalTables.h"

#include <algorithm>
#include <chrono>
#include <fstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace {

using Bytes = std::vector<std::uint8_t>;

class Fixture {
public:
    Fixture()
    {
        const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
        directory_ = std::filesystem::temp_directory_path() / ("antcolonysim-tables-check-" + std::to_string(stamp));
        if (!std::filesystem::create_directory(directory_)) throw std::runtime_error("Cannot create table check directory.");
    }

    ~Fixture()
    {
        std::error_code error;
        std::filesystem::remove(file(), error);
        std::filesystem::remove(directory_, error);
    }

    [[nodiscard]] std::filesystem::path file() const { return directory_ / antcolonysim::localTableFilename; }

    void write(const Bytes& bytes) const
    {
        std::ofstream output(file(), std::ios::binary | std::ios::trunc);
        output.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
        output.close();
        if (!output) throw std::runtime_error("Cannot write the synthetic table check.");
    }

private:
    std::filesystem::path directory_;
};

void require(bool condition, const char* message)
{
    if (!condition) throw std::runtime_error(message);
}

void rejects(const Fixture& fixture, std::string_view diagnostic)
{
    try {
        static_cast<void>(antcolonysim::readLocalTables(fixture.file()));
    } catch (const std::runtime_error& error) {
        if (std::string_view(error.what()).find(diagnostic) != std::string_view::npos) return;
        throw;
    }
    throw std::runtime_error("Invalid or missing table pack was accepted.");
}

} // namespace

void checkLocalTables()
{
    const Fixture fixture;
    rejects(fixture, "Missing local table pack");
    Bytes pack{'S', 'A', 'T', 'B', 'L', 'P', 'K', '1', 3, 0, 6, 0};
    const auto start = [&](std::string_view tag, unsigned length) {
        pack.insert(pack.end(), tag.begin(), tag.end());
        for (unsigned shift = 0; shift < 32; shift += 8)
            pack.push_back(static_cast<std::uint8_t>(length >> shift));
        const auto payload = pack.size();
        pack.resize(payload + length);
        return payload;
    };
    // Generic synthetic contents, ordered differently from the declared schema.
    const auto room = start("ROOM", 83);
    pack[room + 82] = 42;
    const auto yard = start("YARD", 1360);
    pack[yard] = 0xef;
    pack[yard + 1] = 0xff;
    const auto rock = start("ROCK", 204);
    pack[rock + 150] = 37;
    const auto spider = start("SPDR", 800);
    pack[spider + 2] = 19;
    const auto map = start("MAPS", 504);
    pack[map + 144] = 11;
    const auto rule = start("RULE", 323);
    std::fill_n(pack.begin() + rule + 32, 48, std::uint8_t{4});
    pack[rule + 15] = 10;
    pack[rule + 23] = 3;
    pack[rule + 122] = 31;
    pack[rule + 134] = 6;
    pack[rule + 135] = 0xf1;
    pack[rule + 136] = 0xff;
    pack[rule + 299] = 17;
    pack[rule + 301] = 0xf1;
    pack[rule + 302] = 0xff;
    pack[rule + 321] = 93;
    fixture.write(pack);
    const auto actual = antcolonysim::readLocalTables(fixture.file());
    require(actual.room.paperClip.back().back() == 42 && actual.yard.poses[0].x == -17 &&
            actual.rock.small[0] == 37 && actual.spider.bodyOffset[0].y == 19 &&
            actual.map.HTab[0] == 11 && actual.rules.combatOdds.back() == 10 &&
            actual.rules.combatLevels[7] == 3 && actual.rules.redCastes.back().back() == 4 &&
            actual.rules.initialPrograms[2] == 31 && actual.rules.sampleNotes.front().octave == 6 &&
            actual.rules.sampleNotes.front().tuning == -15 &&
            actual.rules.payoffPositions.front().x == -15 &&
            actual.rules.payoffPositions.front().y == 17 &&
            actual.rules.payoffPositions.back().x == 93,
            "Pack data was decoded at the wrong field boundary.");

    auto broken = pack;
    broken.resize(pack.size() - 1);
    fixture.write(broken);
    rejects(fixture, "Invalid native table pack");
    broken = pack;
    broken[8] = 2;
    fixture.write(broken);
    rejects(fixture, "Invalid native table pack");
    broken = pack;
    broken[room - 4] = 84;
    fixture.write(broken);
    rejects(fixture, "Invalid native table pack");
    broken = pack;
    broken[map + 440] = 8;
    fixture.write(broken);
    rejects(fixture, "Invalid native table pack");
    broken = pack;
    broken[yard + 381 * 2] = 127;
    fixture.write(broken);
    rejects(fixture, "Invalid native table pack");
    broken = pack;
    broken[rule + 16] = 4;
    fixture.write(broken);
    rejects(fixture, "Invalid native table pack");
    broken = pack;
    broken[rule + 32] = 7;
    fixture.write(broken);
    rejects(fixture, "Invalid native table pack");
    broken = pack;
    broken[rule + 120] = 55;
    fixture.write(broken);
    rejects(fixture, "Invalid native table pack");
}

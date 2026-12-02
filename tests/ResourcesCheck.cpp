#include "../foundation/Resources.h"
#include "../foundation/EditionProfile.h"

#include <array>
#include <bit>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <span>
#include <stdexcept>
#include <string>

namespace {

constexpr std::uint64_t FnvBasis = 14695981039346656037ull;
constexpr std::uint64_t FnvPrime = 1099511628211ull;

std::uint64_t mix(std::uint64_t hash, std::uint64_t value)
{
    return (hash ^ value) * FnvPrime;
}

std::uint64_t hashBytes(std::span<const std::uint8_t> bytes)
{
    auto hash = FnvBasis;
    for (const auto byte : bytes) {
        hash = mix(hash, byte);
    }
    return hash;
}

void check(bool condition, const char* message)
{
    if (!condition) {
        throw std::runtime_error(message);
    }
}

void checkPreparedDataGate(const std::filesystem::path &assets) {
    namespace fs = std::filesystem;
    using antcolonysim::Resources;
    const auto sourceProfile = assets / antcolonysim::editionProfileFilename;
    if (!fs::exists(sourceProfile)) {
        check(Resources::preparedDataProblem(assets).has_value(), "Legacy data passed normal startup preflight");
        return;
    }
    check(!Resources::preparedDataProblem(assets), "Complete game data did not pass startup preflight");

    struct Scratch {
        fs::path path;
        ~Scratch() {
            std::error_code error;
            fs::remove_all(path, error);
        }
    };
    const auto timestamp = std::chrono::steady_clock::now().time_since_epoch().count();
    const auto directory = fs::temp_directory_path() / ("antcolonysim-preflight-check-" + std::to_string(timestamp));
    check(Resources::preparedDataProblem(directory).has_value(), "Missing data passed startup preflight");
    check(fs::create_directory(directory), "Could not create a preflight fixture");
    const Scratch cleanup{directory};
    constexpr std::array files{"SHARED.DAT", "SHARED.NDX", "HCEGANT.DAT", "HCEGANT.NDX",
                               "FONT1", "FONT2", "FONT3", "FONT4", "NATIVE-TABLES.BIN", "NATIVE-ROOMS.BIN"};
    for (const auto *name : files) fs::copy_file(assets / name, directory / name);
    check(Resources::preparedDataProblem(directory).has_value(), "Missing edition profile passed startup preflight");

    const auto profile = directory / antcolonysim::editionProfileFilename;
    fs::copy_file(sourceProfile, profile);
    check(!Resources::preparedDataProblem(directory), "Complete data without audio failed startup preflight");
    {
        std::ofstream alone(directory / "SOUND.NDX", std::ios::binary);
        alone.put('\0');
    }
    check(Resources::preparedDataProblem(directory).has_value(), "An unpaired SOUND file passed startup preflight");
    fs::remove(directory / "SOUND.NDX");
    const auto size = fs::file_size(profile);
    fs::resize_file(profile, size - 6 - antcolonysim::raidPolicyBytes);
    const auto incomplete = Resources::preparedDataProblem(directory);
    check(incomplete && incomplete->find("incomplete") != std::string::npos,
          "A structurally valid profile with a missing section passed startup preflight");
    fs::resize_file(profile, 5);
    check(Resources::preparedDataProblem(directory).has_value(), "Malformed edition profile passed startup preflight");
}

void checkCorpus(const std::filesystem::path& assets, const antcolonysim::Resources& resources)
{
    std::uint64_t recordsHash = FnvBasis;
    std::uint64_t picturesHash = FnvBasis;
    unsigned records = 0;
    unsigned pictures = 0;
    unsigned masks = 0;
    for (const auto* name : {"HCEGANT.NDX", "SHARED.NDX", "SOUND.NDX"}) {
        std::ifstream index(assets / name, std::ios::binary);
        std::array<unsigned char, 20> header{};
        check(static_cast<bool>(index.read(reinterpret_cast<char*>(header.data()), header.size())),
              "Failed to read fixture index header");
        const auto count = static_cast<unsigned>(header[0]) | (static_cast<unsigned>(header[1]) << 8);
        for (unsigned row = 0; row < count; ++row) {
            std::array<unsigned char, 8> entry{};
            check(static_cast<bool>(index.read(reinterpret_cast<char*>(entry.data()), entry.size())),
                  "Failed to read fixture index key");
            const auto wireId = static_cast<std::uint16_t>(entry[4] | (static_cast<unsigned>(entry[5]) << 8));
            const auto id = std::bit_cast<std::int16_t>(wireId);
            const auto kind = static_cast<antcolonysim::ResourceKind>(entry[6]);
            const auto record = resources.record(kind, id);
            if (!record) {
                throw std::runtime_error("Indexed fixture record missing in " + std::string(name) + " " +
                                         std::to_string(entry[6]) + "/" + std::to_string(id));
            }
            const auto identity = static_cast<std::uint64_t>(wireId) << 32;
            recordsHash = mix(recordsHash, hashBytes(*record) + identity + entry[6]);
            ++records;
            if (kind == antcolonysim::ResourceKind::Bitmap) {
                const auto picture = resources.picture(id);
                const auto width = static_cast<std::uint64_t>(picture.width);
                const auto height = static_cast<std::uint64_t>(picture.height);
                check(picture.pixels.size() == width * height, "Bitmap dimensions and pixels differ");
                picturesHash = mix(picturesHash, identity | (width << 16) | height);
                picturesHash = mix(picturesHash, hashBytes(picture.pixels));
                picturesHash = mix(picturesHash, hashBytes(picture.opaque));
                ++pictures;
                if (!picture.opaque.empty()) {
                    check(picture.opaque.size() == width * height, "Bitmap mask size differs");
                    ++masks;
                }
            }
        }
    }
    check(records == 840 && recordsHash == 0x2cd5f2c76ee8a96eull, "Resource corpus differs");
    check(pictures == 252 && masks == 106 && picturesHash == 0x2568c38d08943300ull, "Bitmap corpus differs");
}

void checkStartup(const antcolonysim::Resources& resources)
{
    const auto splash = resources.picture(0x6d63);
    check(splash.width == 257 && splash.height == 195 && hashBytes(splash.pixels) == 0xe36a442560a04a4aull,
          "Startup splash differs");
    const auto introTop = resources.picture(2000);
    const auto introBottom = resources.picture(2001);
    check(introTop.width == 512 && introTop.height == 172 && hashBytes(introTop.pixels) == 0x2c937d06353f4aa3ull,
          "Top intro bitmap differs");
    check(introBottom.width == 512 && introBottom.height == 200 &&
              hashBytes(introBottom.pixels) == 0x9e06c1ba24daac12ull, "Bottom intro bitmap differs");
    std::uint64_t paletteHash = FnvBasis;
    for (const auto color : resources.palette()) {
        paletteHash = mix(paletteHash, (color >> 16) & 0xff);
        paletteHash = mix(paletteHash, (color >> 8) & 0xff);
        paletteHash = mix(paletteHash, color & 0xff);
    }
    check(paletteHash == 0x8d2b3c7f16ca1672ull, "VGA DAC palette differs");
    check(hashBytes(resources.fontFile(1)) == 0xe621ae79748d549cull, "FONT1 differs");
    check(hashBytes(resources.fontFile(2)) == 0xec3f86eae6758a35ull, "FONT2 differs");
    check(hashBytes(resources.fontFile(3)) == 0xdc7d146c5c1f26eaull, "FONT3 differs");
    check(hashBytes(resources.fontFile(4)) == 0xebe3259c5cd87962ull, "FONT4 differs");
    check(!resources.record(antcolonysim::ResourceKind::Bitmap, -1), "Absent bitmap key was unexpectedly found");
}

} // namespace

void checkResources(const std::filesystem::path& assets, const antcolonysim::Resources& resources)
{
    checkPreparedDataGate(assets);
    checkCorpus(assets, resources);
    checkStartup(resources);
    std::cout << "Verified 840 records, 252 bitmaps, VGA palette and four fonts.\n";
}

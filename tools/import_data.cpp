// Prepare a private data directory from a user-supplied English VGA installation.
#include <algorithm>
#include <array>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>
#include "../foundation/EditionProfile.h"
#include "../platform/SaveFiles.h"
#include "import_event_source.h"
#include "import_raid_policy.h"
#include "import_rooms.h"
#include "import_score_source.h"
#include "import_yard_actors.h"
#include "import_yard_presentation.h"

#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <bcrypt.h>
#include "import_windows.h"
#elif defined(__APPLE__)
#include <CommonCrypto/CommonDigest.h>
#else
#include <openssl/evp.h>
#endif

namespace {
namespace fs = std::filesystem;
using Bytes = std::vector<std::uint8_t>;
using View = std::span<const std::uint8_t>;

std::string digest(View input) {
    std::array<unsigned char, 32> hash{};
#ifdef _WIN32
    if (BCryptHash(BCRYPT_SHA256_ALG_HANDLE, nullptr, 0, const_cast<PUCHAR>(input.data()),
                   static_cast<ULONG>(input.size()), hash.data(),
                   static_cast<ULONG>(hash.size())) < 0)
        throw std::runtime_error("SHA-256 unavailable");
#elif defined(__APPLE__)
    CC_SHA256(input.data(), static_cast<CC_LONG>(input.size()), hash.data());
#else
    unsigned len{};
    if (!EVP_Digest(input.data(), input.size(), hash.data(), &len, EVP_sha256(), nullptr) ||
        len != hash.size())
        throw std::runtime_error("SHA-256 unavailable");
#endif
    std::string out;
    for (auto b : hash) {
        constexpr char digits[] = "0123456789abcdef";
        out.push_back(digits[b >> 4]);
        out.push_back(digits[b & 15]);
    }
    return out;
}

Bytes read(const fs::path &path) {
    std::ifstream stream(path, std::ios::binary | std::ios::ate);
    if (!stream)
        throw std::runtime_error("Could not open " + path.filename().string());
    auto size = stream.tellg();
    if (size < 0 || size > 8 * 1024 * 1024)
        throw std::runtime_error("Unexpected file size: " + path.filename().string());
    Bytes data(static_cast<std::size_t>(size));
    stream.seekg(0);
    if (!stream.read(reinterpret_cast<char *>(data.data()), size))
        throw std::runtime_error("Could not read input");
    return data;
}

std::string asciiUpper(std::string s) {
    for (char &c : s)
        if (c >= 'a' && c <= 'z')
            c = static_cast<char>(c - 'a' + 'A');
    return s;
}

int signedByte(std::uint8_t v) {
    const int value = v;
    return value >= 128 ? value - 256 : value;
}
void word(Bytes &out, int v) {
    const auto u = static_cast<std::uint16_t>(v);
    out.push_back(static_cast<std::uint8_t>(u));
    out.push_back(static_cast<std::uint8_t>(u >> 8));
}
void append(Bytes &out, View data) {
    out.insert(out.end(), data.begin(), data.end());
}
void section(Bytes &out, std::string_view tag, View payload) {
    out.insert(out.end(), tag.begin(), tag.end());
    word(out, static_cast<int>(payload.size()));
    word(out, 0);
    append(out, payload);
}

// Offsets are identifiers for the supported executable. Verify its complete digest
// before interpreting them. Only data records are read; the DOS program is never run.
Bytes packTables(View exe) {
    if (exe.size() != 506509 ||
        digest(exe) != "aa0596c6766322a8229ee3c36e57048c92adc82d50fbe2ef37afb8b85fcf4f11")
        throw std::runtime_error(
            "Unsupported SIMANT.EXE. The English DOS VGA edition is required.");
    Bytes pack{'S', 'A', 'T', 'B', 'L', 'P', 'K', '1'};
    word(pack, 3);
    word(pack, 6);
    Bytes maps;
    for (auto [offset, count] : std::array<std::pair<int, int>, 5>{
             {{371518, 144}, {371662, 208}, {371870, 48}, {371926, 40}, {370772, 64}}})
        append(maps, exe.subspan(offset, count));
    section(pack, "MAPS", maps);
    section(pack, "ROCK", exe.subspan(372978, 204));

    Bytes yard, sequences;
    std::size_t cursor = 479844;
    for (int node = 0; node < 22; ++node) {
        if (node >= 16 && node <= 19) {
            word(sequences, 0);
            word(sequences, 0);
            continue;
        }
        const int count = exe[479822 + node] + 1;
        const int stride = (count + 1) & ~1;
        const bool wide = node >= 20;
        const auto frames = cursor;
        const auto xs = frames + (wide ? 2 * count : stride);
        const auto ys = xs + stride;
        cursor = ys + stride;
        word(sequences, static_cast<int>(yard.size() / 6));
        word(sequences, count);
        for (int i = 0; i < count; ++i) {
            word(yard, exe[xs + i]);
            word(yard, exe[ys + i]);
            word(yard,
                 wide ? exe[frames + 2 * i] + 256 * exe[frames + 2 * i + 1] : exe[frames + i]);
        }
    }
    append(yard, sequences);
    for (auto value : exe.subspan(480258, 66))
        word(yard, value);
    append(yard, exe.subspan(480324, 18));
    for (auto value : exe.subspan(480342, 56))
        word(yard, value);
    append(yard, exe.subspan(480402, 16));
    for (auto value : exe.subspan(481350, 116))
        word(yard, signedByte(value));
    section(pack, "YARD", yard);

    Bytes spider;
    for (int i = 0; i < 8; ++i) {
        word(spider, signedByte(exe[373228 + i]));
        word(spider, signedByte(exe[373236 + i]));
    }
    for (int frame = 0; frame < 8; ++frame)
        for (int leg = 0; leg < 8; ++leg) {
            const auto index = leg % 4;
            const int sign = leg < 4 ? 1 : -1;
            const auto phase = (frame + (leg < 4 ? 0 : 4)) % 8;
            word(spider, sign * signedByte(exe[373300 + index]));
            word(spider, signedByte(exe[373304 + index]));
            for (int joint = 0; joint < 2; ++joint) {
                const auto offset = index * 16 + joint * 8 + phase;
                word(spider, sign * signedByte(exe[373308 + offset]));
                word(spider, signedByte(exe[373372 + offset]));
            }
        }
    section(pack, "SPDR", spider);
    Bytes room;
    append(room, exe.subspan(481866, 65));
    append(room, exe.subspan(481932, 9));
    append(room, exe.subspan(481942, 9));
    section(pack, "ROOM", room);

    Bytes rules;
    // Odds, levels, caste draws, sow frames, pit and hole rims, and wall shapes.
    for (const auto &[offset, count] : std::array<std::pair<std::size_t, std::size_t>, 7>{{
             {477554, 16},
             {477538, 16},
             {373606, 48},
             {373890, 8},
             {477570, 8},
             {477602, 8},
             {482276, 16},
         }})
        append(rules, exe.subspan(offset, count));

    constexpr std::size_t initialPrograms = 470644;
    constexpr std::size_t sampleDescriptors = 471442;
    constexpr std::size_t sampleCount = 55;
    for (std::size_t i = 0; i < 14; ++i) {
        const auto program = exe.subspan(initialPrograms + i * 2, 2);
        if (program[1] != 0 || program[0] >= sampleCount)
            throw std::runtime_error("Unexpected original theme program.");
        rules.push_back(program[0]);
    }
    for (std::size_t i = 0; i < sampleCount; ++i) {
        const auto descriptor = exe.subspan(sampleDescriptors + i * 32, 31);
        if (descriptor[29] != i || descriptor[30] != 0)
            throw std::runtime_error("Unexpected original sample descriptor.");
        append(rules, descriptor.subspan(9, 3));
    }
    // Six signed row/column pairs from the original static payoff table.
    append(rules, exe.subspan(481820, 24));
    section(pack, "RULE", rules);
    if (digest(pack) != "96da6210cd0d9602eeb7b49346c57a540bcb76e964665d5e3ddc326ae0924e70")
        throw std::runtime_error("Private table pack differs from the verified version 3 data.");
    return pack;
}

struct ArchiveFile {
    const char *name;
    std::size_t length;
    const char *sha256;
};
constexpr ArchiveFile inputs[] = {
    {"FONT1", 2950, "bb9591cc742e39864722b9dab2a7e59c82c1a3804f00da684f8459912c993cc3"},
    {"FONT2", 2930, "f5a9f39e46ae7f789ae7b7c5339aff905d2675db8149a1c0c794e33b0f6dedbc"},
    {"FONT3", 3198, "56480958990bda60d7f798d1922ae40762261c7453cc9e99c0573e5f7a2286ff"},
    {"FONT4", 3326, "0d0ccb62f197213e6ea793913c0b68d194fefeed63d58f6b7e36dbe25347bc15"},
    {"HCEGANT.DAT", 629182, "2ef37fd72db89c340b213369730bf7ee261a53bfd66a37ba1cba1806cc541e71"},
    {"HCEGANT.NDX", 2444, "077d8aecdad5e816f0828204f7ca500a68b3a4a3288740ac75e73e44eaa8efc4"},
    {"SHARED.DAT", 95861, "cf41237eeb6dd9f521e0903115c45ed46d78a45a4d33e4056a6a34ae0f1a2399"},
    {"SHARED.NDX", 3868, "e172f030c11f417af4b5be34dacbda9a63f157820827b40d62c08ca2c6ea7477"},
    {"SOUND.DAT", 111214, "4f979aeb79249c492ad2bcad92cbd89863ea90feaa319ca5bea56f4eafb4b37a"},
    {"SOUND.NDX", 1236, "4b73be9e633b612946aac043f930b620df2483676be54c27acc08b699a84ac80"}};

bool containsDirectory(const fs::path &parent, const fs::path &child) {
    if (!fs::is_directory(parent))
        return false;
    for (auto at = fs::weakly_canonical(fs::absolute(child));; at = at.parent_path()) {
        if (fs::exists(at) && fs::equivalent(parent, at))
            return true;
        if (at == at.root_path())
            return false;
    }
}

class StagingDirectory {
  public:
    explicit StagingDirectory(const fs::path &parent) {
        for (unsigned i = 0;; ++i) {
            auto candidate = parent / (".antcolonysim-import-" + std::to_string(i));
            if (fs::create_directory(candidate)) {
                path_ = std::move(candidate);
                break;
            }
        }
    }

    ~StagingDirectory() {
        if (path_.empty()) return;
        std::error_code ignored;
        fs::remove_all(path_, ignored);
    }

    StagingDirectory(const StagingDirectory &) = delete;
    StagingDirectory &operator=(const StagingDirectory &) = delete;

    const fs::path &path() const noexcept { return path_; }
    void release() noexcept { path_.clear(); }
    void write(const std::string &name, const Bytes &bytes) const {
        const auto file = path_ / name;
        if (!antcolonysim::storage::create(file, bytes) || read(file) != bytes)
            throw std::runtime_error("Could not verify imported file: " + name);
    }

  private:
    fs::path path_;
};

void ensureEditionProfile(const fs::path &destination, const Bytes &profile) {
    const auto file = destination / antcolonysim::editionProfileFilename;
    const auto matches = [&] {
        if (antcolonysim::storage::kind(file) != antcolonysim::storage::PathKind::File) return false;
        Bytes prepared(profile.size());
        std::uintmax_t length{};
        return antcolonysim::storage::read(file, prepared, &length) == prepared.size() &&
               length == prepared.size() && prepared == profile;
    };
    if (antcolonysim::storage::kind(file) != antcolonysim::storage::PathKind::Missing) {
        if (matches()) return;
        throw std::runtime_error("Existing NATIVE-PROFILE.BIN differs from the prepared edition profile.");
    }

    StagingDirectory staging(destination);
    staging.write(antcolonysim::editionProfileFilename, profile);
    if (!antcolonysim::storage::publish(staging.path() / antcolonysim::editionProfileFilename, file, false) &&
        !matches()) {
        throw std::runtime_error("Could not publish the private edition profile.");
    }
}

void prepare(const fs::path &source, const fs::path &destination) {
    if (!fs::is_directory(source))
        throw std::runtime_error("Select an installed DOS game directory.");
    if (containsDirectory(source, destination) || containsDirectory(destination, source))
        throw std::runtime_error(
            "Choose a private data folder separate from the original installation.");
    std::map<std::string, fs::path> found;
    for (const auto &entry : fs::directory_iterator(source))
        if (entry.is_regular_file())
            found.emplace(asciiUpper(entry.path().filename().string()), entry.path());
    auto load = [&](const char *name) {
        const auto it = found.find(name);
        if (it == found.end())
            throw std::runtime_error(std::string("Missing ") + name);
        return read(it->second);
    };
    std::map<std::string, Bytes> files;
    const auto originalProgram = load("SIMANT.EXE");
    files.emplace("NATIVE-TABLES.BIN", packTables(originalProgram));
    files.emplace("NATIVE-ROOMS.BIN", room_import::unpack(originalProgram));
    auto profile = event_import::composition(originalProgram);
    const auto appendChunk = [&](std::string_view tag, View payload) {
        profile.insert(profile.end(), tag.begin(), tag.end());
        word(profile, static_cast<int>(payload.size()));
        append(profile, payload);
    };
    appendChunk("YARD", yard_presentation_import::composition(originalProgram));
    appendChunk("SCOR", score_import::composition(originalProgram));
    appendChunk("ACTR", yard_actor_import::composition(originalProgram));
    appendChunk("RSTR", raid_policy_import::composition(originalProgram));
    static_cast<void>(antcolonysim::decodeEditionProfile(profile));
    const bool sound = found.contains("SOUND.DAT") || found.contains("SOUND.NDX");
    for (const auto &input : inputs) {
        const std::string_view name = input.name;
        if (name.starts_with("SOUND.") && !sound)
            continue;
        auto file = load(input.name);
        if (name.ends_with(".DAT") && file.size() == input.length + 256)
            file.resize(input.length);
        if (file.size() != input.length || digest(file) != input.sha256)
            throw std::runtime_error(std::string("Unsupported or damaged original file: ") +
                                     input.name);
        files.emplace(input.name, std::move(file));
    }
    auto verifyExisting = [&] {
        if (!fs::is_directory(destination))
            return false;
        for (const auto &[name, bytes] : files)
            if (!fs::is_regular_file(destination / name) || read(destination / name) != bytes)
                return false;
        return sound ||
               (!fs::exists(destination / "SOUND.DAT") && !fs::exists(destination / "SOUND.NDX"));
    };
    if (verifyExisting()) {
        ensureEditionProfile(destination, profile);
        return;
    }
    if (fs::exists(destination))
        throw std::runtime_error(
            "Destination already exists with different data. Choose a new folder.");
    const auto parent = fs::absolute(destination).parent_path();
    fs::create_directories(parent);
    StagingDirectory staging(parent);
    for (const auto &[name, bytes] : files)
        staging.write(name, bytes);
    staging.write(antcolonysim::editionProfileFilename, profile);
    std::error_code ec;
    fs::rename(staging.path(), destination, ec);
    if (!ec) {
        staging.release();
        return;
    }
    if (!verifyExisting())
        throw fs::filesystem_error("Publishing private data", destination, ec);
    ensureEditionProfile(destination, profile);
}
template <typename Char, typename Report>
int commandLine(int argc, Char **argv, const Report &report) {
    if (argc != 3) {
        report(true, "Usage: antcolonysim-import <original DOS directory> <private data directory>\n");
        return 2;
    }
    try {
        prepare(argv[1], argv[2]);
        report(false, "Private game data verified. Launch the game with --data pointing to this directory.\n");
        return 0;
    } catch (const std::exception &e) {
        report(true, std::string(e.what()) + '\n');
        return 1;
    }
}
} // namespace

#ifdef _WIN32
int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int show) {
    using namespace antcolonysim::windows_import;
    int argc = 0;
    const std::unique_ptr<wchar_t *, decltype(&LocalFree)> args(
        CommandLineToArgvW(GetCommandLineW(), &argc), LocalFree);
    if (!args) return 1;
    if (argc != 1) return commandLine(argc, args.get(), Diagnostics{});
    try {
        ImportWindow window(prepare);
        return window.run(instance, show);
    } catch (const std::exception &error) {
        MessageBoxW(nullptr, wide(error.what()).c_str(), title, MB_OK | MB_ICONERROR);
        return 1;
    }
}
#else
int main(int argc, char **argv) {
    return commandLine(argc, argv, [](bool error, std::string_view text) {
        (error ? std::cerr : std::cout) << text;
    });
}
#endif

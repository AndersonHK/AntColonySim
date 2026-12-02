#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <Windows.h>

#include "../native/Audio.h"
#include "../native/AudioSettings.h"

#include <array>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <string>
#include <string_view>

namespace {

void require(bool condition, const char *message) {
    if (!condition)
        throw std::runtime_error(message);
}

void writeFixture(const std::filesystem::path &file, std::string_view bytes) {
    std::ofstream stream(file, std::ios::binary | std::ios::trunc);
    stream.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    stream.close();
    require(static_cast<bool>(stream), "Could not write audio settings fixture");
}

struct Cleanup {
    std::array<std::filesystem::path, 4> paths;
    ~Cleanup() {
        for (const auto &path : paths) {
            std::error_code ignored;
            std::filesystem::remove(path, ignored);
        }
    }
};

} // namespace

void checkAudioSettings() {
    using antcolonysim::AudioSettings;
    const auto suffix =
        std::to_wstring(GetCurrentProcessId()) + L"-" +
        std::to_wstring(std::chrono::steady_clock::now().time_since_epoch().count());
    const auto root = std::filesystem::temp_directory_path() / (L"antcolonysim-audio-check-" + suffix);
    const auto directory = root / L"relative setting \u58f0";
    const auto file = directory / L"audio-volume.txt";
    const auto blocked = root / L"not-a-directory.txt";
    require(std::filesystem::create_directory(root), "Could not create an isolated settings root");
    const Cleanup cleanup{{file, directory, blocked, root}};
    constexpr auto defaultVolume = antcolonysim::PcmPlayer::defaultVolumePercent;

    const AudioSettings settings(directory);
    require(settings.loadVolumePercent() == defaultVolume && !std::filesystem::exists(directory),
            "Loading missing settings should use the default without creating files");
    require(settings.saveVolumePercent(72) && AudioSettings(directory).loadVolumePercent() == 72,
            "Volume did not round-trip in the configured directory");
    require(settings.saveVolumePercent(0) && settings.loadVolumePercent() == 0,
            "Mute did not survive replacement");
    require(settings.saveVolumePercent(100) && settings.loadVolumePercent() == 100,
            "Maximum volume did not survive replacement");
    require(!settings.saveVolumePercent(101) && settings.loadVolumePercent() == 100,
            "Invalid volume changed the saved settings");

    const HANDLE locked = CreateFileW(file.c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING,
                                      FILE_ATTRIBUTE_NORMAL, nullptr);
    require(locked != INVALID_HANDLE_VALUE, "Could not lock the replacement test file");
    const bool unexpectedlySaved = settings.saveVolumePercent(85);
    const unsigned lockedRead = settings.loadVolumePercent();
    CloseHandle(locked);
    require(!unexpectedlySaved && lockedRead == defaultVolume &&
                settings.loadVolumePercent() == 100,
            "Locked settings did not preserve the existing value");
    auto entries = std::filesystem::directory_iterator(directory);
    require(entries != std::filesystem::directory_iterator{} && entries->path() == file &&
                ++entries == std::filesystem::directory_iterator{},
            "Settings replacement left a temporary file behind");

    for (const std::string_view malformed : {"", "101", "-1", "45 junk", "2147483648000000"}) {
        writeFixture(file, malformed);
        require(settings.loadVolumePercent() == defaultVolume,
                "Malformed settings did not use the default");
    }
    writeFixture(file, std::string(64, '0'));
    require(settings.loadVolumePercent() == defaultVolume,
            "Oversized settings did not use the default");
    writeFixture(file, " \t44\r\n");
    require(settings.loadVolumePercent() == 44, "Settings text with CRLF did not parse");

    writeFixture(blocked, "unrelated file");
    const AudioSettings unavailable(blocked);
    require(!unavailable.saveVolumePercent(56) &&
                unavailable.loadVolumePercent() == defaultVolume &&
                std::filesystem::file_size(blocked) == std::string_view("unrelated file").size(),
            "An unusable settings directory was not handled safely");
}

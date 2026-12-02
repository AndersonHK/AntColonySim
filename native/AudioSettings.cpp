#include "AudioSettings.h"
#include "Audio.h"

#include "../platform/SaveFiles.h"
#include "../platform/UserDirectories.h"

#include <array>
#include <atomic>
#include <charconv>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>

namespace antcolonysim {
AudioSettings::AudioSettings(std::filesystem::path directory) noexcept {
    try {
        if (directory.empty()) {
            directory = userDataDirectory();
            const auto legacy = legacyUserDataDirectory();
            if (!legacy.empty() && legacy != directory)
                legacyFile_ = legacy / "audio-volume.txt";
        }
        if (directory.empty())
            return;
        std::error_code error;
        auto absolute = std::filesystem::absolute(directory, error);
        if (!error)
            file_ = absolute / L"audio-volume.txt";
    } catch (...) {
        file_.clear();
    }
}

unsigned AudioSettings::loadVolumePercent() const noexcept {
    if (file_.empty())
        return PcmPlayer::defaultVolumePercent;
    std::array<std::uint8_t, 32> buffer{};
    std::size_t count{};
    try {
        count = storage::read(preferUserFile(file_, legacyFile_), buffer);
    } catch (...) {
        return PcmPlayer::defaultVolumePercent;
    }
    if (count == buffer.size())
        return PcmPlayer::defaultVolumePercent;

    constexpr std::string_view whitespace = " \r\n\t";
    std::string_view text(reinterpret_cast<const char*>(buffer.data()), count);
    const auto start = text.find_first_not_of(whitespace);
    if (start == std::string_view::npos)
        return PcmPlayer::defaultVolumePercent;
    text = text.substr(start, text.find_last_not_of(whitespace) - start + 1);
    unsigned percent{};
    const auto end = text.data() + text.size();
    const auto result = std::from_chars(text.data(), end, percent);
    if (result.ec != std::errc{} || result.ptr != end || percent > PcmPlayer::maxVolumePercent) {
        return PcmPlayer::defaultVolumePercent;
    }
    return percent;
}

bool AudioSettings::saveVolumePercent(unsigned percent) const noexcept {
    if (file_.empty() || percent > PcmPlayer::maxVolumePercent)
        return false;

    try {
        std::error_code error;
        std::filesystem::create_directories(file_.parent_path(), error);
        if (error)
            return false;

        std::array<char, 4> buffer{};
        const auto number =
            std::to_chars(buffer.data(), buffer.data() + buffer.size() - 1, percent);
        *number.ptr = '\n';
        const auto size = static_cast<std::size_t>(number.ptr - buffer.data() + 1);
        const std::span bytes(reinterpret_cast<const std::uint8_t*>(buffer.data()), size);
        static std::atomic<std::uint64_t> sequence{};
        for (int attempt = 0; attempt < 16; ++attempt) {
            auto temporary = file_;
            temporary += ".tmp-" + std::to_string(storage::processId()) + "-" +
                         std::to_string(sequence.fetch_add(1, std::memory_order_relaxed));
            if (!storage::create(temporary, bytes)) continue;
            try {
                if (storage::publish(temporary, file_, true)) return true;
            } catch (...) {
                storage::remove(temporary);
                throw;
            }
            storage::remove(temporary);
            return false;
        }
    } catch (...) {
        return false;
    }
    return false;
}

} // namespace antcolonysim

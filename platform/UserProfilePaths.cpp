#include "UserDirectories.h"
#include "SaveFiles.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <exception>
#include <string>

namespace antcolonysim {
namespace {
namespace fs = std::filesystem;
constexpr std::size_t maximumLocationBytes = 32768;

fs::path locationFile(const fs::path &settings) {
    const auto profile = settings.empty() ? userDataDirectory() : settings;
    return profile.empty() ? fs::path{} : profile / "data-location.txt";
}

fs::path rememberedLocation(const fs::path &settings) {
    try {
        const auto file = locationFile(settings);
        if (file.empty() || storage::kind(file) != storage::PathKind::File) return {};
        std::array<std::uint8_t, maximumLocationBytes> bytes{};
        std::uintmax_t length{};
        const auto count = storage::read(file, bytes, &length);
        if (count == 0 || count != length) return {};
        const auto end = bytes.begin() + static_cast<std::ptrdiff_t>(count);
        if (std::find(bytes.begin(), end, std::uint8_t{}) != end) return {};
        const fs::path path(std::u8string(bytes.begin(), end));
        return path.is_absolute() ? path : fs::path{};
    } catch (const std::exception &) {
        return {};
    }
}

bool hasSaves(const fs::path &directory) {
    if (directory.empty()) return false;
    const fs::path ant = ".ant", sim = ".sim";
    std::error_code error;
    for (fs::directory_iterator it(directory, error), end; !error && it != end;
         it.increment(error)) {
        auto extension = it->path().extension().native();
        for (auto &letter : extension) {
            if (letter >= 'A' && letter <= 'Z')
                letter = static_cast<fs::path::value_type>(letter + 'a' - 'A');
        }
        std::error_code status;
        if ((extension == ant.native() || extension == sim.native()) && it->is_regular_file(status))
            return true;
    }
    return false;
}
} // namespace

fs::path preparedUserDataDirectory() {
    std::error_code error;
    for (const auto &profile : {userDataDirectory(), legacyUserDataDirectory()}) {
        if (!profile.empty() && fs::is_regular_file(profile / "data" / "NATIVE-TABLES.BIN", error))
            return profile / "data";
    }
    return {};
}

fs::path startupDataDirectory(const fs::path &explicitPath, const fs::path &adjacent,
                              const fs::path &settings) {
    if (!explicitPath.empty()) return explicitPath;
    if (const auto environment = dataEnvironmentDirectory(); !environment.empty()) return environment;
    if (const auto remembered = rememberedLocation(settings); !remembered.empty()) return remembered;
    std::error_code error;
    if (fs::is_regular_file(adjacent / "NATIVE-TABLES.BIN", error)) return adjacent;
    if (const auto prepared = preparedUserDataDirectory(); !prepared.empty()) return prepared;
    return adjacent;
}

bool rememberDataDirectory(const fs::path &directory, const fs::path &settings) noexcept {
    try {
        const auto file = locationFile(settings);
        if (file.empty() || directory.empty()) return false;
        const auto text = fs::absolute(directory).u8string();
        if (text.empty() || text.size() > maximumLocationBytes) return false;
        const std::span bytes(reinterpret_cast<const std::uint8_t *>(text.data()), text.size());
        fs::create_directories(file.parent_path());
        static std::atomic<std::uint64_t> sequence{};
        for (unsigned attempt = 0; attempt < 16; ++attempt) {
            auto temporary = file;
            temporary += ".tmp-" + std::to_string(storage::processId()) + "-" +
                         std::to_string(sequence.fetch_add(1, std::memory_order_relaxed));
            if (!storage::create(temporary, bytes)) continue;
            try {
                if (storage::publish(temporary, file, true)) return true;
            } catch (...) {
                storage::remove(temporary);
                throw;
            }
            storage::remove(temporary);
            return false;
        }
    } catch (const std::exception &) {
        return false;
    }
    return false;
}

fs::path legacySaveDirectory() {
    const auto legacy = legacyUserDataDirectory();
    return legacy.empty() || legacy == userDataDirectory() ? fs::path{} : legacy / "Saves";
}

fs::path preferUserFile(const fs::path &current, const fs::path &legacy) {
    std::error_code error;
    if (!current.empty() && !legacy.empty() && !fs::exists(current, error) && !error)
        return legacy;
    return current;
}

fs::path initialSaveDirectory(const fs::path &current, const fs::path &legacy) {
    return !legacy.empty() && !hasSaves(current) && hasSaves(legacy) ? legacy : current;
}

} // namespace antcolonysim

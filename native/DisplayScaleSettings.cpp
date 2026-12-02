#include "DisplayScaleSettings.h"
#include "../platform/SaveFiles.h"
#include "../platform/UserDirectories.h"

#include <algorithm>
#include <atomic>
#include <locale>
#include <sstream>
#include <string>

namespace antcolonysim {
namespace {
constexpr bool validWindowLength(int length) {
    return length > 0 && length <= 65535;
}

template <std::size_t N>
std::optional<std::array<int, N>> readNumbers(const std::filesystem::path &dir,
                                              const char *filename) {
    if (dir.empty())
        return {};
    std::array<std::uint8_t, 64> bytes{};
    std::uintmax_t length{};
    const auto count = storage::read(dir / filename, bytes, &length);
    if (!count || count != length || count == bytes.size())
        return {};
    std::istringstream stream(std::string(reinterpret_cast<const char *>(bytes.data()), count));
    stream.imbue(std::locale::classic());
    std::array<int, N> values{};
    for (auto &value : values)
        if (!(stream >> value))
            return {};
    stream >> std::ws;
    if (!stream.eof())
        return {};
    return values;
}

bool writeNumbers(const std::filesystem::path &directory, const char *filename,
                  const std::string &text) {
    if (directory.empty())
        return false;
    std::filesystem::create_directories(directory);
    const auto path = directory / filename;
    const auto bytes = std::span(reinterpret_cast<const std::uint8_t *>(text.data()), text.size());
    static std::atomic<unsigned long long> sequence{};
    for (int attempt = 0; attempt < 16; ++attempt) {
        auto temporary = path;
        temporary +=
            ".tmp-" + std::to_string(storage::processId()) + "-" + std::to_string(sequence++);
        if (!storage::create(temporary, bytes))
            continue;
        try {
            if (storage::publish(temporary, path, true))
                return true;
        } catch (...) {
            storage::remove(temporary);
            throw;
        }
        storage::remove(temporary);
        break;
    }
    return false;
}
} // namespace

DisplayScaleSettings::DisplayScaleSettings(std::filesystem::path directory)
    : directory_(directory.empty() ? userDataDirectory() : std::move(directory)) {}

int DisplayScaleSettings::load() const noexcept {
    try {
        const auto value = readNumbers<1>(directory_, "display-scale.txt");
        if (value && std::ranges::find(choices, value->front()) != choices.end())
            return value->front();
    } catch (...) {
    }
    return 0;
}

bool DisplayScaleSettings::save(int percent) const noexcept {
    try {
        return std::ranges::find(choices, percent) != choices.end() &&
               writeNumbers(directory_, "display-scale.txt", std::to_string(percent) + "\n");
    } catch (...) {
        return false;
    }
}

std::optional<std::pair<int, int>> DisplayScaleSettings::loadWindowedSize() const noexcept {
    try {
        const auto values = readNumbers<2>(directory_, "window-size.txt");
        if (values && validWindowLength((*values)[0]) && validWindowLength((*values)[1]))
            return std::pair{(*values)[0], (*values)[1]};
    } catch (...) {
    }
    return {};
}

bool DisplayScaleSettings::saveWindowedSize(int width, int height) const noexcept {
    try {
        return validWindowLength(width) && validWindowLength(height) &&
               writeNumbers(directory_, "window-size.txt",
                            std::to_string(width) + " " + std::to_string(height) + "\n");
    } catch (...) {
        return false;
    }
}

std::optional<WindowedExtent> DisplayScaleSettings::loadWindowedExtent() const noexcept {
    try {
        if (const auto values = readNumbers<3>(directory_, "window-size.txt")) {
            const WindowedExtent size{(*values)[0], (*values)[1], (*values)[2]};
            if (size.valid()) return size;
        }
    } catch (...) {}
    return {};
}

bool DisplayScaleSettings::saveWindowedExtent(WindowedExtent size) const noexcept {
    try {
        return size.valid() && writeNumbers(directory_, "window-size.txt", std::to_string(size.width) + " " +
            std::to_string(size.height) + " " + std::to_string(size.percent) + "\n");
    } catch (...) { return false; }
}
} // namespace antcolonysim

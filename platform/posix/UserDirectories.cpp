#include "../UserDirectories.h"

#include <cstdlib>

namespace antcolonysim {
namespace {
std::filesystem::path absoluteEnvironmentPath(const char* name) {
    const char* value = std::getenv(name);
    if (!value || !*value) return {};
    const std::filesystem::path path(value);
    return path.is_absolute() ? path : std::filesystem::path{};
}
std::filesystem::path appDataDirectory() {
    const auto home = absoluteEnvironmentPath("HOME");
#ifdef __APPLE__
    if (home.empty()) return {};
    return home / "Library" / "Application Support";
#else
    auto data = absoluteEnvironmentPath("XDG_DATA_HOME");
    if (data.empty() && !home.empty()) data = home / ".local" / "share";
    return data;
#endif
}
} // namespace

std::filesystem::path userDataDirectory() {
    const auto base = appDataDirectory();
    return base.empty() ? std::filesystem::path{} : base / "AntColonySim";
}

std::filesystem::path legacyUserDataDirectory() {
    const auto base = appDataDirectory();
    return base.empty() ? std::filesystem::path{} : base / "Sim Ant";
}

std::filesystem::path dataEnvironmentDirectory() {
    const auto *value = std::getenv("ANTCOLONYSIM_DATA");
    constexpr char legacyDataVariable[] = "SIMANT_DATA";
    if (!value || !*value) value = std::getenv(legacyDataVariable);
    return value && *value ? std::filesystem::path(value) : std::filesystem::path{};
}
} // namespace antcolonysim

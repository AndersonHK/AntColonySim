#include "../UserDirectories.h"

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <Windows.h>
#include <ShlObj.h>

#include <memory>
#include <cstdlib>

namespace antcolonysim {
namespace {
std::filesystem::path appDataDirectory() {
    PWSTR raw{};
    const auto status = SHGetKnownFolderPath(FOLDERID_LocalAppData, KF_FLAG_DONT_VERIFY, nullptr, &raw);
    const std::unique_ptr<wchar_t, decltype(&CoTaskMemFree)> directory(raw, CoTaskMemFree);
    return SUCCEEDED(status) && directory && *directory.get()
        ? std::filesystem::path(directory.get()) : std::filesystem::path{};
}

std::filesystem::path environmentPath(const wchar_t *name) {
    wchar_t *raw{};
    std::size_t count{};
    if (_wdupenv_s(&raw, &count, name) != 0) return {};
    const std::unique_ptr<wchar_t, decltype(&std::free)> path(raw, std::free);
    return path && *path.get() ? std::filesystem::path(path.get()) : std::filesystem::path{};
}
} // namespace

std::filesystem::path userDataDirectory() {
    const auto base = appDataDirectory();
    return base.empty() ? std::filesystem::path{} : base / L"AntColonySim";
}

std::filesystem::path legacyUserDataDirectory() {
    const auto base = appDataDirectory();
    return base.empty() ? std::filesystem::path{} : base / L"Sim Ant";
}

std::filesystem::path dataEnvironmentDirectory() {
    const auto current = environmentPath(L"ANTCOLONYSIM_DATA");
    constexpr wchar_t legacyDataVariable[] = L"SIMANT_DATA";
    return current.empty() ? environmentPath(legacyDataVariable) : current;
}
} // namespace antcolonysim

#pragma once

#include <filesystem>

namespace antcolonysim {
// Empty when the operating system cannot identify a writable per-user location.
[[nodiscard]] std::filesystem::path userDataDirectory();
// The previous profile remains a discovery location for existing files.
[[nodiscard]] std::filesystem::path legacyUserDataDirectory();
// ANTCOLONYSIM_DATA takes precedence over the legacy SIMANT_DATA alias.
[[nodiscard]] std::filesystem::path dataEnvironmentDirectory();
[[nodiscard]] std::filesystem::path preparedUserDataDirectory();
[[nodiscard]] std::filesystem::path startupDataDirectory(const std::filesystem::path &explicitPath,
                                                         const std::filesystem::path &adjacent,
                                                         const std::filesystem::path &settings = {});
[[nodiscard]] bool rememberDataDirectory(const std::filesystem::path &directory,
                                         const std::filesystem::path &settings = {}) noexcept;
[[nodiscard]] std::filesystem::path legacySaveDirectory();
[[nodiscard]] std::filesystem::path preferUserFile(const std::filesystem::path &current,
                                                  const std::filesystem::path &legacy);
[[nodiscard]] std::filesystem::path initialSaveDirectory(const std::filesystem::path &current,
                                                         const std::filesystem::path &legacy);
} // namespace antcolonysim

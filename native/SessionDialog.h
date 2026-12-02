#pragma once

#include <Windows.h>

#include <filesystem>
#include <optional>

namespace antcolonysim {

// A directory starts the dialog there. A file path also supplies the initial filename.
// Cancellation returns nullopt. Windows dialog errors throw.
[[nodiscard]] std::optional<std::filesystem::path>
chooseSessionPath(HWND owner, bool save, const std::filesystem::path &initial = {},
                  const std::filesystem::path &recoveryFolder = {},
                  const std::filesystem::path &legacyProfileFolder = {});

// With an active session, revalidate the existing data directory without swapping its resources.
[[nodiscard]] std::optional<std::filesystem::path>
prepareGameData(HWND owner, const std::filesystem::path &destination,
                const std::filesystem::path &importer, const std::filesystem::path &settings,
                bool activeSession = false);

} // namespace antcolonysim

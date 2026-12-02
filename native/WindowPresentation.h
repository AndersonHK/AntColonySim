#pragma once

#include <Windows.h>

#include <filesystem>

namespace antcolonysim {

enum class FullscreenKey { Unhandled, Toggle, Consumed };

class WindowPresentation {
  public:
    explicit WindowPresentation(const std::filesystem::path &settingsDirectory = {}) noexcept;

    void show(HWND window, int command) noexcept;
    [[nodiscard]] bool toggleFullscreen(HWND window) noexcept;
    [[nodiscard]] bool fullscreen() const noexcept {
        return fullscreen_;
    }
    [[nodiscard]] bool windowedMaximized(HWND window) const noexcept;
    void resized(HWND window) noexcept;
    void dpiChanged(HWND window, const RECT &suggested) noexcept;
    void displayChanged(HWND window) noexcept;
    void save(HWND window) const noexcept;

    [[nodiscard]] static FullscreenKey fullscreenKey(UINT message, WPARAM key,
                                                     LPARAM flags) noexcept;
    [[nodiscard]] static wchar_t altMnemonic(WPARAM character, LPARAM flags) noexcept;

  private:
    [[nodiscard]] bool enter(HWND window, const WINDOWPLACEMENT &previous) noexcept;
    [[nodiscard]] bool leave(HWND window) noexcept;

    std::filesystem::path settingsFile_;
    std::filesystem::path legacySettingsFile_;
    WINDOWPLACEMENT previousWindow_{};
    DWORD windowedStyle_{};
    bool fullscreen_{};
    bool applying_{};
    bool initialized_{};
    bool privateSettings_{};
    bool persist_{};
    bool lastMaximized_{};
};

} // namespace antcolonysim

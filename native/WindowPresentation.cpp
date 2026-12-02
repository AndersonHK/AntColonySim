#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include "WindowPresentation.h"
#include "../platform/UserDirectories.h"

#include <array>
#include <atomic>
#include <charconv>
#include <cstdint>
#include <fstream>
#include <limits>
#include <optional>
#include <string>
#include <string_view>

namespace antcolonysim {
namespace {

constexpr DWORD stateStyle = WS_VISIBLE | WS_MAXIMIZE | WS_MINIMIZE;
constexpr unsigned long long altBit = 1ULL << 29;
constexpr unsigned long long repeatBit = 1ULL << 30;

struct Preferences {
    RECT normal;
    bool maximized;
    bool fullscreen;
    WindowedExtent logicalSize;
};

bool validRect(const RECT &bounds) noexcept {
    const auto width = std::int64_t{bounds.right} - bounds.left;
    const auto height = std::int64_t{bounds.bottom} - bounds.top;
    return width > 0 && height > 0 && width <= (std::numeric_limits<LONG>::max)() &&
           height <= (std::numeric_limits<LONG>::max)();
}

std::optional<Preferences> readPreferences(const std::filesystem::path &file) {
    std::ifstream input(file, std::ios::binary);
    std::array<char, 192> buffer{};
    input.read(buffer.data(), static_cast<std::streamsize>(buffer.size()));
    if (!input.eof())
        return std::nullopt;

    std::string_view text(buffer.data(), static_cast<std::size_t>(input.gcount()));
    constexpr std::string_view oldVersion = "window-v1 ", version = "window-v2 ";
    const bool legacy = text.starts_with(oldVersion);
    if (!legacy && !text.starts_with(version))
        return std::nullopt;
    text.remove_prefix(version.size());
    std::array<LONG, 9> values{};
    for (std::size_t i = 0; i < (legacy ? 6u : values.size()); ++i) {
        auto &value = values[i];
        const auto start = text.find_first_not_of(" \r\n\t");
        if (start == text.npos)
            return std::nullopt;
        text.remove_prefix(start);
        const auto result = std::from_chars(text.data(), text.data() + text.size(), value);
        if (result.ec != std::errc{} ||
            (result.ptr != text.data() + text.size() &&
             std::string_view(" \r\n\t").find(*result.ptr) == text.npos)) {
            return std::nullopt;
        }
        text.remove_prefix(static_cast<std::size_t>(result.ptr - text.data()));
    }
    if (text.find_first_not_of(" \r\n\t") != text.npos || (values[0] != 0 && values[0] != 1) ||
        (values[1] != 0 && values[1] != 1)) {
        return std::nullopt;
    }
    const RECT normal{values[2], values[3], values[4], values[5]};
    const WindowedExtent logical{values[6], values[7], values[8]};
    if (!validRect(normal) || (!legacy && !logical.valid()))
        return std::nullopt;
    return Preferences{normal, values[1] != 0, values[0] != 0, logical};
}

void writePreferences(const std::filesystem::path &file, const Preferences &data) {
    std::error_code error;
    std::filesystem::create_directories(file.parent_path(), error);
    if (error)
        return;
    const auto &rect = data.normal;
    const std::string contents = std::string(data.logicalSize.valid() ? "window-v2 " : "window-v1 ") +
                                 std::to_string(static_cast<int>(data.fullscreen)) +
                                 " " + std::to_string(static_cast<int>(data.maximized)) + " " +
                                 std::to_string(rect.left) + " " + std::to_string(rect.top) + " " +
                                 std::to_string(rect.right) + " " + std::to_string(rect.bottom) +
                                 (data.logicalSize.valid() ? " " + std::to_string(data.logicalSize.width) + " " +
                                      std::to_string(data.logicalSize.height) + " " +
                                      std::to_string(data.logicalSize.percent) : "") + "\n";

    static std::atomic<std::uint64_t> sequence{};
    for (int attempt = 0; attempt < 16; ++attempt) {
        auto temporary = file;
        temporary += L".tmp-" + std::to_wstring(GetCurrentProcessId()) + L"-" +
                     std::to_wstring(sequence.fetch_add(1, std::memory_order_relaxed));
        const auto output = CreateFileW(temporary.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW,
                                        FILE_ATTRIBUTE_NORMAL, nullptr);
        if (output == INVALID_HANDLE_VALUE) {
            const auto failure = GetLastError();
            if (failure == ERROR_FILE_EXISTS || failure == ERROR_ALREADY_EXISTS)
                continue;
            return;
        }

        DWORD count{};
        const auto size = static_cast<DWORD>(contents.size());
        const bool complete = WriteFile(output, contents.data(), size, &count, nullptr) &&
                              count == size && FlushFileBuffers(output);
        const bool closed = CloseHandle(output) != FALSE;
        if (complete && closed &&
            MoveFileExW(temporary.c_str(), file.c_str(),
                        MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
            return;
        DeleteFileW(temporary.c_str());
        return;
    }
}

DWORD styleOf(HWND window) noexcept {
    return static_cast<DWORD>(GetWindowLongPtrW(window, GWL_STYLE));
}

bool setStyle(HWND window, DWORD style) noexcept {
    SetLastError(ERROR_SUCCESS);
    return SetWindowLongPtrW(window, GWL_STYLE, static_cast<LONG_PTR>(style)) != 0 ||
           GetLastError() == ERROR_SUCCESS;
}

std::optional<WINDOWPLACEMENT> placement(HWND window) noexcept {
    WINDOWPLACEMENT saved{};
    saved.length = sizeof(saved);
    if (!GetWindowPlacement(window, &saved))
        return std::nullopt;
    return saved;
}

bool maximized(const WINDOWPLACEMENT &saved) noexcept {
    return saved.showCmd == SW_SHOWMAXIMIZED ||
           (saved.showCmd == SW_SHOWMINIMIZED && (saved.flags & WPF_RESTORETOMAXIMIZED) != 0);
}

bool restore(HWND window, WINDOWPLACEMENT previous, bool visible) noexcept {
    const bool zoom = maximized(previous);
    previous.showCmd = visible ? (zoom ? SW_SHOWMAXIMIZED : SW_SHOWNORMAL) : SW_HIDE;
    if (!SetWindowPlacement(window, &previous))
        return false;
    if (!visible) {
        // Restore the saved state on a hidden window without calling a show command.
        const auto current = styleOf(window) & ~WS_MAXIMIZE;
        return setStyle(window, current | (zoom ? WS_MAXIMIZE : 0));
    }
    return true;
}

bool frameChanged(HWND window) noexcept {
    return SetWindowPos(window, nullptr, 0, 0, 0, 0,
                        SWP_NOACTIVATE | SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER |
                            SWP_FRAMECHANGED) != FALSE;
}

bool coverMonitor(HWND window, HMONITOR monitor) noexcept {
    MONITORINFO info{};
    info.cbSize = sizeof(info);
    if (!monitor || !GetMonitorInfoW(monitor, &info) || !validRect(info.rcMonitor))
        return false;
    const auto &bounds = info.rcMonitor;
    return SetWindowPos(window, HWND_TOP, bounds.left, bounds.top, bounds.right - bounds.left,
                        bounds.bottom - bounds.top,
                        SWP_NOACTIVATE | SWP_NOOWNERZORDER | SWP_FRAMECHANGED) != FALSE;
}

bool minimizedCommand(int show) noexcept {
    return show == SW_MINIMIZE || show == SW_SHOWMINIMIZED || show == SW_SHOWMINNOACTIVE ||
           show == SW_FORCEMINIMIZE;
}

UINT windowDpi(HWND window) noexcept {
    const auto dpi = GetDpiForWindow(window);
    return dpi ? dpi : 96;
}

std::pair<int, int> frameMargins(HWND window, DWORD style) noexcept {
    RECT margins{};
    const auto exStyle = static_cast<DWORD>(GetWindowLongPtrW(window, GWL_EXSTYLE));
    if (!AdjustWindowRectExForDpi(&margins, style, GetMenu(window) != nullptr, exStyle, windowDpi(window)))
        return {};
    return {margins.right - margins.left, margins.bottom - margins.top};
}

} // namespace

WindowPresentation::WindowPresentation(const std::filesystem::path &settingsDirectory) noexcept
    : privateSettings_(!settingsDirectory.empty()) {
    try {
        const auto directory = privateSettings_ ? settingsDirectory : userDataDirectory();
        if (!directory.empty())
            settingsFile_ = std::filesystem::absolute(directory) / L"window-placement.txt";
        if (!privateSettings_) {
            const auto legacy = legacyUserDataDirectory();
            if (!legacy.empty() && legacy != directory)
                legacySettingsFile_ = legacy / L"window-placement.txt";
        }
    } catch (...) {
        settingsFile_.clear();
    }
}

void WindowPresentation::show(HWND window, int command, int scale) noexcept {
    if (initialized_)
        return;
    initialized_ = true;
    persist_ = command != SW_HIDE || privateSettings_;
    windowedStyle_ = styleOf(window) & ~stateStyle;
    scale_ = scale;
    dpi_ = windowDpi(window);
    rememberNormal(window, true);
    std::optional<Preferences> preferences;
    try {
        if (!settingsFile_.empty())
            preferences = readPreferences(preferUserFile(settingsFile_, legacySettingsFile_));
    } catch (...) {
        // The window can launch normally when settings cannot be loaded.
    }

    auto selected = placement(window);
    if (!preferences || !selected) {
        if (selected && normalSize_.valid()) {
            const auto outline = selected->rcNormalPosition;
            sizeNormal(window, *selected);
            if (!EqualRect(&outline, &selected->rcNormalPosition)) {
                applying_ = true;
                static_cast<void>(restore(window, *selected, false));
                applying_ = false;
                rememberNormal(window, false);
            }
        }
        ShowWindow(window, command);
        resized(window);
        return;
    }

    lastMaximized_ = preferences->maximized;
    selected->flags = 0;
    selected->rcNormalPosition = preferences->normal;
    selected->showCmd = preferences->maximized ? SW_SHOWMAXIMIZED : SW_SHOWNORMAL;
    if (preferences->logicalSize.valid()) {
        normalSize_ = preferences->logicalSize;
        sizeNormal(window, *selected);
    } else {
        const auto [extraWidth, extraHeight] = frameMargins(window, windowedStyle_);
        const auto &rect = preferences->normal;
        // Old files contain physical geometry with no saved scale. Use monitor DPI as the baseline.
        normalSize_ = {rect.right - rect.left - extraWidth, rect.bottom - rect.top - extraHeight,
                       displayDpiPercent(dpi_)};
        sizeNormal(window, *selected);
    }
    applying_ = true;
    const bool restored = restore(window, *selected, false);
    applying_ = false;
    if (!restored) {
        ShowWindow(window, command);
        return;
    }
    rememberNormal(window, false);
    if (const auto adjusted = placement(window))
        selected->rcNormalPosition = adjusted->rcNormalPosition;

    if (preferences->fullscreen) {
        static_cast<void>(enter(window, *selected));
    }
    if (command == SW_HIDE || minimizedCommand(command)) {
        ShowWindow(window, command);
        return;
    }

    ShowWindow(window, fullscreen_ ? SW_SHOWNORMAL : static_cast<int>(selected->showCmd));
    if (fullscreen_) {
        // The launcher can override the first ShowWindow command.
        if (IsZoomed(window) || IsIconic(window))
            ShowWindow(window, SW_RESTORE);
        displayChanged(window);
    } else if (IsWindowVisible(window)) {
        static_cast<void>(restore(window, *selected, true));
    }
    resized(window);
}

bool WindowPresentation::enter(HWND window, const WINDOWPLACEMENT &previous) noexcept {
    const auto monitor = MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST);
    if (!monitor)
        return false;
    previousWindow_ = previous;
    applying_ = true;
    fullscreen_ = true;

    const bool visible = IsWindowVisible(window) != FALSE;
    if (visible && IsZoomed(window))
        ShowWindow(window, SW_RESTORE);
    const DWORD style =
        (windowedStyle_ & ~WS_OVERLAPPEDWINDOW) | WS_POPUP | (visible ? WS_VISIBLE : 0);
    const bool applied = setStyle(window, style) && coverMonitor(window, monitor);
    if (!applied) {
        fullscreen_ = false;
        static_cast<void>(setStyle(window, windowedStyle_ | (visible ? WS_VISIBLE : 0)));
        static_cast<void>(frameChanged(window));
        static_cast<void>(restore(window, previous, visible));
    }
    applying_ = false;
    return applied;
}

bool WindowPresentation::leave(HWND window) noexcept {
    applying_ = true;
    const bool visible = IsWindowVisible(window) != FALSE;
    const auto decorated = windowedStyle_ | (visible ? WS_VISIBLE : 0);
    auto next = previousWindow_;
    sizeNormal(window, next);
    const bool restored = setStyle(window, decorated) && frameChanged(window) &&
                          restore(window, next, visible);
    if (restored) {
        fullscreen_ = false;
        lastMaximized_ = maximized(previousWindow_);
    } else {
        const auto popup =
            (windowedStyle_ & ~WS_OVERLAPPEDWINDOW) | WS_POPUP | (visible ? WS_VISIBLE : 0);
        static_cast<void>(setStyle(window, popup));
        static_cast<void>(
            coverMonitor(window, MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST)));
    }
    applying_ = false;
    if (restored) rememberNormal(window, false);
    return restored;
}

bool WindowPresentation::toggleFullscreen(HWND window) noexcept {
    if (!initialized_ || applying_ || IsIconic(window))
        return false;
    bool changed = false;
    if (fullscreen_) {
        changed = leave(window);
    } else if (const auto previous = placement(window)) {
        rememberNormal(window, true);
        changed = enter(window, *previous);
    }
    if (changed)
        save(window);
    return changed;
}

bool WindowPresentation::windowedMaximized(HWND window) const noexcept {
    if (fullscreen_)
        return maximized(previousWindow_);
    const auto current = placement(window);
    return IsZoomed(window) || (current && maximized(*current)) ||
           (IsIconic(window) && lastMaximized_);
}

void WindowPresentation::resized(HWND window) noexcept {
    if (initialized_ && !fullscreen_ && !applying_ && !IsIconic(window)) {
        lastMaximized_ = IsZoomed(window) != FALSE;
        rememberNormal(window, true);
    }
}

void WindowPresentation::rememberNormal(HWND window, bool userResize) noexcept {
    if (fullscreen_ || IsZoomed(window) || IsIconic(window)) return;
    RECT client{};
    if (!GetClientRect(window, &client)) return;
    const WindowedExtent observed{client.right - client.left, client.bottom - client.top, scale_};
    if (!observed.valid()) return;
    const auto pixels = std::pair{observed.width, observed.height};
    if (userResize && pixels != lastNormalPixels_) normalSize_ = observed;
    lastNormalPixels_ = pixels;
}

void WindowPresentation::sizeNormal(HWND window, WINDOWPLACEMENT &value, bool screenCoordinates) const noexcept {
    if (!normalSize_.valid()) return;
    auto &rect = value.rcNormalPosition;
    const auto [extraWidth, extraHeight] = frameMargins(window, windowedStyle_);
    auto [width, height] = normalSize_.pixelsAt(scale_);
    MONITORINFO info{};
    info.cbSize = sizeof(info);
    if (GetMonitorInfoW(MonitorFromRect(&rect, MONITOR_DEFAULTTONEAREST), &info)) {
        const auto &work = info.rcWork;
        const auto workWidth = work.right - work.left, workHeight = work.bottom - work.top;
        const auto fitted = fitWindowedExtent(width, height, workWidth - extraWidth, workHeight - extraHeight);
        width = fitted.first;
        height = fitted.second;
        const LONG outerWidth = width + extraWidth, outerHeight = height + extraHeight;
        const DWORD exStyle = static_cast<DWORD>(GetWindowLongPtrW(window, GWL_EXSTYLE));
        const bool workspace = !screenCoordinates && !(exStyle & WS_EX_TOOLWINDOW);
        const LONG workLeft = workspace ? info.rcMonitor.left : work.left;
        const LONG workTop = workspace ? info.rcMonitor.top : work.top;
        // WINDOWPLACEMENT uses workspace coordinates, unlike the WM_DPICHANGED suggestion.
        if (outerWidth <= workWidth && outerHeight <= workHeight &&
            (outerWidth != rect.right - rect.left || outerHeight != rect.bottom - rect.top)) {
            rect.left = std::clamp(rect.left, workLeft, workLeft + workWidth - outerWidth);
            rect.top = std::clamp(rect.top, workTop, workTop + workHeight - outerHeight);
        }
    }
    rect.right = rect.left + width + extraWidth;
    rect.bottom = rect.top + height + extraHeight;
}

void WindowPresentation::scaleChanged(HWND window, int scale) noexcept {
    const UINT dpi = windowDpi(window);
    if (!initialized_ || applying_ || (scale_ == scale && dpi_ == dpi)) return;
    scale_ = scale;
    dpi_ = dpi;
    if (!fullscreen_) {
        if (auto current = placement(window)) {
            sizeNormal(window, *current);
            applying_ = true;
            if (IsIconic(window))
                static_cast<void>(SetWindowPlacement(window, &*current));
            else
                static_cast<void>(restore(window, *current, IsWindowVisible(window) != FALSE));
            applying_ = false;
            rememberNormal(window, false);
        }
    }
    save(window);
}

void WindowPresentation::dpiChanged(HWND window, const RECT &suggested, int scale) noexcept {
    if (!initialized_ || applying_)
        return;
    if (fullscreen_) {
        scaleChanged(window, scale);
        displayChanged(window);
    } else if (!IsZoomed(window) && !IsIconic(window) && validRect(suggested)) {
        scale_ = scale;
        dpi_ = windowDpi(window);
        WINDOWPLACEMENT target{};
        target.rcNormalPosition = suggested;
        sizeNormal(window, target, true);
        const auto &rect = target.rcNormalPosition;
        applying_ = true;
        SetWindowPos(window, nullptr, rect.left, rect.top,
                     rect.right - rect.left, rect.bottom - rect.top,
                     SWP_NOZORDER | SWP_NOACTIVATE);
        applying_ = false;
        rememberNormal(window, false);
    } else {
        scaleChanged(window, scale);
    }
}

void WindowPresentation::displayChanged(HWND window) noexcept {
    if (!fullscreen_ || applying_ || IsIconic(window))
        return;
    applying_ = true;
    static_cast<void>(coverMonitor(window, MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST)));
    applying_ = false;
}

void WindowPresentation::save(HWND window) const noexcept {
    if (!persist_ || applying_ || settingsFile_.empty())
        return;
    try {
        const auto current = fullscreen_ ? std::optional{previousWindow_} : placement(window);
        if (current && validRect(current->rcNormalPosition)) {
            writePreferences(settingsFile_,
                             {current->rcNormalPosition, windowedMaximized(window), fullscreen_, normalSize_});
        }
    } catch (...) {
        // A failed preference write leaves the existing settings intact.
    }
}

FullscreenKey WindowPresentation::fullscreenKey(UINT message, WPARAM key, LPARAM flags) noexcept {
    const auto bits = static_cast<unsigned long long>(flags);
    if (key != VK_RETURN || (bits & altBit) == 0)
        return FullscreenKey::Unhandled;
    if (message == WM_SYSCHAR)
        return FullscreenKey::Consumed;
    if (message == WM_SYSKEYDOWN)
        return (bits & repeatBit) != 0 ? FullscreenKey::Consumed : FullscreenKey::Toggle;
    return FullscreenKey::Unhandled;
}

wchar_t WindowPresentation::altMnemonic(WPARAM character, LPARAM flags) noexcept {
    if ((static_cast<unsigned long long>(flags) & altBit) == 0)
        return L'\0';
    if (character >= 'A' && character <= 'Z')
        character += 'a' - 'A';
    return character >= 'a' && character <= 'z' ? static_cast<wchar_t>(character) : L'\0';
}

} // namespace antcolonysim

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include "../native/WindowPresentation.h"

#include <array>
#include <chrono>
#include <fstream>
#include <stdexcept>
#include <string>

namespace {

using antcolonysim::FullscreenKey;
using antcolonysim::WindowPresentation;

void require(bool condition, const char *message) {
    if (!condition)
        throw std::runtime_error(message);
}

class Settings {
  public:
    Settings() {
        const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
        directory = std::filesystem::temp_directory_path() /
                    ("window-presentation-" + std::to_string(GetCurrentProcessId()) + "-" +
                     std::to_string(stamp));
        require(std::filesystem::create_directory(directory),
                "Could not reserve presentation test settings");
    }
    ~Settings() {
        std::error_code error;
        std::filesystem::remove(directory / L"window-placement.txt", error);
        std::filesystem::remove(directory, error);
    }

    std::filesystem::path directory;
};

class HiddenWindow {
  public:
    explicit HiddenWindow(const RECT &initial)
        : hwnd(CreateWindowExW(0, L"STATIC", L"Window presentation check", WS_OVERLAPPEDWINDOW,
                               initial.left, initial.top, initial.right - initial.left,
                               initial.bottom - initial.top, nullptr, nullptr,
                               GetModuleHandleW(nullptr), nullptr)) {
        require(hwnd != nullptr, "Could not construct a hidden window");
        require(!IsWindowVisible(hwnd), "The presentation check window became visible");
    }
    ~HiddenWindow() {
        DestroyWindow(hwnd);
    }

    const HWND hwnd;
};

WINDOWPLACEMENT windowPlacement(HWND hwnd) {
    WINDOWPLACEMENT placement{};
    placement.length = sizeof(placement);
    require(GetWindowPlacement(hwnd, &placement) != FALSE,
            "Could not query native window placement");
    return placement;
}

RECT windowBounds(HWND hwnd) {
    RECT bounds{};
    require(GetWindowRect(hwnd, &bounds) != FALSE, "Could not query native window bounds");
    return bounds;
}

std::pair<int, int> clientSize(HWND window) {
    RECT client{};
    require(GetClientRect(window, &client) != FALSE, "Could not query native client size");
    return {client.right - client.left, client.bottom - client.top};
}

void checkScaleRestore() {
    const Settings settings;
    const RECT bounds{90, 100, 669, 465};
    std::pair<int, int> original, larger;
    {
        const HiddenWindow window(bounds);
        WindowPresentation presentation(settings.directory);
        presentation.show(window.hwnd, SW_HIDE, 200);
        original = clientSize(window.hwnd);
        MONITORINFO monitor{};
        monitor.cbSize = sizeof(monitor);
        require(GetMonitorInfoW(MonitorFromWindow(window.hwnd, MONITOR_DEFAULTTONEAREST), &monitor) != FALSE,
                "Could not query work area for the scaled window test");
        const auto actual = windowBounds(window.hwnd);
        larger = antcolonysim::fitWindowedExtent(original.first * 2, original.second * 2,
            monitor.rcWork.right - monitor.rcWork.left - (actual.right - actual.left - original.first),
            monitor.rcWork.bottom - monitor.rcWork.top - (actual.bottom - actual.top - original.second));
        require(presentation.toggleFullscreen(window.hwnd), "Could not enter fullscreen for the scale test");
        presentation.scaleChanged(window.hwnd, 400);
        require(presentation.toggleFullscreen(window.hwnd) && clientSize(window.hwnd) == larger,
                "A fullscreen scale change restored the old physical client size");
        presentation.scaleChanged(window.hwnd, 175);
        presentation.scaleChanged(window.hwnd, 200);
        require(clientSize(window.hwnd) == original,
                "Repeated manual scale changes moved the logical window size");
        require(presentation.toggleFullscreen(window.hwnd), "Could not enter fullscreen before saving scale");
        presentation.scaleChanged(window.hwnd, 400);
    }
    {
        const HiddenWindow window(bounds);
        WindowPresentation presentation(settings.directory);
        presentation.show(window.hwnd, SW_HIDE, 400);
        require(presentation.fullscreen() && presentation.toggleFullscreen(window.hwnd) &&
                    clientSize(window.hwnd) == larger,
                "Restart while fullscreen lost the saved logical window size");
        presentation.scaleChanged(window.hwnd, 200);
        require(clientSize(window.hwnd) == original, "Saved logical size rounded differently after restart");
    }
}

void requireFullscreen(WindowPresentation &presentation, HWND window, const RECT &monitor) {
    const auto bounds = windowBounds(window);
    const auto style = static_cast<DWORD>(GetWindowLongPtrW(window, GWL_STYLE));
    require(presentation.fullscreen() && (style & WS_POPUP) != 0 &&
                (style & WS_OVERLAPPEDWINDOW) == 0 && EqualRect(&bounds, &monitor),
            "Borderless presentation did not occupy the entire monitor");
    require(!IsWindowVisible(window), "A hidden borderless transition showed its window");
}

std::array<DWORD, 4> currentMode(const MONITORINFOEXW &monitor) {
    DEVMODEW mode{};
    mode.dmSize = sizeof(mode);
    require(EnumDisplaySettingsExW(monitor.szDevice, ENUM_CURRENT_SETTINGS, &mode, 0) != FALSE,
            "Could not read the current desktop display mode");
    return {mode.dmPelsWidth, mode.dmPelsHeight, mode.dmDisplayFrequency,
            mode.dmDisplayOrientation};
}

class LocalKeyboardState {
  public:
    LocalKeyboardState() {
        require(GetKeyboardState(previous_.data()) != FALSE,
                "Could not save thread keyboard state");
        auto keys = std::array<BYTE, 256>{};
        keys[VK_MENU] = 0x80;
        keys[VK_LMENU] = 0x80;
        require(SetKeyboardState(keys.data()) != FALSE, "Could not configure thread Alt state");
    }
    ~LocalKeyboardState() {
        SetKeyboardState(previous_.data());
    }

  private:
    std::array<BYTE, 256> previous_{};
};

void verifyNativeSystemCharacters(HWND hwnd) {
    constexpr auto alt = (1L << 29);
    constexpr auto previous = (1L << 30);
    require(WindowPresentation::fullscreenKey(WM_SYSKEYDOWN, VK_RETURN, alt) ==
                    FullscreenKey::Toggle &&
                WindowPresentation::fullscreenKey(WM_SYSKEYDOWN, VK_RETURN, alt | previous) ==
                    FullscreenKey::Consumed &&
                WindowPresentation::fullscreenKey(WM_SYSKEYDOWN, VK_RETURN, 0) ==
                    FullscreenKey::Unhandled &&
                WindowPresentation::fullscreenKey(WM_SYSKEYDOWN, VK_F4, alt) ==
                    FullscreenKey::Unhandled,
            "Unexpected classification of Win32 system-key flags");
    const LocalKeyboardState keyboard;
    const auto translate = [hwnd](UINT key) {
        MSG input{};
        input.hwnd = hwnd;
        input.message = WM_SYSKEYDOWN;
        input.wParam = key;
        input.lParam = alt | 1L | static_cast<LPARAM>(MapVirtualKeyW(key, MAPVK_VK_TO_VSC) << 16);
        TranslateMessage(&input);
        MSG output{};
        require(PeekMessageW(&output, hwnd, WM_SYSCHAR, WM_SYSCHAR, PM_REMOVE) != FALSE,
                "Win32 did not translate the system keystroke into a system character");
        return output;
    };
    const auto enter = translate(VK_RETURN);
    require(WindowPresentation::fullscreenKey(enter.message, enter.wParam, enter.lParam) ==
                FullscreenKey::Consumed,
            "The translated Alt+Enter character was not consumed");
    const auto letter = translate('F');
    const auto expected = letter.wParam == L'F' || letter.wParam == L'f'
                              ? L'f'
                              : WindowPresentation::altMnemonic(letter.wParam, alt);
    require(WindowPresentation::altMnemonic(letter.wParam, letter.lParam) == expected &&
                WindowPresentation::altMnemonic(L'W', alt) == L'w' &&
                WindowPresentation::altMnemonic(L'W', 0) == L'\0',
            "The translated Alt mnemonic used the wrong keyboard context");
}

} // namespace

void checkWindowPresentation() {
    checkScaleRestore();
    constexpr RECT firstBounds{91, 143, 923, 711};
    constexpr RECT secondBounds{35, 54, 711, 575};
    const Settings settings;
    const auto foreground = GetForegroundWindow();
    MONITORINFOEXW monitor{};
    monitor.cbSize = sizeof(monitor);
    RECT expectedNormal{};
    {
        const HiddenWindow first(firstBounds);
        WindowPresentation presentation(settings.directory);
        presentation.show(first.hwnd, SW_HIDE);
        const auto before = windowPlacement(first.hwnd);
        const auto originalBounds = windowBounds(first.hwnd);
        expectedNormal = before.rcNormalPosition;
        require(!presentation.fullscreen() && !presentation.windowedMaximized(first.hwnd),
                "First launch did not start windowed and normal");
        require(GetMonitorInfoW(MonitorFromWindow(first.hwnd, MONITOR_DEFAULTTONEAREST),
                                &monitor) != FALSE,
                "Could not read the test monitor");
        const auto nativeMode = currentMode(monitor);
        verifyNativeSystemCharacters(first.hwnd);
        require(presentation.toggleFullscreen(first.hwnd),
                "Could not enter borderless presentation");
        requireFullscreen(presentation, first.hwnd, monitor.rcMonitor);
        require(presentation.toggleFullscreen(first.hwnd),
                "Could not leave borderless presentation");
        const auto returned = windowPlacement(first.hwnd);
        const auto actual = windowBounds(first.hwnd);
        require(EqualRect(&before.rcNormalPosition, &returned.rcNormalPosition) &&
                    EqualRect(&actual, &originalBounds) && !IsWindowVisible(first.hwnd) &&
                    !IsZoomed(first.hwnd),
                "Leaving borderless did not exactly restore a normal window's geometry");

        SetWindowLongPtrW(first.hwnd, GWL_STYLE,
                          GetWindowLongPtrW(first.hwnd, GWL_STYLE) | WS_MAXIMIZE);
        require(IsZoomed(first.hwnd) && presentation.toggleFullscreen(first.hwnd),
                "Could not test the previously maximized presentation");
        requireFullscreen(presentation, first.hwnd, monitor.rcMonitor);
        require(presentation.windowedMaximized(first.hwnd),
                "The underlying maximize state was lost");
        require(currentMode(monitor) == nativeMode,
                "A borderless transition changed the desktop mode");
    }
    {
        const HiddenWindow next(secondBounds);
        WindowPresentation presentation(settings.directory);
        presentation.show(next.hwnd, SW_HIDE);
        requireFullscreen(presentation, next.hwnd, monitor.rcMonitor);
        require(presentation.windowedMaximized(next.hwnd) &&
                    presentation.toggleFullscreen(next.hwnd) && IsZoomed(next.hwnd),
                "Fullscreen relaunch lost the prior maximize state");
        const auto persisted = windowPlacement(next.hwnd);
        require(EqualRect(&persisted.rcNormalPosition, &expectedNormal),
                "Relaunch lost the underlying restored window geometry");
    }
    {
        const HiddenWindow next(secondBounds);
        WindowPresentation presentation(settings.directory);
        presentation.show(next.hwnd, SW_HIDE);
        const auto persisted = windowPlacement(next.hwnd);
        require(!presentation.fullscreen() && IsZoomed(next.hwnd) &&
                    EqualRect(&persisted.rcNormalPosition, &expectedNormal) &&
                    !IsWindowVisible(next.hwnd),
                "A previously maximized window did not relaunch maximized and hidden");
    }
    {
        std::ofstream settingsFile(settings.directory / L"window-placement.txt", std::ios::trunc);
        settingsFile << "window-v1 1 1 10 10 -10 -10\n";
        settingsFile.close();
        const HiddenWindow next(secondBounds);
        WindowPresentation presentation(settings.directory);
        presentation.show(next.hwnd, SW_HIDE);
        require(!presentation.fullscreen() && !IsZoomed(next.hwnd) && !IsWindowVisible(next.hwnd),
                "Malformed window settings did not fall back to ordinary hidden startup");
    }
    require(GetForegroundWindow() == foreground,
            "The hidden presentation check changed foreground focus");
}

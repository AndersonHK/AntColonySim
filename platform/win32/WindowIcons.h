#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include "ColonyIconId.h"

#include <memory>
#include <stdexcept>

namespace antcolonysim::win32 {

class WindowIcons {
  public:
    WindowIcons(HINSTANCE instance, UINT dpi)
        : large_(load(instance, dpi, SM_CXICON, SM_CYICON)),
          small_(load(instance, dpi, SM_CXSMICON, SM_CYSMICON)) {}

    [[nodiscard]] HICON large() const noexcept { return large_.get(); }
    [[nodiscard]] HICON small() const noexcept { return small_.get(); }

    void apply(HWND window) const noexcept {
        SendMessageW(window, WM_SETICON, ICON_BIG, reinterpret_cast<LPARAM>(large()));
        SendMessageW(window, WM_SETICON, ICON_SMALL, reinterpret_cast<LPARAM>(small()));
    }

  private:
    struct Destroy {
        using pointer = HICON;
        void operator()(HICON icon) const noexcept { DestroyIcon(icon); }
    };
    using Icon = std::unique_ptr<void, Destroy>;

    static Icon load(HINSTANCE instance, UINT dpi, int width, int height) {
        const UINT actualDpi = dpi ? dpi : GetDpiForSystem();
        const auto icon = static_cast<HICON>(LoadImageW(
            instance, MAKEINTRESOURCEW(ANTCOLONYSIM_COLONY_ICON), IMAGE_ICON,
            GetSystemMetricsForDpi(width, actualDpi), GetSystemMetricsForDpi(height, actualDpi),
            LR_DEFAULTCOLOR));
        if (!icon)
            throw std::runtime_error("Unable to load the colony icon from the executable.");
        return Icon(icon);
    }

    Icon large_, small_;
};

} // namespace antcolonysim::win32

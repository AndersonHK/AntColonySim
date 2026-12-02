#pragma once

#include "../platform/win32/WindowIcons.h"
#include <shellapi.h>
#include <shobjidl.h>
#include <wrl/client.h>

#include <filesystem>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>

namespace antcolonysim::windows_import {

inline constexpr wchar_t title[] = L"AntColonySim Importer";

inline std::wstring wide(std::string_view message) {
    const int size = static_cast<int>(message.size());
    if (!size) return {};
    UINT code = CP_UTF8;
    int count = MultiByteToWideChar(code, MB_ERR_INVALID_CHARS, message.data(), size, nullptr, 0);
    if (!count) {
        code = CP_ACP;
        count = MultiByteToWideChar(code, 0, message.data(), size, nullptr, 0);
    }
    std::wstring result(static_cast<std::size_t>(count), L'\0');
    if (count) MultiByteToWideChar(code, 0, message.data(), size, result.data(), count);
    return result;
}

inline bool validOutput(HANDLE output) noexcept {
    return output && output != INVALID_HANDLE_VALUE && GetFileType(output) != FILE_TYPE_UNKNOWN;
}

class Diagnostics {
  public:
    Diagnostics() : output_(GetStdHandle(STD_OUTPUT_HANDLE)), error_(GetStdHandle(STD_ERROR_HANDLE)) {
        if ((!validOutput(output_) || !validOutput(error_)) && AttachConsole(ATTACH_PARENT_PROCESS)) {
            if (!validOutput(output_)) output_ = GetStdHandle(STD_OUTPUT_HANDLE);
            if (!validOutput(error_)) error_ = GetStdHandle(STD_ERROR_HANDLE);
        }
    }

    void operator()(bool error, std::string_view text) const noexcept {
        const HANDLE output = error ? error_ : output_;
        if (!validOutput(output)) return;
        DWORD written{};
        WriteFile(output, text.data(), static_cast<DWORD>(text.size()), &written, nullptr);
    }

  private:
    HANDLE output_, error_;
};

inline std::filesystem::path executableDirectory() {
    std::wstring name(512, L'\0');
    while (name.size() <= 32768) {
        const auto count = GetModuleFileNameW(nullptr, name.data(), static_cast<DWORD>(name.size()));
        if (count && count < name.size()) {
            name.resize(count);
            return std::filesystem::path(name).parent_path();
        }
        if (!count) break;
        name.resize(name.size() * 2);
    }
    throw std::runtime_error("Could not locate the importer directory.");
}

inline std::optional<std::filesystem::path> chooseFolder(HWND owner, const wchar_t *caption) {
    Microsoft::WRL::ComPtr<IFileOpenDialog> dialog;
    Microsoft::WRL::ComPtr<IShellItem> item;
    FILEOPENDIALOGOPTIONS options{};
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER,
                                IID_PPV_ARGS(&dialog))) ||
        FAILED(dialog->GetOptions(&options)) ||
        FAILED(dialog->SetOptions(options | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST)) ||
        FAILED(dialog->SetTitle(caption)))
        throw std::runtime_error("Could not open the Windows folder picker.");
    const auto result = dialog->Show(owner);
    if (result == HRESULT_FROM_WIN32(ERROR_CANCELLED)) return {};
    PWSTR path{};
    if (FAILED(result) || FAILED(dialog->GetResult(&item)) ||
        FAILED(item->GetDisplayName(SIGDN_FILESYSPATH, &path)))
        throw std::runtime_error("Could not use the selected folder.");
    std::unique_ptr<wchar_t, decltype(&CoTaskMemFree)> owned(path, CoTaskMemFree);
    return std::filesystem::path(owned.get());
}

class ImportWindow {
  public:
    using Prepare = void (*)(const std::filesystem::path &, const std::filesystem::path &);

    explicit ImportWindow(Prepare prepare) : prepare_(prepare), destination_(executableDirectory() / L"data") {}

    int run(HINSTANCE instance, int show) {
        const auto apartment = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
        if (FAILED(apartment)) throw std::runtime_error("Could not start the Windows folder picker.");
        const struct Apartment { ~Apartment() { CoUninitialize(); } } initialized;
        const win32::WindowIcons icons(instance, 0);
        WNDCLASSEXW type{};
        type.cbSize = sizeof(type);
        type.lpfnWndProc = windowProcedure;
        type.hInstance = instance;
        type.hIcon = icons.large();
        type.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        type.hbrBackground = GetSysColorBrush(COLOR_WINDOW);
        type.lpszClassName = L"AntColonySim.Native.Importer";
        if (!RegisterClassExW(&type)) throw std::runtime_error("Could not register the importer window.");
        constexpr DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU;
        RECT bounds{0, 0, 560, 211};
        AdjustWindowRectEx(&bounds, style, FALSE, WS_EX_CONTROLPARENT);
        window_ = CreateWindowExW(WS_EX_CONTROLPARENT, type.lpszClassName, title, style,
                                  CW_USEDEFAULT, CW_USEDEFAULT, bounds.right - bounds.left,
                                  bounds.bottom - bounds.top, nullptr, nullptr, instance, this);
        if (!window_) throw std::runtime_error("Could not create the importer window.");
        icons.apply(window_);
        add(L"STATIC", L"Original English DOS VGA installation", 0, 16, 14, 520, 20);
        sourceField_ = add(L"EDIT", L"", WS_BORDER | ES_READONLY | ES_AUTOHSCROLL | WS_TABSTOP,
                           16, 38, 428, 25);
        const auto browse = add(L"BUTTON", L"Browse…", WS_TABSTOP, 454, 38, 90, 25, chooseSource);
        add(L"STATIC", L"Prepared data folder", 0, 16, 75, 520, 20);
        destinationField_ = add(L"EDIT", destination_.c_str(), WS_BORDER | ES_READONLY | ES_AUTOHSCROLL | WS_TABSTOP,
                                16, 99, 428, 25);
        add(L"BUTTON", L"Change…", WS_TABSTOP, 454, 99, 90, 25, chooseDestination);
        status_ = add(L"STATIC", L"Choose the folder containing SIMANT.EXE.", 0, 16, 140, 528, 20);
        prepareButton_ = add(L"BUTTON", L"Prepare", WS_TABSTOP | BS_DEFPUSHBUTTON,
                             350, 174, 90, 26, IDOK);
        EnableWindow(prepareButton_, FALSE);
        add(L"BUTTON", L"Cancel", WS_TABSTOP, 454, 174, 90, 26, IDCANCEL);
        ShowWindow(window_, show);
        SetFocus(browse);
        MSG message{};
        BOOL pending;
        while ((pending = GetMessageW(&message, nullptr, 0, 0)) > 0) {
            if (!IsDialogMessageW(window_, &message)) {
                TranslateMessage(&message);
                DispatchMessageW(&message);
            }
        }
        return pending < 0 ? 1 : 0;
    }

  private:
    static constexpr int chooseSource = 100, chooseDestination = 101;
    Prepare prepare_;
    std::filesystem::path source_, destination_;
    HWND window_{}, sourceField_{}, destinationField_{}, prepareButton_{}, status_{};

    HWND add(const wchar_t *type, const wchar_t *text, DWORD style, int x, int y, int w, int h,
             int id = 0) const {
        const auto child = CreateWindowExW(0, type, text, WS_CHILD | WS_VISIBLE | style,
                                           x, y, w, h, window_, reinterpret_cast<HMENU>(IntToPtr(id)),
                                           nullptr, nullptr);
        if (!child) throw std::runtime_error("Could not create the importer controls.");
        SendMessageW(child, WM_SETFONT, reinterpret_cast<WPARAM>(GetStockObject(DEFAULT_GUI_FONT)), TRUE);
        return child;
    }

    void command(int id) {
        switch (id) {
        case chooseSource:
            if (const auto path = chooseFolder(window_, L"Choose the original DOS installation")) {
                source_ = *path;
                SetWindowTextW(sourceField_, source_.c_str());
                EnableWindow(prepareButton_, TRUE);
                SetWindowTextW(status_, L"Check the folders, then choose Prepare.");
            }
            break;
        case chooseDestination:
            if (const auto path = chooseFolder(window_, L"Choose where to place the prepared data folder")) {
                destination_ = *path / L"data";
                SetWindowTextW(destinationField_, destination_.c_str());
            }
            break;
        case IDOK:
            if (source_.empty()) return;
            SetWindowTextW(status_, L"Preparing and verifying game data…");
            UpdateWindow(status_);
            prepare_(source_, destination_);
            MessageBoxW(window_, (L"Game data is ready at:\n" + destination_.wstring() +
                                   L"\n\nOpen AntColonySim using this data folder.").c_str(),
                        title, MB_OK | MB_ICONINFORMATION);
            DestroyWindow(window_);
            break;
        case IDCANCEL:
            DestroyWindow(window_);
            break;
        }
    }

    static LRESULT CALLBACK windowProcedure(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
        if (message == WM_NCCREATE) {
            const auto *create = reinterpret_cast<CREATESTRUCTW *>(lParam);
            SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(create->lpCreateParams));
        } else if (message == WM_COMMAND) {
            auto *self = reinterpret_cast<ImportWindow *>(GetWindowLongPtrW(window, GWLP_USERDATA));
            try {
                self->command(LOWORD(wParam));
            } catch (const std::exception &error) {
                SetWindowTextW(self->status_, L"Check the folder selections and try again.");
                MessageBoxW(window, wide(error.what()).c_str(), title, MB_OK | MB_ICONERROR);
            }
            return 0;
        } else if (message == WM_DESTROY) {
            PostQuitMessage(0);
            return 0;
        }
        return DefWindowProcW(window, message, wParam, lParam);
    }
};

} // namespace antcolonysim::windows_import

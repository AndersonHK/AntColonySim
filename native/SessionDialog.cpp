#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include "SessionDialog.h"
#include "../foundation/Resources.h"
#include "../platform/UserDirectories.h"

#include <commctrl.h>
#include <ShObjIdl.h>
#include <ShlObj.h>
#include <wrl/client.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <future>
#include <memory>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>

namespace antcolonysim {
namespace {

using Microsoft::WRL::ComPtr;

void check(HRESULT status, const char *operation) {
    if (FAILED(status)) {
        throw std::system_error(static_cast<int>(status), std::system_category(), operation);
    }
}

class DialogApartment {
  public:
    DialogApartment() {
        check(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE),
              "Initialize Windows file dialog");
    }
    ~DialogApartment() {
        CoUninitialize();
    }
    DialogApartment(const DialogApartment &) = delete;
    DialogApartment &operator=(const DialogApartment &) = delete;
};

void setInitialPath(IFileDialog &dialog, const std::filesystem::path &initial) {
    if (initial.empty())
        return;
    std::error_code error;
    const auto absolute = std::filesystem::absolute(initial, error);
    if (error)
        return;

    const bool directory = std::filesystem::is_directory(absolute, error);
    const auto folder = directory ? absolute : absolute.parent_path();
    ComPtr<IShellItem> item;
    if (!folder.empty() &&
        SUCCEEDED(SHCreateItemFromParsingName(folder.c_str(), nullptr, IID_PPV_ARGS(&item)))) {
        check(dialog.SetFolder(item.Get()), "Set the initial session folder");
    }
    if (!directory && absolute.has_filename()) {
        check(dialog.SetFileName(absolute.filename().c_str()), "Set the initial session name");
    }
}

std::optional<std::filesystem::path> selectedPath(IFileDialog &dialog, HWND owner) {
    const auto selection = dialog.Show(owner);
    if (selection == HRESULT_FROM_WIN32(ERROR_CANCELLED)) return std::nullopt;
    check(selection, "Show Windows file dialog");
    ComPtr<IShellItem> selected;
    check(dialog.GetResult(&selected), "Read Windows file dialog selection");
    PWSTR raw = nullptr;
    const auto result = selected->GetDisplayName(SIGDN_FILESYSPATH, &raw);
    const std::unique_ptr<wchar_t, decltype(&CoTaskMemFree)> path(raw, CoTaskMemFree);
    check(result, "Read selected path");
    if (!path || !*path.get()) throw std::runtime_error("The dialog returned an empty path.");
    return std::filesystem::path(path.get());
}

std::optional<std::filesystem::path> chooseFolder(HWND owner, const wchar_t *title,
                                                  const wchar_t *button) {
    const DialogApartment apartment;
    ComPtr<IFileDialog> dialog;
    check(CoCreateInstance(__uuidof(FileOpenDialog), nullptr, CLSCTX_INPROC_SERVER,
                           IID_PPV_ARGS(&dialog)), "Create the folder picker");
    FILEOPENDIALOGOPTIONS options{};
    check(dialog->GetOptions(&options), "Read folder picker options");
    check(dialog->SetOptions(options | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM |
                             FOS_NOCHANGEDIR | FOS_PATHMUSTEXIST), "Set folder picker options");
    check(dialog->SetTitle(title), "Set the folder picker title");
    check(dialog->SetOkButtonLabel(button), "Set the folder picker action");
    return selectedPath(*dialog.Get(), owner);
}

std::wstring wideMessage(const std::string &text) {
    const auto length = static_cast<int>(text.size());
    const bool utf8 = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(), length,
                                         nullptr, 0) > 0;
    const auto encoding = utf8 ? CP_UTF8 : CP_ACP;
    const auto count = MultiByteToWideChar(encoding, 0, text.data(), length, nullptr, 0);
    std::wstring result(static_cast<std::size_t>(count), L'\0');
    if (count != 0)
        MultiByteToWideChar(encoding, 0, text.data(), length, result.data(), count);
    return result;
}

std::wstring quoteArgument(std::wstring_view value) {
    std::wstring result{L'"'};
    std::size_t slashes = 0;
    for (const auto character : value) {
        if (character == L'\\') {
            ++slashes;
            continue;
        }
        result.append(character == L'"' ? 2 * slashes + 1 : slashes, L'\\');
        result.push_back(character);
        slashes = 0;
    }
    result.append(2 * slashes, L'\\');
    result.push_back(L'"');
    return result;
}

std::optional<std::string> runImporter(const std::filesystem::path &importer,
                                       const std::filesystem::path &source,
                                       const std::filesystem::path &destination) {
    using Handle = std::unique_ptr<void, decltype(&CloseHandle)>;
    SECURITY_ATTRIBUTES inheritable{sizeof(SECURITY_ATTRIBUTES), nullptr, TRUE};
    HANDLE rawRead{}, rawWrite{};
    if (!CreatePipe(&rawRead, &rawWrite, &inheritable, 0))
        check(HRESULT_FROM_WIN32(GetLastError()), "Open the importer output pipe");
    const Handle reader(rawRead, CloseHandle);
    Handle writer(rawWrite, CloseHandle);
    if (!SetHandleInformation(reader.get(), HANDLE_FLAG_INHERIT, 0))
        check(HRESULT_FROM_WIN32(GetLastError()), "Configure importer output");
    const auto rawInput = CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                                     &inheritable, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (rawInput == INVALID_HANDLE_VALUE)
        check(HRESULT_FROM_WIN32(GetLastError()), "Open the importer input");
    const Handle input(rawInput, CloseHandle);
    STARTUPINFOW launch{};
    launch.cb = sizeof(launch);
    launch.dwFlags = STARTF_USESTDHANDLES;
    launch.hStdInput = input.get();
    launch.hStdOutput = writer.get();
    launch.hStdError = writer.get();
    PROCESS_INFORMATION child{};
    auto command = quoteArgument(importer.native()) + L' ' + quoteArgument(source.native()) +
                   L' ' + quoteArgument(destination.native());
    if (!CreateProcessW(importer.c_str(), command.data(), nullptr, nullptr, TRUE,
                        CREATE_NO_WINDOW, nullptr, nullptr, &launch, &child))
        check(HRESULT_FROM_WIN32(GetLastError()), "Start antcolonysim-import.exe");
    const Handle process(child.hProcess, CloseHandle), thread(child.hThread, CloseHandle);
    writer.reset();

    std::string output;
    std::array<char, 1024> chunk{};
    for (;;) {
        DWORD count{};
        if (!ReadFile(reader.get(), chunk.data(), static_cast<DWORD>(chunk.size()), &count, nullptr)) {
            const auto error = GetLastError();
            if (error == ERROR_BROKEN_PIPE) break;
            check(HRESULT_FROM_WIN32(error), "Read importer output");
        }
        if (count == 0) break;
        constexpr std::size_t limit = 8192;
        output.append(chunk.data(), std::min<std::size_t>(count, limit - output.size()));
    }
    if (WaitForSingleObject(process.get(), INFINITE) != WAIT_OBJECT_0)
        check(HRESULT_FROM_WIN32(GetLastError()), "Wait for the importer");
    DWORD status{};
    if (!GetExitCodeProcess(process.get(), &status))
        check(HRESULT_FROM_WIN32(GetLastError()), "Read the importer result");
    if (status == 0) return std::nullopt;
    return output.empty() ? "Import failed. Check the original installation and destination." : output;
}

HRESULT CALLBACK updateImportProgress(HWND window, UINT notice, WPARAM, LPARAM, LONG_PTR state) {
    auto &result = *reinterpret_cast<std::future<std::optional<std::string>> *>(state);
    if (notice == TDN_CREATED) {
        SendMessageW(window, TDM_ENABLE_BUTTON, IDOK, FALSE);
        SendMessageW(window, TDM_SET_PROGRESS_BAR_MARQUEE, TRUE, 30);
    } else if (notice == TDN_TIMER &&
               result.wait_for(std::chrono::milliseconds{}) == std::future_status::ready) {
        SendMessageW(window, TDM_ENABLE_BUTTON, IDOK, TRUE);
        SendMessageW(window, TDM_CLICK_BUTTON, IDOK, 0);
    }
    return S_OK;
}

std::optional<std::string> importWithProgress(HWND owner, const std::filesystem::path &importer,
                                              const std::filesystem::path &source,
                                              const std::filesystem::path &destination) {
    auto result = std::async(std::launch::async, runImporter, importer, source, destination);
    TASKDIALOGCONFIG dialog{};
    dialog.cbSize = sizeof(dialog);
    dialog.hwndParent = owner;
    dialog.dwFlags = TDF_CALLBACK_TIMER | TDF_SHOW_MARQUEE_PROGRESS_BAR;
    dialog.dwCommonButtons = TDCBF_OK_BUTTON;
    dialog.pszWindowTitle = L"AntColonySim Setup";
    dialog.pszMainInstruction = L"Preparing game data";
    dialog.pszContent = L"Checking the original installation and writing private data.";
    dialog.pfCallback = updateImportProgress;
    dialog.lpCallbackData = reinterpret_cast<LONG_PTR>(&result);
    static_cast<void>(TaskDialogIndirect(&dialog, nullptr, nullptr, nullptr));
    return result.get();
}

enum SetupButton { ImportOriginal = 100, ChoosePrepared, ChooseDestination, ExitSetup };

int setupChoice(HWND owner, const std::wstring &details, bool activeSession) {
    constexpr TASKDIALOG_BUTTON startupButtons[]{{ImportOriginal, L"Choose original DOS folder and import"},
        {ChoosePrepared, L"Use an existing prepared folder"},
        {ChooseDestination, L"Choose another destination"}, {ExitSetup, L"Exit"}};
    constexpr TASKDIALOG_BUTTON sessionButtons[]{{ImportOriginal, L"Choose original DOS folder and import"},
        {ExitSetup, L"Cancel"}};
    TASKDIALOGCONFIG dialog{};
    dialog.cbSize = sizeof(dialog);
    dialog.hwndParent = owner;
    dialog.dwFlags = TDF_ALLOW_DIALOG_CANCELLATION | TDF_USE_COMMAND_LINKS;
    dialog.pszWindowTitle = L"AntColonySim Setup";
    dialog.pszMainInstruction = L"Prepare original DOS game data";
    dialog.pszContent = details.c_str();
    dialog.pButtons = activeSession ? sessionButtons : startupButtons;
    dialog.cButtons = activeSession ? 2 : 4;
    dialog.nDefaultButton = ImportOriginal;
    int button = ExitSetup;
    check(TaskDialogIndirect(&dialog, &button, nullptr, nullptr), "Open AntColonySim Setup");
    return button;
}

} // namespace

std::optional<std::filesystem::path>
chooseSessionPath(HWND owner, bool save, const std::filesystem::path &initial,
                  const std::filesystem::path &recoveryFolder,
                  const std::filesystem::path &legacySaveFolder) {
    const DialogApartment apartment;
    ComPtr<IFileDialog> dialog;
    const auto &id = save ? __uuidof(FileSaveDialog) : __uuidof(FileOpenDialog);
    check(CoCreateInstance(id, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dialog)),
          "Create Windows file dialog");

    FILEOPENDIALOGOPTIONS options{};
    check(dialog->GetOptions(&options), "Read Windows file dialog options");
    options |= FOS_NOCHANGEDIR | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST;
    options |= save ? FOS_OVERWRITEPROMPT | FOS_STRICTFILETYPES : FOS_FILEMUSTEXIST;
    check(dialog->SetOptions(options), "Set Windows file dialog options");

    constexpr COMDLG_FILTERSPEC filters[]{
        {L"AntColonySim saves (*.antx)", L"*.antx"},
    };
    constexpr COMDLG_FILTERSPEC loadFilters[]{
        {L"Ant colony games", L"*.antx;*.colony;*.ant;*.sim"},
        {L"AntColonySim saves (*.antx; *.colony)", L"*.antx;*.colony"},
        {L"DOS game saves (*.ant; *.sim)", L"*.ant;*.sim"},
        {L"All files (*.*)", L"*.*"},
    };
    check(dialog->SetFileTypes(save ? 1 : 4, save ? filters : loadFilters), "Set session file types");
    check(dialog->SetFileTypeIndex(1), "Select the initial session file type");
    if (save) check(dialog->SetDefaultExtension(L"antx"), "Set the default session extension");
    check(dialog->SetTitle(save ? L"Save session" : L"Load session"),
          "Set the session dialog title");
    if (!save) {
        for (const auto *path : {&legacySaveFolder, &recoveryFolder}) {
            ComPtr<IShellItem> folder;
            if (!path->empty() && SUCCEEDED(SHCreateItemFromParsingName(
                    path->c_str(), nullptr, IID_PPV_ARGS(&folder)))) {
                dialog->AddPlace(folder.Get(), FDAP_TOP);
            }
        }
    }
    setInitialPath(*dialog.Get(), initial);

    return selectedPath(*dialog.Get(), owner);
}

std::optional<std::filesystem::path>
prepareGameData(HWND owner, const std::filesystem::path &destination,
                const std::filesystem::path &importer, const std::filesystem::path &settings,
                bool activeSession) {
    auto selected = std::filesystem::absolute(destination);
    auto problem = Resources::preparedDataProblem(selected);
    if (!activeSession && !problem) return selected;
    const auto complete = [&] {
        if (!activeSession && !rememberDataDirectory(selected, settings)) {
            MessageBoxW(owner, L"Game data is ready for this launch. Use --data with this folder next time to select it again.",
                        L"AntColonySim Setup", MB_OK | MB_ICONWARNING);
        } else if (activeSession) {
            MessageBoxW(owner, L"Game data is ready.", L"AntColonySim Setup", MB_OK | MB_ICONINFORMATION);
        }
        return selected;
    };
    for (;;) {
        const auto details = wideMessage(problem.value_or("Verify the prepared data for the current session.")) +
                             L"\n\nData folder:\n" + selected.native();
        const auto choice = setupChoice(owner, details, activeSession);
        try {
            if (choice == ImportOriginal) {
                const auto original = chooseFolder(owner, L"Choose the folder containing the original DOS SIMANT.EXE",
                                                   L"Import");
                if (!original) continue;
                problem = importWithProgress(owner, importer, *original, selected);
                if (!problem) problem = Resources::preparedDataProblem(selected);
                if (!problem) return complete();
            } else if (choice == ChoosePrepared) {
                const auto existing = chooseFolder(owner, L"Choose an existing prepared game data folder", L"Use folder");
                if (!existing) continue;
                selected = *existing;
                problem = Resources::preparedDataProblem(selected);
                if (!problem) return complete();
            } else if (choice == ChooseDestination) {
                const auto parent = chooseFolder(owner, L"Choose a folder for an AntColonySim data subfolder", L"Choose destination");
                if (!parent) continue;
                selected = *parent / L"AntColonySim data";
                problem = Resources::preparedDataProblem(selected);
                if (!problem) return complete();
            } else {
                return std::nullopt;
            }
        } catch (const std::exception &error) {
            problem = error.what();
        }
    }
}

} // namespace antcolonysim

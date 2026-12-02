#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <windowsx.h>
#include <shellapi.h>
#include "Display.h"
#include "DisplayScaleSettings.h"
#include "BuildIdentity.h"
#include "foundation/PatchSeeds.h"
#include "GameDesktop.h"
#include "SessionDialog.h"
#include "AudioSettings.h"
#include "../foundation/Autosave.h"

#include <future>
#include "../foundation/SoundEffects.h"
#include "../foundation/Soundtrack.h"
#include "Opening.h"
#include "QuickGame.h"
#include "VulkanPresenter.h"
#include "../platform/win32/VulkanSurface.h"
#include "../platform/win32/WindowIcons.h"
#include "GameAudio.h"
#include "WindowPresentation.h"
#include "../foundation/Resources.h"
#include "../platform/UserDirectories.h"
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace {
using namespace antcolonysim;
using Clock = std::chrono::steady_clock;
constexpr DWORD style = WS_OVERLAPPEDWINDOW;
constexpr wchar_t className[] = L"AntColonySim.Native.GameWindow";
void showProblem(HWND owner, const char *message, bool interactive) {
    if (interactive)
        MessageBoxA(owner, message, "AntColonySim", MB_OK);
    else {
        OutputDebugStringA(message);
        std::fputs(message, stderr);
        std::fputc('\n', stderr);
    }
}
static_assert(Opening::width == QuickGame::width && Opening::height == QuickGame::height);

struct LaunchOptions {
    std::filesystem::path data, settingsDirectory;
    std::filesystem::path runtimeReport;
    std::optional<std::uint16_t> seed;
    bool silent{};
};
LaunchOptions launchOptions() {
    int argc = 0;
    std::unique_ptr<wchar_t *, decltype(&LocalFree)> argv(
        CommandLineToArgvW(GetCommandLineW(), &argc), LocalFree);
    if (!argv)
        throw std::runtime_error("Unable to read the command line.");
    LaunchOptions options;
    for (int i = 1; i < argc; ++i) {
        const std::wstring_view key(argv.get()[i]);
        if (i + 1 < argc && key == L"--data")
            options.data = argv.get()[++i];
        else if (key == L"--silent")
            options.silent = true;
        else if (i + 1 < argc && key == L"--settings-dir")
            options.settingsDirectory = argv.get()[++i];
        else if (i + 1 < argc && key == L"--runtime-report")
            options.runtimeReport = argv.get()[++i];
        else if (i + 1 < argc && key == L"--seed") {
            const std::wstring_view digits(argv.get()[++i]);
            if (digits.empty() || digits.size() > 5 ||
                digits.find_first_not_of(L"0123456789") != digits.npos)
                throw std::runtime_error("--seed expects a decimal value from 1 to 65535.");
            const int value = std::stoi(std::wstring(digits));
            if (value < 1 || value > 65535)
                throw std::runtime_error("--seed is outside 1..65535.");
            options.seed = static_cast<std::uint16_t>(value);
        } else
            throw std::runtime_error("Usage: AntColonySim.exe [--data <directory>] [--seed <1..65535>] "
                                     "[--settings-dir <directory>] [--runtime-report <file>] [--silent]");
    }
    options.data = startupDataDirectory(options.data, executablePath().parent_path() / L"data",
                                        options.settingsDirectory);
    return options;
}

class GameWindow {
  public:
    GameWindow(const LaunchOptions &options, AudioOutput output)
        : interactiveAudio_(output == AudioOutput::DefaultDevice), resources_(options.data),
          opening_(resources_), audio_(resources_, output), settings_(options.settingsDirectory),
          presentation_(options.settingsDirectory), displaySettings_(options.settingsDirectory),
          persistDisplay_(interactiveAudio_ || !options.settingsDirectory.empty()),
          volume_(settings_.loadVolumePercent()),
          desktop_(resources_, volume_), reportPath_(options.runtimeReport),
          pixels_(Opening::width * Opening::height), seed_(options.seed) {
        desktop_.setDisplayScalePercent(displaySettings_.load());
        if (const auto dir = settings_.directory(); !dir.empty())
            autosaves_.emplace(dir / L"Saves");
        if (options.settingsDirectory.empty()) {
            if (const auto dir = legacySaveDirectory(); !dir.empty())
                legacyAutosaves_.emplace(dir);
        }
        bitmap_.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        bitmap_.bmiHeader.biWidth = Opening::width;
        bitmap_.bmiHeader.biHeight = -Opening::height;
        bitmap_.bmiHeader.biPlanes = 1;
        bitmap_.bmiHeader.biBitCount = 32;
        bitmap_.bmiHeader.biCompression = BI_RGB;
        buildId_ = executableSha256();
#ifdef _DEBUG
        desktop_.setBuildLabel("Debug x64   " + buildId_.substr(0, 12));
#else
        desktop_.setBuildLabel("Release x64   " + buildId_.substr(0, 12));
#endif
        audio_.player().setVolumePercent(volume_);
        opening_.render(pixels_);
    }
    void startGraphics(HWND hwnd) {
        try {
            vulkan_.emplace(makeWin32VulkanSurface(hwnd), !reportPath_.empty());
            verifiedDepthFrames_ = vulkan_->verifiedDepthFrames();
            device_ = vulkan_->deviceName();
            fallbackReason_.clear();
        } catch (const std::exception &error) {
            fallbackReason_ = error.what();
        }
        previous_ = Clock::now();
    }
    void show(HWND hwnd, int command) noexcept {
        presentation_.show(hwnd, command, displayPercent(GetDpiForWindow(hwnd)));
    }
    void writeRuntimeReport(const std::filesystem::path &path) const {
        if (path.empty())
            return;
        std::ofstream report(path);
        report << "yard_mode=" << desktop_.visibleYardMode() << '\n';
        report << "autosaves_written=" << autosavesWritten_ << '\n';
        report << "build_sha256=" << buildId_ << '\n';
        report << "renderer=" << (fallbackReason_.empty() ? "Vulkan" : "GDI") << '\n'
               << "depth_readback=" << verifiedDepthFrames_ << '\n'
               << "indexed_shader=" << indexedPresented_ << '\n'
               << "device=" << device_ << '\n'
               << "presented=" << presented_ << '\n'
               << "maximized_presented=" << maximizedPresented_ << '\n'
               << "fullscreen_presented=" << fullscreenPresented_ << '\n'
               << "fullscreen_toggles=" << fullscreenToggles_ << '\n'
               << "fullscreen=" << presentation_.fullscreen() << '\n'
               << "windowed_maximized=" << lastWindowedMaximized_ << '\n'
               << "player_exits=" << playerExits_ << '\n'
               << "player_returns=" << playerReturns_ << '\n'
               << "fallback=" << fallbackReason_ << '\n'
               << "dig_events=" << audio_.digEvents() << '\n'
               << "dig_voices_started=" << audio_.digStarts() << '\n';
        const auto &black =
            session_ ? session_->simulation().census(Nest::Colony::Black) : lastBlack_;
        const auto &red = session_ ? session_->simulation().census(Nest::Colony::Red) : lastRed_;
        report << "sessions=" << sessions_ << "\nvolume_percent=" << volume_
               << "\nfood_events=" << foodEvents_ << "\nblack_delivered=" << black.delivered
               << "\nred_delivered=" << red.delivered << "\nblack_eggs_laid=" << black.laid
               << "\nred_eggs_laid=" << red.laid << "\n";
        report << "in_game=" << static_cast<bool>(session_) << "\n";
        report << "opening_scene=" << static_cast<int>(opening_.scene()) << "\n";
        report << "frame_width=" << lastLayout_.width << "\nframe_height=" << lastLayout_.height
               << "\nframe_left=" << lastLayout_.target.left << "\nframe_top=" << lastLayout_.target.top
               << "\nframe_pixel_width=" << lastLayout_.target.width
               << "\nframe_pixel_height=" << lastLayout_.target.height
               << "\nsoftware_frames=" << softwareFrames_ << '\n';
        report << "audio_device_opens=" << audio_.player().deviceOpenAttempts() << "\n";
        for (const auto [channel, key] :
             {std::pair{AudioChannel::Music, "music"}, std::pair{AudioChannel::Ambient, "ambient"},
              std::pair{AudioChannel::Effects, "effects"}}) {
            const auto e = audio_.player().evidence(channel);
            report << key << "_clips=" << e.acceptedClips << "\n"
                   << key << "_samples=" << e.sampleCount << "\n"
                   << key << "_checksum=" << e.checksum << "\n";
        }
        if (session_) {
            auto a = session_->yellow();
            auto o = session_->viewOrigin();
            auto v = desktop_.viewBounds();
            report << "turn=" << session_->turns() << "\npatch_seed=" << session_->yard().currentSeed()
                   << "\nunder=" << a.underground
                   << "\nview_under=" << session_->underground() << "\ncarrying=" << a.carryingFood
                   << "\nant_x=" << a.x << "\nant_y=" << a.y << "\nleft=" << o[0]
                   << "\ntop=" << o[1] << "\nview_x=" << v[0] << "\nview_y=" << v[1]
                   << "\nview_width=" << v[2] - v[0] << "\nview_height=" << v[3] - v[1]
                   << "\nspeed=" << desktop_.speedFactor() << "\nblack_eaten=" << black.eaten
                   << "\nred_eaten=" << red.eaten << "\nblack_hatched=" << black.hatched
                   << "\nred_hatched=" << red.hatched << '\n';
        }
        if (!report)
            throw std::runtime_error("Unable to write the runtime report.");
    }
    static LRESULT CALLBACK dispatch(HWND hwnd, UINT message, WPARAM w, LPARAM l) noexcept {
        auto *game = reinterpret_cast<GameWindow *>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
        if (message == WM_NCCREATE) {
            game = static_cast<GameWindow *>(reinterpret_cast<CREATESTRUCTW *>(l)->lpCreateParams);
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(game));
        }
        try {
            if (game)
                return game->handle(hwnd, message, w, l);
        } catch (const std::exception &error) {
            KillTimer(hwnd, 1);
            showProblem(hwnd, error.what(), game && game->interactiveAudio_);
            PostQuitMessage(1);
            return 0;
        }
        return DefWindowProcW(hwnd, message, w, l);
    }
    RECT windowSize(UINT dpi) const {
        const int percent = displayPercent(dpi);
        RECT rect{0, 0, scaledDisplayLength(Opening::width, percent),
                       scaledDisplayLength(Opening::height, percent)};
        if (!AdjustWindowRectExForDpi(&rect, style, FALSE, 0, dpi))
            throw std::runtime_error("Unable to size the game window.");
        return rect;
    }

  private:
    bool interactiveAudio_;
    std::string buildId_;
    Resources resources_;
    Opening opening_;
    GameAudio audio_;
    AudioSettings settings_;
    std::optional<AutosaveStore> autosaves_;
    std::optional<AutosaveStore> legacyAutosaves_;
    AutosaveScheduler autosaveClock_;
    std::future<AutosaveResult> pendingAutosave_;
    std::shared_ptr<const DosSimSave> submitted_, saved_;
    unsigned autosavesWritten_{};
    bool autosaveWarningShown_{};
    void finishAutosave(bool wait) {
        if (!pendingAutosave_.valid() || (!wait && pendingAutosave_.wait_for(std::chrono::seconds(
                                                       0)) != std::future_status::ready))
            return;
        if (pendingAutosave_.get() == AutosaveResult::Saved) {
            ++autosavesWritten_;
            saved_ = submitted_;
            autosaveWarningShown_ = false;
        }
    }
    bool isRecoveryFile(const std::filesystem::path &file) const {
        if (file.empty()) return false;
        const auto inStore = [&](const AutosaveStore &store) {
            std::error_code ec;
            if (!std::filesystem::equivalent(file.parent_path(), store.directory(), ec))
                return false;
            for (auto generation :
                 {AutosaveGeneration::Current, AutosaveGeneration::Old, AutosaveGeneration::Older})
                if (_wcsicmp(file.filename().c_str(), store.path(generation).filename().c_str()) == 0)
                    return true;
            return false;
        };
        return (autosaves_ && inStore(*autosaves_)) || (legacyAutosaves_ && inStore(*legacyAutosaves_));
    }
    void updateAutosave(HWND hwnd, std::chrono::milliseconds elapsed) {
        try {
            finishAutosave(false);
            if (!session_ || fileDialog_ || !autosaveClock_.advance(elapsed) ||
                pendingAutosave_.valid())
                return;
            if (!autosaves_)
                throw std::runtime_error("The Windows settings folder is unavailable.");
            auto snapshot = std::make_shared<const DosSimSave>(captureSave());
            if (saved_ && *saved_ == *snapshot)
                return;
            submitted_ = snapshot;
            pendingAutosave_ = std::async(std::launch::async, [store = *autosaves_, snapshot] {
                return store.save(*snapshot);
            });
        } catch (const std::exception &error) {
            if (!autosaveWarningShown_) {
                autosaveWarningShown_ = true;
                const std::string message =
                    std::string("Autosave failed. Use File > Save As to save your game.\n") +
                    error.what();
                showProblem(hwnd, message.c_str(), interactiveAudio_);
            }
        }
    }
    WindowPresentation presentation_;
    DisplayScaleSettings displaySettings_;
    bool persistDisplay_;
    unsigned volume_;
    GameDesktop desktop_;
    std::filesystem::path reportPath_;
    bool volumeDirty_{}, fileDialog_{};
    std::filesystem::path savePath_;
    std::unique_ptr<QuickGame> session_;
    DosSimSave captureSave() const {
        auto save = session_->toDos();
        desktop_.writeDosOptions(save);
        return save;
    }
    unsigned sessions_{}, foodEvents_{};
    ColonyCensus lastBlack_{}, lastRed_{};
    std::vector<std::uint32_t> pixels_;
    BITMAPINFO bitmap_{};
    DisplayLayout lastLayout_{};
    NearestDisplayBuffer nearestPixels_;
    std::uint64_t softwareFrames_{};
    Clock::time_point previous_ = Clock::now();
    std::optional<std::uint16_t> seed_;
    std::optional<VulkanPresenter> vulkan_;
    std::int64_t simulationFraction_{};
    std::chrono::milliseconds gameElapsed(std::chrono::milliseconds elapsed) {
        // 21 and 7 Mac ticks round up to seven and three 18.2 Hz DOS ticks.
        // The two uncapped DOS speeds use native finite rates.
        const int speed = desktop_.speedFactor();
        const int factor = speed == 1 ? 325 : speed == 2 ? 759 : speed * 500;
        simulationFraction_ += std::min<std::int64_t>(elapsed.count(), 250) * factor;
        auto delta = std::chrono::milliseconds(simulationFraction_ / 1000);
        simulationFraction_ %= 1000;
        return delta;
    }
    std::uint64_t indexedPresented_{};
    unsigned verifiedDepthFrames_{};
    bool redrawPending_ = true;
    bool sizing_{};
    bool closing_{};
    std::string device_, fallbackReason_;
    unsigned playerExits_{}, playerReturns_{};
    std::uint64_t presented_{}, maximizedPresented_{}, fullscreenPresented_{};
    unsigned fullscreenToggles_{};
    bool lastWindowedMaximized_{};
    void play(SoundEffect id) {
        audio_.effect(id, desktop_.soundEnabled());
    }

    int displayPercent(UINT dpi) const noexcept {
        const int preference = desktop_.displayScalePercent();
        return preference ? preference : displayDpiPercent(dpi);
    }
    DisplayLayout layout(HWND hwnd) {
        RECT client{};
        if (!GetClientRect(hwnd, &client))
            return {};
        const auto dpi = GetDpiForWindow(hwnd);
        desktop_.setSystemDisplayScale(displayDpiPercent(dpi));
        const bool responsive = session_ != nullptr;
        const auto frame = fitDisplayFrame(client.right, client.bottom, displayPercent(dpi),
                                           responsive ? 320 : Opening::width,
                                           responsive ? 240 : Opening::height, responsive);
        if (frame.width && (frame.width != desktop_.width() || frame.height != desktop_.height())) {
            desktop_.resize(frame.width, frame.height);
            if (session_) desktop_.observe(*session_);
        }
        return frame;
    }
    bool logicalClick(HWND hwnd, int &x, int &y) {
        return layout(hwnd).logicalPoint(x, y);
    }
    void commitVolume() {
        if (volumeDirty_ && settings_.saveVolumePercent(volume_))
            volumeDirty_ = false;
    }
    void beginSession() {
        if (vulkan_)
            vulkan_->invalidate();
        ++sessions_;
        autosaveClock_.reset();
        autosaveWarningShown_ = false;
        desktop_.begin(*session_);
        audio_.beginSession(*session_);
    }
    void leaveGame() {
        if (vulkan_)
            vulkan_->invalidate();
        if (session_) {
            lastBlack_ = session_->simulation().census(Nest::Colony::Black);
            lastRed_ = session_->simulation().census(Nest::Colony::Red);
        }
        session_.reset();
        savePath_.clear();
        opening_.resetChooser();
        desktop_.beginOpening();
        audio_.leaveSession();
    }
    void fileAction(HWND hwnd, DesktopAction action) {
        if (!IsWindowVisible(hwnd))
            return;
        fileDialog_ = true;
        try {
            const bool save = action != DesktopAction::Load;
            auto initial = savePath_;
            std::filesystem::path recoveryFolder;
            const auto legacyFolder = legacyAutosaves_ ? legacyAutosaves_->directory()
                                                       : std::filesystem::path{};
            if (autosaves_) {
                recoveryFolder = autosaves_->directory();
                if (!save) {
                    finishAutosave(true);
                    if (autosaves_->recover() == AutosaveResult::Busy)
                        throw std::runtime_error(
                            "Another AntColonySim instance is updating the autosaves. Try Load again.");
                }
                std::error_code ec;
                std::filesystem::create_directories(recoveryFolder, ec);
                if (ec)
                    recoveryFolder.clear();
            }
            if (initial.empty())
                initial = save ? recoveryFolder : initialSaveDirectory(recoveryFolder, legacyFolder);
            auto path = (action == DesktopAction::Save && !savePath_.empty())
                            ? std::optional{savePath_}
                            : chooseSessionPath(hwnd, save, initial, recoveryFolder,
                                                legacyFolder.parent_path());
            if (path && save && session_) {
                if (isRecoveryFile(*path))
                    throw std::runtime_error(
                        "That file is part of the autosave history. Choose another save name.");
                saveDosSimSave(*path, captureSave());
                savePath_ = *path;
            } else if (path && !save) {
                const auto saved = loadDosSimSave(*path);
                auto game = QuickGame::fromDos(resources_, saved);
                session_ = std::move(game);
                savePath_ = isRecoveryFile(*path) ? std::filesystem::path{} : *path;
                beginSession();
                desktop_.readDosOptions(*session_, saved);
            }
        } catch (const std::exception &e) {
            showProblem(hwnd, e.what(), interactiveAudio_);
        }
        previous_ = Clock::now();
        fileDialog_ = false;
    }
    void openDataSetup(HWND hwnd) {
        if (!interactiveAudio_ || !IsWindowVisible(hwnd)) return;
        fileDialog_ = true;
        try {
            static_cast<void>(prepareGameData(hwnd, resources_.dataDirectory(),
                executablePath().parent_path() / L"antcolonysim-import.exe", {}, true));
        } catch (const std::exception &error) {
            showProblem(hwnd, error.what(), interactiveAudio_);
        }
        previous_ = Clock::now();
        fileDialog_ = false;
    }
    void applyEvent(HWND hwnd) {
        if (session_)
            desktop_.observe(*session_);
        auto event = desktop_.takeEvent();
        if (!event)
            return;
        switch (event->action) {
        case DesktopAction::Volume:
            volume_ = event->value;
            audio_.player().setVolumePercent(volume_);
            volumeDirty_ = true;
            break;
        case DesktopAction::DisplayScale:
            if (persistDisplay_) static_cast<void>(displaySettings_.save(static_cast<int>(event->value)));
            presentation_.scaleChanged(hwnd, displayPercent(GetDpiForWindow(hwnd)));
            if (vulkan_) vulkan_->invalidate();
            redrawPending_ = true;
            break;
        case DesktopAction::NewGame:
            leaveGame();
            break;
        case DesktopAction::Quit:
            PostMessageW(hwnd, WM_CLOSE, 0, 0);
            break;
        case DesktopAction::PrepareData:
            openDataSetup(hwnd);
            break;
        default:
            fileAction(hwnd, event->action);
            break;
        }
    }
    void collectPresentation() {
        if (!vulkan_)
            return;
        auto report = vulkan_->takePresentation();
        presented_ += report.frames;
        indexedPresented_ += report.indexed;
        fullscreenPresented_ += report.fullscreen;
        maximizedPresented_ += report.maximized;
        if (!report.error.empty()) {
            fallbackReason_ = std::move(report.error);
            vulkan_.reset();
            redrawPending_ = true;
        }
    }
    void stopGraphics() {
        if (!vulkan_) return;
        vulkan_->finish();
        collectPresentation();
        vulkan_.reset();
    }
    void drawPixels(DisplayLayout frame) {
        ++softwareFrames_;
        pixels_.resize(static_cast<std::size_t>(frame.width) * frame.height);
        bitmap_.bmiHeader.biWidth = frame.width;
        bitmap_.bmiHeader.biHeight = -frame.height;
        if (session_) {
            desktop_.render(*session_, pixels_);
        } else {
            opening_.render(pixels_);
            if (opening_.scene() != OpeningScene::Logo)
                desktop_.renderOpening(pixels_);
        }
    }
    void paintPixels(HDC dc, DisplayLayout frame) {
        const auto &target = frame.target;
        const auto raster = nearestPixels_.raster(pixels_, frame);
        SetStretchBltMode(dc, COLORONCOLOR);
        auto bitmap = bitmap_;
        bitmap.bmiHeader.biWidth = raster.width;
        bitmap.bmiHeader.biHeight = -raster.height;
        StretchDIBits(dc, target.left, target.top, target.width, target.height, 0, 0, raster.width,
                      raster.height, raster.pixels.data(), &bitmap, DIB_RGB_COLORS, SRCCOPY);
    }
    void render(HWND hwnd) {
        collectPresentation();
        lastWindowedMaximized_ = presentation_.windowedMaximized(hwnd);
        const auto frame = layout(hwnd);
        if (IsIconic(hwnd) || !frame.width)
            return;
        lastLayout_ = frame;
        const bool fullscreen = presentation_.fullscreen();
        const bool maximized = !fullscreen && IsZoomed(hwnd);
        if (session_ && vulkan_ && !sizing_ && vulkan_->supportsIndexedComposite()) {
            vulkan_->submit(desktop_.snapshot(*session_), frame.target, maximized, fullscreen);
        } else {
            drawPixels(frame);
            if (vulkan_ && !sizing_)
                vulkan_->submit(pixels_, frame.width, frame.height, frame.target, maximized, fullscreen);
            else
                InvalidateRect(hwnd, nullptr, FALSE);
        }
        redrawPending_ = false;
    }
    const Clock::time_point clockOrigin_ = Clock::now();
    std::optional<YardSeedSequence> startupSeeds_;
    void initializeStartupSeeds() {
        if (!startupSeeds_)
            startupSeeds_.emplace(
                std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - clockOrigin_));
    }
    YardCampaign startupYard() {
        if (seed_)
            return YardCampaign(*seed_);
        initializeStartupSeeds();
        YardCampaign::SeedTable seeds{};
        startupSeeds_->fillNext(seeds);
        return YardCampaign(seeds);
    }
    void choice(HWND hwnd) {
        const auto selection = opening_.takeChoice();
        if (!selection)
            return;
        if (*selection == OpeningChoice::Quit) {
            PostMessageW(hwnd, WM_CLOSE, 0, 0);
        } else if (*selection != OpeningChoice::LoadGame) {
            const auto mode = *selection == OpeningChoice::FullGame       ? GameMode::Full
                              : *selection == OpeningChoice::Experimental ? GameMode::Experimental
                              : *selection == OpeningChoice::Tutorial     ? GameMode::Tutorial
                                                                          : GameMode::Quick;
            session_ = std::make_unique<QuickGame>(resources_, startupYard(), mode);
            beginSession();
        } else {
            opening_.resetChooser();
            fileAction(hwnd, DesktopAction::Load);
        }
    }
    LRESULT handle(HWND hwnd, UINT msg, WPARAM w, LPARAM l) {
        if (closing_ && msg != WM_DESTROY) {
            if (msg == WM_CLOSE) return 0;
            return DefWindowProcW(hwnd, msg, w, l);
        }
        switch (msg) {
        case WM_APP + 3:
            writeRuntimeReport(reportPath_);
            return 0;
        case WM_CREATE:
            if (!SetTimer(hwnd, 1, 16, nullptr))
                throw std::runtime_error("Unable to start the frame timer.");
            previous_ = Clock::now();
            return 0;
        case WM_TIMER: {
            collectPresentation();
            const auto now = Clock::now();
            auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(now - previous_);
            previous_ += elapsed;
            updateAutosave(hwnd, elapsed);
            if (fileDialog_)
                return 0;
            if (IsIconic(hwnd)) {
                if (session_ && session_->outcome() != CampaignOutcome::InProgress) {
                    desktop_.advancePresentation(*session_, elapsed);
                    applyEvent(hwnd);
                }
                return 0;
            }
            const auto oldScene = opening_.scene();
            const auto priorSession = session_.get();
            const auto priorTurn = session_ ? session_->turns() : 0;
            bool animating = false;
            if (session_) {
                const auto before = session_->yellow();
                animating = desktop_.advancePresentation(*session_, elapsed);
                const auto event = animating ? Nest::StepResult::Idle
                                             : session_->update(gameElapsed(elapsed), true);
                if (event == Nest::StepResult::Dug)
                    play(SoundEffect::Dig);
                else if (event == Nest::StepResult::Rejected)
                    play(SoundEffect::Reject);
                else if (event == Nest::StepResult::FoodHandled) {
                    ++foodEvents_;
                    play(SoundEffect::Food);
                }
                const auto after = session_->yellow();
                if (after.underground != before.underground) {
                    audio_.travel();
                    if (before.underground)
                        ++playerExits_;
                    else
                        ++playerReturns_;
                }

            } else {
                animating = desktop_.advanceAbout(elapsed);
                if (!animating)
                    opening_.update(elapsed);
                if (opening_.scene() == OpeningScene::Intro)
                    initializeStartupSeeds();
                choice(hwnd);
            }
            applyEvent(hwnd);
            audio_.update(std::min(elapsed, std::chrono::milliseconds(250)),
                          std::chrono::duration_cast<std::chrono::milliseconds>(now - clockOrigin_),
                          session_.get(), desktop_, !session_ && opening_.scene() == OpeningScene::Intro);
            if (redrawPending_ || animating || oldScene != opening_.scene() ||
                priorSession != session_.get() || (session_ && priorTurn != session_->turns()))
                render(hwnd);
            return 0;
        }
        case WM_SYSKEYDOWN: {
            const auto fullscreenKey = WindowPresentation::fullscreenKey(msg, w, l);
            if (fullscreenKey != FullscreenKey::Unhandled) {
                if (fullscreenKey == FullscreenKey::Toggle && !fileDialog_ &&
                    presentation_.toggleFullscreen(hwnd)) {
                    presentation_.scaleChanged(hwnd, displayPercent(GetDpiForWindow(hwnd)));
                    ++fullscreenToggles_;
                    render(hwnd);
                }
                return 0;
            }
            if (w == VK_F10 && !fileDialog_) {
                if ((l & (1L << 30)) == 0) {
                    if (session_) {
                        desktop_.key(*session_, VK_F10);
                        applyEvent(hwnd);
                    } else if (opening_.scene() != OpeningScene::Logo) {
                        desktop_.openingKey(VK_F10);
                    }
                    render(hwnd);
                }
                return 0;
            }
            break;
        }
        case WM_SYSCHAR: {
            if (WindowPresentation::fullscreenKey(msg, w, l) == FullscreenKey::Consumed)
                return 0;
            if ((session_ || opening_.scene() != OpeningScene::Logo) && !fileDialog_) {
                const auto letter = WindowPresentation::altMnemonic(w, l);
                if (letter == 'f' || letter == 'w' || letter == 'v' || letter == 'o' ||
                    letter == 's') {
                    if ((l & (1L << 30)) == 0 && desktop_.openMenu(static_cast<wchar_t>(letter)))
                        render(hwnd);
                    return 0;
                }
            }
            break;
        }
        case WM_KEYDOWN:
            if (session_) {
                if (w == VK_F10 && (l & (1L << 30)))
                    return 0;
                if (desktop_.key(*session_, static_cast<int>(w))) {
                    applyEvent(hwnd);
                    commitVolume();
                    render(hwnd);
                    return 0;
                }
                switch (w) {
                case VK_LEFT:
                    session_->pan(-1, 0);
                    break;
                case VK_RIGHT:
                    session_->pan(1, 0);
                    break;
                case VK_UP:
                    session_->pan(0, -1);
                    break;
                case VK_DOWN:
                    session_->pan(0, 1);
                    break;
                case VK_TAB:
                    if (!(l & (1L << 30))) {
                        session_->switchView();
                    }
                    break;
                case VK_ESCAPE:
                    leaveGame();
                    break;
                }
            } else {
                if ((static_cast<unsigned long long>(l) & (1ULL << 30)) != 0)
                    return 0;
                if (opening_.scene() != OpeningScene::Logo &&
                    desktop_.openingKey(static_cast<int>(w))) {
                    applyEvent(hwnd);
                    commitVolume();
                } else {
                    opening_.key(static_cast<int>(w));
                    choice(hwnd);
                }
            }
            render(hwnd);
            return 0;
        case WM_LBUTTONDOWN:
        case WM_RBUTTONDOWN:
        case WM_RBUTTONDBLCLK:
        case WM_LBUTTONDBLCLK: {
            int x = GET_X_LPARAM(l), y = GET_Y_LPARAM(l);
            if (logicalClick(hwnd, x, y)) {
                if (session_) {
                    SetCapture(hwnd);
                    const auto click = msg == WM_LBUTTONDOWN     ? DesktopClick::Primary
                                       : msg == WM_LBUTTONDBLCLK ? DesktopClick::DoublePrimary
                                                                 : DesktopClick::Secondary;
                    desktop_.down(*session_, x, y, click, (GetKeyState(VK_MENU) & 0x8000) != 0);
                    applyEvent(hwnd);
                } else {
                    if (opening_.scene() != OpeningScene::Logo &&
                        desktop_.openingPointer(DesktopPointerPhase::Down, x, y)) {
                        SetCapture(hwnd);
                        applyEvent(hwnd);
                    } else {
                        opening_.click(x, y);
                        choice(hwnd);
                    }
                }
                render(hwnd);
            }
            return 0;
        }
        case WM_SIZE:
            if (vulkan_)
                vulkan_->invalidate();
            redrawPending_ = true;
            presentation_.resized(hwnd);
            if (sizing_) render(hwnd);
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        case WM_DISPLAYCHANGE:
            if (vulkan_)
                vulkan_->invalidate();
            redrawPending_ = true;
            presentation_.displayChanged(hwnd);
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        case WM_ENTERSIZEMOVE:
            if (vulkan_)
                vulkan_->invalidate();
            sizing_ = true;
            render(hwnd);
            return 0;
        case WM_EXITSIZEMOVE:
            sizing_ = false;
            redrawPending_ = true;
            presentation_.save(hwnd);
            return 0;
        case WM_MOUSEWHEEL: {
            if (!session_ || fileDialog_)
                break;
            POINT point{GET_X_LPARAM(l), GET_Y_LPARAM(l)};
            if (ScreenToClient(hwnd, &point)) {
                int x = point.x, y = point.y;
                if (logicalClick(hwnd, x, y) &&
                    desktop_.scrollInfo(x, y, -GET_WHEEL_DELTA_WPARAM(w) / 4)) {
                    redrawPending_ = true;
                    return 0;
                }
            }
            break;
        }
        case WM_MOUSEMOVE:
        case WM_RBUTTONUP:
        case WM_LBUTTONUP: {
            if (fileDialog_)
                break;
            int x = GET_X_LPARAM(l), y = GET_Y_LPARAM(l);
            if (!logicalClick(hwnd, x, y)) {
                x = -1;
                y = -1;
            }
            if (!session_) {
                if (opening_.scene() != OpeningScene::Logo)
                    (void)desktop_.openingPointer(msg == WM_MOUSEMOVE ? DesktopPointerPhase::Move
                                                                      : DesktopPointerPhase::Up,
                                                  x, y);
            } else if (msg == WM_MOUSEMOVE)
                desktop_.move(*session_, x, y,
                              (w & MK_RBUTTON) != 0 || (GetKeyState(VK_MENU) & 0x8000) != 0);
            else
                desktop_.up(*session_, x, y);
            applyEvent(hwnd);
            if (msg == WM_LBUTTONUP || msg == WM_RBUTTONUP) {
                if (GetCapture() == hwnd)
                    ReleaseCapture();
                commitVolume();
            }
            if (msg == WM_MOUSEMOVE)
                redrawPending_ = true;
            else
                render(hwnd);
            return 0;
        }
        case WM_CAPTURECHANGED:
            desktop_.cancelPointer();
            commitVolume();
            return 0;
        case WM_DPICHANGED: {
            presentation_.dpiChanged(hwnd, *reinterpret_cast<const RECT *>(l), displayPercent(HIWORD(w)));
            if (vulkan_) vulkan_->invalidate();
            redrawPending_ = true;
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        }
        case WM_PAINT: {
            const auto frame = layout(hwnd);
            if ((!vulkan_ || sizing_) && frame.width &&
                (bitmap_.bmiHeader.biWidth != frame.width || bitmap_.bmiHeader.biHeight != -frame.height))
                drawPixels(frame);
            PAINTSTRUCT paint{};
            auto dc = BeginPaint(hwnd, &paint);
            if (vulkan_ && !sizing_) {
                EndPaint(hwnd, &paint);
                return 0;
            }
            const auto position = frame.target;
            FillRect(dc, &paint.rcPaint, static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH)));
            if (position.width > 0 && position.height > 0) paintPixels(dc, frame);
            EndPaint(hwnd, &paint);
            return 0;
        }
        case WM_ERASEBKGND:
            return 1;
        case WM_CLOSE:
            closing_ = true;
            KillTimer(hwnd, 1);
            // Release the Vulkan surface and swapchain while their native window is alive.
            stopGraphics();
            if (!DestroyWindow(hwnd)) throw std::runtime_error("Unable to close the game window.");
            return 0;
        case WM_DESTROY:
            closing_ = true;
            lastWindowedMaximized_ = presentation_.windowedMaximized(hwnd);
            presentation_.save(hwnd);
            commitVolume();
            KillTimer(hwnd, 1);
            stopGraphics();
            PostQuitMessage(0);
            return 0;
        }
        return DefWindowProcW(hwnd, msg, w, l);
    }
};
} // namespace

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int show) {
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    GetStartupInfoW(&startup);
    bool interactive = show != SW_HIDE && (!(startup.dwFlags & STARTF_USESHOWWINDOW) ||
                                           startup.wShowWindow != SW_HIDE);
    try {
        auto options = launchOptions();
        interactive = interactive && !options.silent && options.runtimeReport.empty();
        if (interactive) {
            const auto data = prepareGameData(nullptr, options.data,
                executablePath().parent_path() / L"antcolonysim-import.exe", options.settingsDirectory);
            if (!data) return 0;
            options.data = *data;
        } else if (const auto problem = Resources::preparedDataProblem(options.data)) {
            throw std::runtime_error(*problem + " Run antcolonysim-import with the original DOS folder and data destination.");
        }
        GameWindow game(options, interactive ? AudioOutput::DefaultDevice : AudioOutput::Offline);
        static const win32::WindowIcons icons(instance, GetDpiForSystem());
        WNDCLASSEXW type{};
        type.cbSize = sizeof(type);
        type.style = CS_DBLCLKS;
        type.lpfnWndProc = GameWindow::dispatch;
        type.hInstance = instance;
        type.hIcon = icons.large();
        type.hIconSm = icons.small();
        type.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        type.lpszClassName = className;
        if (!RegisterClassExW(&type))
            throw std::runtime_error("Unable to register the game window.");
        const RECT size = game.windowSize(GetDpiForSystem());
        auto hwnd = CreateWindowExW(0, className, L"AntColonySim", style, CW_USEDEFAULT, CW_USEDEFAULT,
                                    size.right - size.left, size.bottom - size.top, nullptr,
                                    nullptr, instance, &game);
        if (!hwnd)
            throw std::runtime_error("Unable to create the game window.");
        const RECT actual = game.windowSize(GetDpiForWindow(hwnd));
        SetWindowPos(hwnd, nullptr, 0, 0, actual.right - actual.left, actual.bottom - actual.top,
                     SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
        game.startGraphics(hwnd);
        const bool hidden = show == SW_HIDE || ((startup.dwFlags & STARTF_USESHOWWINDOW) &&
                                                startup.wShowWindow == SW_HIDE);
        game.show(hwnd, hidden ? SW_HIDE : show);
        MSG message{};
        BOOL result{};
        while ((result = GetMessageW(&message, nullptr, 0, 0)) > 0) {
            TranslateMessage(&message);
            DispatchMessageW(&message);
        }
        game.writeRuntimeReport(options.runtimeReport);
        return result < 0 ? 1 : static_cast<int>(message.wParam);
    } catch (const std::exception &error) {
        showProblem(nullptr, error.what(), interactive);
        return 1;
    }
}

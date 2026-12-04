#include "AudioSettings.h"
#include "GameDesktop.h"
#include "SessionFiles.h"
#include <future>
#include "GameAudio.h"
#include "Opening.h"
#include "QuickGame.h"
#include "foundation/Autosave.h"
#include "foundation/PatchSeeds.h"
#include "foundation/Resources.h"
#include "platform/UserDirectories.h"

#ifdef _WIN32
#include "platform/win32/WindowIcons.h"
#endif

#include "Display.h"
#include "DisplayScaleSettings.h"
#include "VulkanPresenter.h"
#include "VulkanSurface.h"

#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>

#include <algorithm>
#include <array>
#include <charconv>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <iostream>
#include <memory>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace {
using namespace antcolonysim;
using namespace std::chrono_literals;
namespace fs = std::filesystem;
using Clock = std::chrono::steady_clock;
#ifdef _WIN32
constexpr char launcher[] = "AntColonySim.exe";
#elif defined(__APPLE__)
constexpr char launcher[] = "AntColonySim";
#else
constexpr char launcher[] = "antcolonysim";
#endif

struct Options {
    fs::path data, savedGame, settingsDirectory;
    std::optional<std::uint16_t> seed;
    bool offline{}, smoke{};
};

fs::path utf8Path(std::string_view value) {
    return fs::path(std::u8string(value.begin(), value.end()));
}

Options parseOptions(int argc, char** argv) {
    Options options;
    for (int i = 1; i < argc; ++i) {
        const std::string_view name(argv[i]);
        if (name == "--offline-audio") options.offline = true;
        else if (name == "--smoke") options.smoke = options.offline = true;
        else if (name == "--data" && i + 1 < argc) options.data = utf8Path(argv[++i]);
        else if (name == "--load" && i + 1 < argc) options.savedGame = utf8Path(argv[++i]);
        else if (name == "--settings-dir" && i + 1 < argc) options.settingsDirectory = utf8Path(argv[++i]);
        else if (name == "--renderer" && i + 1 < argc) {
            if (std::string_view(argv[++i]) != "vulkan")
                throw std::invalid_argument("AntColonySim requires hardware Vulkan rendering.");
        }
        else if (name == "--seed" && i + 1 < argc) {
            const std::string_view text(argv[++i]);
            unsigned seed{};
            const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), seed);
            if (error != std::errc{} || end != text.data() + text.size() || seed == 0 || seed > 0xffffU)
                throw std::invalid_argument("The seed must be a decimal integer from 1 to 65535.");
            options.seed = static_cast<std::uint16_t>(seed);
        } else {
            throw std::invalid_argument(std::string("Usage: ") + launcher +
                                        " [--data directory] [--load save.antx] [--seed number]"
                                        " [--settings-dir directory] [--offline-audio]");
        }
    }
    return options;
}

fs::path executableDirectory() {
    const auto* base = SDL_GetBasePath();
    auto directory = base ? utf8Path(base) : fs::current_path();
    if (directory.filename().empty()) directory = directory.parent_path();
    return directory;
}

void sdl(bool ok, const char* operation) {
    if (!ok) throw std::runtime_error(std::string(operation) + ": " + SDL_GetError());
}

struct SdlQuit {
    ~SdlQuit() { SDL_Quit(); }
};

struct DialogResult {
    explicit DialogResult(DesktopAction next) : action(next) {}
    DesktopAction action;
    std::mutex mutex;
    std::string startingPath;
    std::optional<fs::path> path;
    bool ready{}, failed{};
};

void SDLCALL dialogCallback(void* context, const char* const* files, int) noexcept {
    const std::unique_ptr<std::shared_ptr<DialogResult>> guard(static_cast<std::shared_ptr<DialogResult>*>(context));
    const std::scoped_lock lock((*guard)->mutex);
    auto& state = **guard;
    try {
        state.failed = files == nullptr;
        if (files && *files) state.path = utf8Path(*files);
    } catch (...) {
        state.failed = true;
    }
    state.ready = true;
}

std::string pathText(const fs::path &path) {
    const auto encoded = path.u8string();
    return {encoded.begin(), encoded.end()};
}

using ImportProcess = std::unique_ptr<SDL_Process, decltype(&SDL_DestroyProcess)>;

ImportProcess startImporter(const fs::path &source, const fs::path &destination) {
    const auto base = executableDirectory();
#ifdef _WIN32
    const auto importer = base / "antcolonysim-import.exe";
#else
    auto importer = base / "antcolonysim-import";
#ifdef __APPLE__
    if (!fs::is_regular_file(importer))
        importer = base.parent_path().parent_path().parent_path() / "bin" / "antcolonysim-import";
#endif
#endif
    const auto command = pathText(importer);
    const auto original = pathText(fs::absolute(source));
    const auto target = pathText(fs::absolute(destination));
    const char *argv[]{command.c_str(), original.c_str(), target.c_str(), nullptr};
    ImportProcess process(SDL_CreateProcess(argv, false), SDL_DestroyProcess);
    sdl(static_cast<bool>(process), "Start antcolonysim-import");
    return process;
}

bool importFinished(SDL_Process *process, int &exitCode) {
    SDL_ClearError();
    if (SDL_WaitProcess(process, false, &exitCode)) return true;
    if (const auto *error = SDL_GetError(); error && *error)
        throw std::runtime_error(std::string("Wait for antcolonysim-import: ") + error);
    return false;
}

std::optional<fs::path> setupFolder() {
    auto selected = std::make_shared<DialogResult>(DesktopAction::PrepareData);
    auto token = std::make_unique<std::shared_ptr<DialogResult>>(selected);
    SDL_ShowOpenFolderDialog(dialogCallback, token.release(), nullptr, nullptr, false);
    for (;;) {
        {
            const std::scoped_lock lock(selected->mutex);
            if (selected->ready) {
                if (selected->failed)
                    throw std::runtime_error("The desktop folder picker could not open. Run antcolonysim-import from a terminal.");
                return selected->path;
            }
        }
        SDL_PumpEvents();
        SDL_Delay(20);
    }
}

std::optional<fs::path> prepareGameData(fs::path destination, std::string problem,
                                        const fs::path &settingsDirectory) {
    enum SetupChoice { ImportOriginal, ChoosePrepared, ChooseDestination, ExitSetup };
    constexpr SDL_MessageBoxButtonData buttons[]{
        {SDL_MESSAGEBOX_BUTTON_RETURNKEY_DEFAULT, ImportOriginal, "Choose original DOS folder and import"},
        {0, ChoosePrepared, "Use an existing prepared folder"},
        {0, ChooseDestination, "Choose another destination"},
        {SDL_MESSAGEBOX_BUTTON_ESCAPEKEY_DEFAULT, ExitSetup, "Exit"}};
    const auto ready = [&] {
        if (!rememberDataDirectory(destination, settingsDirectory)) {
            SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_WARNING, "AntColonySim Setup",
                "Game data is ready for this launch. Use --data with this folder next time to select it again.", nullptr);
        }
        return destination;
    };
    for (;;) {
        const auto text = problem + "\n\nData folder:\n" + pathText(destination) +
            "\n\nChoose another destination to prepare a separate AntColonySim data subfolder.";
        const SDL_MessageBoxData prompt{SDL_MESSAGEBOX_WARNING, nullptr, "AntColonySim Setup",
                                      text.c_str(), static_cast<int>(std::size(buttons)), buttons, nullptr};
        int choice = ExitSetup;
        sdl(SDL_ShowMessageBox(&prompt, &choice), "Open AntColonySim Setup");
        if (choice < ImportOriginal || choice > ChooseDestination) return std::nullopt;
        try {
            const auto picked = setupFolder();
            if (!picked) continue;
            if (choice == ImportOriginal) {
                auto child = startImporter(*picked, destination);
                int result{};
                while (!importFinished(child.get(), result)) {
                    SDL_PumpEvents();
                    SDL_Delay(20);
                }
                if (result != 0) {
                    problem = "Import failed. Choose the folder containing the original DOS SIMANT.EXE and its archives, or choose a writable destination.";
                    continue;
                }
            } else if (choice == ChoosePrepared) {
                destination = *picked;
            } else {
                destination = *picked / "AntColonySim data";
            }
            const auto invalid = Resources::preparedDataProblem(destination);
            if (!invalid) return ready();
            problem = *invalid;
        } catch (const std::exception &error) {
            problem = error.what();
        }
    }
}

int desktopKey(SDL_Keycode key) noexcept {
    switch (key) {
    case SDLK_RETURN: case SDLK_KP_ENTER: return 13;
    case SDLK_ESCAPE: return 27;
    case SDLK_TAB: return 9;
    case SDLK_BACKSPACE: return 8;
    case SDLK_LEFT: return 37;
    case SDLK_UP: return 38;
    case SDLK_RIGHT: return 39;
    case SDLK_DOWN: return 40;
    case SDLK_HOME: return 36;
    case SDLK_END: return 35;
    default:
        if (key >= SDLK_F1 && key <= SDLK_F12) return static_cast<int>(key - SDLK_F1) + 0x70;
        if (key >= 'a' && key <= 'z') return static_cast<int>(key - 'a' + 'A');
        return key <= 0x7fU ? static_cast<int>(key) : 0;
    }
}

class Application {
public:
    explicit Application(const Options& options)
        : options_(options), resources_(options.data), opening_(resources_),
          audio_(resources_, options.offline ? AudioOutput::Offline : AudioOutput::DefaultDevice),
          settings_(options.settingsDirectory), displaySettings_(options.settingsDirectory),
          volume_(settings_.loadVolumePercent()), desktop_(resources_, volume_),
          pixels_(static_cast<std::size_t>(Opening::width) * Opening::height) {
        if (const auto *setting = SDL_GetHint(SDL_HINT_MOUSE_DOUBLE_CLICK_TIME)) {
            const auto interval = SDL_atoi(setting);
            if (interval > 0)
                desktop_.setDoubleClickInterval(std::chrono::milliseconds(interval));
        }
        desktop_.setDisplayScalePercent(options.smoke && options.settingsDirectory.empty() ? 0 : displaySettings_.load());
        const auto flags = SDL_WINDOW_HIDDEN | SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY | SDL_WINDOW_VULKAN;
        window_.reset(SDL_CreateWindow("AntColonySim", Opening::width, Opening::height, flags));
        sdl(static_cast<bool>(window_), "Create SDL game window");
        if (persistDisplay()) {
            if (const auto saved = displaySettings_.loadWindowedExtent()) {
                windowedSize_ = *saved;
            } else if (const auto legacy = displaySettings_.loadWindowedSize()) {
                const auto density = pixelDensity();
                const WindowedExtent migrated{static_cast<int>(std::lround(legacy->first * density)),
                    static_cast<int>(std::lround(legacy->second * density)), systemDisplayPercent()};
                if (migrated.valid()) windowedSize_ = migrated;
            }
        }
        sdl(applyWindowedSize(displayPercent(), pixelDensity(), SDL_GetDisplayForWindow(window_.get())),
            "Set SDL window size");
#ifdef _WIN32
        const auto properties = SDL_GetWindowProperties(window_.get());
        if (const auto hwnd = static_cast<HWND>(
                SDL_GetPointerProperty(properties, SDL_PROP_WINDOW_WIN32_HWND_POINTER, nullptr))) {
            windowIcons_.emplace(GetModuleHandleW(nullptr), GetDpiForWindow(hwnd));
            windowIcons_->apply(hwnd);
        }
#endif
        vulkan_.emplace(makeSdlVulkanSurface(window_.get()));
        if (options.smoke) std::cout << "Vulkan device: " << vulkan_->deviceName() << '\n';
        if (!options.smoke) sdl(SDL_ShowWindow(window_.get()), "Show SDL window");
        audio_.player().setVolumePercent(volume_);
        if (resources_.hasSoundArchive() && !options.offline && !SDL_InitSubSystem(SDL_INIT_AUDIO))
            std::cerr << "Audio subsystem unavailable: " << SDL_GetError() << '\n';
        if (!options.smoke) {
            const auto user = settings_.directory();
            if (!user.empty()) autosaves_.emplace(user / "Saves");
            if (options.settingsDirectory.empty()) {
                if (const auto old = legacySaveDirectory(); !old.empty()) legacyAutosaves_.emplace(old);
            }
        }
        if (!options.savedGame.empty()) load(options.savedGame);
        else if (options.smoke) start(GameMode::Quick);
    }

    int run() {
        unsigned smokeFrames = 0;
        auto previous = Clock::now();
        while (running_) {
            SDL_Event event;
            while (SDL_PollEvent(&event)) dispatch(event);
            rememberWindowedSize();
            pollDialog();
            pollImporter();
            const auto now = Clock::now();
            const auto elapsed = options_.smoke ? 125ms : std::chrono::duration_cast<std::chrono::milliseconds>(now - previous);
            if (elapsed.count() > 0) previous = now;
            update(std::min(elapsed, 250ms));
            draw();
            if (options_.smoke && ++smokeFrames >= 4) {
                const bool pendingFrame = vulkanFrames_ == 0 || indexedFrames_ == 0;
                if (pendingFrame && smokeFrames < 250) {
                    SDL_Delay(8);
                    continue;
                }
                if (pendingFrame || !session_ || session_->turns() == 0 || audio_.player().deviceOpenAttempts() != 0)
                    throw std::runtime_error("SDL smoke did not advance the session silently.");
                std::cout << "Shared Vulkan frames: " << vulkanFrames_
                                       << ", indexed: " << indexedFrames_ << '\n';
                std::cout << "SDL logical frame " << lastLayout_.width << 'x' << lastLayout_.height
                          << ", presented " << lastLayout_.target.width << 'x' << lastLayout_.target.height << '\n';
                break;
            }
            SDL_Delay(8);
        }
        if (persistDisplay())
            static_cast<void>(displaySettings_.saveWindowedExtent(windowedSize_));
        return 0;
    }

private:
    Options options_;
    Resources resources_;
    Opening opening_;
    GameAudio audio_;
    AudioSettings settings_;
    DisplayScaleSettings displaySettings_;
    unsigned volume_;
    GameDesktop desktop_;
    std::vector<std::uint32_t> pixels_;
    DisplayLayout lastLayout_{};
#ifdef _WIN32
    std::optional<win32::WindowIcons> windowIcons_;
#endif
    std::unique_ptr<SDL_Window, decltype(&SDL_DestroyWindow)> window_{nullptr, SDL_DestroyWindow};
    WindowedExtent windowedSize_{Opening::width, Opening::height, 100};
    std::pair<int, int> lastWindowedPoints_{};
    std::optional<std::pair<int, int>> pendingWindowedPoints_;
    SDL_DisplayID windowedDisplay_{};
    double windowedDensity_{};
    int windowedScale_{};
    bool normalWindow_{};
    std::optional<VulkanPresenter> vulkan_;
    std::uint64_t vulkanFrames_{}, indexedFrames_{};
    std::unique_ptr<QuickGame> session_;
    std::shared_ptr<DialogResult> dialog_;
    ImportProcess importer_{nullptr, SDL_DestroyProcess};
    fs::path savePath_;
    std::optional<AutosaveStore> autosaves_;
    std::optional<AutosaveStore> legacyAutosaves_;
    AutosaveScheduler autosaveClock_;
    std::future<AutosaveResult> pendingAutosave_;
    std::chrono::milliseconds audioClock_{};
    bool running_ = true, fullscreen_ = false, volumeDirty_ = false;

    bool persistDisplay() const noexcept {
        return !options_.smoke || !options_.settingsDirectory.empty();
    }

    void rememberWindowedSize() {
        const auto flags = SDL_GetWindowFlags(window_.get());
        constexpr auto expanded = SDL_WINDOW_MINIMIZED | SDL_WINDOW_FULLSCREEN | SDL_WINDOW_MAXIMIZED;
        if (fullscreen_ || (flags & expanded) != 0) {
            normalWindow_ = false;
            return;
        }
        const int scale = displayPercent();
        const double density = pixelDensity();
        const SDL_DisplayID display = SDL_GetDisplayForWindow(window_.get());
        if (!normalWindow_ || scale != windowedScale_ || std::abs(density - windowedDensity_) > 0.005 ||
            display != windowedDisplay_) {
            static_cast<void>(applyWindowedSize(scale, density, display));
            return;
        }
        int width{}, height{};
        if (!SDL_GetWindowSize(window_.get(), &width, &height) || width <= 0 || height <= 0) return;
        const auto points = std::pair{width, height};
        if (pendingWindowedPoints_) {
            // The window manager may apply a size request on a later event or clamp it.
            if (points != lastWindowedPoints_ || points == *pendingWindowedPoints_) {
                lastWindowedPoints_ = points;
                pendingWindowedPoints_.reset();
            }
            return;
        }
        if (points != lastWindowedPoints_) {
            lastWindowedPoints_ = points;
            if (SDL_GetWindowSizeInPixels(window_.get(), &width, &height)) {
                const WindowedExtent observed{width, height, scale};
                if (observed.valid()) windowedSize_ = observed;
            }
        }
    }

    double pixelDensity() const noexcept {
        const float density = SDL_GetWindowPixelDensity(window_.get());
        return std::isfinite(density) && density > 0 ? density : 1.0;
    }

    bool applyWindowedSize(int scale, double density, SDL_DisplayID display) {
        const auto pixels = windowedSize_.pixelsAt(scale);
        auto requested = std::pair{std::max(1, static_cast<int>(std::lround(pixels.first / density))),
                                   std::max(1, static_cast<int>(std::lround(pixels.second / density)))};
        SDL_Rect work{};
        int top{}, left{}, bottom{}, right{};
        const bool available = SDL_GetDisplayUsableBounds(display, &work);
        if (available) {
            if (!SDL_GetWindowBordersSize(window_.get(), &top, &left, &bottom, &right))
                top = left = bottom = right = 0;
            requested = fitWindowedExtent(requested.first, requested.second, work.w - left - right,
                                           work.h - top - bottom);
        }
        normalWindow_ = true;
        windowedDisplay_ = display;
        windowedDensity_ = density;
        windowedScale_ = scale;
        static_cast<void>(SDL_GetWindowSize(window_.get(), &lastWindowedPoints_.first, &lastWindowedPoints_.second));
        pendingWindowedPoints_.reset();
        if (requested == lastWindowedPoints_) return true;
        if (!SDL_SetWindowSize(window_.get(), requested.first, requested.second)) return false;
        if (available) {
            int x{}, y{};
            if (SDL_GetWindowPosition(window_.get(), &x, &y)) {
                const int movedX = std::clamp(x, work.x + left,
                    std::max(work.x + left, work.x + work.w - requested.first - right));
                const int movedY = std::clamp(y, work.y + top,
                    std::max(work.y + top, work.y + work.h - requested.second - bottom));
                if (x != movedX || y != movedY)
                    static_cast<void>(SDL_SetWindowPosition(window_.get(), movedX, movedY));
            }
        }
        pendingWindowedPoints_ = requested;
        return true;
    }

    int systemDisplayPercent() const noexcept {
        const float scale = SDL_GetWindowDisplayScale(window_.get());
        return std::isfinite(scale) && scale > 0
            ? static_cast<int>(std::lround(std::clamp(scale, 0.01F, 10.0F) * 100.0F)) : 100;
    }

    int displayPercent() {
        const int system = systemDisplayPercent();
        desktop_.setSystemDisplayScale(system);
        const int preference = desktop_.displayScalePercent();
        return preference ? preference : system;
    }

    DisplayLayout layout(int width, int height) {
        const bool responsive = session_ != nullptr;
        const auto frame = fitDisplayFrame(width, height, displayPercent(), responsive ? 320 : Opening::width,
                                           responsive ? 240 : Opening::height, responsive);
        if (frame.width && (frame.width != desktop_.width() || frame.height != desktop_.height())) {
            desktop_.resize(frame.width, frame.height);
            if (session_) desktop_.observe(*session_);
        }
        return frame;
    }

    void play(SoundEffect effect) {
        audio_.effect(effect, desktop_.soundEnabled());
    }

    void start(GameMode mode) {
        if (options_.seed || options_.smoke) {
            session_ = std::make_unique<QuickGame>(resources_, options_.seed.value_or(std::uint16_t{0x3751}), mode);
        } else {
            const auto ticks = SDL_GetTicks();
            const auto clock = static_cast<std::uint16_t>((ticks * 1193182ULL) / (65536ULL * 1000));
            GameRandom random(static_cast<std::uint16_t>(clock ^ 0x3751u));
            YardCampaign::SeedTable seeds{};
            static_cast<void>(fillPatchSeeds(seeds, clock, random.draw(128), {0x7fff, -0xc000, 0x7fff}));
            session_ = std::make_unique<QuickGame>(resources_, YardCampaign(seeds), mode);
        }
        savePath_.clear();
        beginSession();
    }

    void beginSession(bool preserveHeldMove = false) {
        desktop_.begin(*session_, preserveHeldMove);
        autosaveClock_.reset();
        audio_.beginSession(*session_);
    }

    void leave() {
        session_.reset();
        savePath_.clear();
        opening_.resetChooser();
        desktop_.beginOpening();
        audio_.leaveSession();
    }

    [[nodiscard]] bool recoveryFile(const fs::path& file) const {
        return (autosaves_ && autosaves_->contains(file)) || (legacyAutosaves_ && legacyAutosaves_->contains(file));
    }

    [[nodiscard]] std::vector<std::uint8_t> snapshot() const {
        return session_->toNative(desktop_.nativeOptions());
    }

    void load(const fs::path& path) {
        if (pendingAutosave_.valid()) pendingAutosave_.get();
        auto loaded = loadSessionFile(resources_, path);
        savePath_ = isCurrentNativeSavePath(path) && !recoveryFile(path) ? path : fs::path{};
        session_ = std::move(loaded.game);
        beginSession(!loaded.imported);
        loaded.applyOptions(desktop_, *session_);
    }

    void save(const fs::path &path) {
        if (!session_) return;
        auto target = nativeSavePath(path);
        if (recoveryFile(target)) throw std::runtime_error("Choose a name outside the autosave history.");
        saveNativeFile(target, snapshot(), target == path);
        savePath_ = std::move(target);
    }

    void requestFile(DesktopAction action) {
        if (options_.smoke || dialog_ || importer_ ||
            (action == DesktopAction::PrepareData && options_.offline)) return;
        try {
            if (action == DesktopAction::PrepareData) {
                auto selected = std::make_shared<DialogResult>(action);
                auto token = std::make_unique<std::shared_ptr<DialogResult>>(selected);
                dialog_ = std::move(selected);
                SDL_ShowOpenFolderDialog(dialogCallback, token.release(), window_.get(), nullptr, false);
                return;
            }
            if (action == DesktopAction::Save && !savePath_.empty()) {
                save(savePath_);
                return;
            }
            auto selected = std::make_shared<DialogResult>(action);
            const bool load = action == DesktopAction::Load;
            const auto recoveryFolder = autosaves_ ? autosaves_->directory() : fs::path{};
            const auto legacyFolder = legacyAutosaves_ ? legacyAutosaves_->directory() : fs::path{};
            if (load && autosaves_) {
                if (pendingAutosave_.valid()) pendingAutosave_.get();
                if (autosaves_->recover() == AutosaveResult::Busy)
                    throw std::runtime_error("Another AntColonySim process is updating autosaves.");
            }
            auto directory = load ? initialSaveDirectory(recoveryFolder, legacyFolder) : recoveryFolder;
            if (!directory.empty() && directory == recoveryFolder) {
                std::error_code error;
                fs::create_directories(directory, error);
                if (error) directory.clear();
            }
            const auto location = !load && !savePath_.empty() ? fs::absolute(savePath_)
                                : directory.empty() ? fs::path{} : directory / "";
            const auto path = location.u8string();
            selected->startingPath.assign(path.begin(), path.end());
            auto token = std::make_unique<std::shared_ptr<DialogResult>>(selected);
            dialog_ = selected;
            static constexpr SDL_DialogFileFilter loadFilters[]{
                {"Ant colony games", "antx;colony;ant;sim;ANTX;COLONY;ANT;SIM"},
                {"All files", "*"},
            };
            static constexpr SDL_DialogFileFilter saveFilter{"AntColonySim saves", "antx"};
            const auto* startingPath = selected->startingPath.empty() ? nullptr : selected->startingPath.c_str();
            if (load)
                SDL_ShowOpenFileDialog(dialogCallback, token.release(), window_.get(), loadFilters, 2, startingPath, false);
            else
                SDL_ShowSaveFileDialog(dialogCallback, token.release(), window_.get(), &saveFilter, 1, startingPath);
        } catch (const std::exception& error) {
            report(error.what());
        }
    }

    void pollDialog() {
        if (!dialog_) return;
        const auto pending = dialog_;
        std::optional<fs::path> path;
        bool failed{};
        {
            const std::scoped_lock lock(pending->mutex);
            if (!pending->ready) return;
            path = std::move(pending->path);
            failed = pending->failed;
        }
        dialog_.reset();
        if (failed) {
            report("The desktop file picker could not open. You can load a save with --load <file>.");
            return;
        }
        if (!path) return;
        try {
            if (pending->action == DesktopAction::PrepareData)
                importer_ = startImporter(*path, resources_.dataDirectory());
            else if (pending->action == DesktopAction::Load) load(*path);
            else save(*path);
        } catch (const std::exception& error) {
            report(error.what());
        }
    }

    void pollImporter() {
        if (!importer_) return;
        try {
            int result{};
            if (!importFinished(importer_.get(), result)) return;
            importer_.reset();
            if (result != 0) throw std::runtime_error("Import failed. Choose the original DOS installation and retry Prepare Game Data.");
            if (const auto problem = Resources::preparedDataProblem(resources_.dataDirectory()))
                throw std::runtime_error(*problem);
            SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_INFORMATION, "AntColonySim Setup",
                                      "Game data is ready.", window_.get());
        } catch (const std::exception &error) {
            importer_.reset();
            report(error.what());
        }
    }

    void report(const char* message) const {
        std::cerr << message << '\n';
        if (!options_.smoke)
            SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "AntColonySim", message, window_.get());
    }

    void volumeChanged() {
        if (volumeDirty_ && !options_.smoke) static_cast<void>(settings_.saveVolumePercent(volume_));
        volumeDirty_ = false;
    }

    void applyEvent() {
        if (session_) desktop_.observe(*session_);
        if (const auto event = desktop_.takeEvent()) {
            switch (event->action) {
            case DesktopAction::Volume:
                audio_.player().setVolumePercent(volume_ = event->value);
                volumeDirty_ = true;
                break;
            case DesktopAction::DisplayScale:
                if (persistDisplay()) static_cast<void>(displaySettings_.save(static_cast<int>(event->value)));
                vulkan_->invalidate();
                break;
            case DesktopAction::NewGame: leave(); break;
            case DesktopAction::Quit: running_ = false; break;
            default: requestFile(event->action); break;
            }
        }
    }

    void choice() {
        if (const auto mode = opening_.takeChoice()) {
            switch (*mode) {
            case OpeningChoice::Quit: running_ = false; break;
            case OpeningChoice::LoadGame:
                opening_.resetChooser();
                requestFile(DesktopAction::Load);
                break;
            case OpeningChoice::QuickGame: start(GameMode::Quick); break;
            case OpeningChoice::FullGame: start(GameMode::Full); break;
            case OpeningChoice::Tutorial: start(GameMode::Tutorial); break;
            case OpeningChoice::Experimental: start(GameMode::Experimental); break;
            }
        }
    }

    void key(const SDL_KeyboardEvent& event) {
        const auto key = desktopKey(event.key);
        const bool alt = (event.mod & SDL_KMOD_ALT) != 0;
        if (alt && key == 13 && !event.repeat) {
            rememberWindowedSize();
            if (SDL_SetWindowFullscreen(window_.get(), !fullscreen_)) fullscreen_ = !fullscreen_;
        } else if (alt && key >= 'A' && key <= 'Z' && !event.repeat && opening_.scene() != OpeningScene::Logo &&
                   desktop_.openMenu(static_cast<wchar_t>(key))) {
        } else if (session_) {
            if (key == 'M' && event.repeat)
                return;
            if (!desktop_.key(*session_, key)) {
                switch (key) {
                case 37: session_->pan(-1, 0); break;
                case 38: session_->pan(0, -1); break;
                case 39: session_->pan(1, 0); break;
                case 40: session_->pan(0, 1); break;
                case 9: if (!event.repeat) session_->switchView(); break;
                case 27: leave(); break;
                }
            }
        } else if (!event.repeat && (opening_.scene() == OpeningScene::Logo || !desktop_.openingKey(key))) {
            opening_.key(key);
            choice();
        }
        applyEvent();
        volumeChanged();
    }

    [[nodiscard]] std::optional<std::array<int, 2>> logicalPoint(float x, float y) {
        int pointWidth{}, pointHeight{}, pixelWidth{}, pixelHeight{};
        if (!SDL_GetWindowSize(window_.get(), &pointWidth, &pointHeight) ||
            !SDL_GetWindowSizeInPixels(window_.get(), &pixelWidth, &pixelHeight) ||
            pointWidth <= 0 || pointHeight <= 0 || !(x >= 0) || !(y >= 0) ||
            x >= static_cast<float>(pointWidth) || y >= static_cast<float>(pointHeight))
            return std::nullopt;
        int px = static_cast<int>(static_cast<double>(x) * pixelWidth / pointWidth);
        int py = static_cast<int>(static_cast<double>(y) * pixelHeight / pointHeight);
        if (!layout(pixelWidth, pixelHeight).logicalPoint(px, py)) return std::nullopt;
        return std::array{px, py};
    }

    void pointer(DesktopPointerPhase phase, float x, float y, DesktopClick click) {
        const auto at = logicalPoint(x, y);
        if (!at && phase == DesktopPointerPhase::Down) return;
        const auto [xx, yy] = at.value_or(std::array{-1, -1});
        const bool alt = (SDL_GetModState() & SDL_KMOD_ALT) != 0;
        if (phase == DesktopPointerPhase::Down) static_cast<void>(SDL_CaptureMouse(true));
        if (session_) {
            switch (phase) {
            case DesktopPointerPhase::Down: desktop_.down(*session_, xx, yy, click, alt); break;
            case DesktopPointerPhase::Move:
                desktop_.move(*session_, xx, yy, alt || (SDL_GetMouseState(nullptr, nullptr) & SDL_BUTTON_RMASK) != 0);
                break;
            case DesktopPointerPhase::Up: desktop_.up(*session_, xx, yy); break;
            }
        } else if ((opening_.scene() == OpeningScene::Logo || !desktop_.openingPointer(phase, xx, yy)) &&
                   phase == DesktopPointerPhase::Down) {
            opening_.click(xx, yy);
            choice();
        }
        applyEvent();
        if (phase == DesktopPointerPhase::Up) {
            static_cast<void>(SDL_CaptureMouse(false));
            volumeChanged();
        }
    }

    void dispatch(const SDL_Event& event) {
        if (event.type == SDL_EVENT_QUIT || event.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED) {
            running_ = false;
            return;
        }
        if (event.type == SDL_EVENT_WINDOW_FOCUS_LOST) {
            desktop_.cancelPointer();
            static_cast<void>(SDL_CaptureMouse(false));
            volumeChanged();
        }
        if (event.type == SDL_EVENT_WINDOW_LEAVE_FULLSCREEN || event.type == SDL_EVENT_WINDOW_RESTORED)
            normalWindow_ = false;
        if (event.type == SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED ||
                        event.type == SDL_EVENT_WINDOW_DISPLAY_SCALE_CHANGED)
            vulkan_->invalidate();
        if (dialog_) return;
        switch (event.type) {
        case SDL_EVENT_KEY_DOWN: key(event.key); break;
        case SDL_EVENT_MOUSE_BUTTON_DOWN:
        case SDL_EVENT_MOUSE_BUTTON_UP:
            if (event.button.button == SDL_BUTTON_LEFT || event.button.button == SDL_BUTTON_RIGHT) {
                const auto click = event.button.button == SDL_BUTTON_RIGHT ? DesktopClick::Secondary
                    : event.button.clicks >= 2 ? DesktopClick::DoublePrimary : DesktopClick::Primary;
                pointer(event.type == SDL_EVENT_MOUSE_BUTTON_DOWN ? DesktopPointerPhase::Down : DesktopPointerPhase::Up,
                        event.button.x, event.button.y, click);
            }
            break;
        case SDL_EVENT_MOUSE_MOTION:
            pointer(DesktopPointerPhase::Move, event.motion.x, event.motion.y, DesktopClick::Primary);
            break;
        case SDL_EVENT_MOUSE_WHEEL:
            if (session_) {
                float x{}, y{};
                SDL_GetMouseState(&x, &y);
                if (const auto at = logicalPoint(x, y))
                    desktop_.scrollInfo((*at)[0], (*at)[1], static_cast<int>(-event.wheel.y * 30));
            }
            break;
        default: break;
        }
    }

    void update(std::chrono::milliseconds elapsed) {
        if (dialog_) return;
        if (session_) {
            const bool animating = desktop_.advancePresentation(*session_, elapsed);
            const auto before = session_->yellow();
            switch (animating ? Nest::StepResult::Idle
                              : session_->update(desktop_.simulationElapsed(elapsed), true)) {
            case Nest::StepResult::Digging:
            case Nest::StepResult::Dug: play(SoundEffect::Dig); break;
            case Nest::StepResult::Rejected: play(SoundEffect::Reject); break;
            case Nest::StepResult::FoodHandled: play(SoundEffect::Food); break;
            default: break;
            }
            if (before.underground != session_->yellow().underground) audio_.travel();
            desktop_.observe(*session_);
            if (autosaves_ && autosaveClock_.advance(elapsed)) {
                try {
                    if (pendingAutosave_.valid() && pendingAutosave_.wait_for(std::chrono::seconds(0)) == std::future_status::ready)
                        pendingAutosave_.get();
                    if (!pendingAutosave_.valid())
                        pendingAutosave_ = std::async(std::launch::async, [store = *autosaves_, bytes = snapshot()] {
                            return store.save(bytes);
                        });
                } catch (const std::exception& error) {
                    report(error.what());
                }
            }
        } else {
            opening_.update(elapsed);
            desktop_.advanceAbout(elapsed);
            choice();
        }
        applyEvent();
        audioClock_ += elapsed;
        audio_.update(elapsed, audioClock_, session_.get(), desktop_,
                      !session_ && opening_.scene() == OpeningScene::Intro);
    }

    void draw() {
        const auto flags = SDL_GetWindowFlags(window_.get());
        int width{}, height{};
        if (!SDL_GetWindowSizeInPixels(window_.get(), &width, &height) || width <= 0 || height <= 0 ||
            (flags & SDL_WINDOW_MINIMIZED) != 0) return;
        const auto frame = layout(width, height);
        lastLayout_ = frame;
        const auto report = vulkan_->takePresentation();
        if (!report.error.empty()) throw std::runtime_error(report.error);
        vulkanFrames_ += report.frames;
        indexedFrames_ += report.indexed;
        const bool maximized = (flags & SDL_WINDOW_MAXIMIZED) != 0;
        if (session_) {
            vulkan_->submit(desktop_.snapshot(*session_), frame.target, maximized, fullscreen_);
        } else {
            pixels_.resize(static_cast<std::size_t>(frame.width) * frame.height);
            opening_.render(pixels_);
            if (opening_.scene() != OpeningScene::Logo) desktop_.renderOpening(pixels_);
            vulkan_->submit(pixels_, frame.width, frame.height, frame.target, maximized, fullscreen_);
        }
    }
};

} // namespace

int main(int argc, char** argv) {
    bool interactive = true;
    try {
        auto options = parseOptions(argc, argv);
        interactive = !options.smoke && !options.offline;
        sdl(SDL_SetAppMetadata("AntColonySim", nullptr, "org.antcolonysim.engine"),
            "Set SDL application identity");
        sdl(SDL_Init(SDL_INIT_VIDEO), "Initialize SDL video");
        const SdlQuit quit;
        options.data = startupDataDirectory(options.data, executableDirectory() / "data",
                                            options.settingsDirectory);
        if (const auto problem = Resources::preparedDataProblem(options.data)) {
            if (options.offline)
                throw std::runtime_error(*problem + " Run antcolonysim-import with the original DOS folder and data destination.");
            const auto selected = prepareGameData(options.data, *problem, options.settingsDirectory);
            if (!selected) return 0;
            options.data = *selected;
        }
        Application app(options);
        return app.run();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        if (interactive)
            SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "AntColonySim", error.what(), nullptr);
        return 1;
    }
}

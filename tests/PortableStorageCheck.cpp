#include "foundation/Autosave.h"
#include "foundation/DosSimSave.h"
#include "foundation/NativeSnapshot.h"
#include "foundation/SnapshotFiles.h"
#include "native/DisplayScaleSettings.h"
#include "platform/SaveFiles.h"
#include "platform/UserDirectories.h"

#include <chrono>
#include <array>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <string>
#include <string_view>

namespace {
namespace fs = std::filesystem;

class Fixture {
public:
    Fixture() {
        const auto time = std::chrono::steady_clock::now().time_since_epoch().count();
        directory = fs::temp_directory_path() / ("antcolonysim-storage-" + std::to_string(antcolonysim::storage::processId()) +
                                                 "-" + std::to_string(time));
        if (!fs::create_directory(directory)) throw std::runtime_error("Unable to reserve a storage test directory.");
    }

    ~Fixture() {
        std::error_code error;
        for (const auto *name : {".ant-autosave-rotation", ".antx-autosave-rotation"}) {
            const auto stage = directory / name;
            for (fs::directory_iterator it(stage, error), end; !error && it != end; it.increment(error))
                fs::remove(it->path(), error);
            fs::remove(stage, error);
            error.clear();
        }
        for (fs::directory_iterator it(directory, error), end; !error && it != end; it.increment(error))
            fs::remove(it->path(), error);
        fs::remove(directory, error);
    }

    fs::path directory;
};

void require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

void checkProfileDiscovery() {
    using namespace antcolonysim;
    const Fixture current, legacy;
    const auto currentSettings = current.directory / "audio-volume.txt";
    const auto legacySettings = legacy.directory / "audio-volume.txt";
    constexpr std::array<std::uint8_t, 2> value{'7', '3'};
    require(storage::create(legacySettings, value), "Could not prepare legacy preferences");
    require(preferUserFile(currentSettings, legacySettings) == legacySettings &&
                preferUserFile(currentSettings, {}) == currentSettings,
            "A missing public preference or explicit override selected the wrong file");
    require(storage::create(currentSettings, {}) &&
                preferUserFile(currentSettings, legacySettings) == currentSettings,
            "An existing public preference lost precedence over legacy settings");

    require(storage::create(current.directory / ".ant-autosave.lock", {}) &&
                storage::create(legacy.directory / "Manual.Ant", {}) &&
                initialSaveDirectory(current.directory, legacy.directory) == legacy.directory,
            "A lock file hid the legacy save folder");
    for (const auto *name : {"Current.SIM", "Current.CoLoNy", "Current.AnTx"}) {
        const auto save = current.directory / name;
        require(storage::create(save, {}) &&
                    initialSaveDirectory(current.directory, legacy.directory) == current.directory,
                "An existing public save did not select the public save folder");
        storage::remove(save);
    }
    storage::remove(legacy.directory / "Manual.Ant");
    require(initialSaveDirectory(current.directory / "missing", legacy.directory) == legacy.directory,
            "An existing legacy save folder was hidden by a missing public folder");

    const auto chosen = legacy.directory / "prepared data";
    const auto adjacent = current.directory / "adjacent data";
    require(rememberDataDirectory(chosen, current.directory), "Could not save the chosen data location");
    require(startupDataDirectory(adjacent, {}, current.directory) == adjacent,
            "A stored data path overrode an explicit launch path");
    const auto environment = dataEnvironmentDirectory();
    require(startupDataDirectory({}, adjacent, current.directory) ==
                (environment.empty() ? fs::absolute(chosen) : environment),
            "Startup data did not use the remembered folder or explicit environment precedence");
}

void checkNativeStorage() {
    using namespace antcolonysim;
    using Generation = AutosaveGeneration;
    const auto snapshot = [](std::uint8_t turn) {
        const std::array sample{turn};
        const std::array sections{NativeSnapshot::Section{0, sample}};
        return NativeSnapshot::write(sample, sections);
    };
    const Fixture fixture;
    const AutosaveStore store(fixture.directory);
    const auto priorNative = fixture.directory / "Autosave.CoLoNy";
    const auto priorDos = fixture.directory / "Autosave.ANT";
    const auto first = snapshot(1);
    require(isNativeSavePath(priorNative) && !isCurrentNativeSavePath(priorNative) &&
                storage::create(priorNative, first), "Could not prepare the earlier native autosave");
    const DosSimSave dos;
    saveDosSimSave(priorDos, dos);
    require(store.contains(nativeSavePath(fixture.directory / "autosave")) &&
                !store.contains(fixture.directory.parent_path() / "Autosave.antx"),
            "The recovery names were not reserved in the right directory");

    const auto manual = fixture.directory / "New game";
    const auto target = manual.parent_path() / "New game.antx";
    require(nativeSavePath(manual) == target && isCurrentNativeSavePath(target),
            "An unnamed native save did not acquire the .antx extension");
    saveNativeFile(manual, first);
    for (const auto &selection : {target, priorNative, priorDos}) {
        bool rejected{};
        try {
            saveNativeFile(selection, snapshot(9), selection != target);
        } catch (const std::runtime_error &) {
            rejected = true;
        }
        require(rejected, "A native save overwrote a prior format or an unconfirmed target");
    }

    for (std::uint8_t turn = 2; turn <= 5; ++turn)
        require(store.save(snapshot(turn)) == AutosaveResult::Saved, "A native checkpoint could not rotate");
    require(store.path(Generation::Current).filename() == "Autosave.antx" &&
                store.path(Generation::Old).filename() == "Autosave.old.antx" &&
                store.path(Generation::Older).filename() == "Autosave.older.antx" &&
                loadNativeFile(store.path(Generation::Current)) == snapshot(5) &&
                loadNativeFile(store.path(Generation::Old)) == snapshot(4) &&
                loadNativeFile(store.path(Generation::Older)) == snapshot(3),
            "The native .antx checkpoint names or generations were wrong");
    require(loadNativeFile(target) == first && loadNativeFile(priorNative) == first &&
                loadDosSimSave(priorDos) == dos,
            "Native autosave rotation modified a named save or a prior format");
}

void checkDisplayScaleSettings() {
    using antcolonysim::DisplayScaleSettings;
    const Fixture fixture;
    const DisplayScaleSettings settings(fixture.directory);
    require(settings.load() == 0 && !settings.loadWindowedSize() && fs::is_empty(fixture.directory),
            "Missing display settings did not use System and the default window size");

    for (const int choice : DisplayScaleSettings::choices) {
        require(settings.save(choice) && DisplayScaleSettings(fixture.directory).load() == choice,
                "A display scale choice did not persist across settings instances");
    }
    require(!settings.save(110) && !settings.save(-1) && settings.load() == 400,
            "An unsupported scale changed the saved display preference");

    const auto write = [&](const char *name, std::string_view contents) {
        std::ofstream out(fixture.directory / name, std::ios::binary | std::ios::trunc);
        out.write(contents.data(), static_cast<std::streamsize>(contents.size()));
        out.close();
        require(static_cast<bool>(out), "Could not prepare a display settings file");
    };
    for (const std::string_view invalid : {"", "110", "-1", "125 junk", "2147483648"}) {
        write("display-scale.txt", invalid);
        require(settings.load() == 0, "An invalid scale file did not fall back to System");
    }
    write("display-scale.txt", std::string(65, '0'));
    require(settings.load() == 0, "The scale reader accepted an oversized record");
    write("display-scale.txt", " \t150\r\n");
    require(settings.load() == 150, "The scale reader rejected a supported value and CRLF");

    constexpr std::array sizes{std::pair{3840, 2160}, std::pair{1, 65535}, std::pair{65535, 1}};
    for (const auto &[width, height] : sizes) {
        require(settings.saveWindowedSize(width, height) &&
                    DisplayScaleSettings(fixture.directory).loadWindowedSize() == std::pair{width, height},
                "A supported SDL window size did not persist");
    }
    for (const auto &[width, height] : {std::pair{0, 1200}, std::pair{1200, -1},
                                       std::pair{65536, 1200}, std::pair{1200, 65536}}) {
        require(!settings.saveWindowedSize(width, height) &&
                    settings.loadWindowedSize() == sizes.back(),
                "An invalid SDL window size changed the saved dimensions");
    }
    for (const std::string_view invalid : {"1200", "0 1200", "1200 -1", "65536 1200", "1200 65536",
                                           "2147483648 1200", "1200 800 junk"}) {
        write("window-size.txt", invalid);
        require(!settings.loadWindowedSize(), "A corrupted SDL window size was accepted");
    }
    write("window-size.txt", "640 480" + std::string(60, ' '));
    require(!settings.loadWindowedSize() && settings.load() == 150,
            "An oversized SDL window record was accepted or changed the scale preference");
}
} // namespace

void checkPortableStorage() {
    using namespace antcolonysim;
    checkProfileDiscovery();
    checkNativeStorage();
    checkDisplayScaleSettings();
    const Fixture fixture;
    AutosaveStore store(fixture.directory, AutosaveFormat::Dos);
    DosSimSave snapshot;
    for (int turn = 1; turn <= 3; ++turn) {
        snapshot.set("GameTime", turn);
        require(store.save(snapshot) == AutosaveResult::Saved, "The autosave did not publish on this host.");
    }
    require(loadDosSimSave(store.path(AutosaveGeneration::Current)).get("GameTime") == 3 &&
            loadDosSimSave(store.path(AutosaveGeneration::Old)).get("GameTime") == 2 &&
            loadDosSimSave(store.path(AutosaveGeneration::Older)).get("GameTime") == 1,
            "The three autosave generations were not rotated correctly.");
    {
        const storage::DirectoryLock locked(fixture.directory / ".ant-autosave.lock");
        require(locked.acquired() && store.save(snapshot) == AutosaveResult::Busy,
                "A second autosave bypassed the directory lock.");
    }
    const auto named = fixture.directory / "Manual.SIM";
    saveDosSimSave(named, snapshot);
    require(loadDosSimSave(named) == snapshot, "The portable save round-trip changed the DOS payload.");
}

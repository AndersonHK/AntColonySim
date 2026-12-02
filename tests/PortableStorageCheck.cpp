#include "foundation/Autosave.h"
#include "foundation/DosSimSave.h"
#include "platform/SaveFiles.h"
#include "platform/UserDirectories.h"

#include <chrono>
#include <array>
#include <filesystem>
#include <stdexcept>
#include <string>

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
        const auto stage = directory / ".ant-autosave-rotation";
        for (fs::directory_iterator it(stage, error), end; !error && it != end; it.increment(error))
            fs::remove(it->path(), error);
        error.clear();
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
    require(storage::create(current.directory / "Current.SIM", {}) &&
                initialSaveDirectory(current.directory, legacy.directory) == current.directory,
            "An existing public save did not select the public save folder");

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
} // namespace

void checkPortableStorage() {
    using namespace antcolonysim;
    checkProfileDiscovery();
    const Fixture fixture;
    AutosaveStore store(fixture.directory);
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

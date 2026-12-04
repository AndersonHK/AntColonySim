#include "Autosave.h"
#include "NativeSnapshot.h"
#include "SnapshotFiles.h"
#include "DosSimSave.h"

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <Windows.h>

#include <array>
#include <chrono>
#include <fstream>
#include <iterator>
#include <stdexcept>
#include <string>

namespace {

using namespace antcolonysim;
using namespace std::chrono_literals;
namespace fs = std::filesystem;
using Generation = AutosaveGeneration;

class TestDirectory {
  public:
    TestDirectory() {
        const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
        path = fs::temp_directory_path() /
               (L"antcolonysim-autosave-test-" + std::to_wstring(GetCurrentProcessId()) + L"-" +
                std::to_wstring(stamp));
        if (!fs::create_directory(path))
            throw std::runtime_error("Autosave fixture directory already exists");
    }
    ~TestDirectory() {
        std::error_code error;
        const auto rotation = path / L".ant-autosave-rotation";
        for (const auto &entry : fs::directory_iterator(rotation, error))
            fs::remove(entry.path(), error);
        fs::remove(rotation, error);
        for (const auto &entry : fs::directory_iterator(path, error))
            fs::remove(entry.path(), error);
        fs::remove(path, error);
    }
    fs::path path;
};

class ReadLock {
  public:
    ReadLock(const fs::path &path, DWORD share)
        : handle_(
              CreateFileW(path.c_str(), GENERIC_READ, share, nullptr, OPEN_EXISTING, 0, nullptr)) {
        if (handle_ == INVALID_HANDLE_VALUE)
            throw std::runtime_error("Could not acquire an autosave test lock");
    }
    ~ReadLock() {
        CloseHandle(handle_);
    }
    ReadLock(const ReadLock &) = delete;
    ReadLock &operator=(const ReadLock &) = delete;

  private:
    HANDLE handle_;
};

void require(bool condition, const char *reason) {
    if (!condition)
        throw std::runtime_error(reason);
}

template <typename Operation> void requireFailure(Operation operation) {
    try {
        operation();
    } catch (const std::exception &) {
        return;
    }
    throw std::runtime_error("The autosave accepted a locked or invalid input");
}

DosSimSave fixture(std::uint16_t stamp) {
    DosSimSave state;
    state.set("GameTime", stamp);
    state.set("YMapSeeds", stamp, 0);
    return state;
}

void assertSlots(const AutosaveStore &store, std::uint16_t current, std::uint16_t old,
                 std::uint16_t older) {
    constexpr std::array slots{Generation::Current, Generation::Old, Generation::Older};
    const std::array expected{current, old, older};
    for (std::size_t i = 0; i < slots.size(); ++i) {
        const auto file = store.path(slots[i]);
        if (expected[i])
            require(loadDosSimSave(file) == fixture(expected[i]), "Wrong autosave generation");
        else
            require(!fs::exists(file), "Unexpected autosave generation");
    }
}

void writeBytes(const fs::path &path, std::string_view bytes) {
    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    file.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    file.close();
    require(static_cast<bool>(file), "Could not create a test file");
}

std::string readBytes(const fs::path &path) {
    std::ifstream file(path, std::ios::binary);
    require(static_cast<bool>(file), "Could not read a test file");
    return {std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
}

void verifyScheduler() {
    AutosaveScheduler timer;
    require(!timer.advance(119'999ms) && !timer.advance(-3s) && timer.advance(1ms),
            "Autosave interval was early, late or changed by negative time");
    require(!timer.advance(0ms) && timer.advance(6min + 30s) && !timer.advance(89'999ms) &&
                timer.advance(1ms),
            "Autosave did not coalesce a long callback and preserve timing remainder");
    require(!timer.advance(45s), "Timer retained a stale due event");
    timer.reset();
    require(!timer.advance(75s) && timer.advance(45s),
            "Opening a session did not reset autosave time");
    require(timer.advance(std::chrono::milliseconds::max()),
            "Long elapsed input did not remain safe");
}

void verifyRotation() {
    TestDirectory temp;
    const AutosaveStore store(temp.path, AutosaveFormat::Dos);
    const AutosaveStore second(temp.path, AutosaveFormat::Dos);
    const AutosaveStore absent(temp.path / L"absent");
    require(absent.recover() == AutosaveResult::Saved && !fs::exists(absent.directory()),
            "Opening recovery created a directory without autosaves");
    const auto manual = temp.path / L"A manual save.ant";
    saveDosSimSave(manual, fixture(42));
    const auto legacyLock = temp.path / L".autosave.lock";
    const auto legacySave = temp.path / L"Autosave.saj";
    writeBytes(legacyLock, "previous rotation lock");
    writeBytes(legacySave, "previous journal autosave");
    {
        const ReadLock oldInstance(legacyLock, 0);
        require(store.save(fixture(1)) == AutosaveResult::Saved,
                "The previous format's lock blocked the .ANT autosave");
    }
    assertSlots(store, 1, 0, 0);
    require(second.save(fixture(2)) == AutosaveResult::Saved, "Second instance could not autosave");
    assertSlots(store, 2, 1, 0);
    require(store.save(fixture(3)) == AutosaveResult::Saved, "Third autosave failed");
    assertSlots(store, 3, 2, 1);
    require(second.save(fixture(4)) == AutosaveResult::Saved, "Fourth autosave failed");
    assertSlots(store, 4, 3, 2);

    {
        const ReadLock lock(temp.path / L".ant-autosave.lock", 0);
        require(second.save(fixture(5)) == AutosaveResult::Busy &&
                    second.recover() == AutosaveResult::Busy,
                "A second instance bypassed the autosave lock");
    }
    {
        const ReadLock lock(store.path(Generation::Current), FILE_SHARE_READ);
        requireFailure([&] { static_cast<void>(second.save(fixture(5))); });
        assertSlots(store, 4, 3, 2);
    }
    const auto currentSlot = store.path(Generation::Current);
    require(SetFileAttributesW(currentSlot.c_str(), FILE_ATTRIBUTE_READONLY) != 0,
            "Could not mark the test autosave read-only");
    try {
        requireFailure([&] { static_cast<void>(store.save(fixture(5))); });
    } catch (...) {
        SetFileAttributesW(currentSlot.c_str(), FILE_ATTRIBUTE_NORMAL);
        throw;
    }
    require(SetFileAttributesW(currentSlot.c_str(), FILE_ATTRIBUTE_NORMAL) != 0,
            "Could not clear the test read-only attribute");
    assertSlots(store, 4, 3, 2);
    assertSlots(store, 4, 3, 2);

    const auto corrupt = store.path(Generation::Current);
    auto preserved = corrupt;
    preserved += L".invalid";
    writeBytes(preserved, "previous quarantine");
    writeBytes(corrupt, "invalid bytes worth preserving");
    require(store.save(fixture(5)) == AutosaveResult::Saved, "Could not bypass an invalid slot");
    assertSlots(store, 5, 3, 2);
    auto preservedSecond = corrupt;
    preservedSecond += L".1.invalid";
    require(readBytes(preserved) == "previous quarantine" &&
                readBytes(preservedSecond) == "invalid bytes worth preserving" &&
                readBytes(legacySave) == "previous journal autosave" &&
                loadDosSimSave(manual) == fixture(42),
            "Autosave clobbered a prior quarantine or a named manual save");
}

void verifyInterruptedRotation() {
    TestDirectory temp;
    const AutosaveStore store(temp.path, AutosaveFormat::Dos);
    for (const auto seed : {std::uint16_t{10}, std::uint16_t{11}, std::uint16_t{12}})
        require(store.save(fixture(seed)) == AutosaveResult::Saved,
                "Could not seed the crash fixture");
    const auto stage = temp.path / L".ant-autosave-rotation";

    // A crash before the ready marker leaves an unpublished save with no claim on the slots.
    saveDosSimSave(stage / L"incoming.ant", fixture(99));
    require(store.recover() == AutosaveResult::Saved, "Unprepared stage blocked recovery");
    assertSlots(store, 12, 11, 10);
    require(store.save(fixture(13)) == AutosaveResult::Saved,
            "Next save could not discard an unprepared stage");
    assertSlots(store, 13, 12, 11);

    // Emulate process termination after replacing the two older public paths.
    saveDosSimSave(stage / L"incoming.ant", fixture(14));
    saveDosSimSave(stage / L"before-current.ant", fixture(13));
    saveDosSimSave(stage / L"before-old.ant", fixture(12));
    saveDosSimSave(stage / L"before-older.ant", fixture(11));
    writeBytes(stage / L"ready", std::string_view{"ANTAUTO\x01\x07", 9});
    saveDosSimSave(store.path(Generation::Older), fixture(12));
    saveDosSimSave(store.path(Generation::Old), fixture(13));
    assertSlots(store, 13, 13, 12);
    {
        const ReadLock lock(store.path(Generation::Current), FILE_SHARE_READ);
        requireFailure([&] { static_cast<void>(store.recover()); });
        require(loadDosSimSave(stage / L"before-older.ant") == fixture(11),
                "Blocked recovery discarded the prior valid oldest snapshot");
    }
    const AutosaveStore reopened(temp.path, AutosaveFormat::Dos);
    require(reopened.recover() == AutosaveResult::Saved, "Pending rotation did not recover");
    assertSlots(reopened, 14, 13, 12);
    require(fs::is_empty(stage) && reopened.recover() == AutosaveResult::Saved,
            "Recovery left a pending plan or could not be repeated");
    assertSlots(reopened, 14, 13, 12);
}

} // namespace

void checkAutosave() {
    verifyScheduler();
    verifyRotation();
    TestDirectory temp;
    const AutosaveStore native(temp.path);
    const std::array<std::uint8_t, 1> marker{7};
    const std::array sections{NativeSnapshot::Section{0, marker}};
    const auto snapshot = NativeSnapshot::write(marker, sections);
    require(native.save(snapshot) == AutosaveResult::Saved && native.save(snapshot) == AutosaveResult::Saved &&
                loadNativeFile(native.path(Generation::Old)) == snapshot, "Native autosave rotation lost a snapshot");
    verifyInterruptedRotation();
}

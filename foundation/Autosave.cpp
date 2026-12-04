#include "Autosave.h"

#include "DosSimSave.h"
#include "NativeSnapshot.h"
#include "SnapshotFiles.h"

#include "../platform/SaveFiles.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <optional>
#include <stdexcept>
#include <string>
#include <system_error>

namespace antcolonysim {
namespace {

namespace fs = std::filesystem;
constexpr std::array generations{AutosaveGeneration::Current, AutosaveGeneration::Old,
                                 AutosaveGeneration::Older};
constexpr std::array<const char *, 3> filenames{"Autosave.ant", "Autosave.old.ant",
                                                   "Autosave.older.ant"};
constexpr std::array<const char *, 3> snapshots{"before-current.ant", "before-old.ant",
                                                   "before-older.ant"};
constexpr std::array<const char *, 3> nativeFilenames{"Autosave.antx", "Autosave.old.antx", "Autosave.older.antx"};
constexpr auto dosLockName = ".ant-autosave.lock";
constexpr auto nativeLockName = ".antx-autosave.lock";
constexpr auto dosStageName = ".ant-autosave-rotation";
constexpr auto nativeStageName = ".antx-autosave-rotation";
constexpr auto newest = "incoming.ant";
constexpr auto ready = "ready";
constexpr auto temporaryPlan = "ready.tmp";
constexpr auto completedPlan = "complete";
constexpr auto publishing = "publishing.ant";
constexpr std::array<std::uint8_t, 8> planId{'A', 'N', 'T', 'A', 'U', 'T', 'O', 1};
using Plan = std::array<std::uint8_t, planId.size() + 1>;

bool regularFile(const fs::path &path) {
    const auto kind = storage::kind(path);
    if (kind == storage::PathKind::Missing) return false;
    if (kind != storage::PathKind::File)
        throw std::runtime_error("An autosave slot must be a regular file.");
    return true;
}

bool regularStage(const fs::path &stage) {
    const auto kind = storage::kind(stage);
    if (kind == storage::PathKind::Missing) return false;
    if (kind != storage::PathKind::Directory)
        throw std::runtime_error("The autosave staging directory is invalid.");
    return true;
}

void removeFile(const fs::path &path) {
    if (regularFile(path)) storage::remove(path);
}

void preflightSlots(const AutosaveStore &store) {
    for (const auto generation : generations) {
        const auto path = store.path(generation);
        if (regularFile(path)) storage::checkReplaceable(path);
    }
}

using Bytes = std::vector<std::uint8_t>;

Bytes loadSnapshot(const fs::path &path, const AutosaveStore &store) {
    if (store.native()) return loadNativeFile(path);
    const auto dos = loadDosSimSave(path);
    return {dos.bytes().begin(), dos.bytes().end()};
}

std::optional<Bytes> readSlot(const fs::path &path, const AutosaveStore &store) {
    if (!regularFile(path))
        return std::nullopt;
    try {
        return loadSnapshot(path, store);
    } catch (const std::system_error &) {
        throw;
    } catch (const UnsupportedSnapshotVersion &) {
        throw; // A newer checkpoint must remain available to its owning version.
    } catch (const std::runtime_error &) {
        // Quarantine a readable slot whose stored data fails validation.
        return std::nullopt;
    }
}

void quarantine(const fs::path &path) {
    for (unsigned i = 0; i < 128; ++i) {
        auto target = path;
        target += i ? "." + std::to_string(i) + ".invalid" : ".invalid";
        if (storage::publish(path, target, false)) return;
    }
    throw std::runtime_error("Could not reserve a name for an invalid autosave slot.");
}

void cleanUnpreparedStage(const fs::path &stage) {
    removeFile(stage / newest);
    removeFile(stage / temporaryPlan);
    removeFile(stage / completedPlan);
    removeFile(stage / publishing);
    for (const auto name : snapshots)
        removeFile(stage / name);
    for (const auto &entry : fs::directory_iterator(stage)) {
        const auto name = entry.path().filename().u8string();
        if ((name.starts_with(u8".dos-save-") || name.starts_with(u8".save-")) &&
            entry.path().extension() == ".tmp")
            removeFile(entry.path());
    }
}

void sealStage(const fs::path &stage, std::uint8_t mask) {
    const auto temp = stage / temporaryPlan;
    Plan plan{};
    std::ranges::copy(planId, plan.begin());
    plan.back() = mask;
    if (!storage::create(temp, plan) || !storage::publish(temp, stage / ready, false))
        throw std::runtime_error("An autosave rotation plan already exists.");
}

std::uint8_t readPlan(const fs::path &path) {
    std::array<std::uint8_t, planId.size() + 2> bytes{};
    const auto count = storage::read(path, bytes);
    if (count != planId.size() + 1 || !std::equal(planId.begin(), planId.end(), bytes.begin()) ||
        bytes[planId.size()] >= (1u << snapshots.size()))
        throw std::runtime_error("The pending autosave rotation plan is invalid.");
    return bytes[planId.size()];
}

Bytes readPrepared(const fs::path &path, const AutosaveStore &store) {
    if (!regularFile(path))
        throw std::runtime_error("A prepared autosave snapshot is missing.");
    return loadSnapshot(path, store);
}

void publishSlot(const fs::path &path, const fs::path &stage, const Bytes *snapshot, const AutosaveStore &store) {
    if (regularFile(path) && !readSlot(path, store))
        quarantine(path);
    if (!snapshot) {
        removeFile(path);
        return;
    }
    const auto temp = stage / publishing;
    removeFile(temp);
    storage::writeAtomic(temp, *snapshot);
    if (!storage::publish(temp, path, regularFile(path)))
        throw std::runtime_error("An autosave generation was created during rotation.");
}

void recoverLocked(const AutosaveStore &store, const fs::path &stage) {
    if (!regularStage(stage) || !regularFile(stage / ready))
        return;
    const auto mask = readPlan(stage / ready);
    (void)readPrepared(stage / newest, store);
    std::array<const char *, generations.size()> publish{newest};
    std::size_t next = 1;
    for (std::size_t i = 0; i < snapshots.size(); ++i) {
        if (!(mask & (1u << i)))
            continue;
        (void)readPrepared(stage / snapshots[i], store);
        if (next < publish.size())
            publish[next++] = snapshots[i];
    }

    // Every source remains staged until the final public generation has been replaced.
    preflightSlots(store);
    for (std::size_t i = publish.size(); i-- > 0;) {
        if (publish[i]) {
            const auto bytes = readPrepared(stage / publish[i], store);
            publishSlot(store.path(generations[i]), stage, &bytes, store);
        } else {
            publishSlot(store.path(generations[i]), stage, nullptr, store);
        }
    }
    if (!storage::publish(stage / ready, stage / completedPlan, false))
        throw std::runtime_error("The completed autosave plan already exists.");
    cleanUnpreparedStage(stage);
}

} // namespace

bool AutosaveScheduler::advance(std::chrono::milliseconds elapsed) noexcept {
    if (elapsed <= std::chrono::milliseconds::zero())
        return false;
    const bool wholeInterval = elapsed >= interval;
    elapsed_ += elapsed % interval;
    const bool due = wholeInterval || elapsed_ >= interval;
    elapsed_ %= interval;
    return due;
}

AutosaveStore::AutosaveStore(fs::path directory, AutosaveFormat format) : directory_(fs::absolute(directory)), format_(format) {}

fs::path AutosaveStore::path(AutosaveGeneration generation) const {
    return directory_ / (native() ? nativeFilenames : filenames).at(static_cast<std::size_t>(generation));
}

bool AutosaveStore::contains(const fs::path &file) const {
    if (!file.has_filename()) return false;
    std::error_code error;
    const auto absolute = fs::absolute(file, error);
    if (error || !fs::equivalent(absolute.parent_path(), directory_, error)) return false;
    const auto filename = file.filename().native();
    const auto fold = [](fs::path::value_type letter) {
        return letter >= 'A' && letter <= 'Z' ? static_cast<fs::path::value_type>(letter + 'a' - 'A') : letter;
    };
    for (const auto generation : generations) {
        const auto checkpoint = path(generation);
        if (std::ranges::equal(filename, checkpoint.filename().native(), {}, fold, fold) ||
            fs::equivalent(absolute, checkpoint, error))
            return true;
    }
    return false;
}

AutosaveResult AutosaveStore::save(const DosSimSave &snapshot) const {
    if (native()) throw std::logic_error("Cannot rotate a DOS snapshot into native autosaves.");
    return save(snapshot.bytes());
}

AutosaveResult AutosaveStore::save(std::span<const std::uint8_t> snapshot) const {
    if (native()) (void)NativeSnapshot::read(snapshot);
    else (void)DosSimSave::fromBytes(snapshot);
    fs::create_directories(directory_);
    const storage::DirectoryLock lock(directory_ / (native() ? nativeLockName : dosLockName));
    if (!lock.acquired())
        return AutosaveResult::Busy;
    const auto stage = directory_ / (native() ? nativeStageName : dosStageName);
    recoverLocked(*this, stage);
    preflightSlots(*this);
    if (!regularStage(stage))
        fs::create_directory(stage);
    cleanUnpreparedStage(stage);
    storage::writeAtomic(stage / newest, snapshot);

    std::uint8_t mask = 0;
    for (std::size_t i = 0; i < generations.size(); ++i) {
        if (const auto prior = readSlot(path(generations[i]), *this)) {
            storage::writeAtomic(stage / snapshots[i], *prior);
            mask = static_cast<std::uint8_t>(mask | (1u << i));
        }
    }
    sealStage(stage, mask);
    recoverLocked(*this, stage);
    return AutosaveResult::Saved;
}

AutosaveResult AutosaveStore::recover() const {
    if (storage::kind(directory_) == storage::PathKind::Missing)
        return AutosaveResult::Saved;
    const storage::DirectoryLock lock(directory_ / (native() ? nativeLockName : dosLockName));
    if (!lock.acquired())
        return AutosaveResult::Busy;
    recoverLocked(*this, directory_ / (native() ? nativeStageName : dosStageName));
    return AutosaveResult::Saved;
}

} // namespace antcolonysim

#include "YardFixture.h"
#include "GameAudio.h"
#include "GameDesktop.h"
#include "Resources.h"
#include "SnapshotFiles.h"
#include "platform/SaveFiles.h"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <iomanip>
#include <iostream>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <psapi.h>
#elif defined(__linux__)
#include <fstream>
#include <unistd.h>
#elif defined(__APPLE__)
#include <mach/mach.h>
#endif

namespace {
using namespace antcolonysim;
using namespace antcolonysim::headless;
using namespace std::chrono_literals;
using Clock = std::chrono::steady_clock;
namespace fs = std::filesystem;

enum class Workload { Sparse, Mature, Contested };

class ScratchSave {
  public:
    ScratchSave() {
        const auto nonce = Clock::now().time_since_epoch().count();
        const auto directory = fs::temp_directory_path() /
            ("antcolonysim-save-benchmark-" + std::to_string(storage::processId()) + '-' + std::to_string(nonce));
        file = nativeSavePath(directory / "sample");
        require(fs::create_directory(directory), "Could not reserve a native save benchmark directory");
    }

    ~ScratchSave() {
        std::error_code error;
        fs::remove(file, error);
        fs::remove(file.parent_path(), error);
    }

    fs::path file;
};

struct YardOccupancy {
    unsigned occupied{}, contested{};
    unsigned blackAdults{}, redAdults{};
};

YardOccupancy occupancy(const QuickGame &game) {
    YardOccupancy result;
    for (int y = 0; y < YardCampaign::height; ++y) {
        for (int x = 0; x < YardCampaign::width; ++x) {
            const auto &site = game.yard().patch(x, y);
            result.occupied += site.black > 0 || site.red > 0;
            result.contested += site.black > 0 && site.red > 0;
            result.blackAdults += static_cast<unsigned>(site.black);
            result.redAdults += static_cast<unsigned>(site.red);
        }
    }
    return result;
}

double milliseconds(Clock::duration elapsed) {
    return std::chrono::duration<double, std::milli>(elapsed).count();
}

std::optional<std::uint64_t> residentBytes() {
#ifdef _WIN32
    PROCESS_MEMORY_COUNTERS counters{};
    if (K32GetProcessMemoryInfo(GetCurrentProcess(), &counters, sizeof(counters)))
        return static_cast<std::uint64_t>(counters.WorkingSetSize);
#elif defined(__linux__)
    std::ifstream stats("/proc/self/statm");
    std::uint64_t virtualPages{}, residentPages{};
    const auto pageSize = sysconf(_SC_PAGESIZE);
    if (pageSize > 0 && (stats >> virtualPages >> residentPages))
        return residentPages * static_cast<std::uint64_t>(pageSize);
#elif defined(__APPLE__)
    mach_task_basic_info_data_t info{};
    mach_msg_type_number_t count = MACH_TASK_BASIC_INFO_COUNT;
    if (task_info(mach_task_self(), MACH_TASK_BASIC_INFO, reinterpret_cast<task_info_t>(&info), &count) == KERN_SUCCESS)
        return static_cast<std::uint64_t>(info.resident_size);
#endif
    return {};
}

void printMemory(std::string_view label, std::optional<std::uint64_t> bytes) {
    std::cout << ' ' << label << '=';
    if (bytes)
        std::cout << *bytes;
    else
        std::cout << "unavailable";
}

double percentile(const std::vector<double> &sorted, unsigned percent) {
    // Nearest-rank percentiles remain actual observed samples.
    const auto rank = (static_cast<std::uint64_t>(sorted.size()) * percent + 99) / 100;
    return sorted[static_cast<std::size_t>(rank - 1)];
}

std::unique_ptr<QuickGame> createGame(const Resources &resources, Workload workload, std::size_t workers) {
    if (workload == Workload::Sparse)
        return foundCampaign(resources, workers);
    const bool contested = workload == Workload::Contested;
    auto game = QuickGame::fromDos(resources, populatedYard(resources, contested), workers);
    if (contested) {
        prepareContestedColonies(*game);
        require(game->transferPatch(firstContested.x, firstContested.y),
                "Benchmark could not select a populated contested patch");
    }
    return game;
}

void measure(const Resources &resources, std::string_view name, Workload workload,
             unsigned ticks, std::size_t workers) {
    const auto baseMemory = residentBytes();
    const auto game = createGame(resources, workload, workers);
    const auto initialMemory = residentBytes();
    const auto initialOccupancy = occupancy(*game);
    game->setPatchProfiling(true);
    std::vector<double> tickTimes;
    tickTimes.reserve(ticks);
    double totalMilliseconds = 0;
    std::size_t mostPatches = 0;
    std::chrono::nanoseconds slowest{};
    GridPoint slowestPatch{};
    std::uint64_t slowestTick = 0;
    const auto firstTick = game->turns();
    for (unsigned i = 0; i < ticks; ++i) {
        const auto start = Clock::now();
        game->update(tickLength);
        const auto elapsed = milliseconds(Clock::now() - start);
        require(game->turns() == firstTick + i + 1, "Benchmark campaign ended before the requested tick");
        tickTimes.push_back(elapsed);
        totalMilliseconds += elapsed;
        const auto patches = game->lastPatchTimings();
        mostPatches = std::max(mostPatches, patches.size());
        for (const auto &patch : patches) {
            if (patch.elapsed > slowest) {
                slowest = patch.elapsed;
                slowestPatch = patch.patch;
                slowestTick = game->turns();
            }
        }
    }
    const auto postTickMemory = residentBytes();
    const auto finalOccupancy = occupancy(*game);
    require(mostPatches > 0 && slowestTick > 0, "Benchmark received no live patch timings");
    const auto patchCount = game->lastPatchTimings().size();
    game->setPatchProfiling(false);
    std::ranges::sort(tickTimes);

    constexpr unsigned saveSamples = 5;
    const ScratchSave scratch;
    std::vector<double> encodeTimes, writeTimes, readTimes, restoreTimes;
    std::uint64_t stateHash = 0;
    std::size_t saveBytes = 0;
    for (unsigned sample = 0; sample < saveSamples; ++sample) {
        auto start = Clock::now();
        const auto saved = game->toNative();
        encodeTimes.push_back(milliseconds(Clock::now() - start));
        start = Clock::now();
        saveNativeFile(scratch.file, saved);
        writeTimes.push_back(milliseconds(Clock::now() - start));
        start = Clock::now();
        const auto loaded = loadNativeFile(scratch.file);
        readTimes.push_back(milliseconds(Clock::now() - start));
        start = Clock::now();
        const auto restored = QuickGame::fromNative(resources, loaded, workers);
        restoreTimes.push_back(milliseconds(Clock::now() - start));
        require(loaded == saved, "Benchmark save readback changed the encoded native state");
        require(restored->turns() == game->turns(), "Benchmark restore changed the committed tick");
        saveBytes = saved.size();
        stateHash = snapshotHash(saved);
    }
    std::ranges::sort(encodeTimes);
    std::ranges::sort(writeTimes);
    std::ranges::sort(readTimes);
    std::ranges::sort(restoreTimes);

    std::cout << std::fixed << std::setprecision(3) << "workload=" << name << " seed=" << campaignSeed
              << " requested_workers=" << workers << " ticks=" << ticks << " scheduled_patches=" << patchCount
              << " max_scheduled_patches=" << mostPatches << " occupied_initial=" << initialOccupancy.occupied
              << " contested_initial=" << initialOccupancy.contested << " occupied_final=" << finalOccupancy.occupied
              << " contested_final=" << finalOccupancy.contested
              << " tick_p50_ms=" << percentile(tickTimes, 50) << " tick_p95_ms=" << percentile(tickTimes, 95)
              << " tick_p99_ms=" << percentile(tickTimes, 99) << " tick_max_ms=" << tickTimes.back()
              << " ticks_per_second=" << (totalMilliseconds > 0 ? ticks * 1000.0 / totalMilliseconds : 0)
              << " slowest_patch_x=" << slowestPatch.x << " slowest_patch_y=" << slowestPatch.y
              << " slowest_patch_tick=" << slowestTick << " slowest_patch_ms=" << milliseconds(slowest)
              << " snapshot_bytes=" << saveBytes << " snapshot_samples=" << saveSamples
              << " snapshot_encode_p50_ms=" << percentile(encodeTimes, 50)
              << " snapshot_encode_max_ms=" << encodeTimes.back()
              << " snapshot_write_p50_ms=" << percentile(writeTimes, 50)
              << " snapshot_read_p50_ms=" << percentile(readTimes, 50)
              << " snapshot_restore_p50_ms=" << percentile(restoreTimes, 50)
              << " snapshot_restore_max_ms=" << restoreTimes.back()
              << " final_fnv64=" << std::hex << stateHash << std::dec;
    printMemory("rss_before_bytes", baseMemory);
    printMemory("rss_initialized_bytes", initialMemory);
    printMemory("rss_after_ticks_bytes", postTickMemory);
    std::cout << '\n';
}

void measureSavedTicks(const Resources &resources, std::span<const std::uint8_t> saved, unsigned ticks,
                       std::size_t workers) {
    const auto game = QuickGame::fromNative(resources, saved, workers);
    require(game->mode() == GameMode::Full, "The save benchmark requires a Full Game snapshot");
    require(game->outcome() == CampaignOutcome::InProgress, "The saved campaign has already ended");
    const auto initial = occupancy(*game);
    const auto firstTurn = game->turns();
    std::vector<double> tickTimes;
    tickTimes.reserve(ticks);
    double totalMilliseconds = 0;
    for (unsigned i = 0; i < ticks && game->outcome() == CampaignOutcome::InProgress; ++i) {
        const auto start = Clock::now();
        game->update(tickLength);
        const auto elapsed = milliseconds(Clock::now() - start);
        require(game->turns() == firstTurn + i + 1, "The benchmark update did not commit exactly one tick");
        tickTimes.push_back(elapsed);
        totalMilliseconds += elapsed;
    }
    std::ranges::sort(tickTimes);
    const auto final = occupancy(*game);
    const auto workersUsed = std::min(PatchExecutor{workers}.workerCount(), YardCampaign::patchCount);
    std::cout << std::fixed << std::setprecision(3) << "phase=simulation"
              << " workers=" << workersUsed << " initial_turn=" << firstTurn
              << " ticks=" << tickTimes.size() << " requested_ticks=" << ticks
              << " scheduled_patches=" << YardCampaign::patchCount
              << " occupied_initial=" << initial.occupied << " contested_initial=" << initial.contested
              << " black_adults_initial=" << initial.blackAdults << " red_adults_initial=" << initial.redAdults
              << " occupied_final=" << final.occupied << " contested_final=" << final.contested
              << " black_adults_final=" << final.blackAdults << " red_adults_final=" << final.redAdults
              << " tick_p50_ms=" << percentile(tickTimes, 50) << " tick_p95_ms=" << percentile(tickTimes, 95)
              << " tick_p99_ms=" << percentile(tickTimes, 99) << " tick_max_ms=" << tickTimes.back()
              << " ticks_per_second=" << (static_cast<double>(tickTimes.size()) * 1000.0 / totalMilliseconds)
              << " final_fnv64=" << std::hex << snapshotHash(game->toNative()) << std::dec << std::endl;
}

void selectUltra(GameDesktop &desktop, QuickGame &game) {
    if (desktop.speedFactor() == 0)
        require(desktop.key(game, 32), "Could not unpause the saved campaign");
    if (desktop.speedFactor() == 12)
        return;
    // The first row of Speed is Pause. Up wraps to the last row, Ultra.
    require(desktop.openMenu(L'S') && desktop.key(game, 38) && desktop.key(game, 13) &&
                desktop.speedFactor() == 12,
            "Could not select Ultra in the Speed menu");
}

void advanceSavedDesktop(GameDesktop &desktop, QuickGame &game, GameAudio &audio,
                         std::chrono::milliseconds elapsed, std::chrono::milliseconds wallTime,
                         Clock::time_point now, unsigned &suspendedFrames, unsigned &snapshots) {
    const auto priorTurn = game.turns();
    const auto before = game.yellow();
    const bool animating = desktop.advancePresentation(game, elapsed, now);
    if (animating) {
        ++suspendedFrames;
    } else {
        const auto step = game.update(desktop.simulationElapsed(elapsed), true);
        if (step == Nest::StepResult::Digging || step == Nest::StepResult::Dug)
            audio.effect(SoundEffect::Dig, desktop.soundEnabled());
        else if (step == Nest::StepResult::Rejected)
            audio.effect(SoundEffect::Reject, desktop.soundEnabled());
        else if (step == Nest::StepResult::FoodHandled)
            audio.effect(SoundEffect::Food, desktop.soundEnabled());
    }
    if (before.underground != game.yellow().underground)
        audio.travel();
    desktop.observe(game);
    audio.update(std::min(elapsed, 250ms), wallTime, &game, desktop, false);
    if (animating || game.turns() != priorTurn) {
        static_cast<void>(desktop.snapshot(game));
        ++snapshots;
    }
}

void measureSavedDesktop(const Resources &resources, std::span<const std::uint8_t> saved, unsigned ticks,
                         std::size_t workers) {
    std::vector<std::uint8_t> options;
    const auto game = QuickGame::fromNative(resources, saved, workers, &options);
    GameDesktop desktop(resources, PcmPlayer::defaultVolumePercent);
    desktop.begin(*game, true);
    desktop.applyNativeOptions(*game, options);
    selectUltra(desktop, *game);
    const auto ultraScale = static_cast<double>(desktop.simulationElapsed(250ms).count()) / 250.0;
    const auto tickBudget = static_cast<double>(tickLength.count()) / ultraScale;
    const auto duration = std::chrono::ceil<std::chrono::milliseconds>(
        std::chrono::duration<double, std::milli>(ticks * tickBudget));
    GameAudio audio(resources, AudioOutput::Offline);
    audio.beginSession(*game);
    static_cast<void>(desktop.snapshot(*game));

    constexpr auto timerInterval = 16ms;
    const auto start = Clock::now();
    auto previous = start;
    const auto stop = start + duration;
    auto next = start + timerInterval;
    const auto initialTurn = game->turns();
    std::vector<double> frameTimes;
    unsigned cappedFrames = 0, suspendedFrames = 0, slowFrames = 0, snapshots = 0;
    while (previous < stop && game->outcome() == CampaignOutcome::InProgress) {
        std::this_thread::sleep_until(std::min(stop, next));
        const auto now = Clock::now();
        const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(now - previous);
        previous += elapsed;
        cappedFrames += elapsed > 250ms;
        advanceSavedDesktop(desktop, *game, audio, elapsed,
                            std::chrono::duration_cast<std::chrono::milliseconds>(now - start), now,
                            suspendedFrames, snapshots);
        const auto frameTime = Clock::now() - now;
        frameTimes.push_back(milliseconds(frameTime));
        slowFrames += frameTime > timerInterval;
        if (now >= stop)
            break;
        next += ((now - next) / timerInterval + 1) * timerInterval;
    }
    const auto wallMilliseconds = milliseconds(Clock::now() - start);
    const auto audioDrain = Clock::now();
    require(audio.waitIdle(5s), "The offline audio worker failed to drain");
    const auto audioDrainMs = milliseconds(Clock::now() - audioDrain);
    require(audio.player().deviceOpenAttempts() == 0, "The benchmark attempted to open an audio device");
    const auto committed = game->turns() - initialTurn;
    const auto sustained = static_cast<double>(committed) * 1000.0 / wallMilliseconds;
    std::ranges::sort(frameTimes);
    std::cout << "phase=desktop_ultra"
              << " target_ticks_per_second=" << 1000.0 / tickBudget << " tick_budget_ms=" << tickBudget
              << " target_duration_ms=" << duration.count() << " wall_ms=" << wallMilliseconds
              << " ticks=" << committed << " ticks_per_second=" << sustained
              << " effective_speed=" << sustained * static_cast<double>(tickLength.count()) / 1000.0
              << " frames=" << frameTimes.size() << " snapshots=" << snapshots
              << " desktop_width=" << desktop.width() << " desktop_height=" << desktop.height()
              << " frame_p50_ms=" << percentile(frameTimes, 50) << " frame_p95_ms=" << percentile(frameTimes, 95)
              << " frame_p99_ms=" << percentile(frameTimes, 99) << " frame_max_ms=" << frameTimes.back()
              << " frames_over_16ms=" << slowFrames << " clamped_timer_updates=" << cappedFrames
              << " suspended_updates=" << suspendedFrames << " campaign_ended="
              << (game->outcome() != CampaignOutcome::InProgress)
              << " audio_music=" << desktop.musicEnabled() << " audio_effects=" << desktop.soundEnabled()
              << " audio_clock_frames=" << audio.player().offlineSampleCursor()
              << " audio_mixed_frames=" << audio.mixedFrames() << " audio_drain_ms=" << audioDrainMs
              << " audio_device_opens=" << audio.player().deviceOpenAttempts() << '\n';
}

} // namespace

void benchmarkNativeSession(const antcolonysim::Resources &resources, unsigned ticks, std::size_t workers) {
    require(ticks > 0 && workers > 0, "Benchmark ticks and workers must be positive");
    measure(resources, "sparse", Workload::Sparse, ticks, workers);
    measure(resources, "mature", Workload::Mature, ticks, workers);
    measure(resources, "contested", Workload::Contested, ticks, workers);
}

void benchmarkSavedSession(const antcolonysim::Resources &resources, const fs::path &path,
                           unsigned ticks, std::size_t workers) {
    require(ticks > 0, "Benchmark ticks must be positive");
    require(isNativeSavePath(path), "Choose an .antx save for the benchmark");
    const auto saved = loadNativeFile(path);
    measureSavedTicks(resources, saved, ticks, workers);
    measureSavedDesktop(resources, saved, ticks, workers);
}

#include "DosSimSave.h"
#include "QuickGame.h"
#include "Resources.h"

#include <algorithm>
#include <chrono>
#include <iomanip>
#include <iostream>
#include <limits>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

#ifdef ANTCOLONYSIM_ARCH_BENCHMARK
std::uint64_t benchmarkPatchTransferFixture(unsigned workers, unsigned repetitions);
#endif

namespace {
using namespace antcolonysim;
using namespace std::chrono_literals;
using Clock = std::chrono::steady_clock;

unsigned count(const wchar_t *argument) {
    const std::wstring input(argument);
    std::size_t parsed{};
    const auto value = std::stoul(input, &parsed);
    if (parsed != input.size() || !value || value > std::numeric_limits<unsigned>::max())
        throw std::invalid_argument("A positive benchmark count is required");
    return static_cast<unsigned>(value);
}

double elapsed(Clock::time_point start) {
    return std::chrono::duration<double, std::milli>(Clock::now() - start).count();
}

void report(std::string_view metric, std::vector<double> samples, unsigned operations) {
    std::ranges::sort(samples);
    const auto middle = samples.size() / 2;
    const auto median = samples.size() % 2 ? samples[middle]
                                          : (samples[middle - 1] + samples[middle]) / 2;
    const auto p95 = samples.size() - 1 - samples.size() / 20;
    std::cout << metric << " median_ms=" << median << " p95_ms=" << samples[p95]
              << " max_ms=" << samples.back()
              << " operations=" << operations << " per_second=" << operations * 1000.0 / median
              << '\n';
}

std::uint64_t hash(const DosSimSave &save) {
    std::uint64_t value = 14695981039346656037ull;
    for (const auto byte : save.bytes())
        value = (value ^ byte) * 1099511628211ull;
    return value;
}

void turns(QuickGame &game, unsigned total, unsigned batch, std::vector<double> *updates = nullptr) {
    const auto first = game.turns();
    for (unsigned remaining = total; remaining;) {
        const auto next = std::min(remaining, batch);
        if (updates && next == batch) {
            const auto start = Clock::now();
            game.update(125ms * next);
            updates->push_back(elapsed(start));
        } else {
            game.update(125ms * next);
        }
        remaining -= next;
    }
    if (game.turns() - first != total)
        throw std::runtime_error("The game ended during the benchmark. Use an earlier save or fewer turns.");
}

void measure(const Resources &resources, const std::filesystem::path &file,
             unsigned repeat, unsigned total) {
    std::vector<double> loads;
    for (unsigned i = 0; i < repeat; ++i) {
        const auto start = Clock::now();
        const auto loaded = QuickGame::fromDos(resources, loadDosSimSave(file));
        if (loaded->mode() != GameMode::Quick)
            throw std::runtime_error("Use a Quick Game save for the legacy benchmark");
        loads.push_back(elapsed(start));
    }
    report("read_and_restore", std::move(loads), 1);

    const auto saved = loadDosSimSave(file);
    std::optional<std::uint64_t> expected;
    // Ultra advances 6 times wall time. A clamped 250 ms host frame issues 12 turns.
    for (const unsigned batch : {1u, 12u}) {
        std::vector<double> times;
        std::vector<double> updates;
        if (batch > 1)
            updates.reserve(static_cast<std::size_t>(total / batch) * repeat);
        for (unsigned i = 0; i < repeat; ++i) {
            const auto game = QuickGame::fromDos(resources, saved);
            const auto start = Clock::now();
            turns(*game, total, batch, batch > 1 ? &updates : nullptr);
            times.push_back(elapsed(start));
            const auto state = hash(game->toDos());
            if (expected && state != *expected)
                throw std::runtime_error("Elapsed-time grouping changed the committed DOS state");
            expected = state;
        }
        report(batch == 1 ? "one_turn_per_call" : "ultra_max_batch", std::move(times), total);
        if (!updates.empty())
            report("ultra_single_full_batch", std::move(updates), batch);
    }
    std::cout << "committed_ant_fnv64=" << std::hex << *expected << std::dec << '\n';
}

#ifdef ANTCOLONYSIM_ARCH_BENCHMARK
void architecture(unsigned repeat, unsigned fixtures) {
    std::optional<std::uint64_t> expected;
    for (const unsigned workers : {1u, 2u, 4u}) {
        std::vector<double> times;
        for (unsigned i = 0; i < repeat; ++i) {
            const auto start = Clock::now();
            const auto state = benchmarkPatchTransferFixture(workers, fixtures);
            times.push_back(elapsed(start));
            if (expected && state != *expected)
                throw std::runtime_error("A scheduler benchmark changed the committed fixture state");
            expected = state;
        }
        report("transfer_fixture_workers_" + std::to_string(workers), std::move(times), fixtures);
    }
    std::cout << "fixture_fnv64=" << std::hex << *expected << std::dec << '\n';
}
#endif
} // namespace

int wmain(int argc, wchar_t **argv) try {
    std::cout << std::fixed << std::setprecision(3);
#ifdef ANTCOLONYSIM_ARCH_BENCHMARK
    if (argc == 4 && std::wstring_view(argv[1]) == L"architecture") {
        architecture(count(argv[2]), count(argv[3]));
        return 0;
    }
#endif
    if (argc == 5 && std::wstring_view(argv[1]) == L"prepare") {
        const Resources resources(argv[2]);
        QuickGame game(resources, 14161);
        turns(game, count(argv[4]), 1);
        saveDosSimSave(argv[3], game.toDos());
        return 0;
    }
    if (argc == 6 && std::wstring_view(argv[1]) == L"measure") {
        const Resources resources(argv[2]);
        measure(resources, argv[3], count(argv[4]), count(argv[5]));
        return 0;
    }
    throw std::invalid_argument("Expected prepare <data> <save> <turns>, measure <data> <save> <samples> <turns>, or architecture <samples> <fixtures>");
} catch (const std::exception &error) {
    std::cerr << error.what() << '\n';
    return 1;
}

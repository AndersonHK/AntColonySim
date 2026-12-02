#include "../foundation/PatchSeeds.h"
#include "../foundation/DosSimSave.h"
#include "../foundation/Scenario.h"

#include <array>
#include <limits>
#include <stdexcept>

namespace {

void require(bool condition, const char *description) {
    if (!condition)
        throw std::runtime_error(description);
}

std::uint64_t seedChecksum(std::span<const std::uint16_t> seeds) {
    std::uint64_t hash = 14695981039346656037ULL;
    for (const auto seed : seeds) {
        hash = (hash ^ (seed & 0xffu)) * 1099511628211ULL;
        hash = (hash ^ (seed >> 8)) * 1099511628211ULL;
    }
    return hash;
}

void checkGenerator() {
    using antcolonysim::CrtRandom15;
    // Published Microsoft CRT example for srand(1792).
    constexpr std::array<std::uint16_t, 10> documented{
        5890, 1279, 19497, 1207, 11420, 3377, 15317, 29489, 9716, 23323,
    };
    CrtRandom15 generator(1792);
    for (const auto expected : documented) {
        require(generator.next() == expected,
                "CRT sequence differs from the published seed fixture");
    }

    generator.reset(0);
    constexpr std::array<std::uint16_t, 6> zeroSeed{38, 7719, 21238, 2437, 8855, 11797};
    for (const auto expected : zeroSeed) {
        require(generator.next() == expected, "Reset to zero diverged from the CRT sequence");
    }
    generator.reset(1792);
    require(generator.next() == documented.front(), "Reset did not restore the original sequence");

    constexpr std::array<std::uint64_t, 8> skips{0, 1, 6, 31, 32, 63, 128, 1'037};
    for (const auto skip : skips) {
        CrtRandom15 stepped(0x12345678);
        CrtRandom15 jumped(0x12345678);
        for (std::uint64_t index = 0; index < skip; ++index)
            static_cast<void>(stepped.next());
        jumped.discard(skip);
        require(jumped.next() == stepped.next(), "Warm-up skipping differs from sequential draws");
    }

    CrtRandom15 longJump(0x12345678);
    CrtRandom15 splitJump(0x12345678);
    constexpr std::uint64_t first = (1ULL << 40) + 919;
    constexpr std::uint64_t second = (1ULL << 56) + 19'003;
    longJump.discard(first + second);
    splitJump.discard(first);
    splitJump.discard(second);
    require(longJump.next() == splitJump.next(), "Large warm-up jumps did not compose");
}

void checkTable() {
    using antcolonysim::fillPatchSeeds;
    using antcolonysim::patchSeedAt;
    std::array<std::uint16_t, 192> table{};
    require(fillPatchSeeds(table, 0x4321, 7, {1009, -200, 0x7fff}),
            "Valid table generation failed");

    require(seedChecksum(table) == 0x8cf4efca26e45aebULL, "Seed-table bytes or storage order changed");
    require(patchSeedAt(table, 0, 0, 12) == 521 && patchSeedAt(table, 0, 11, 12) == 374 &&
                patchSeedAt(table, 1, 0, 12) == 32646 && patchSeedAt(table, 7, 11, 12) == 707 &&
                patchSeedAt(table, 8, 0, 12) == 147 && patchSeedAt(table, 15, 11, 12) == 26,
            "Seed lookup did not honor row, column and stride");
    require(!patchSeedAt(table, 0, 12, 12) && !patchSeedAt(table, 16, 0, 12) &&
                !patchSeedAt(table, 0, 0, 0) &&
                !patchSeedAt(table, std::numeric_limits<std::size_t>::max(), 1, 2),
            "Invalid table coordinates produced a selected seed");

    auto unchanged = table;
    require(!fillPatchSeeds(table, 0, 0, {0, 0, 0xffff}) && table == unchanged,
            "Invalid scaling mutated the destination table");
    require(fillPatchSeeds(table, 0, 0, {1, 0, 0xffff}) && patchSeedAt(table, 1, 0, 12) == 0,
            "A generated zero seed was lost during selection");
    const auto partial = std::span<const std::uint16_t>(table).first(15);
    require(patchSeedAt(partial, 1, 2, 12) == 0 && !patchSeedAt(partial, 1, 3, 12),
            "Lookup did not respect the last partial row");
}

void checkStartupSequence() {
    using namespace antcolonysim;
    using namespace std::chrono_literals;
    struct ExpectedYards {
        std::array<std::uint64_t, 3> tables;
        std::array<std::uint16_t, 3> startingSeeds;
    };
    // Each row covers three full tables from the preceding native startup algorithm.
    constexpr ExpectedYards tickZero{{0x99a4bb2f5e1e8c1d, 0xd651c9bb0c79798d, 0xa16f33605c6f76e2},
                                     {30405, 23745, 17846}};
    constexpr ExpectedYards tickOne{{0x8809fafa6e76e6c4, 0x1f3ec0da2ec5eba9, 0x0ee6ee03439a37ee},
                                    {27721, 32666, 1194}};
    constexpr ExpectedYards normal{{0x9befd5d18bac1544, 0x93041a164ac48ed9, 0x333d89da0917b617},
                                   {4066, 13501, 29759}};
    constexpr ExpectedYards late{{0xed34ce2e57c30b9a, 0x6031fd6d519d1746, 0x75a9ac5f64847d56},
                                 {2872, 22739, 6743}};
    constexpr ExpectedYards beforeWrap{{0x7c66e2e54ea05609, 0x125e6e51ca87ce2e, 0x614d68188e368dcb},
                                       {23390, 15475, 15445}};
    const auto check = [](std::chrono::milliseconds elapsed, const ExpectedYards &expected) {
        YardSeedSequence sequence(elapsed);
        for (std::size_t index = 0; index < expected.tables.size(); ++index) {
            YardCampaign::SeedTable seeds{};
            sequence.fillNext({});
            sequence.fillNext(seeds);
            require(seedChecksum(seeds) == expected.tables[index],
                    "Consecutive startup yard seed table changed");

            YardCampaign yard(seeds);
            DosSimSave save;
            yard.writeDos(save);
            for (std::size_t patch = 0; patch < seeds.size(); ++patch) {
                require(save.get("YMapSeeds", patch) == seeds[patch],
                        "The DOS save seed table diverged from storage order");
            }
            require(yard.currentSeed() == expected.startingSeeds[index],
                    "Startup did not select the expected starting patch");
        }
    };
    check(0ms, tickZero);
    check(54ms, tickZero);
    check(55ms, tickOne);
    check(4569ms, normal);
    check(2'777'222ms, late);
    check(3'599'591ms, beforeWrap);
    check(3'599'592ms, tickZero);
    check(3'599'647ms, tickOne);

    YardSeedSequence boundary(1429ms);
    YardCampaign::SeedTable seeds{};
    boundary.fillNext(seeds);
    boundary.fillNext(seeds);
    require(seeds[12] == 0x4000, "The maximum CRT output did not wrap before seed rotation");

    for (const auto seed : std::array<std::uint16_t, 3>{1, 14161, 65535}) {
        const YardCampaign explicitYard(seed);
        require(explicitYard.currentSeed() == seed, "An explicit patch seed changed at construction");
        DosSimSave save;
        explicitYard.writeDos(save);
        YardCampaign restored(1);
        restored.readDos(save);
        require(restored.currentSeed() == seed, "An explicit patch seed changed after a save round trip");
    }
}

} // namespace

void checkPatchSeeds() {
    checkGenerator();
    checkTable();
    checkStartupSequence();
}

#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <stdexcept>

namespace antcolonysim {

inline constexpr std::size_t scoreRuleBytes = 42;

struct ScoreRules {
    std::array<std::uint8_t, 8> weights;
    std::uint16_t statMultiplier, quickDivisor, quickMultiplier, turnsPerStep;
    std::uint16_t quickRampSteps, fullRampSteps, fullMultiplier, tiersPerOutcome;
    std::uint16_t historySamples, percentScale, outsideSites, insideSites;
    std::uint16_t insideColumns, partialColumnRows, fullRatingDivisor;
    std::uint32_t ratingStride;
};

[[nodiscard]] inline ScoreRules decodeScoreRules(std::span<const std::uint8_t> bytes) {
    if (bytes.size() != scoreRuleBytes)
        throw std::runtime_error("Invalid private scoring rules size.");

    std::array<std::uint8_t, 8> weights{};
    std::ranges::copy(bytes.first<8>(), weights.begin());
    std::size_t cursor = weights.size();
    const auto word = [&] {
        const auto value = static_cast<std::uint16_t>(bytes[cursor] |
            (static_cast<unsigned>(bytes[cursor + 1]) << 8));
        cursor += 2;
        return value;
    };
    const auto dword = [&] {
        const auto low = word();
        const auto high = word();
        return static_cast<std::uint32_t>(low) | (static_cast<std::uint32_t>(high) << 16);
    };
    const ScoreRules rules{
        weights, word(), word(), word(), word(), word(), word(), word(), word(),
        word(), word(), word(), word(), word(), word(), word(), dword(),
    };
    if (!rules.statMultiplier || !rules.quickDivisor || !rules.quickMultiplier || !rules.turnsPerStep ||
        !rules.quickRampSteps || !rules.fullRampSteps || !rules.fullMultiplier || !rules.tiersPerOutcome ||
        !rules.historySamples || !rules.percentScale || !rules.outsideSites || !rules.insideSites ||
        !rules.fullRatingDivisor || !rules.ratingStride)
        throw std::runtime_error("Invalid private scoring rule value.");
    return rules;
}

struct ScoreResult {
    std::uint64_t overall;
    unsigned rating;
};

[[nodiscard]] inline ScoreResult evaluateScore(const ScoreRules &rules, std::span<const int, 8> measures,
                                               unsigned health, std::uint64_t turns,
                                               bool full, bool lost) noexcept {
    std::uint64_t points = health;
    for (std::size_t i = 0; i < measures.size(); ++i)
        points += static_cast<std::uint64_t>(measures[i]) * rules.weights[i] * rules.statMultiplier;

    if (!full)
        points = points * rules.quickMultiplier / rules.quickDivisor;
    const std::uint64_t rampSteps = full ? rules.fullRampSteps : rules.quickRampSteps;
    const auto elapsedSteps = std::max<std::uint64_t>(1, turns / rules.turnsPerStep);
    if (turns < rampSteps * rules.turnsPerStep)
        points = points * elapsedSteps / rampSteps;
    if (full)
        points *= rules.fullMultiplier;

    const auto overall = turns + points;
    const auto rated = full ? overall / rules.fullRatingDivisor : overall;
    const auto tier = std::min<std::uint64_t>(rated / rules.ratingStride, rules.tiersPerOutcome - 1u);
    return {overall, static_cast<unsigned>(tier) + (lost ? rules.tiersPerOutcome : 0u)};
}

} // namespace antcolonysim

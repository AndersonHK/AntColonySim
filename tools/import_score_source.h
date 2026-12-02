#pragma once

#include "../foundation/ScoreRules.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <stdexcept>
#include <vector>

namespace score_import {

// The caller verifies the whole supported English VGA executable first.
// These file locations identify observed scoring operands in that edition.
[[nodiscard]] inline std::vector<std::uint8_t> composition(std::span<const std::uint8_t> executable) {
    constexpr std::size_t weights = 481512;
    constexpr std::size_t weightCount = 8;
    if (executable.size() < weights + weightCount)
        throw std::runtime_error("Missing private DOS scoring operands.");

    const auto word = [&](std::size_t at) {
        return static_cast<std::uint16_t>(executable[at] | (static_cast<unsigned>(executable[at + 1]) << 8));
    };
    const auto ratingThreshold = [&](std::size_t high, std::size_t low) {
        return (static_cast<std::uint32_t>(executable[high]) << 16) | word(low);
    };
    const auto turnsPerStep = word(303443);
    const auto quickRampSteps = word(303486);
    const auto fullRampSteps = word(303597);
    const auto insideColumns = static_cast<std::uint16_t>(executable[303199]);
    const auto partialColumnRows = static_cast<std::uint16_t>(executable[303204]);
    const auto tiersPerOutcome = static_cast<std::uint16_t>(executable[306254]);
    const auto historySamples = static_cast<std::uint16_t>(executable[302559] + 1u);
    const auto percentScale = word(302726);
    const auto ratingStride = ratingThreshold(306172, 306178);
    constexpr std::array otherPercentageOperands{302795u, 302850u, 302972u, 303030u, 303156u, 303260u};
    if (turnsPerStep != word(303554) ||
        static_cast<std::uint32_t>(turnsPerStep) * quickRampSteps != word(303435) ||
        static_cast<std::uint32_t>(turnsPerStep) * fullRampSteps != word(303549) ||
        word(303478) != 1 || word(303589) != 1 ||
        insideColumns != word(303072) || insideColumns + 1u != word(303077) ||
        insideColumns + 1u != executable[303209] || partialColumnRows != executable[303068] ||
        historySamples - 1u != word(302588) || historySamples - 1u != word(302642) ||
        historySamples - 1u != word(302692) || tiersPerOutcome != word(306238) + 1u ||
        std::ranges::any_of(otherPercentageOperands, [&](unsigned at) { return word(at) != percentScale; }) ||
        ratingThreshold(306188, 306194) != 2 * ratingStride ||
        ratingThreshold(306205, 306211) != 3 * ratingStride ||
        ratingThreshold(306222, 306228) != 4 * ratingStride)
        throw std::runtime_error("Inconsistent private DOS scoring operands.");

    const auto weightsBytes = executable.subspan(weights, weightCount);
    std::vector<std::uint8_t> bytes(weightsBytes.begin(), weightsBytes.end());
    bytes.reserve(antcolonysim::scoreRuleBytes);
    const std::array words{
        word(303311), word(303371), word(303377), turnsPerStep, quickRampSteps, fullRampSteps,
        word(303633), tiersPerOutcome, historySamples, percentScale, word(303148), word(303254),
        insideColumns, partialColumnRows, word(306148),
    };
    for (const auto value : words) {
        bytes.push_back(static_cast<std::uint8_t>(value));
        bytes.push_back(static_cast<std::uint8_t>(value >> 8));
    }
    for (unsigned shift = 0; shift < 32; shift += 8)
        bytes.push_back(static_cast<std::uint8_t>(ratingStride >> shift));
    static_cast<void>(antcolonysim::decodeScoreRules(bytes));
    return bytes;
}

} // namespace score_import

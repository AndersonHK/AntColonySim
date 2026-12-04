#pragma once

#include "Nourishment.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <stdexcept>

namespace antcolonysim {

// Ordered from routine maintenance to the most urgent recovery need.
enum class ColonyNeed { None, Expansion, Crowding, Recovery, UrgentRecovery };
enum class RaidWindow { None, Proposed, Opened, Existing };

struct RaidAssessment {
    ColonyNeed health, space;
    bool emergencyOpportunity, decisiveAdvantage, mayProbe;
    bool leaderAlive;
    int activeTurns;
};

struct RaidTiming {
    int firstProbeRange, secondProbeRange;
    int minimumTurns, extraTurnRange;
};

struct RaidPolicy {
    int criticalHealth, urgentHealth, recoveryHealth; // Whole points in the imported table.
    int emergencyDivisor, expansionMultiplier;
    int maturePopulation, matureDivisor, probePopulation;
    RaidTiming timing;
};

inline constexpr std::size_t raidPolicyBytes = 24;

[[nodiscard]] inline RaidPolicy decodeRaidPolicy(std::span<const std::uint8_t> bytes) {
    if (bytes.size() != raidPolicyBytes)
        throw std::runtime_error("Invalid raid policy section size");
    std::size_t cursor = 0;
    const auto next = [&] {
        const auto low = bytes[cursor++];
        return static_cast<int>(low | (static_cast<unsigned>(bytes[cursor++]) << 8));
    };
    const RaidPolicy policy{next(), next(), next(), next(), next(), next(), next(), next(),
                            {next(), next(), next(), next()}};
    const auto &timing = policy.timing;
    if (policy.criticalHealth > policy.urgentHealth || policy.urgentHealth > policy.recoveryHealth ||
        policy.recoveryHealth > 100 || !policy.emergencyDivisor || !policy.expansionMultiplier ||
        !policy.matureDivisor ||
        !timing.firstProbeRange || !timing.secondProbeRange || !timing.minimumTurns ||
        !timing.extraTurnRange) {
        throw std::runtime_error("Invalid raid policy parameters");
    }
    return policy;
}

struct RaidObservation {
    int population, opponentPopulation, queenReserve, space;
    bool opponentLeaderAlive, leaderAlive;
    int activeTurns;
};

struct RaidDecision {
    ColonyNeed priority;
    RaidWindow window;
    int turns;
};

// The caller assesses pressures and opportunities. Draw(range) returns a value
// in [0, range) for a positive range. A draw occurs only to probe or open a raid.
template<class Draw>
[[nodiscard]] RaidDecision chooseRaid(const RaidAssessment &assessment, const RaidTiming &timing,
                                      Draw &&draw) {
    const auto priority = std::max(assessment.health, assessment.space);
    if (assessment.activeTurns > 0)
        return {priority, RaidWindow::Existing, assessment.activeTurns - 1};

    const bool opening = assessment.emergencyOpportunity ||
        (priority == ColonyNeed::None &&
         (assessment.decisiveAdvantage ||
          (assessment.mayProbe && draw(timing.firstProbeRange) == 0 && draw(timing.secondProbeRange) == 0)));
    if (!opening)
        return {priority, RaidWindow::None, assessment.activeTurns};
    if (!assessment.leaderAlive)
        return {priority, RaidWindow::Proposed, assessment.activeTurns};
    return {priority, RaidWindow::Opened, timing.minimumTurns + draw(timing.extraTurnRange)};
}

// Local profiles tune new raid opportunities. An older prepared directory
// uses defensive upkeep and allows an already-open raid window to finish.
template<class Draw>
[[nodiscard]] RaidDecision assessRaid(const RaidObservation &state,
                                      const std::optional<RaidPolicy> &profile, Draw &&draw) {
    const auto below = [&state](int points) {
        return state.queenReserve < points * static_cast<int>(Nourishment::unitsPerPoint);
    };
    if (!profile) {
        const auto upkeep = below(25) ? ColonyNeed::UrgentRecovery
                          : below(60) ? ColonyNeed::Recovery
                          : state.space < state.population ? ColonyNeed::Crowding
                                                          : ColonyNeed::None;
        if (state.activeTurns > 0)
            return {upkeep, RaidWindow::Existing, state.activeTurns - 1};
        return {upkeep, RaidWindow::None, state.activeTurns};
    }

    const auto &policy = *profile;
    const auto health = below(policy.urgentHealth) ? ColonyNeed::UrgentRecovery
                      : below(policy.recoveryHealth) ? ColonyNeed::Recovery
                                                           : ColonyNeed::None;
    const auto space = state.space < state.population ? ColonyNeed::Crowding
                     : state.space < std::int64_t{policy.expansionMultiplier} * state.population
                         ? ColonyNeed::Expansion : ColonyNeed::None;
    const bool hasOpponent = state.opponentPopulation > 0 && state.opponentLeaderAlive;
    return chooseRaid({health, space,
        below(policy.criticalHealth) && hasOpponent &&
            state.population / policy.emergencyDivisor > state.opponentPopulation,
        state.population > policy.maturePopulation && hasOpponent &&
            state.population / policy.matureDivisor > state.opponentPopulation,
        state.population > policy.probePopulation && state.population > state.opponentPopulation,
        state.leaderAlive, state.activeTurns}, policy.timing, draw);
}

} // namespace antcolonysim

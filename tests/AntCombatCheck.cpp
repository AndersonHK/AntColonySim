#include "../foundation/AntCombat.h"
#include "../foundation/GameRandom.h"

#include <algorithm>
#include <array>
#include <limits>
#include <stdexcept>
#include <vector>

namespace {

using namespace antcolonysim;

void require(bool condition, const char *reason) {
    if (!condition)
        throw std::runtime_error(reason);
}

void tick(AntCombat &combat, std::span<const Combatant> ants, GameRandom &random) {
    static_cast<void>(combat.step(ants, random));
}

bool event(const AntCombat &combat, CombatEventKind kind, CombatantId actor, CombatantId target) {
    return std::ranges::any_of(combat.events(), [=](const CombatEvent &e) {
        return e.kind == kind && e.actor == actor && e.target == target;
    });
}

} // namespace

void checkAntCombat() {
    GameRandom random(0x1234);
    int decisions = 0;
    int resolutionChecks = 0;
    AntCombatRules rules;
    rules.minimumFightTurns = 2;
    rules.recoveryTurns = 2;
    rules.firstWins = [&](const Combatant &first, const Combatant &second, GameRandom &) {
        require(first.id < second.id, "Fight policy order depended on observation order");
        ++decisions;
        return first.powerClass > second.powerClass;
    };
    rules.shouldFinish = [&](unsigned elapsed, GameRandom &) {
        ++resolutionChecks;
        return elapsed == 3;
    };

    AntCombat combat(rules);
    const CombatPosition rally{19, 5, CombatPlane::BlackNest};
    combat.setRaidOrder(CombatSide::Red, rally);
    std::array ants{
        Combatant{3, CombatSide::Red, {1, 3, CombatPlane::Surface}, {100, 30, 4}, true, 42, {}},
        Combatant{
            1, CombatSide::Black, {8, 3, CombatPlane::BlackNest}, {100, 28, 1}, false, 11, {}},
        Combatant{2, CombatSide::Black, {1, 3, CombatPlane::RedNest}, {}, false, 0, {}},
    };
    tick(combat, ants, random);
    require(combat.state(3)->phase == CombatPhase::Raiding && combat.state(3)->destination == rally,
            "Raid did not preserve rally destination across planes");
    require(combat.state(2)->phase == CombatPhase::Idle && combat.events().empty(),
            "Ants in different planes fought through a wall");
    ants[1].position.plane = CombatPlane::Surface;
    tick(combat, ants, random);
    require(combat.state(3)->destination == ants[1].position,
            "Raid did not pursue the nearby opponent");
    ants[0].position.x = 7;
    tick(combat, ants, random);
    require(combat.state(1)->phase == CombatPhase::Fighting && combat.state(1)->opponent == 3 &&
                combat.state(3)->phase == CombatPhase::Fighting && combat.state(3)->opponent == 1 &&
                !combat.state(3)->destination && event(combat, CombatEventKind::Engaged, 1, 3) &&
                decisions == 1,
            "Contact did not start a symmetric fight");
    tick(combat, ants, random);
    require(combat.state(3)->phase == CombatPhase::Fighting && resolutionChecks == 0,
            "The fight resolved before its minimum duration");
    tick(combat, ants, random);
    require(combat.state(3)->phase == CombatPhase::Fighting && resolutionChecks == 1,
            "The resolution policy was not observed");
    tick(combat, ants, random);
    require(decisions == 1 && resolutionChecks == 2 && combat.state(1)->health == 0 &&
                combat.state(1)->phase == CombatPhase::Defeated && combat.state(3)->health == 88 &&
                combat.state(3)->phase == CombatPhase::Recovering &&
                event(combat, CombatEventKind::Injured, 1, 3) &&
                event(combat, CombatEventKind::Defeated, 3, 1),
            "Combat outcome did not reflect the selected winner and the loser's counterattack");
    tick(combat, ants, random);
    require(combat.state(1)->phase == CombatPhase::Defeated && combat.state(3)->health == 91,
            "A defeated identity respawned or a survivor failed to heal");
    tick(combat, ants, random);
    require(combat.state(3)->health == 94 && event(combat, CombatEventKind::Recovered, 3, 0),
            "Combat recovery did not finish after its configured duration");
    tick(combat, std::span{ants}.first(1), random);
    require(!combat.state(1) && combat.state(3)->phase == CombatPhase::Raiding,
            "Defeated identities could not be removed without interrupting the surviving raid");

    AntCombatRules bounded;
    bounded.minimumFightTurns = 1;
    bounded.maximumFightTurns = 2;
    bounded.shouldFinish = [](unsigned, GameRandom &) { return false; };
    AntCombat first(bounded);
    AntCombat second(bounded);
    GameRandom firstRandom(0x1234);
    GameRandom secondRandom(0x1234);
    auto shuffled = ants;
    std::ranges::reverse(shuffled);
    for (int turn = 0; turn < 3; ++turn) {
        const auto expected = first.step(ants, firstRandom);
        const auto actual = second.step(shuffled, secondRandom);
        require(std::ranges::equal(actual, expected) &&
                    std::ranges::equal(first.events(), second.events()) &&
                    firstRandom.state() == secondRandom.state(),
                "Observation order changed the fight or RNG stream");
    }
    require(first.state(1)->phase == CombatPhase::Defeated ||
                first.state(3)->phase == CombatPhase::Defeated,
            "A finish policy could leave a fight stuck beyond its maximum duration");

    AntCombat disengagement(rules);
    tick(disengagement, ants, random);
    ants[0].position.plane = CombatPlane::RedNest;
    tick(disengagement, ants, random);
    require(!disengagement.state(1)->opponent && disengagement.state(1)->health == 100,
            "A separated opponent still took damage from an old fight");

    std::array invalid{ants[0], ants[0]};
    const auto seed = random.state();
    try {
        tick(disengagement, invalid, random);
        throw std::runtime_error("Duplicate combat IDs were accepted");
    } catch (const std::invalid_argument &) {
        require(random.state() == seed && disengagement.state(1)->health == 100,
                "Rejected combat observations changed published state");
    }

    AntCombat contactTie;
    const std::array contactAnts{
        Combatant{3, CombatSide::Black, {-1, 0, CombatPlane::Surface}, {}, false, 0, {}},
        Combatant{1, CombatSide::Red, {0, 0, CombatPlane::Surface}, {}, false, 0, {}},
        Combatant{2, CombatSide::Black, {1, 0, CombatPlane::Surface}, {}, false, 0, {}},
    };
    tick(contactTie, contactAnts, random);
    require(contactTie.state(1)->opponent == 2 && contactTie.events().size() == 1,
            "An equally near contact across a cell boundary overrode stable ID order");
    contactTie.discard(2);
    const auto *survivor = contactTie.state(1);
    require(!contactTie.state(2) && survivor && survivor->phase == CombatPhase::Idle &&
                !survivor->opponent && survivor->health == 100 &&
                !event(contactTie, CombatEventKind::Defeated, 1, 2),
            "Removing an ant outside combat left a fight or credited a defeat");

    AntCombat queenContact;
    constexpr CombatPosition tail{16, 7, CombatPlane::RedNest};
    std::array queenAnts{
        Combatant{1, CombatSide::Black, {15, 7, CombatPlane::RedNest}, {}, false, 0, {}, false, tail},
        Combatant{2, CombatSide::Red, {17, 7, CombatPlane::RedNest}, {}, false, 0, {}},
    };
    tick(queenContact, queenAnts, random);
    require(queenContact.events().empty(), "An enemy worker engaged a queen by her tail");
    queenAnts[1].soldier = true;
    tick(queenContact, queenAnts, random);
    require(queenContact.state(1)->fightAt == tail && queenContact.state(2)->fightAt == tail &&
                event(queenContact, CombatEventKind::Engaged, 1, 2),
            "A soldier did not engage the nearer queen segment across a spatial cell boundary");
    queenAnts[1].position = tail;
    tick(queenContact, queenAnts, random);
    require(queenContact.state(1)->phase == CombatPhase::Fighting &&
                queenContact.state(2)->fightAt == tail && queenContact.events().empty(),
            "Moving a soldier onto the queen's tail interrupted its fight");

    AntCombat raidTie;
    constexpr int edge = std::numeric_limits<int>::min();
    const std::array raidAnts{
        Combatant{4, CombatSide::Black, {edge, -26, CombatPlane::Surface}, {}, false, 0, {}},
        Combatant{1, CombatSide::Red, {edge, -16, CombatPlane::Surface}, {}, true, 0, {}},
        Combatant{3, CombatSide::Black, {edge + 10, -16, CombatPlane::Surface}, {}, false, 0, {}},
        Combatant{2, CombatSide::Black, {edge, -16, CombatPlane::BlackNest}, {}, false, 0, {}},
    };
    tick(raidTie, raidAnts, random);
    require(raidTie.state(1)->destination == raidAnts[2].position && raidTie.events().empty(),
            "Raid sight at the coordinate limit lost stable ID order or crossed planes");
}

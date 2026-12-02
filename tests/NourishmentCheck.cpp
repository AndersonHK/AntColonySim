#include "Nourishment.h"

#include <stdexcept>

namespace {

using namespace antcolonysim;
using Status = FoodExchangeStatus;
constexpr FoodParticipant player{1, 7, 3, {10, 8}, true};
constexpr FoodParticipant nestmate{2, 7, 3, {11, 8}, true};
constexpr FoodParticipant secondNestmate{3, 7, 3, {10, 9}, true};
constexpr unsigned points(unsigned whole) { return whole * Nourishment::rawPerUnit; }

void require(bool condition, const char *message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

void checkClocksAndThresholds() {
    Nourishment body;
    require(body.health() == 100 && body.carriedUnits() == 0 && !body.wantsFood(),
            "Initial player stock differs");
    body.advanceTurn();
    require(body.healthRaw() == points(100) - points(1) / Nourishment::turnsPerUnit,
            "The first idle turn did not spend a fractional reserve");
    for (unsigned i = 2; i < Nourishment::turnsPerUnit; ++i)
        body.advanceTurn();
    body.successfulStep();
    body.successfulStep();
    require(body.healthRaw() == points(100) - points(1) * 71 / 72 - points(8) / 9,
            "The separate movement and idle clocks did not keep their fractions");
    body.advanceTurn();
    body.successfulStep();
    require(body.healthRaw() == points(99) - points(12) / 9 && body.health() == 98,
            "Overlapping turn and movement costs did not both apply");
    for (int step = 3; step < 90; ++step)
        body.successfulStep();
    require(body.healthRaw() == points(59), "Movement did not consume exactly four units per nine steps");

    Nourishment worker(30);
    require(!worker.wantsFood() && !worker.wantsFood(Nourishment::urgentHungerThreshold),
            "Threshold 30 should be strict");
    worker.advanceTurn();
    require(worker.health() == 30 && worker.wantsFood() && !worker.aboveHealth(30),
            "The hunger comparison used the displayed whole point");
    for (unsigned i = 1; i < Nourishment::turnsPerUnit; ++i)
        worker.advanceTurn();
    require(worker.healthRaw() == points(29) && worker.wantsFood(),
            "Worker reserve did not age below the hunger threshold");
    Nourishment urgent(10);
    require(urgent.wantsFood() && !urgent.wantsFood(Nourishment::urgentHungerThreshold),
            "Urgent threshold should be strict");
    for (unsigned i = 0; i < 40; ++i)
        urgent.successfulStep();
    require(!urgent.alive() && urgent.healthRaw() == 0 &&
                urgent.wantsFood(Nourishment::urgentHungerThreshold),
            "Empty health underflowed or failed the urgent threshold");
    Nourishment lastPoint(1);
    for (unsigned turn = 1; turn < Nourishment::turnsPerUnit; ++turn)
        lastPoint.advanceTurn();
    require(lastPoint.alive() && lastPoint.healthRaw() == 4 && lastPoint.health() == 1,
            "A positive subpoint reserve was displayed or treated as dead");
    lastPoint.advanceTurn();
    require(!lastPoint.alive() && lastPoint.health() == 0,
            "Body did not reach exact zero at the idle deadline");

    bool rejected = false;
    try {
        static_cast<void>(Nourishment(101));
    } catch (const std::invalid_argument &) {
        rejected = true;
    }
    require(rejected, "Invalid initial nourishment was accepted");
}

void checkRationConversion() {
    Nourishment receiver(70);
    Nourishment donor(50);
    require(donor.takeRation() && donor.hasWholeRation() && donor.carriedUnits() == 100 &&
                !donor.takeRation(),
            "Whole ration failed to occupy the donor's one carry slot");
    auto distant = nestmate;
    distant.position.x += 5;
    require(receiver.receiveCarried(player, distant, donor) ==
                    FoodExchangeResult{Status::OutOfReach, 0} &&
                donor.hasWholeRation() && donor.carriedUnits() == 100,
            "A rejected request opened or consumed a ration");
    require(!receiver.wantsFood() && receiver.receiveCarried(player, nestmate, donor) ==
                                         FoodExchangeResult{Status::Transferred, points(30)},
            "Manual request above the automatic hunger threshold was blocked");
    require(receiver.health() == 100 && donor.health() == 50 && donor.carriedUnits() == 70 &&
                !donor.hasWholeRation() && donor.takeRation() && donor.carriedUnits() == 170 &&
                donor.dropWholeRation() && donor.carriedUnits() == 70,
            "Converted remainder was lost, duplicated, or treated as a new ration");
    require(receiver.receiveCarried(player, nestmate, donor) ==
                    FoodExchangeResult{Status::ReceiverFull, 0} &&
                donor.carriedUnits() == 70,
            "Feeding a full recipient consumed remaining fluid");

    Nourishment another(10);
    require(another.receiveCarried(secondNestmate, nestmate, donor, 5) ==
                    FoodExchangeResult{Status::Transferred, points(5)} &&
                another.health() == 15 && donor.carriedUnits() == 65,
            "Receiver request did not cap its share");
    require(another.receiveCarried(secondNestmate, nestmate, donor) ==
                    FoodExchangeResult{Status::Transferred, points(65)} &&
                another.health() == 80 && donor.carriedUnits() == 0,
            "A partially used ration was converted a second time");
    require(another.receiveCarried(secondNestmate, nestmate, donor) ==
                FoodExchangeResult{Status::DonorEmpty, 0},
            "Exhausted ration fed again");
    require(donor.takeRation() && donor.dropWholeRation() && donor.carriedUnits() == 0,
            "Unopened replacement did not drop cleanly");
}

void checkDonation() {
    Nourishment giver(23);
    Nourishment peer(20);
    require(giver.donate(player, nestmate, peer, 99) ==
                    FoodExchangeResult{Status::Transferred, points(10)} &&
                giver.health() == 13 && peer.health() == 30,
            "Donation bypassed the maximum or credited unequal units");
    require(giver.donate(player, nestmate, peer) == FoodExchangeResult{Status::Transferred, points(3)} &&
                giver.health() == 10 && peer.health() == 33,
            "Donation did not protect the health reserve");
    require(giver.donate(player, nestmate, peer) == FoodExchangeResult{Status::DonorEmpty, 0},
            "Strict reserve was not enforced");

    Nourishment loaded;
    Nourishment nearlyFull(98);
    require(loaded.donate(player, nestmate, nearlyFull) ==
                    FoodExchangeResult{Status::Transferred, points(2)} &&
                loaded.health() == 98 && nearlyFull.health() == 100,
            "Recipient capacity did not cap the actual debit");
    auto refused = secondNestmate;
    refused.consenting = false;
    require(loaded.donate(player, refused, peer) == FoodExchangeResult{Status::NoConsent, 0} &&
                loaded.health() == 98 && peer.health() == 33,
            "Rejected donation altered nourishment");
    require(loaded.donate(player, nestmate, loaded) ==
                    FoodExchangeResult{Status::SelfExchange, 0} &&
                loaded.receiveCarried(player, nestmate, loaded) ==
                    FoodExchangeResult{Status::SelfExchange, 0},
            "Two identities allowed a single body to exchange with itself");
}

void checkSelfConsumption() {
    Nourishment body(90);
    require(body.takeRation() && body.eatCarried(0) == 0 && body.hasWholeRation(),
            "Zero consumption opened a ration");
    require(body.eatCarried() == points(10) && body.health() == 100 && body.carriedUnits() == 90 &&
                !body.hasWholeRation(),
            "Self-feeding lost overflow or did not consume the deficit");
    body.successfulStep();
    body.successfulStep();
    body.successfulStep();
    require(body.eatCarried() == points(12) / 9 && body.carriedRaw() == points(90) - points(12) / 9 &&
                body.healthRaw() == Nourishment::maximumRaw,
            "Later self-feeding did not debit only the retained fluid");
}

void checkEmergencySharing() {
    Nourishment donor(56), recipient(0);
    require(donor.feedHungryNestmate(player, nestmate, recipient) == points(10) &&
                donor.health() == 46 && recipient.health() == 10,
            "Emergency sharing did not conserve the transferred reserve");
    require(donor.feedHungryNestmate(player, nestmate, recipient) == 0,
            "An ant above the urgent threshold kept draining its donor");
    Nourishment nearlyHungry(33), empty(0);
    require(nearlyHungry.feedHungryNestmate(player, nestmate, empty) == points(3) &&
                nearlyHungry.health() == Nourishment::hungerThreshold &&
                nearlyHungry.feedHungryNestmate(player, nestmate, empty) == 0,
            "Emergency sharing made the donor hungry");
    auto stranger = nestmate;
    stranger.colony++;
    require(donor.feedHungryNestmate(player, stranger, empty) == 0,
            "An enemy received an automatic donation");
    auto otherPlane = nestmate;
    otherPlane.plane++;
    require(donor.feedHungryNestmate(player, otherPlane, empty) == 0,
            "Food crossed between physical planes");
}

void checkFractionalSharing() {
    Nourishment donor(1), recipient(1);
    for (unsigned turn = 1; turn < Nourishment::turnsPerUnit; ++turn)
        recipient.advanceTurn();
    require(donor.takeRation() && recipient.receiveCarried(nestmate, player, donor) ==
                FoodExchangeResult{Status::Transferred, points(100) - 4} &&
                recipient.healthRaw() == points(100) && donor.carriedRaw() == 4 &&
                !donor.hasWholeRation(),
            "Opening a whole ration lost its fractional remainder");
    Nourishment hungry(0);
    require(donor.feedHungryNestmate(player, secondNestmate, hungry) == 4 &&
                hungry.healthRaw() == 4 && hungry.alive() && donor.carriedRaw() == 0 &&
                donor.healthRaw() == points(1),
            "Sharing a subpoint remainder lost energy or drew from the donor's body");
    require(donor.takeRation() && donor.feedHungryNestmate(player, secondNestmate, hungry) == points(10) &&
                !donor.hasWholeRation() && donor.carriedRaw() == points(90) &&
                donor.healthRaw() == points(1) && hungry.healthRaw() == points(10) + 4,
            "Automatic feeding did not spend the whole ration before body reserve");
    Nourishment healthy(33), empty(0);
    healthy.successfulStep();
    const auto share = healthy.healthRaw() - points(30);
    require(healthy.feedHungryNestmate(player, nestmate, empty) == share &&
                healthy.healthRaw() == points(30) && empty.healthRaw() == share,
            "Automatic reserve donation did not protect an exact fractional floor");
}

} // namespace

void checkNourishment() {
    checkClocksAndThresholds();
    checkRationConversion();
    checkDonation();
    checkSelfConsumption();
    checkEmergencySharing();
    checkFractionalSharing();
}

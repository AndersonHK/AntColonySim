#include "Nourishment.h"

#include <stdexcept>

namespace {

using namespace antcolonysim;
using Status = FoodExchangeStatus;
constexpr FoodParticipant player{1, 7, 3, {10, 8}, true};
constexpr FoodParticipant nestmate{2, 7, 3, {11, 8}, true};
constexpr FoodParticipant secondNestmate{3, 7, 3, {10, 9}, true};

void require(bool condition, const char *message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

void checkClocksAndThresholds() {
    Nourishment body;
    require(body.health() == 100 && body.carriedUnits() == 0 && !body.wantsFood(),
            "Initial player stock differs");
    for (unsigned i = 0; i < 63; ++i)
        body.advanceTurn();
    body.successfulStep();
    require(body.health() == 100, "Aging or walking depleted stock before its interval");
    body.advanceTurn();
    body.successfulStep();
    require(body.health() == 98, "Overlapping turn and movement costs did not both apply");

    Nourishment worker(30);
    require(!worker.wantsFood() && !worker.wantsFood(Nourishment::urgentHungerThreshold),
            "Threshold 30 should be strict");
    for (unsigned i = 0; i < 64; ++i)
        worker.advanceTurn();
    require(worker.health() == 29 && worker.wantsFood(),
            "Worker reserve did not age below the hunger threshold");
    Nourishment urgent(10);
    require(urgent.wantsFood() && !urgent.wantsFood(Nourishment::urgentHungerThreshold),
            "Urgent threshold should be strict");
    for (unsigned i = 0; i < 40; ++i)
        urgent.successfulStep();
    require(urgent.health() == 0 && urgent.wantsFood(Nourishment::urgentHungerThreshold),
            "Empty health underflowed or failed the urgent threshold");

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
                                         FoodExchangeResult{Status::Transferred, 30},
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
                    FoodExchangeResult{Status::Transferred, 5} &&
                another.health() == 15 && donor.carriedUnits() == 65,
            "Receiver request did not cap its share");
    require(another.receiveCarried(secondNestmate, nestmate, donor) ==
                    FoodExchangeResult{Status::Transferred, 65} &&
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
                    FoodExchangeResult{Status::Transferred, 10} &&
                giver.health() == 13 && peer.health() == 30,
            "Donation bypassed the maximum or credited unequal units");
    require(giver.donate(player, nestmate, peer) == FoodExchangeResult{Status::Transferred, 3} &&
                giver.health() == 10 && peer.health() == 33,
            "Donation did not protect the health reserve");
    require(giver.donate(player, nestmate, peer) == FoodExchangeResult{Status::DonorEmpty, 0},
            "Strict reserve was not enforced");

    Nourishment loaded;
    Nourishment nearlyFull(98);
    require(loaded.donate(player, nestmate, nearlyFull) ==
                    FoodExchangeResult{Status::Transferred, 2} &&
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
    require(body.eatCarried() == 10 && body.health() == 100 && body.carriedUnits() == 90 &&
                !body.hasWholeRation(),
            "Self-feeding lost overflow or did not consume the deficit");
    body.successfulStep();
    body.successfulStep();
    require(body.eatCarried() == 1 && body.carriedUnits() == 89 && body.health() == 100,
            "Later self-feeding did not debit only the retained fluid");
}

} // namespace

void checkNourishment() {
    checkClocksAndThresholds();
    checkRationConversion();
    checkDonation();
    checkSelfConsumption();
}

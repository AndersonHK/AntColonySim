#include "FoodExchange.h"

#include <limits>
#include <stdexcept>

namespace {

using namespace antcolonysim;
using Status = FoodExchangeStatus;
constexpr FoodParticipant donor{1, 17, 2, {10, 15}, true};
constexpr FoodParticipant recipient{2, 17, 2, {11, 15}, true};

void require(bool condition, const char *reason) {
    if (!condition) {
        throw std::runtime_error(reason);
    }
}

void reject(Status expected, FoodParticipant source, FoodParticipant destination,
            FoodStock left = {10, 20}, FoodStock right = {5, 20}, unsigned request = 5,
            unsigned reserve = 0) {
    const auto beforeLeft = left;
    const auto beforeRight = right;
    require(shareFood(source, left, destination, right, request, reserve) ==
                FoodExchangeResult{expected, 0},
            "Rejected food exchange reported the wrong outcome");
    require(left == beforeLeft && right == beforeRight, "A rejected exchange changed an inventory");
}

} // namespace

void checkFoodExchange() {
    FoodStock left{17, 20};
    FoodStock nourishment{92, 100};
    require(shareFood(donor, left, recipient, nourishment, 15, 7) ==
                    FoodExchangeResult{Status::Transferred, 8} &&
                left.units == 9 && nourishment.units == 100,
            "Transfer failed to cap nourishment and debit its donor equally");
    require(shareFood(recipient, nourishment, donor, left, 3, 80) ==
                    FoodExchangeResult{Status::Transferred, 3} &&
                nourishment.units == 97 && left.units == 12,
            "Reverse exchange did not let the former recipient donate");

    FoodParticipant diagonal = recipient;
    diagonal.position.y += 1;
    FoodStock crop{0, 12};
    require(shareFood(donor, left, diagonal, crop, 12, 6) ==
                    FoodExchangeResult{Status::Transferred, 6} &&
                left.units == 6 && crop.units == 6,
            "Diagonal exchange failed to protect the donor reserve");

    FoodParticipant other = recipient;
    other.actor = donor.actor;
    reject(Status::SelfExchange, donor, other);
    other = recipient;
    other.colony += 1;
    reject(Status::DifferentColony, donor, other);
    other = recipient;
    other.plane += 1;
    reject(Status::DifferentPlane, donor, other);
    other = recipient;
    other.position.x += 1;
    reject(Status::OutOfReach, donor, other);
    other.position = donor.position;
    reject(Status::OutOfReach, donor, other);
    other = recipient;
    other.consenting = false;
    reject(Status::NoConsent, donor, other);
    reject(Status::NoConsent, other, donor);
    reject(Status::InvalidAmount, donor, recipient, {8, 8}, {0, 4}, 0);
    reject(Status::InvalidStock, donor, recipient, {5, 4}, {0, 4});
    reject(Status::InvalidStock, donor, recipient, {5, 6}, {5, 4});
    require(shareFood(donor, crop, recipient, crop, 1) ==
                    FoodExchangeResult{Status::InvalidStock, 0} &&
                crop.units == 6,
            "Aliased stock was treated as two separate inventories");
    reject(Status::DonorEmpty, donor, recipient, {0, 5}, {0, 4});
    reject(Status::DonorEmpty, donor, recipient, {6, 10}, {0, 4}, 1, 6);
    reject(Status::ReceiverFull, donor, recipient, {5, 5}, {4, 4});

    FoodParticipant distantDonor = donor;
    distantDonor.position.x = std::numeric_limits<int>::min();
    other = recipient;
    other.position.x = std::numeric_limits<int>::max();
    reject(Status::OutOfReach, distantDonor, other);

    constexpr auto maximum = std::numeric_limits<unsigned>::max();
    FoodStock large{maximum, maximum};
    FoodStock almostFull{maximum - 4, maximum};
    require(shareFood(donor, large, recipient, almostFull, maximum) ==
                    FoodExchangeResult{Status::Transferred, 4} &&
                large.units == maximum - 4 && almostFull.units == maximum,
            "Large inventory arithmetic did not conserve stock");
}

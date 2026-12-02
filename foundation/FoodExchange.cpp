#include "FoodExchange.h"

#include <algorithm>

namespace antcolonysim {

FoodExchangeResult shareFood(const FoodParticipant &donor, FoodStock &donorStock,
                             const FoodParticipant &receiver, FoodStock &receiverStock,
                             unsigned requested, unsigned donorReserve) noexcept {
    using Status = FoodExchangeStatus;
    if (donor.actor == receiver.actor) {
        return {Status::SelfExchange, 0};
    }
    if (donor.colony != receiver.colony) {
        return {Status::DifferentColony, 0};
    }
    if (donor.plane != receiver.plane) {
        return {Status::DifferentPlane, 0};
    }
    const auto dx = static_cast<std::int64_t>(receiver.position.x) - donor.position.x;
    const auto dy = static_cast<std::int64_t>(receiver.position.y) - donor.position.y;
    if (dx < -1 || dx > 1 || dy < -1 || dy > 1 || (dx == 0 && dy == 0)) {
        return {Status::OutOfReach, 0};
    }
    if (!donor.consenting || !receiver.consenting) {
        return {Status::NoConsent, 0};
    }
    if (requested == 0) {
        return {Status::InvalidAmount, 0};
    }
    if (&donorStock == &receiverStock || donorStock.units > donorStock.capacity ||
        receiverStock.units > receiverStock.capacity) {
        return {Status::InvalidStock, 0};
    }
    if (donorStock.units <= donorReserve) {
        return {Status::DonorEmpty, 0};
    }
    if (receiverStock.units == receiverStock.capacity) {
        return {Status::ReceiverFull, 0};
    }

    const auto amount = std::min(
        {requested, donorStock.units - donorReserve, receiverStock.capacity - receiverStock.units});
    donorStock.units -= amount;
    receiverStock.units += amount;
    return {Status::Transferred, amount};
}

} // namespace antcolonysim

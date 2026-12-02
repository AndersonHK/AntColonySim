#pragma once

#include "DistanceField.h"

#include <cstdint>

namespace antcolonysim {

struct FoodParticipant {
    std::uint32_t actor{};
    std::uint32_t colony{};
    std::uint32_t plane{};
    GridPoint position{};
    bool consenting{};
};

// The caller chooses stock units, which must be common to both participants.
// A stock may represent stored food or nourishment already held by an actor.
struct FoodStock {
    unsigned units{};
    unsigned capacity{};
    bool operator==(const FoodStock &) const = default;
};

enum class FoodExchangeStatus {
    Transferred,
    SelfExchange,
    DifferentColony,
    DifferentPlane,
    OutOfReach,
    NoConsent,
    InvalidAmount,
    InvalidStock,
    DonorEmpty,
    ReceiverFull,
};

struct FoodExchangeResult {
    FoodExchangeStatus status;
    unsigned transferred;
    bool operator==(const FoodExchangeResult &) const = default;
};

// Eight-neighbor contact includes diagonal neighbors. The donor's reserve is
// protected, even when the request exceeds the available amount. Rejected
// transactions leave both stocks unchanged. The caller owns actor state and
// synchronizes shared stocks if multiple threads can access them.
[[nodiscard]] FoodExchangeResult shareFood(const FoodParticipant &donor, FoodStock &donorStock,
                                           const FoodParticipant &receiver,
                                           FoodStock &receiverStock, unsigned requested,
                                           unsigned donorReserve = 0) noexcept;

} // namespace antcolonysim

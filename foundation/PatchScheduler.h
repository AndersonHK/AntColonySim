#pragma once

#include "Organisms.h"
#include "PatchExecutor.h"

#include <cstddef>
#include <memory>

namespace antcolonysim {

using PatchId = std::uint32_t;

struct PatchTransfer {
    PatchId source, destination;
    std::uint64_t sequence;
    GridPoint entrance;
    OrganismRecord actor;
    bool operator==(const PatchTransfer &) const = default;
};

struct TransferDecision {
    PatchTransfer transfer;
    bool accepted;
    bool operator==(const TransferDecision &) const = default;
};

class ScheduledPatch {
  public:
    virtual ~ScheduledPatch() = default;
    [[nodiscard]] virtual PatchId id() const noexcept = 0;
    // Jobs mutate only their own patch. Each outgoing actor stays reserved through the barrier.
    virtual void advance(PatchTurn &turn, std::vector<PatchTransfer> &outgoing) = 0;
    [[nodiscard]] virtual bool reserved(const PatchTransfer &transfer) const noexcept = 0;
    // Return false with local state unchanged. On success the arrival can first act next tick.
    virtual bool admit(const PatchTransfer &transfer) = 0;
    virtual void resolve(const PatchTransfer &transfer, bool accepted) noexcept = 0;
};

class PatchScheduler {
  public:
    explicit PatchScheduler(std::size_t workers = 1);
    ~PatchScheduler();

    PatchScheduler(const PatchScheduler &) = delete;
    PatchScheduler &operator=(const PatchScheduler &) = delete;

    // Called by the session owner. Returning publishes the complete ownership boundary.
    // A throwing patch aborts the tick. The caller must discard that session or restore a snapshot.
    [[nodiscard]] std::vector<TransferDecision> advance(std::uint64_t tick,
                                                       std::span<ScheduledPatch *const> patches);

  private:
    PatchExecutor executor_;
};

} // namespace antcolonysim

#pragma once

#include <chrono>
#include <cstdint>

namespace antcolonysim {

class SnapshotReader;
class SnapshotWriter;

class SimulationClock {
  public:
    void readSnapshot(SnapshotReader &reader);
    void writeSnapshot(SnapshotWriter &writer) const;
    void admit(std::chrono::milliseconds delta) noexcept {
        if (delta > std::chrono::milliseconds::zero())
            pending_ += delta;
    }
    [[nodiscard]] bool ready() const noexcept { return pending_ >= interval; }
    [[nodiscard]] std::uint64_t turns() const noexcept { return turns_; }

    void commit() noexcept {
        pending_ -= interval;
        ++turns_;
    }
    void discardWholeTicks() noexcept { pending_ %= interval; }
    void clearPending() noexcept { pending_ = {}; }
    void restore(std::uint64_t turns) noexcept {
        turns_ = turns;
        clearPending();
    }

  private:
    static constexpr auto interval = std::chrono::milliseconds{125};
    std::chrono::milliseconds pending_{};
    std::uint64_t turns_{};
};

} // namespace antcolonysim

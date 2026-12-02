#pragma once

#include <chrono>
#include <filesystem>

namespace antcolonysim {

class DosSimSave;

enum class AutosaveGeneration { Current, Old, Older };
enum class AutosaveResult { Saved, Busy };

class AutosaveScheduler {
  public:
    static constexpr std::chrono::milliseconds interval = std::chrono::minutes{2};

    // Emit at most one save request for an update, retaining its subinterval remainder.
    [[nodiscard]] bool advance(std::chrono::milliseconds elapsed) noexcept;
    void reset() noexcept {
        elapsed_ = {};
    }

  private:
    std::chrono::milliseconds elapsed_{};
};

class AutosaveStore {
  public:
    // The caller supplies an application-managed directory for the three reserved filenames.
    explicit AutosaveStore(std::filesystem::path directory);

    [[nodiscard]] const std::filesystem::path &directory() const noexcept {
        return directory_;
    }
    [[nodiscard]] std::filesystem::path path(AutosaveGeneration generation) const;

    // Busy indicates that another store owns the directory lock. Filesystem errors throw.
    [[nodiscard]] AutosaveResult save(const DosSimSave &snapshot) const;
    // Saved indicates that the published files are ready, with or without a pending rotation.
    [[nodiscard]] AutosaveResult recover() const;

  private:
    std::filesystem::path directory_;
};

} // namespace antcolonysim

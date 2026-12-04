#include "SaveFiles.h"
#include <atomic>
#include <stdexcept>
#include <string>

namespace antcolonysim::storage {
namespace fs = std::filesystem;
namespace {
class PendingSave {
  public:
    PendingSave(const fs::path &directory, std::span<const std::uint8_t> bytes) {
        static std::atomic<std::uint64_t> sequence{};
        for (int attempt = 0; attempt < 16; ++attempt) {
            path_ = directory / (".save-" + std::to_string(storage::processId()) + "-" +
                                 std::to_string(sequence.fetch_add(1, std::memory_order_relaxed)) + ".tmp");
            if (storage::create(path_, bytes)) return;
        }
        throw std::runtime_error("Could not reserve a temporary save name.");
    }

    ~PendingSave() {
        if (!path_.empty()) {
            try {
                storage::remove(path_);
            } catch (...) {
            }
        }
    }

    void publish(const fs::path &destination, bool replace) {
        if (!storage::publish(path_, destination, replace))
            throw std::runtime_error("The save destination was created during the write.");
        path_.clear();
    }

  private:
    fs::path path_;
};
} // namespace

void writeAtomic(const fs::path &path, std::span<const std::uint8_t> bytes, bool replace) {
    const auto destination = fs::absolute(path);
    const auto existing = storage::kind(destination);
    if (!replace && existing != storage::PathKind::Missing)
        throw std::runtime_error("That save filename already exists. Choose another name or select the existing file.");
    if (existing != storage::PathKind::File && existing != storage::PathKind::Missing)
        throw std::runtime_error("Save destination must be a regular file.");
    if (existing == storage::PathKind::File) storage::checkReplaceable(destination);
    PendingSave pending(destination.parent_path(), bytes);
    pending.publish(destination, existing == storage::PathKind::File);
}
} // namespace antcolonysim::storage

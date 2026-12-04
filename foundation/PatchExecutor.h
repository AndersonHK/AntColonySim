#pragma once

#include <atomic>
#include <condition_variable>
#include <cstddef>
#include <functional>
#include <mutex>
#include <thread>
#include <vector>

namespace antcolonysim {

// One coordinating caller, one exclusive job per patch, one barrier per turn.
// Worker count includes the calling thread. Zero selects hardware concurrency.
class PatchExecutor {
  public:
    explicit PatchExecutor(std::size_t workers = 0);
    ~PatchExecutor();
    PatchExecutor(const PatchExecutor &) = delete;
    PatchExecutor &operator=(const PatchExecutor &) = delete;
    void run(std::size_t count, std::function<void(std::size_t)> job);
    std::size_t workerCount() const noexcept { return workers_; }

  private:
    void consume();
    void worker();
    void stop();

    std::size_t workers_;
    std::vector<std::thread> threads_;
    std::mutex mutex_;
    std::condition_variable wake_, finished_;
    std::atomic<std::size_t> next_{};
    std::size_t count_{}, outstanding_{}, generation_{};
    bool stopping_{};
    std::function<void(std::size_t)> job_;
    std::exception_ptr failure_;
};
}

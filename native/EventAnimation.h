#pragma once

#include "../foundation/Resources.h"

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace antcolonysim {

struct EventAnimationFrame {
    IndexedPicture picture;
    std::chrono::milliseconds duration;
};

struct EventAnimationBitmap {
    std::int16_t id;
    std::chrono::milliseconds duration;
};

class FramePlayback {
  public:
    enum class Mode { Once, Loop };
    explicit FramePlayback(std::vector<std::chrono::milliseconds> durations);

    void start(Mode mode) noexcept;
    [[nodiscard]] bool active() const noexcept;
    [[nodiscard]] std::size_t frame() const noexcept {
        return frame_;
    }
    // Returns elapsed time after a one-shot playback ends.
    std::chrono::milliseconds advance(std::chrono::milliseconds elapsed) noexcept;
    void stop() noexcept;

  private:
    std::vector<std::chrono::milliseconds> durations_;
    std::size_t frame_{};
    std::chrono::milliseconds remaining_{};
    std::optional<std::chrono::milliseconds> period_{std::chrono::milliseconds::zero()};
    Mode mode_ = Mode::Once;
};

class EventAnimation {
  public:
    using Playback = FramePlayback::Mode;

    EventAnimation(Palette palette, std::vector<EventAnimationFrame> frames);
    EventAnimation(const Resources &resources, std::span<const EventAnimationBitmap> frames,
                   std::int16_t paletteId = 0);

    void start(Playback playback = Playback::Once) noexcept;
    [[nodiscard]] bool active() const noexcept;
    void advance(std::chrono::milliseconds elapsed) noexcept;
    void dismiss() noexcept;
    const IndexedPicture *picture() const noexcept {
        return active() ? &frames_[playback_.frame()].picture : nullptr;
    }

    // Overlay the current picture in the center of the row-major RGB framebuffer.
    void render(std::span<std::uint32_t> pixels, int viewportWidth, int viewportHeight) const;

  private:
    Palette palette_;
    std::vector<EventAnimationFrame> frames_;
    FramePlayback playback_;
};

} // namespace antcolonysim

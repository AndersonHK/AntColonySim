#include "EventAnimation.h"

#include <algorithm>
#include <stdexcept>
#include <utility>

namespace antcolonysim {
namespace {

using namespace std::chrono_literals;

std::size_t pixelCount(int width, int height) noexcept {
    return static_cast<std::size_t>(width) * static_cast<std::size_t>(height);
}

std::vector<EventAnimationFrame> loadFrames(const Resources &resources,
                                            std::span<const EventAnimationBitmap> bitmaps) {
    std::vector<EventAnimationFrame> frames;
    frames.reserve(bitmaps.size());
    for (const auto &bitmap : bitmaps) {
        frames.push_back({resources.picture(bitmap.id), bitmap.duration});
    }
    return frames;
}

std::vector<std::chrono::milliseconds> frameDurations(std::span<const EventAnimationFrame> frames) {
    std::vector<std::chrono::milliseconds> durations;
    durations.reserve(frames.size());
    for (const auto &frame : frames) {
        durations.push_back(frame.duration);
    }
    return durations;
}

} // namespace

FramePlayback::FramePlayback(std::vector<std::chrono::milliseconds> durations)
    : durations_(std::move(durations)) {
    if (durations_.empty()) {
        throw std::invalid_argument("An event animation must contain at least one frame");
    }
    for (const auto duration : durations_) {
        if (duration <= 0ms) {
            throw std::invalid_argument("Invalid event animation frame duration");
        }
        if (period_ && duration <= std::chrono::milliseconds::max() - *period_) {
            *period_ += duration;
        } else {
            period_.reset();
        }
    }
}

void FramePlayback::start(Mode mode) noexcept {
    mode_ = mode;
    frame_ = 0;
    remaining_ = durations_.empty() ? 0ms : durations_.front();
}

bool FramePlayback::active() const noexcept {
    return frame_ < durations_.size() && remaining_ > 0ms;
}

std::chrono::milliseconds FramePlayback::advance(std::chrono::milliseconds elapsed) noexcept {
    if (elapsed <= 0ms) {
        return 0ms;
    }
    if (!active()) {
        return elapsed;
    }
    // Whole periods leave both the frame and its remaining time unchanged.
    if (mode_ == Mode::Loop && period_) {
        elapsed %= *period_;
    }
    while (elapsed >= remaining_) {
        elapsed -= remaining_;
        if (frame_ + 1 == durations_.size()) {
            if (mode_ == Mode::Once) {
                stop();
                return elapsed;
            }
            frame_ = 0;
        } else {
            ++frame_;
        }
        remaining_ = durations_[frame_];
    }
    remaining_ -= elapsed;
    return 0ms;
}

void FramePlayback::stop() noexcept {
    remaining_ = 0ms;
}

EventAnimation::EventAnimation(Palette palette, std::vector<EventAnimationFrame> frames)
    : palette_(palette), frames_(std::move(frames)), playback_(frameDurations(frames_)) {
    for (const auto &frame : frames_) {
        const auto &image = frame.picture;
        if (image.width <= 0 || image.height <= 0 ||
            image.pixels.size() != pixelCount(image.width, image.height) ||
            (!image.opaque.empty() && image.opaque.size() != image.pixels.size())) {
            throw std::invalid_argument("Invalid event animation frame");
        }
    }
}

EventAnimation::EventAnimation(const Resources &resources,
                               std::span<const EventAnimationBitmap> frames, std::int16_t paletteId)
    : EventAnimation(resources.palette(paletteId), loadFrames(resources, frames)) {}

void EventAnimation::start(Playback playback) noexcept {
    playback_.start(playback);
}

bool EventAnimation::active() const noexcept {
    return playback_.active();
}

void EventAnimation::advance(std::chrono::milliseconds elapsed) noexcept {
    playback_.advance(elapsed);
}

void EventAnimation::dismiss() noexcept {
    playback_.stop();
}

void EventAnimation::render(std::span<std::uint32_t> pixels, int viewportWidth,
                            int viewportHeight) const {
    if (!active()) {
        return;
    }
    if (viewportWidth <= 0 || viewportHeight <= 0 ||
        pixels.size() < pixelCount(viewportWidth, viewportHeight)) {
        throw std::invalid_argument("Invalid event animation framebuffer");
    }
    const auto &image = frames_[playback_.frame()].picture;
    const int left = (viewportWidth - image.width) / 2;
    const int top = (viewportHeight - image.height) / 2;
    const int right = std::min(viewportWidth, left + image.width);
    const int bottom = std::min(viewportHeight, top + image.height);
    for (int y = std::max(0, top); y < bottom; ++y) {
        const auto sourceRow = pixelCount(y - top, image.width);
        const auto destinationRow = pixelCount(y, viewportWidth);
        for (int x = std::max(0, left); x < right; ++x) {
            const auto source = sourceRow + static_cast<std::size_t>(x - left);
            if (image.opaque.empty() || image.opaque[source] != 0) {
                pixels[destinationRow + static_cast<std::size_t>(x)] =
                    palette_[image.pixels[source]];
            }
        }
    }
}

} // namespace antcolonysim

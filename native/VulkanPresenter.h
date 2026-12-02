#pragma once

#include "Display.h"
#include "VulkanSurface.h"

#include <cstdint>
#include <memory>
#include <span>
#include <string>

namespace antcolonysim {

class IndexedFrameSnapshot;

struct VulkanPresentation {
    std::uint64_t frames{}, indexed{}, maximized{}, fullscreen{};
    std::string error;
};

class VulkanPresenter {
public:
    explicit VulkanPresenter(std::unique_ptr<VulkanSurface> surface, bool verifyDepth = false);
    ~VulkanPresenter();

    // The host thread samples its drawable and replaces the pending frame. The
    // render thread owns any frame already in progress.
    void submit(std::span<const std::uint32_t> pixels, int sourceWidth, int sourceHeight,
                FramePlacement placement, bool maximized, bool fullscreen);
    void submit(IndexedFrameSnapshot frame, FramePlacement placement, bool maximized, bool fullscreen);
    void invalidate();
    void finish() noexcept;
    [[nodiscard]] VulkanPresentation takePresentation();
    [[nodiscard]] bool supportsIndexedComposite() const noexcept;
    [[nodiscard]] unsigned verifiedDepthFrames() const noexcept;
    [[nodiscard]] const std::string& deviceName() const noexcept;

private:
    struct State;
    struct Worker;
    std::unique_ptr<State> state_;
    std::unique_ptr<Worker> worker_;
};

} // namespace antcolonysim

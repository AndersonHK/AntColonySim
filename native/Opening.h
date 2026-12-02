#pragma once

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>

namespace antcolonysim {

class Resources;

enum class OpeningScene { Logo, Intro, Chooser };
enum class OpeningChoice { Tutorial, QuickGame, FullGame, Experimental, LoadGame, Quit };

class Opening {
  public:
    static constexpr int width = 640;
    static constexpr int height = 480;

    explicit Opening(const Resources &resources);
    ~Opening();
    [[nodiscard]] OpeningScene scene() const noexcept {
        return scene_;
    }

    void update(std::chrono::milliseconds elapsed) noexcept;
    void key(int virtualKey) noexcept;
    void click(int x, int y) noexcept;
    void render(std::span<std::uint32_t> pixels) const;
    [[nodiscard]] std::optional<OpeningChoice> takeChoice() noexcept;
    void resetChooser() noexcept;

  private:
    struct Frames;
    std::unique_ptr<const Frames> frames_;
    OpeningScene scene_ = OpeningScene::Logo;
    std::chrono::milliseconds remaining_{};
    std::optional<std::size_t> pressedButton_;
    std::optional<OpeningChoice> choice_;

    void press(std::size_t button) noexcept;
};

} // namespace antcolonysim

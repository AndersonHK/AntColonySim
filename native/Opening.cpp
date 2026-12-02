#include "Opening.h"
#include "GuiResources.h"
namespace antcolonysim {
using namespace ui;
using namespace std::chrono_literals;
constexpr int scenarioWindow = 2;
constexpr auto choiceByObject = std::array{
    OpeningChoice::QuickGame, OpeningChoice::FullGame, OpeningChoice::Experimental,
    OpeningChoice::Quit,      OpeningChoice::Tutorial, OpeningChoice::LoadGame,
};

struct Opening::Frames {
    explicit Frames(const Resources &resources) : palette(resources.palette()) {
        Canvas splash(15);
        const auto logo = resources.picture(0x6d63);
        splash.picture(logo, (width - logo.width) / 2, (height - logo.height) / 2);
        frames[static_cast<std::size_t>(OpeningScene::Logo)] = std::move(splash).release();
        const BitmapFont menuFont(resources.fontFile(3));
        const BitmapFont dialogFont(resources.fontFile(2));
        const auto colors = requiredRecord(resources, ResourceKind::Window, 0x81);
        auto background = desktop(resources, menuFont);
        auto intro = background;
        drawWindow(intro, resources, readWindow(resources, 3), colors, dialogFont);
        frames[static_cast<std::size_t>(OpeningScene::Intro)] = std::move(intro).release();
        auto scenario = background;
        const auto window = readWindow(resources, scenarioWindow);
        drawWindow(scenario, resources, window, colors, dialogFont);
        for (std::size_t i = 0; i < buttons.size(); ++i) {
            const auto index = i + 2U;
            if (index >= window.size() || !window[index].visible() || !window[index].selectable()) {
                invalidResource("Missing SimAnt scenario button");
            }
            buttons[i] = window[index].rect;
        }
        frames[static_cast<std::size_t>(OpeningScene::Chooser)] = std::move(scenario).release();
    }

    Palette palette;
    std::array<std::vector<Byte>, 3> frames;
    std::array<Rect, choiceByObject.size()> buttons;
};
Opening::Opening(const Resources &resources)
    : frames_(std::make_unique<Frames>(resources)), remaining_(3955ms) {}
Opening::~Opening() = default;
void Opening::update(std::chrono::milliseconds elapsed) noexcept {
    while (scene_ != OpeningScene::Chooser) {
        if (elapsed < remaining_) {
            remaining_ -= elapsed;
            return;
        }
        elapsed -= remaining_;
        if (scene_ == OpeningScene::Logo) {
            scene_ = OpeningScene::Intro;
            remaining_ = 39547ms;
        } else
            resetChooser();
    }
    if (!pressedButton_)
        return;
    remaining_ -= elapsed;
    if (remaining_.count() <= 0) {
        choice_ = choiceByObject[*pressedButton_];
        pressedButton_.reset();
    }
}
void Opening::press(std::size_t button) noexcept {
    if (!pressedButton_ && !choice_) {
        pressedButton_ = button;
        remaining_ = 275ms;
    }
}

void Opening::key(int virtualKey) noexcept {
    if (scene_ == OpeningScene::Intro) {
        if (virtualKey != 0x10 && virtualKey != 0x11 && virtualKey != 0x12)
            resetChooser();
        return;
    }
    if (scene_ != OpeningScene::Chooser)
        return;
    switch (virtualKey) {
    case 0x0d: // Enter
    case 'Q':
        press(0);
        break;
    case 'F':
        press(1);
        break;
    case 'E':
        press(2);
        break;
    case 0x1b: // Escape
        press(3);
        break;
    case 'T':
        press(4);
        break;
    case 'L':
        press(5);
        break;
    }
}

void Opening::click(int x, int y) noexcept {
    if (scene_ == OpeningScene::Logo) {
        update(remaining_);
        return;
    }
    if (scene_ == OpeningScene::Intro) {
        resetChooser();
        return;
    }
    if (scene_ != OpeningScene::Chooser)
        return;
    {
        for (std::size_t i = 0; i < frames_->buttons.size(); ++i) {
            if (frames_->buttons[i].contains(x, y)) {
                press(i);
                return;
            }
        }
    }
}

void Opening::render(std::span<std::uint32_t> pixels) const {
    if (pixels.size() < pixelCount) {
        throw std::invalid_argument("The opening framebuffer is smaller than 640x480");
    }
    const auto &frame = frames_->frames[static_cast<std::size_t>(scene_)];
    std::ranges::transform(frame, pixels.begin(),
                           [this](Byte pixel) { return frames_->palette[pixel]; });
    if (pressedButton_) {
        const auto rect = intersect(frames_->buttons[*pressedButton_], screen);
        for (int y = rect.top(); y < rect.bottom(); ++y) {
            for (int x = rect.left(); x < rect.right(); ++x) {
                const auto offset = pixelOffset(x, y);
                pixels[offset] = frames_->palette[frame[offset] ^ 0x0fU];
            }
        }
    }
}

std::optional<OpeningChoice> Opening::takeChoice() noexcept {
    return std::exchange(choice_, std::nullopt);
}

void Opening::resetChooser() noexcept {
    scene_ = OpeningScene::Chooser;
    remaining_ = 0ms;
    pressedButton_.reset();
    choice_.reset();
}

} // namespace antcolonysim

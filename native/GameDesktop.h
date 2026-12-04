#pragma once
#include "EventPictures.h"
#include "IndexedCompositeFrame.h"
#include <chrono>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <array>
#include <vector>

namespace antcolonysim {
class QuickGame;
class Resources;
class DosSimSave;
enum class DesktopAction { NewGame, Load, Save, SaveAs, Quit, Volume, PrepareData, DisplayScale };
enum class DesktopCue { FirstWorkerEgg, FirstWorkerHatch };
struct TimedDesktopCue {
    DesktopCue cue;
    std::chrono::milliseconds withinUpdate;
    bool operator==(const TimedDesktopCue &) const = default;
};
enum class DesktopPointerPhase { Down, Move, Up };
enum class DesktopClick { Primary, Secondary, DoublePrimary };

[[nodiscard]] constexpr bool alternateWorldAction(DesktopClick click, bool experimental) {
    return click == DesktopClick::Secondary ||
           (click == DesktopClick::DoublePrimary && !experimental);
}
struct DesktopEvent {
    DesktopAction action;
    unsigned value{};
};
class GameDesktop {
  public:
    explicit GameDesktop(const Resources &resources, unsigned volume);
    ~GameDesktop();
    void setBuildLabel(std::string label);
    void setDoubleClickInterval(std::chrono::milliseconds interval);
    void setDisplayScalePercent(int percent);
    [[nodiscard]] int displayScalePercent() const;
    void setSystemDisplayScale(int percent);
    void setAboutCredits(std::vector<std::string> credits);
    bool advanceAbout(std::chrono::milliseconds elapsed);
    void begin(QuickGame &game, bool preserveHeldMove = false);
    void beginOpening();
    void observe(QuickGame &game);
    void resize(int logicalWidth, int logicalHeight);
    [[nodiscard]] int width() const noexcept;
    [[nodiscard]] int height() const noexcept;
    [[nodiscard]] std::vector<TimedDesktopCue> takeCues();
    // These spans stay valid until the next desktop render.
    IndexedCompositeFrame layers(const QuickGame &game);
    [[nodiscard]] IndexedFrameSnapshot snapshot(const QuickGame &game);
    void showEventPicture(EventPictureSpec picture);
    [[nodiscard]] bool eventPictureActive() const noexcept;
    bool advancePresentation(std::chrono::milliseconds elapsed);
    bool advancePresentation(QuickGame &game, std::chrono::milliseconds elapsed,
                             std::chrono::steady_clock::time_point now = std::chrono::steady_clock::now());
    void renderOpening(std::span<std::uint32_t> output);
    bool openingPointer(DesktopPointerPhase phase, int x, int y);
    bool openingKey(int key);
    void writeDosOptions(DosSimSave &) const;
    std::vector<std::uint8_t> nativeOptions(
        std::chrono::steady_clock::time_point now = std::chrono::steady_clock::now()) const;
    static void validateNativeOptions(std::span<const std::uint8_t> bytes);
    void applyNativeOptions(QuickGame &, std::span<const std::uint8_t> bytes,
                            std::chrono::steady_clock::time_point now = std::chrono::steady_clock::now());
    void readDosOptions(QuickGame &, const DosSimSave &);
    void down(QuickGame &game, int x, int y, bool alternate);
    void down(QuickGame &game, int x, int y, DesktopClick click, bool alternateModifier = false,
              std::chrono::steady_clock::time_point now = std::chrono::steady_clock::now());
    void move(QuickGame &game, int x, int y, std::optional<bool> erase = std::nullopt);
    void up(QuickGame &game, int x, int y);
    bool scrollInfo(int x, int y, int deltaPixels);
    void cancelPointer();
    bool openMenu(wchar_t mnemonic);
    bool key(QuickGame &game, int key);
    std::optional<DesktopEvent> takeEvent();
    int speedFactor() const;
    std::chrono::milliseconds simulationElapsed(std::chrono::milliseconds elapsed);
    bool soundEnabled() const;
    bool musicEnabled() const;
    bool yardInFront() const;
    int visibleYardMode() const;
    std::array<int, 4> viewBounds() const;

  private:
    struct State;
    std::unique_ptr<State> state_;
};
} // namespace antcolonysim

#include "Replay.h"
#include "YardFixture.h"

#include "GameDesktop.h"
#include "Opening.h"
#include "QuickGame.h"
#include "Resources.h"
#include "native/GameAudio.h"
#include "../tests/IndexedFrameOracle.h"

#include <algorithm>
#include <charconv>
#include <chrono>
#include <cstdint>
#include <fstream>
#include <iostream>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace {

using namespace antcolonysim;
using namespace std::chrono_literals;
using Clock = std::chrono::steady_clock;

template <class Integer>
Integer number(std::string_view text) {
    const bool hex = text.starts_with("0x");
    const auto digits = hex ? text.substr(2) : text;
    Integer result{};
    const auto [end, error] = std::from_chars(digits.data(), digits.data() + digits.size(),
                                              result, hex ? 16 : 10);
    if (error != std::errc{} || end != digits.data() + digits.size())
        throw std::runtime_error("Invalid number '" + std::string(text) + "'");
    return result;
}

std::string formatHash(std::uint64_t hash) {
    std::ostringstream out;
    out << "0x" << std::hex << hash;
    return out.str();
}

std::string pointLabel(GridPoint point) {
    return std::to_string(point.x) + ',' + std::to_string(point.y);
}

DosSimSave starvingPlayerFixture(const Resources &resources) {
    using Side = Nest::Colony;
    QuickGame source(resources, 16);
    auto save = source.toDos();
    const auto brood = source.yellow();
    const auto slot = static_cast<std::size_t>(save.get("ListIndexB"));
    save.set("BlistX", brood.x, slot);
    save.set("BlistY", brood.y, slot);
    save.set("BlistT", 1, slot);
    save.set("BlistM", 8, slot);
    save.set("ListIndexB", static_cast<int>(slot + 1));
    source.showPlane(false, Side::Black);
    GridPoint deathSite{93, 20};
    while (deathSite.x < SurfaceWorld::width &&
           (source.groundAt(deathSite.x, deathSite.y) >= 0x38 || source.lifeAt(deathSite.x, deathSite.y)))
        ++deathSite.x;
    if (deathSite.x == SurfaceWorld::width)
        throw std::runtime_error("The death replay fixture has no open surface tile");
    save.set("MeLocX", deathSite.x);
    save.set("MeLocY", deathSite.y);
    save.set("MePlane", 1);
    save.set("MeHealth", 0);
    save.set("SpidOn", 0);
    save.set("MapPlane", 2);
    save.set("GameSpeed", 1);
    save.set("OptionStates", 1, 3);
    return save;
}

int keyCode(std::string_view key) {
    constexpr std::pair<std::string_view, int> controls[]{
        {"Enter", 13}, {"Escape", 27}, {"Space", 32}, {"Tab", 9}, {"Backspace", 8},
        {"Left", 37}, {"Up", 38}, {"Right", 39}, {"Down", 40}, {"F10", 121},
    };
    for (const auto &[name, code] : controls) {
        if (key == name)
            return code;
    }
    if (key.size() == 1 && ((key.front() >= 'A' && key.front() <= 'Z') ||
                            (key.front() >= '0' && key.front() <= '9')))
        return key.front();
    throw std::runtime_error("Unknown key '" + std::string(key) + "'");
}

std::string_view eventName(DesktopAction action) {
    switch (action) {
    case DesktopAction::NewGame: return "new-game";
    case DesktopAction::Load: return "load";
    case DesktopAction::Save: return "save";
    case DesktopAction::SaveAs: return "save-as";
    case DesktopAction::Quit: return "quit";
    case DesktopAction::Volume: return "volume";
    case DesktopAction::PrepareData: return "prepare-data";
    case DesktopAction::DisplayScale: return "display-scale";
    }
    throw std::logic_error("Unknown desktop event");
}

class Replay {
  public:
    explicit Replay(const Resources &resources)
        : resources_(resources), opening_(resources),
          desktop_(resources, PcmPlayer::defaultVolumePercent), audio_(resources, AudioOutput::Offline) {
        desktop_.beginOpening();
        desktop_.setDoubleClickInterval(500ms);
    }

    void execute(const std::vector<std::string> &words);
    void finish() {
        syncAudio();
        if (dialogChoice_)
            throw std::runtime_error("The queued file slot was never selected by a UI file action");
        std::cout << "Replay passed " << assertions_ << " assertions in " << ticks_
                  << " timer updates with " << audio_.player().deviceOpenAttempts() << " audio device opens.\n";
    }

  private:
    const Resources &resources_;
    Opening opening_;
    GameDesktop desktop_;
    GameAudio audio_;
    std::unique_ptr<QuickGame> game_;
    using SaveSlot = std::variant<std::vector<std::uint8_t>, DosSimSave>;
    std::map<std::string, SaveSlot> saves_;
    std::map<std::string, std::string> observed_;
    std::optional<std::string> dialogChoice_;
    std::optional<GridPoint> watchedPatch_;
    std::string currentSave_;
    std::string_view event_ = "none";
    std::chrono::milliseconds now_{};
    std::uint64_t ticks_{}, assertions_{};
    std::uint16_t seed_ = 0x3751;
    std::size_t workers_ = 1;
    bool closed_{}, alternatePointer_{};

    void tick(std::chrono::milliseconds elapsed);
    void pointer(DesktopPointerPhase phase, int x, int y, std::string_view button = "primary");
    void key(int code);
    void chooseGame();
    void leaveGame();
    void dispatch();
    void fileAction(DesktopAction action);
    [[nodiscard]] Clock::time_point clock() const { return Clock::time_point{} + now_; }
    [[nodiscard]] std::string field(std::string_view name);
    void syncAudio() {
        if (!audio_.waitIdle(5s))
            throw std::runtime_error("The offline audio queue did not drain");
        if (!audio_.player().offline() || audio_.player().deviceOpenAttempts() != 0)
            throw std::logic_error("Replay audio left the offline backend");
    }
};

void Replay::leaveGame() {
    game_.reset();
    currentSave_.clear();
    opening_.resetChooser();
    desktop_.beginOpening();
    audio_.leaveSession();
}

void Replay::chooseGame() {
    const auto choice = opening_.takeChoice();
    if (!choice)
        return;
    switch (*choice) {
    case OpeningChoice::Quit:
        closed_ = true;
        event_ = "quit";
        return;
    case OpeningChoice::LoadGame:
        opening_.resetChooser();
        fileAction(DesktopAction::Load);
        return;
    default:
        break;
    }
    const auto mode = *choice == OpeningChoice::FullGame ? GameMode::Full
                    : *choice == OpeningChoice::Experimental ? GameMode::Experimental
                    : *choice == OpeningChoice::Tutorial ? GameMode::Tutorial : GameMode::Quick;
    game_ = std::make_unique<QuickGame>(resources_, seed_, mode, workers_);
    desktop_.begin(*game_);
    audio_.beginSession(*game_);
}

void Replay::fileAction(DesktopAction action) {
    event_ = eventName(action);
    const auto slot = action == DesktopAction::Save && !currentSave_.empty()
                          ? currentSave_ : std::exchange(dialogChoice_, std::nullopt).value_or("");
    if (slot.empty())
        throw std::runtime_error("Choose a replay file slot before invoking a save or load dialog");
    if (action == DesktopAction::Load) {
        const auto saved = saves_.find(slot);
        if (saved == saves_.end())
            throw std::runtime_error("No save in replay file slot '" + slot + "'");
        if (const auto *dos = std::get_if<DosSimSave>(&saved->second)) {
            game_ = QuickGame::fromDos(resources_, *dos, workers_);
            desktop_.begin(*game_);
            desktop_.readDosOptions(*game_, *dos);
            currentSave_.clear();
        } else {
            std::vector<std::uint8_t> options;
            auto loaded = QuickGame::fromNative(resources_, std::get<std::vector<std::uint8_t>>(saved->second),
                                                workers_, &options);
            GameDesktop::validateNativeOptions(options);
            game_ = std::move(loaded);
            desktop_.begin(*game_, true);
            desktop_.applyNativeOptions(*game_, options, clock());
            currentSave_ = slot;
        }
        audio_.beginSession(*game_);
    } else {
        if (!game_)
            throw std::runtime_error("Start a game before saving");
        saves_[slot] = game_->toNative(desktop_.nativeOptions(clock()));
        currentSave_ = slot;
    }
}

void Replay::dispatch() {
    if (game_)
        desktop_.observe(*game_);
    const auto event = desktop_.takeEvent();
    if (!event)
        return;
    event_ = eventName(event->action);
    switch (event->action) {
    case DesktopAction::NewGame: leaveGame(); break;
    case DesktopAction::Quit: closed_ = true; break;
    case DesktopAction::Volume: audio_.player().setVolumePercent(event->value); break;
    case DesktopAction::Save:
    case DesktopAction::SaveAs:
    case DesktopAction::Load: fileAction(event->action); break;
    case DesktopAction::DisplayScale:
    case DesktopAction::PrepareData: break;
    }
}

void Replay::tick(std::chrono::milliseconds elapsed) {
    ++ticks_;
    now_ += elapsed;
    const auto admitted = std::min(elapsed, 250ms);
    if (game_) {
        const auto before = game_->yellow();
        if (!desktop_.advancePresentation(*game_, elapsed, clock())) {
            const auto step = game_->update(desktop_.simulationElapsed(elapsed), true);
            if (step == Nest::StepResult::Digging || step == Nest::StepResult::Dug)
                audio_.effect(SoundEffect::Dig, desktop_.soundEnabled());
            else if (step == Nest::StepResult::Rejected)
                audio_.effect(SoundEffect::Reject, desktop_.soundEnabled());
            else if (step == Nest::StepResult::FoodHandled)
                audio_.effect(SoundEffect::Food, desktop_.soundEnabled());
        }
        if (game_->yellow().underground != before.underground)
            audio_.travel();
    } else {
        if (!desktop_.advanceAbout(elapsed))
            opening_.update(elapsed);
        chooseGame();
    }
    dispatch();
    audio_.update(admitted, now_, game_.get(), desktop_, !game_ && opening_.scene() == OpeningScene::Intro);
}

void Replay::key(int code) {
    if (game_) {
        if (!desktop_.key(*game_, code)) {
            switch (code) {
            case 37: game_->pan(-1, 0); break;
            case 38: game_->pan(0, -1); break;
            case 39: game_->pan(1, 0); break;
            case 40: game_->pan(0, 1); break;
            case 9: game_->switchView(); break;
            case 27: leaveGame(); break;
            }
        }
    } else if (opening_.scene() == OpeningScene::Logo || !desktop_.openingKey(code)) {
        opening_.key(code);
        chooseGame();
    }
    dispatch();
}

void Replay::pointer(DesktopPointerPhase phase, int x, int y, std::string_view button) {
    if (game_) {
        switch (phase) {
        case DesktopPointerPhase::Down: {
            const auto click = button == "secondary" ? DesktopClick::Secondary
                             : button == "double" ? DesktopClick::DoublePrimary : DesktopClick::Primary;
            alternatePointer_ = click == DesktopClick::Secondary || button == "alt";
            desktop_.down(*game_, x, y, click, button == "alt", clock());
            break;
        }
        case DesktopPointerPhase::Move: desktop_.move(*game_, x, y, alternatePointer_); break;
        case DesktopPointerPhase::Up:
            desktop_.up(*game_, x, y);
            alternatePointer_ = false;
            break;
        }
    } else {
        const bool consumed = opening_.scene() != OpeningScene::Logo && desktop_.openingPointer(phase, x, y);
        if (phase == DesktopPointerPhase::Down && !consumed) {
            opening_.click(x, y);
            chooseGame();
        }
    }
    dispatch();
}

std::string Replay::field(std::string_view name) {
    if (name == "scene") {
        if (closed_) return "closed";
        if (game_) return "game";
        switch (opening_.scene()) {
        case OpeningScene::Logo: return "logo";
        case OpeningScene::Intro: return "intro";
        case OpeningScene::Chooser: return "chooser";
        }
    }
    if (name == "frame") {
        std::vector<std::uint32_t> pixels(IndexedCompositeFrame::pixelsFor(desktop_.width(), desktop_.height()));
        if (game_) {
            const auto frame = desktop_.snapshot(*game_);
            antcolonysim::test::composeFrame(frame.view(), pixels);
        } else {
            opening_.render(pixels);
            if (opening_.scene() != OpeningScene::Logo)
                desktop_.renderOpening(pixels);
        }
        return formatHash(antcolonysim::headless::replayHash(std::span{std::as_const(pixels)}));
    }
    if (name == "event") return std::string(event_);
    if (name == "speed") return std::to_string(desktop_.speedFactor());
    if (name == "sound") return desktop_.soundEnabled() ? "on" : "off";
    if (name == "music") return desktop_.musicEnabled() ? "on" : "off";
    if (name == "volume") return std::to_string(audio_.player().volumePercent());
    if (name == "audio-samples") return std::to_string(audio_.player().offlineSampleCursor());
    if (name == "mixed-frames") return std::to_string(audio_.mixedFrames());
    if (name == "device-opens") return std::to_string(audio_.player().deviceOpenAttempts());
    if (name == "dig-starts") return std::to_string(audio_.digStarts());
    if (name == "effect-volume")
        return std::to_string(audio_.player().evidence(AudioChannel::Effects).volumePercentAtStart);
    if (name == "music-clips" || name == "ambient-clips" || name == "effect-clips") {
        const auto channel = name == "music-clips" ? AudioChannel::Music
                           : name == "ambient-clips" ? AudioChannel::Ambient : AudioChannel::Effects;
        return std::to_string(audio_.player().evidence(channel).acceptedClips);
    }
    if (game_) {
        const auto &colony = game_->simulation();
        if (name == "turns") return std::to_string(game_->turns());
        if (name == "actions") return std::to_string(game_->actionCount());
        if (name == "entrance") return std::to_string(game_->lastEntranceColumn(game_->viewedColony()));
        if (name == "player") return pointLabel({game_->yellow().x, game_->yellow().y});
        if (name == "state") return formatHash(antcolonysim::headless::snapshotHash(game_->toNative()));
        if (name == "session") {
            const auto bytes = game_->toNative(desktop_.nativeOptions(clock()));
            return formatHash(antcolonysim::headless::snapshotHash(bytes));
        }
        if (name == "view") {
            if (!game_->underground()) return "surface";
            return game_->viewedColony() == Nest::Colony::Black ? "black" : "red";
        }
        if (name == "player-plane") return game_->yellow().underground ? "nest" : "surface";
        if (name == "camera") {
            const auto [x, y] = game_->viewOrigin();
            return pointLabel({x, y});
        }
        if (name == "player-deaths") return std::to_string(colony.encounters().playerDeaths());
        if (name == "rebirths") return std::to_string(colony.encounters().rebirths);
        if (name == "death-site" || name == "yellow-corpse") {
            const auto &death = colony.latestPlayerDeath();
            if (name == "yellow-corpse")
                return death && colony.corpseAt(death->at) == AntCorpse::Yellow ? "yes" : "no";
            if (!death) return "none";
            return pointLabel({death->at.x, death->at.y});
        }
        if (name == "mode") {
            switch (game_->mode()) {
            case GameMode::Quick: return "quick";
            case GameMode::Tutorial: return "tutorial";
            case GameMode::Full: return "full";
            case GameMode::Experimental: return "experimental";
            }
        }
        if (game_->mode() == GameMode::Full) {
            if (name == "yard-patch") return pointLabel(game_->yard().current());
            if (name == "yard-mode") return std::to_string(desktop_.visibleYardMode());
            if (name == "queen-reserve") return std::to_string(game_->yard().queens());
            if (watchedPatch_) {
                const auto &patch = game_->simulationAt(watchedPatch_->x, watchedPatch_->y);
                const auto &black = patch.census(Nest::Colony::Black);
                if (name == "patch-turns") return std::to_string(patch.turns());
                if (name == "patch-player") return patch.playerAlive() ? "yes" : "no";
                if (name == "patch-black-queen") return black.queenAlive ? "yes" : "no";
                if (name == "patch-black-eggs") return std::to_string(black.eggs);
                if (name == "patch-black-hatched") return std::to_string(black.hatched);
                if (name == "patch-black-adults") return std::to_string(black.adults());
                if (name == "patch-red-queen") return patch.census(Nest::Colony::Red).queenAlive ? "yes" : "no";
            }
        }
    }
    throw std::runtime_error("Unavailable replay field '" + std::string(name) + "'");
}

void Replay::execute(const std::vector<std::string> &words) {
    const auto &cmd = words[0];
    const auto size = words.size();
    if (cmd == "expect" && size == 4) {
        const auto actual = field(words[1]);
        const auto &value = words[3];
        const auto expected = value.starts_with('$') ? observed_.at(value.substr(1)) : value;
        const auto &comparison = words[2];
        bool passed;
        if (comparison == "==") passed = actual == expected;
        else if (comparison == "!=") passed = actual != expected;
        else if (comparison == ">=") passed = number<std::uint64_t>(actual) >= number<std::uint64_t>(expected);
        else if (comparison == ">") passed = number<std::uint64_t>(actual) > number<std::uint64_t>(expected);
        else throw std::runtime_error("Unknown comparison '" + comparison + "'");
        if (!passed)
            throw std::runtime_error("Expected " + words[1] + " " + comparison + " " + expected + ", got " + actual);
        ++assertions_;
    } else if (cmd == "remember" && size == 3) {
        if (!observed_.emplace(words[1], field(words[2])).second)
            throw std::runtime_error("Already recorded '" + words[1] + "'");
    } else if (cmd == "print" && size == 2) {
        std::cout << words[1] << '=' << field(words[1]) << '\n';
    } else if (closed_) {
        throw std::runtime_error("The replay has already closed");
    } else if (cmd == "seed" && size == 2 && opening_.scene() == OpeningScene::Logo) {
        seed_ = number<std::uint16_t>(words[1]);
    } else if (cmd == "workers" && size == 2) {
        workers_ = number<std::size_t>(words[1]);
    } else if (cmd == "fixture" && size == 3 &&
               (words[1] == "contested-yard" || words[1] == "starving-player")) {
        if (saves_.contains(words[2]))
            throw std::runtime_error("Replay file slot already exists '" + words[2] + "'");
        saves_.emplace(words[2], words[1] == "contested-yard"
                      ? antcolonysim::headless::populatedYard(resources_, true)
                      : starvingPlayerFixture(resources_));
    } else if (cmd == "watch" && size == 3) {
        const GridPoint patch{number<int>(words[1]), number<int>(words[2])};
        if (!YardCampaign::contains(patch.x, patch.y))
            throw std::runtime_error("Yard patch is outside the map: " + pointLabel(patch));
        watchedPatch_ = patch;
    } else if (cmd == "choose" && size == 2 && !dialogChoice_) {
        dialogChoice_ = words[1];
    } else if (cmd == "checkpoint" && size == 2 && game_) {
        if (saves_.contains(words[1]))
            throw std::runtime_error("Replay file slot already exists '" + words[1] + "'");
        saves_.emplace(words[1], game_->toNative(desktop_.nativeOptions(clock())));
    } else if (cmd == "tick" && (size == 2 || size == 3)) {
        const auto elapsed = std::chrono::milliseconds{number<unsigned>(words[1])};
        const auto count = size == 3 ? number<unsigned>(words[2]) : 1u;
        if (!count)
            throw std::runtime_error("A tick count must be positive");
        for (unsigned i = 0; i < count && !closed_; ++i)
            tick(elapsed);
        syncAudio();
    } else if (cmd == "key" && size == 2) {
        key(keyCode(words[1]));
    } else if (cmd == "menu" && size == 2 && words[1].size() == 1) {
        if ((!game_ && opening_.scene() == OpeningScene::Logo) ||
            !desktop_.openMenu(static_cast<wchar_t>(words[1].front())))
            throw std::runtime_error("The menu mnemonic is unavailable");
        dispatch();
    } else if (((cmd == "click" || cmd == "down") && (size == 3 || size == 4)) ||
               ((cmd == "move" || cmd == "up") && size == 3)) {
        const auto x = number<int>(words[1]);
        const auto y = number<int>(words[2]);
        const auto button = size == 4 ? std::string_view{words[3]} : std::string_view{"primary"};
        if (button != "primary" && button != "secondary" && button != "double" && button != "alt")
            throw std::runtime_error("Unknown pointer button '" + std::string(button) + "'");
        const auto phase = cmd == "move" ? DesktopPointerPhase::Move
                         : cmd == "up" ? DesktopPointerPhase::Up : DesktopPointerPhase::Down;
        pointer(phase, x, y, button);
        if (cmd == "click" && !closed_)
            pointer(DesktopPointerPhase::Up, x, y);
    } else {
        throw std::runtime_error("Invalid replay command '" + cmd + "'");
    }
}

} // namespace

void runReplay(const std::filesystem::path &script, const std::filesystem::path &data) {
    std::ifstream input(script);
    if (!input)
        throw std::runtime_error("Cannot read replay script " + script.string());
    const Resources resources(data);
    Replay replay(resources);
    std::size_t lineNumber = 0;
    try {
        for (std::string line; std::getline(input, line);) {
            ++lineNumber;
            const auto comment = line.find('#');
            std::istringstream tokens(line.substr(0, comment));
            std::vector<std::string> words;
            for (std::string word; tokens >> word;)
                words.push_back(std::move(word));
            if (!words.empty())
                replay.execute(words);
        }
        if (input.bad())
            throw std::runtime_error("Could not finish reading the replay script");
        replay.finish();
    } catch (const std::exception &error) {
        throw std::runtime_error(script.string() + ':' + std::to_string(lineNumber) + ": " + error.what());
    }
}

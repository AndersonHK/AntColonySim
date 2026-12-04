#include "../tests/IndexedFrameOracle.h"
#include "Opening.h"
#include "DosSimPoint.h"
#include "GameDesktop.h"
#include "SessionFiles.h"
#include "NativeSnapshot.h"
#include "Resources.h"
#include "LocalTables.h"
#include "foundation/Soundtrack.h"
#include "foundation/SoundEffects.h"
#include "native/Audio.h"
#include "native/AudioCueQueue.h"
#include "SurfaceWorld.h"
#include "QuickGame.h"
#include "Replay.h"
#include "DosSimSave.h"
#include "platform/UserDirectories.h"
#include <chrono>
#include <algorithm>
#include <array>
#include <charconv>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <set>
#include <stdexcept>
#include <string_view>
#include <vector>
void checkResources(const std::filesystem::path&, const antcolonysim::Resources&);
void checkTiles(const antcolonysim::Resources&);
void checkSurface();
void checkTraversal(const antcolonysim::Resources&);
void checkPlayerInputs(const antcolonysim::Resources &);
void checkAllStartingExits();
void checkDisplayFit();
namespace antcolonysim { void checkSoundEffects(const Resources&); }

void checkColony(const antcolonysim::Resources&);
void checkDosColony();
void checkInfoCards(const antcolonysim::Resources&);
void checkWindowStack();
void checkDesktop(const antcolonysim::Resources&);
void checkMidiMusic();
void checkCardViewer();
void checkMenuBar();
void checkDistanceField();
void checkAllocation();
void checkAudioSettings();
void checkOfflinePcm();

void checkAutosave();
void checkDosSimSave();
void checkWorldDos();
void checkBroodPassage(const antcolonysim::Resources &);

void checkAntCombat();
void checkRaidPolicy();
void checkContextOverlay();
void checkFoodExchange();
void checkNestDepth();
void checkChamberSteering();
void checkNourishment();
void checkNursing(const antcolonysim::Resources &);
void checkPatchSeeds();
void checkFounderPlacement();
void checkPortableStorage();
void checkPredator();
void checkSceneAudio();
void checkScentNavigation();
void checkSimulationArchitecture(const antcolonysim::Resources &);
void checkSimulationArchitectureCore();
void checkLocalTables();
void checkRoomScenes();
void checkRoomImport();
void checkEventComposition();
void checkSpiderView();
void checkWindowPresentation();
void checkMap(const antcolonysim::Resources&);
void checkEncounter(const antcolonysim::Resources&);
void checkScenarios(const antcolonysim::Resources &);
void checkEventAnimation();
void checkEnvironmentalEffects();
void checkEventPictures(const antcolonysim::Resources &);
void checkYardLife(const antcolonysim::Resources &);
void checkColonyTraffic(const antcolonysim::Resources&);
void checkQueenCare();
void checkNativeSession(const antcolonysim::Resources &);
void checkNativeEnvelope();
void checkLongNativeSession(const antcolonysim::Resources &, unsigned ticks);
void benchmarkNativeSession(const antcolonysim::Resources &, unsigned ticks, std::size_t workers);
void benchmarkSavedSession(const antcolonysim::Resources &, const std::filesystem::path &,
                           unsigned ticks, std::size_t workers);
namespace {
using namespace antcolonysim;
using namespace std::chrono_literals;
using Frame = std::vector<std::uint32_t>;
void require(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}
void saveFrame(const std::filesystem::path& dir, const char* name, const Frame& frame) {
    if (dir.empty()) return;
    std::filesystem::create_directories(dir);
    std::ofstream file(dir / name, std::ios::binary);
    file << "P6\n" << Opening::width << " " << Opening::height << "\n255\n";
    for (const auto pixel : frame) {
        for (int shift : {16, 8, 0}) file.put(static_cast<char>((pixel >> shift) & 255));
    }
    if (!file) throw std::runtime_error("Failed to write frame.");
}
void check(const std::filesystem::path& data, const std::filesystem::path& output) {
    static_assert(sizeof(void*) == 8 && __cplusplus >= 202002L);
    checkDisplayFit();
    const Resources resources(data);
    checkAntCombat();
    checkRaidPolicy();
    checkDosColony();
    checkContextOverlay();
    checkFoodExchange();
    checkNestDepth();
    checkChamberSteering();
    checkNourishment();
    checkNursing(resources);
    checkPatchSeeds();
    checkFounderPlacement();
    checkPredator();
    checkSceneAudio();
    checkScentNavigation();
    checkSpiderView();
    checkLocalTables();
    checkRoomScenes();
    checkRoomImport();
    checkEventComposition();
    checkSimulationArchitecture(resources);
    checkMap(resources);
    checkEventAnimation();
    checkEnvironmentalEffects();
    checkEventPictures(resources);
    checkYardLife(resources);
    checkEncounter(resources);
    checkColonyTraffic(resources);
    checkQueenCare();
    checkNativeSession(resources);

    checkResources(data,resources);
    checkTiles(resources);
    checkSurface();
    checkTraversal(resources);
    checkPlayerInputs(resources);
    checkSoundEffects(resources);
    Opening opening(resources);
    Frame frame(Opening::width * Opening::height);
    checkScenarios(resources);
    checkDesktop(resources);
    checkMidiMusic();
    checkCardViewer();
    const SoundEffects effects(resources);
    Soundtrack soundtrack(resources,effects);
    for (const std::int16_t cue : std::array<std::int16_t, 2>{20000, 20001}) {
        const auto &clip = soundtrack.song(cue);
        require(std::ranges::any_of(clip.samples, [](auto sample) { return sample != 128; }),
                "The first worker birth cue contained no audible samples");
    }
    {
        PcmPlayer player(AudioOutput::Offline), reference(AudioOutput::Offline);
        const auto &last = soundtrack.song(20001);
        require(reference.play(AudioChannel::Music, last.sampleRate, last.samples),
                "Could not prepare the reference first-worker cue");
        AudioCueQueue audio(effects, soundtrack, player);
        const AudioBatch first{1, 7, 480, {SoundEffect::Dig, AudioSong{20000},
                                         AudioSample{AudioChannel::Ambient, 47, true}}};
        require(audio.submit(first) && !audio.submit(first) &&
                    !audio.submit({2, 7, 479, {SoundEffect::Dig}}) &&
                    !audio.submit({2, 6, 480, {SoundEffect::Dig}}),
                "An audio batch was rejected, duplicated or allowed to move backward");
        require(audio.submit({2, 8, 960, {AudioSong{20001},
                                        AudioSample{AudioChannel::Ambient, 44, true}}}),
                "The audio worker rejected a later batch after skipped frames");
        require(audio.waitIdle(std::chrono::seconds(5)), "Audio worker failed to drain its batch");
        audio.rethrowFailure();
        const auto played = player.evidence(AudioChannel::Music);
        require(played.acceptedClips == 2 &&
                    played.checksum == reference.evidence(AudioChannel::Music).checksum &&
                    audio.digStarts() == 1 &&
                    player.evidence(AudioChannel::Effects).acceptedClips == 1 &&
                    player.evidence(AudioChannel::Ambient).acceptedClips == 1 &&
                    player.offlineSampleCursor() == 960 && audio.mixedFrames() == 480 &&
                    player.deviceOpenAttempts() == 0,
                "The offline worker lost cue order, ambient priority or exact sample timing");
        audio.reset();
        require(player.idle(AudioChannel::Music) && player.idle(AudioChannel::Ambient) &&
                    player.idle(AudioChannel::Effects) &&
                    audio.submit({3, 0, 961, {SoundEffect::Dig}}) &&
                    audio.waitIdle(std::chrono::seconds(5)) && audio.digStarts() == 2,
                "Audio session reset failed to stop old voices or admit the next game tick");
    }
    for(const std::int16_t id:std::array<std::int16_t,4>{10001,10003,10004,10005}) {
        const auto& clip=soundtrack.song(id);
        require(clip.samples.size()>clip.sampleRate,"Score duration too short");
        const auto [lo,hi]=std::minmax_element(clip.samples.begin(),clip.samples.end());
        require(*hi-*lo>20,"Original MIDI score rendered a flat waveform");
        std::cout<<"SOUND song "<<id<<": "<<clip.samples.size()<<" PCM frames in memory.\n";
    }
    checkDistanceField(); checkInfoCards(resources); checkColony(resources);
    checkWindowStack();
    checkMenuBar();
    checkAllocation();
    checkOfflinePcm();
#ifdef _WIN32
    checkAudioSettings();
    checkAutosave();
    checkDosSimSave();
#endif
    checkWorldDos();
    checkBroodPassage(resources);
    require(opening.scene()==OpeningScene::Logo,"Maxis logo startup");
    opening.render(frame);saveFrame(output,"logo.ppm",frame);
    opening.click(320, 240);
    require(opening.scene()==OpeningScene::Intro,"SimAnt title after Maxis logo");
    opening.render(frame);saveFrame(output,"intro.ppm",frame);
    opening.key(13);
    require(opening.scene()==OpeningScene::Chooser,"Registration must be skipped on both registered and unregistered installs");
    opening.render(frame);
    saveFrame(output,"chooser.ppm",frame);
    opening.click(370,165);
    opening.update(300ms);
    require(opening.takeChoice() == OpeningChoice::QuickGame, "Quick Game hit test failed");
    require(!opening.takeChoice(), "Quick Game choice repeated");
    auto yard = std::make_unique<QuickGame>(resources, std::uint16_t{0x3751});
    {
        GameDesktop desktop(resources,30);
        QuickGame uiGame(resources,0x3751);
        desktop.begin(uiGame);
        antcolonysim::test::renderDesktop(desktop, uiGame, frame);
        saveFrame(output,"desktop.ppm",frame);
        for(int i=0;i<500;++i) uiGame.update(125ms);
        antcolonysim::test::renderDesktop(desktop, uiGame, frame);
        saveFrame(output,"colony.ppm",frame);
    }
    yard->render(frame);
    saveFrame(output, "nest.ppm", frame);
    require(yard->underground(), "Quick Game should start in the black nest");
    const Frame initialNest = frame;
    require(yard->command(20 * 16, 24 * 16, true), "Nest digging command rejected");
    bool dug = false;
    for (int tick = 0; tick < 64; ++tick) {
        if (yard->update(125ms) == Nest::StepResult::Dug) dug = true;
    }
    yard->render(frame);
    require(dug && frame != initialNest, "Dig command failed to excavate and redraw the nest");
    saveFrame(output, "excavated.ppm", frame);
    yard->switchView();
    yard->render(frame);
    saveFrame(output, "yard.ppm", frame);
    const Frame center = frame;
    yard->pan(1, 0);
    yard->render(frame);
    require(frame != center, "Yard pan did not change frame");
    for (int row = 0; row < QuickGame::height; ++row) {
        auto line = frame.begin() + row * QuickGame::width;
        auto previous = center.begin() + row * QuickGame::width;
        require(std::equal(line, line + QuickGame::width - 16, previous + 16), "Yard pan pixel mismatch");
    }
    SurfaceWorld world(0x3751);
    const auto before = world.randomState();
    for (int step = 0; step < 40; ++step) world.advanceSowBugs();
    require(world.randomState() != before, "Creature updates failed to advance the generator");
    std::cout << "Quick Game selection, nest digging, terrain rendering, camera and surface creature updates passed.\n";
}

void verifySession(const std::filesystem::path &path, const std::filesystem::path &data) {
    const Resources resources(data);
    const auto start = std::chrono::steady_clock::now();
    if (isNativeSavePath(path)) {
        auto loaded = loadSessionFile(resources, path);
        const auto elapsed = std::chrono::duration<double, std::milli>(
            std::chrono::steady_clock::now() - start).count();
        const auto bytes = loadNativeFile(path);
        const auto canonical = loaded.game->toNative(loaded.options);
        if (NativeSnapshot::read(bytes).storedRules() == NativeSnapshot::rulesVersion) {
            require(canonical == bytes, "Native state changed during load");
        } else {
            std::vector<std::uint8_t> options;
            auto migrated = QuickGame::fromNative(resources, canonical, 1, &options);
            require(migrated->toNative(options) == canonical, "Migrated native state changed during reload");
        }
        std::cout << "restored_turns=" << loaded.game->turns() << " bytes=" << bytes.size()
                  << " load_ms=" << elapsed << '\n';
        return;
    }
    require(isDosSavePath(path), "Choose an .antx, .ANT or .SIM save");
    const auto saved = loadDosSimSave(path);
    const auto restored = QuickGame::fromDos(resources, saved);
    const auto elapsed =
        std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
    require(restored->turns() == static_cast<unsigned>(saved.get("GameTime")),
            "DOS game time changed on load");
    for (const auto side : {Nest::Colony::Black, Nest::Colony::Red}) {
        const auto links = saved.record(side == Nest::Colony::Black ? "HoleMapB" : "HoleMapR");
        const bool storesRows = readDosPoint(saved, side == Nest::Colony::Black ? "LastNewExitB" : "LastNewExitR").y == 1;
        for (int column = 0; column < Nest::width; ++column) {
            const auto mouth = restored->surfaceEntrance(side, column).value_or(GridPoint{});
            require((storesRows ? mouth.y : mouth.x) == links[column],
                    "DOS entrance links changed on load");
        }
    }
    const auto &black = restored->simulation().census(Nest::Colony::Black);
    const auto &red = restored->simulation().census(Nest::Colony::Red);
    std::cout << "restored_turns=" << restored->turns() << " bytes=" << DosSimSave::wireSize
              << " load_ms=" << elapsed << " black_adults=" << black.adults()
              << " red_adults=" << red.adults() << '\n';
}
}
namespace {

void coreOnly() {
    checkNativeEnvelope();
    checkSimulationArchitectureCore();
    checkLocalTables();
    checkRoomScenes();
    checkRoomImport();
    checkEventComposition();
    checkPortableStorage();
    checkDisplayFit();
    checkAntCombat();
    checkRaidPolicy();
    checkContextOverlay();
    checkFoodExchange();
    checkNestDepth();
    checkChamberSteering();
    checkNourishment();
    checkPatchSeeds();
    checkFounderPlacement();
    checkPredator();
    checkSceneAudio();
    checkScentNavigation();
    checkSpiderView();
    checkDistanceField();
    checkWindowStack();
    checkMenuBar();
    checkAllocation();
    checkOfflinePcm();
}

std::filesystem::path defaultData() {
    if (const auto configured = antcolonysim::dataEnvironmentDirectory(); !configured.empty()) return configured;
    const auto prepared = std::filesystem::current_path() / "data";
    if (std::filesystem::is_directory(prepared)) return prepared;
    const auto user = antcolonysim::preparedUserDataDirectory();
    if (!user.empty()) return user;
    throw std::runtime_error("Supply an external data directory or set ANTCOLONYSIM_DATA.");
}

template <class Integer>
Integer benchmarkNumber(const std::filesystem::path &arg, const char *label) {
    const auto text = arg.string();
    Integer value{};
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
    if (error != std::errc{} || end != text.data() + text.size() || value == 0)
        throw std::runtime_error(std::string(label) + " must be a positive integer.");
    return value;
}

} // namespace

#ifdef _WIN32
int wmain(int argc, wchar_t** argv) {
#else
int main(int argc, char** argv) {
#endif
    try {
        const auto option = argc >= 2 ? std::filesystem::path(argv[1]) : std::filesystem::path{};
        if (argc == 2 && option == "--core-only") {
            coreOnly();
            return 0;
        }
#ifdef _WIN32
        if (option == "--window-presentation") {
            if (argc != 2) {
                std::cerr << "Usage: AntColonySimCheck --window-presentation\n";
                return 2;
            }
            checkWindowPresentation();
            return 0;
        }
#endif
        if (option == "--replay") {
            if (argc < 3 || argc > 4) {
                std::cerr << "Usage: AntColonySimCheck --replay <script> [prepared data directory]\n";
                return 2;
            }
            runReplay(argv[2], argc == 4 ? std::filesystem::path(argv[3]) : defaultData());
            return 0;
        }
        if (option == "--check-native") {
            if (argc > 3) {
                std::cerr << "Usage: AntColonySimCheck --check-native [prepared data directory]\n";
                return 2;
            }
            checkNativeSession(antcolonysim::Resources(argc == 3 ? std::filesystem::path(argv[2]) : defaultData()));
            return 0;
        }
        if (option == "--check-native-soak") {
            if (argc < 3 || argc > 4) {
                std::cerr << "Usage: AntColonySimCheck --check-native-soak <ticks> [prepared data directory]\n";
                return 2;
            }
            const auto ticks = benchmarkNumber<unsigned>(argv[2], "Ticks");
            checkLongNativeSession(
                antcolonysim::Resources(argc == 4 ? std::filesystem::path(argv[3]) : defaultData()), ticks);
            return 0;
        }
        if (option == "--benchmark") {
            if (argc < 4 || argc > 5) {
                std::cerr << "Usage: AntColonySimCheck --benchmark <ticks> <workers> [prepared data directory]\n";
                return 2;
            }
            const auto ticks = benchmarkNumber<unsigned>(argv[2], "Ticks");
            const auto workers = benchmarkNumber<std::size_t>(argv[3], "Workers");
            benchmarkNativeSession(antcolonysim::Resources(argc == 5 ? std::filesystem::path(argv[4]) : defaultData()),
                                   ticks, workers);
            return 0;
        }
        if (option == "--benchmark-save") {
            if (argc < 5 || argc > 6) {
                std::cerr << "Usage: AntColonySimCheck --benchmark-save <native Full Game save> "
                             "<ticks> <default|workers> [prepared data directory]\n";
                return 2;
            }
            const auto ticks = benchmarkNumber<unsigned>(argv[3], "Ticks");
            const auto workers = std::filesystem::path(argv[4]) == "default"
                ? std::size_t{0} : benchmarkNumber<std::size_t>(argv[4], "Workers");
            benchmarkSavedSession(antcolonysim::Resources(argc == 6 ? std::filesystem::path(argv[5]) : defaultData()),
                                  argv[2], ticks, workers);
            return 0;
        }
        if (argc >= 2 && option == "--import-dos") {
            if (argc != 4 && argc != 5)
                throw std::runtime_error("Usage: --import-dos <input.ant> <new.antx> [data directory]");
            const antcolonysim::Resources resources(argc == 5 ? std::filesystem::path(argv[4]) : defaultData());
            const auto target = antcolonysim::nativeSavePath(argv[3]);
            const auto source = antcolonysim::loadDosSimSave(argv[2]);
            const auto game = antcolonysim::QuickGame::fromDos(resources, source);
            antcolonysim::GameDesktop desktop(resources, 30);
            desktop.begin(*game);
            desktop.readDosOptions(*game, source);
            antcolonysim::saveNativeFile(target, game->toNative(desktop.nativeOptions()), false);
            return 0;
        }
        if (argc >= 2 && option == "--verify-session") {
            if (argc < 3 || argc > 4) {
                std::cerr << "Usage: AntColonySimCheck --verify-session <game.ant> [data directory]\n";
                return 2;
            }
            verifySession(argv[2], argc == 4 ? std::filesystem::path(argv[3]) : defaultData());
            return 0;
        }
        if (argc > 3) {
            std::cerr << "Usage: AntColonySimCheck [data directory] [frame output directory] or "
                         "AntColonySimCheck --all-seeds [prepared data directory]\n";
            return 2;
        }
        if (argc >= 2 && option == "--encounters") {
            const antcolonysim::Resources resources(argc == 3 ? std::filesystem::path(argv[2]) : defaultData());
            checkEncounter(resources);
            return 0;
        }
        if (argc >= 2 && option == "--all-seeds") {
            antcolonysim::configureLocalTables(argc == 3 ? std::filesystem::path(argv[2]) : defaultData());
            checkAllStartingExits();
            return 0;
        }
        check(argc > 1 ? option : defaultData(), argc > 2 ? std::filesystem::path(argv[2]) : std::filesystem::path{});
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}

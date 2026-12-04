#include "DosSimSave.h"
#include "Nourishment.h"

#include "../platform/SaveFiles.h"

#include <algorithm>
#include <atomic>
#include <bit>
#include <mutex>
#include <stdexcept>
#include <string>
#include <system_error>

namespace antcolonysim {

std::uint16_t decodeDOSHealth(std::int32_t points) noexcept {
    return static_cast<std::uint16_t>(std::clamp(points, 0, static_cast<int>(Nourishment::maximumHealth)) *
                                      static_cast<int>(Nourishment::unitsPerPoint));
}

std::int32_t encodeDOSHealth(unsigned reserve) noexcept {
    if (reserve == 0)
        return 0;
    constexpr unsigned unit = Nourishment::unitsPerPoint;
    const auto points = reserve / unit + (reserve % unit >= unit / 2);
    return static_cast<std::int32_t>(std::clamp(points, 1u, Nourishment::maximumHealth));
}

namespace {
namespace fs = std::filesystem;

// Bind the native adapters' named fields to independently verified English DOS byte offsets.
// Sort by name for lookup. Every byte outside these views stays in the opaque save image.
constexpr std::array fields{
    DosSimRecord{"AMapPnt", 45784, 4, 1},
    DosSimRecord{"AlistM", 26576, 1, 1000},
    DosSimRecord{"AlistS", 28576, 1, 1000},
    DosSimRecord{"AlistT", 27576, 1, 1000},
    DosSimRecord{"AlistX", 24576, 1, 1000},
    DosSimRecord{"AlistY", 25576, 1, 1000},
    DosSimRecord{"BAntsEaten", 45712, 4, 1},
    DosSimRecord{"BAntsExpired", 45716, 4, 1},
    DosSimRecord{"BAntsKilled", 45720, 4, 1},
    DosSimRecord{"BColoniesKilled", 47976, 2, 1},
    DosSimRecord{"BColoniesStarted", 47978, 2, 1},
    DosSimRecord{"BMapPnt", 45788, 4, 1},
    DosSimRecord{"Barrier", 47980, 2, 1},
    DosSimRecord{"BirdFrame", 47982, 2, 1},
    DosSimRecord{"BirdGoalX", 47984, 2, 1},
    DosSimRecord{"BirdGoalY", 47986, 2, 1},
    DosSimRecord{"BirdOn", 47988, 2, 1},
    DosSimRecord{"BirdX", 47990, 2, 1},
    DosSimRecord{"BirdY", 47992, 2, 1},
    DosSimRecord{"BlackWon", 48354, 2, 1},
    DosSimRecord{"BlistM", 30576, 1, 500},
    DosSimRecord{"BlistS", 31576, 1, 500},
    DosSimRecord{"BlistT", 31076, 1, 500},
    DosSimRecord{"BlistX", 29576, 1, 500},
    DosSimRecord{"BlistY", 30076, 1, 500},
    DosSimRecord{"BlkQueens", 47996, 2, 1},
    DosSimRecord{"BoyDir", 48000, 2, 1},
    DosSimRecord{"BoyFrame", 48002, 2, 1},
    DosSimRecord{"BoyHere", 48004, 2, 1},
    DosSimRecord{"BoyIsMowing", 48352, 2, 1},
    DosSimRecord{"BoyStandCnt", 48014, 2, 1},
    DosSimRecord{"BoyTurnCnt", 48016, 2, 1},
    DosSimRecord{"BoyX", 48020, 2, 1},
    DosSimRecord{"BoyY", 48022, 2, 1},
    DosSimRecord{"BpopT", 48024, 2, 1},
    DosSimRecord{"CastePopB", 46546, 2, 6},
    DosSimRecord{"CastePopR", 46558, 2, 6},
    DosSimRecord{"CatCycle", 48026, 2, 1},
    DosSimRecord{"CatDir", 48028, 2, 1},
    DosSimRecord{"CatFrame", 48030, 2, 1},
    DosSimRecord{"CatOn", 48032, 2, 1},
    DosSimRecord{"CatX", 48034, 2, 1},
    DosSimRecord{"CatY", 48036, 2, 1},
    DosSimRecord{"ClearRainFlag", 48040, 2, 1},
    DosSimRecord{"ColonyTotalBlack", 48042, 2, 1},
    DosSimRecord{"ColonyTotalRed", 48044, 2, 1},
    DosSimRecord{"CurExpTool", 48050, 2, 1},
    DosSimRecord{"CurGameType", 48054, 2, 1},
    DosSimRecord{"CurYardPnt", 45792, 4, 1},
    DosSimRecord{"Cycle", 48056, 2, 1},
    DosSimRecord{"DogDir", 48062, 2, 1},
    DosSimRecord{"DogFrame", 48064, 2, 1},
    DosSimRecord{"DogTurnCnt", 48070, 2, 1},
    DosSimRecord{"DogX", 48072, 2, 1},
    DosSimRecord{"DogY", 48074, 2, 1},
    DosSimRecord{"EatCnt", 48076, 2, 1},
    DosSimRecord{"EatCountB", 48078, 2, 1},
    DosSimRecord{"EatCountR", 48080, 2, 1},
    DosSimRecord{"ExitMapB", 16384, 1, 4096},
    DosSimRecord{"ExitMapR", 20480, 1, 4096},
    DosSimRecord{"FlyAwayB", 48082, 2, 1},
    DosSimRecord{"FlyAwayR", 48084, 2, 1},
    DosSimRecord{"FoodA", 48086, 2, 1},
    DosSimRecord{"FoodB", 48088, 2, 1},
    DosSimRecord{"FoodR", 48090, 2, 1},
    DosSimRecord{"FootHere", 48092, 2, 1},
    DosSimRecord{"FootTog", 48358, 2, 1},
    DosSimRecord{"FootX", 48094, 2, 1},
    DosSimRecord{"FootY", 48096, 2, 1},
    DosSimRecord{"ForSaleState", 48360, 2, 1},
    DosSimRecord{"GamePaused", 48102, 2, 1},
    DosSimRecord{"GameSpeed", 48104, 2, 1},
    DosSimRecord{"GameTime", 45740, 4, 1},
    DosSimRecord{"GrassMap", 46570, 2, 12},
    DosSimRecord{"H_ADead", 46594, 2, 64},
    DosSimRecord{"H_BFood", 46722, 2, 64},
    DosSimRecord{"H_BHeal", 46850, 2, 64},
    DosSimRecord{"H_BPop", 46978, 2, 64},
    DosSimRecord{"H_FDead", 47106, 2, 64},
    DosSimRecord{"H_FoodA", 47234, 2, 64},
    DosSimRecord{"H_PDead", 47362, 2, 64},
    DosSimRecord{"H_RFood", 47490, 2, 64},
    DosSimRecord{"H_RHeal", 47618, 2, 64},
    DosSimRecord{"H_RPop", 47746, 2, 64},
    DosSimRecord{"HealthB", 48106, 2, 1},
    DosSimRecord{"HealthR", 48108, 2, 1},
    DosSimRecord{"HistCnt", 48110, 2, 1},
    DosSimRecord{"HistStart", 48112, 2, 1},
    DosSimRecord{"HoleMapB", 44816, 1, 64},
    DosSimRecord{"HoleMapR", 44880, 1, 64},
    DosSimRecord{"HouseColonies", 48114, 2, 1},
    DosSimRecord{"IsGameOver", 48362, 2, 1},
    DosSimRecord{"JustToBeMean", 48118, 2, 1},
    DosSimRecord{"LastMowX", 48120, 2, 1},
    DosSimRecord{"LastMowY", 48122, 2, 1},
    DosSimRecord{"LastNewExitB", 45804, 4, 1},
    DosSimRecord{"LastNewExitR", 45808, 4, 1},
    DosSimRecord{"LastNewHoleB", 45812, 4, 1},
    DosSimRecord{"LastNewHoleR", 45816, 4, 1},
    DosSimRecord{"LayDownQueenMode", 48126, 2, 1},
    DosSimRecord{"LionIndex", 48130, 2, 1},
    DosSimRecord{"LionListM", 46236, 1, 10},
    DosSimRecord{"LionListS", 46246, 1, 10},
    DosSimRecord{"LionListT", 46256, 1, 10},
    DosSimRecord{"LionListX", 46266, 1, 10},
    DosSimRecord{"LionListY", 46276, 1, 10},
    DosSimRecord{"ListIndexA", 48132, 2, 1},
    DosSimRecord{"ListIndexB", 48134, 2, 1},
    DosSimRecord{"ListIndexR", 48136, 2, 1},
    DosSimRecord{"MapA", 0, 1, 8192},
    DosSimRecord{"MapB", 8192, 1, 4096},
    DosSimRecord{"MapMode", 48140, 2, 1},
    DosSimRecord{"MapPlane", 48142, 2, 1},
    DosSimRecord{"MapPnt", 45824, 4, 1},
    DosSimRecord{"MapR", 12288, 1, 4096},
    DosSimRecord{"MeBase", 48144, 2, 1},
    DosSimRecord{"MeCmd", 48146, 2, 1},
    DosSimRecord{"MeCrazyCnt", 48150, 2, 1},
    DosSimRecord{"MeCrazyDir", 48152, 2, 1},
    DosSimRecord{"MeCrazyRot", 48154, 2, 1},
    DosSimRecord{"MeDir", 48156, 2, 1},
    DosSimRecord{"MeDis", 48158, 2, 1},
    DosSimRecord{"MeDropAlarm", 48368, 2, 1},
    DosSimRecord{"MeEgg", 48160, 2, 1},
    DosSimRecord{"MeGoalPlane", 48166, 2, 1},
    DosSimRecord{"MeGoalX", 48168, 2, 1},
    DosSimRecord{"MeGoalY", 48170, 2, 1},
    DosSimRecord{"MeHealth", 48172, 2, 1},
    DosSimRecord{"MeLastX", 48176, 2, 1},
    DosSimRecord{"MeLastY", 48178, 2, 1},
    DosSimRecord{"MeLocX", 48180, 2, 1},
    DosSimRecord{"MeLocY", 48182, 2, 1},
    DosSimRecord{"MeMode", 48184, 2, 1},
    DosSimRecord{"MeMoveMe", 48186, 2, 1},
    DosSimRecord{"MeNestStarted", 48188, 2, 1},
    DosSimRecord{"MePlane", 48190, 2, 1},
    DosSimRecord{"MePrevDis", 48192, 2, 1},
    DosSimRecord{"MeSteps", 48198, 2, 1},
    DosSimRecord{"MeType", 48210, 2, 1},
    DosSimRecord{"ModeAuto", 48374, 2, 1},
    DosSimRecord{"MowX", 48216, 2, 1},
    DosSimRecord{"MowY", 48218, 2, 1},
    DosSimRecord{"NextFeed", 48220, 2, 1},
    DosSimRecord{"NodeCnt", 48222, 2, 1},
    DosSimRecord{"NodeNum", 48224, 2, 1},
    DosSimRecord{"OptionStates", 47962, 2, 6},
    DosSimRecord{"PherMapA", 34576, 1, 2048},
    DosSimRecord{"PherMapBN", 36624, 1, 2048},
    DosSimRecord{"PherMapBT", 38672, 1, 2048},
    DosSimRecord{"PherMapRN", 40720, 1, 2048},
    DosSimRecord{"PherMapRT", 42768, 1, 2048},
    DosSimRecord{"PillDir", 48228, 2, 1},
    DosSimRecord{"PillarMap", 47906, 2, 6},
    DosSimRecord{"PillarSeg", 48230, 2, 1},
    DosSimRecord{"PillarState", 48232, 2, 1},
    DosSimRecord{"PillarX", 48234, 2, 1},
    DosSimRecord{"PillarY", 48236, 2, 1},
    DosSimRecord{"QueenStorageB", 48238, 2, 1},
    DosSimRecord{"QueenStorageR", 48240, 2, 1},
    DosSimRecord{"RAntsEaten", 45748, 4, 1},
    DosSimRecord{"RAntsExpired", 45752, 4, 1},
    DosSimRecord{"RAntsKilled", 45756, 4, 1},
    DosSimRecord{"RColoniesKilled", 48242, 2, 1},
    DosSimRecord{"RColoniesStarted", 48244, 2, 1},
    DosSimRecord{"RMapPnt", 45828, 4, 1},
    DosSimRecord{"RainCnt", 48246, 2, 1},
    DosSimRecord{"RainOn", 48248, 2, 1},
    DosSimRecord{"RebornX", 48250, 2, 1},
    DosSimRecord{"RebornY", 48252, 2, 1},
    DosSimRecord{"RedQueens", 48266, 2, 1},
    DosSimRecord{"RlistM", 33076, 1, 500},
    DosSimRecord{"RlistS", 34076, 1, 500},
    DosSimRecord{"RlistT", 33576, 1, 500},
    DosSimRecord{"RlistX", 32076, 1, 500},
    DosSimRecord{"RlistY", 32576, 1, 500},
    DosSimRecord{"RpopT", 48270, 2, 1},
    DosSimRecord{"RxTab", 46286, 1, 100},
    DosSimRecord{"RyTab", 46386, 1, 100},
    DosSimRecord{"SMode", 48274, 2, 1},
    DosSimRecord{"Scycle2", 48276, 2, 1},
    DosSimRecord{"SowDir", 47918, 2, 3},
    DosSimRecord{"SowSave", 47924, 2, 3},
    DosSimRecord{"SowX", 47930, 2, 3},
    DosSimRecord{"SowY", 47936, 2, 3},
    DosSimRecord{"SpidDir", 48282, 2, 1},
    DosSimRecord{"SpidOn", 48284, 2, 1},
    DosSimRecord{"SpidX", 48288, 2, 1},
    DosSimRecord{"SpidY", 48290, 2, 1},
    DosSimRecord{"StrategicModeR", 48298, 2, 1},
    DosSimRecord{"SwarmCntB", 48308, 2, 1},
    DosSimRecord{"SwarmCntR", 48310, 2, 1},
    DosSimRecord{"SwarmDelayB", 48312, 2, 1},
    DosSimRecord{"SwarmDelayR", 48314, 2, 1},
    DosSimRecord{"TERRAINset", 48316, 2, 1},
    DosSimRecord{"TilesDugB", 48326, 2, 1},
    DosSimRecord{"TilesDugR", 48328, 2, 1},
    DosSimRecord{"TotalEggsDiedB", 45776, 4, 1},
    DosSimRecord{"TotalEggsLaidB", 45780, 4, 1},
    DosSimRecord{"TutLesson", 48334, 2, 1},
    DosSimRecord{"WaterTable", 48338, 2, 1},
    DosSimRecord{"YMapPnt", 45832, 4, 1},
    DosSimRecord{"YMapPopB", 44944, 1, 192},
    DosSimRecord{"YMapPopR", 45136, 1, 192},
    DosSimRecord{"YMapSeeds", 45328, 2, 192},
    DosSimRecord{"YardCycle", 48340, 2, 1},
    DosSimRecord{"YardMode", 48342, 2, 1},
    DosSimRecord{"casteLevels", 46486, 2, 3},
    DosSimRecord{"modeLevels", 46516, 2, 3},
};

static_assert([] {
    std::string_view previous;
    for (const auto &[name, offset, width, count] : fields) {
        if (name <= previous || (width != 1 && width != 2 && width != 4) || !count ||
            offset > DosSimSave::wireSize || count > (DosSimSave::wireSize - offset) / width)
            return false;
        previous = name;
    }
    return true;
}());

std::size_t elementOffset(const DosSimRecord &field, std::size_t index) {
    if (index >= field.elementCount)
        throw std::out_of_range("DOS save record element index");
    return field.offset + index * field.elementSize;
}

void checkFilename(const fs::path &path) {
    using Character = fs::path::value_type;
    if (!path.has_filename() || path.native().find(Character{}) != fs::path::string_type::npos ||
        path.filename().native().find(static_cast<Character>(':' )) != fs::path::string_type::npos)
        throw std::invalid_argument("Choose a regular DOS save file.");
    auto extension = path.extension().u8string();
    for (auto& letter : extension) {
        if (letter >= u8'A' && letter <= u8'Z') letter = static_cast<char8_t>(letter - u8'A' + u8'a');
    }
    if (extension != u8".ant" && extension != u8".sim")
        throw std::invalid_argument("Choose a DOS .ANT save or its .SIM filename alias.");
}

void checkLength(std::uintmax_t length) {
    if (length != DosSimSave::wireSize)
        throw std::runtime_error("The English DOS save must contain exactly 48,386 bytes.");
}

void checkActorList(const DosSimSave &save, std::string_view countName, std::string_view xName,
                    std::string_view yName, int width) {
    const auto x = save.record(xName);
    const auto y = save.record(yName);
    const auto count = save.get(countName);
    if (count < 0 || static_cast<std::size_t>(count) >= x.size() || x.size() != y.size())
        throw std::runtime_error("A DOS save actor list index is outside its storage.");
    // DoLoadInitializations visits the index itself before descending through the list.
    for (std::size_t i = 0; i <= static_cast<std::size_t>(count); ++i) {
        if (x[i] >= width || y[i] >= 64)
            throw std::runtime_error("A DOS save actor position is outside its plane.");
    }
}

void checkSafetyFields(const DosSimSave &save) {
    const auto speed = save.get("GameSpeed");
    const auto mode = save.get("CurGameType");
    const auto water = save.get("WaterTable");
    const auto patch = save.record("CurYardPnt");
    const auto patchX = patch[0] | (patch[1] << 8);
    const auto patchY = patch[2] | (patch[3] << 8);
    if (speed < 0 || speed >= 4 || mode < 0 || mode > 3 || water < 0 || water > 64 ||
        patchX >= 12 || patchY >= 16)
        throw std::runtime_error("A DOS save contains invalid simulation or yard indices.");
    checkActorList(save, "ListIndexA", "AlistX", "AlistY", 128);
    checkActorList(save, "ListIndexB", "BlistX", "BlistY", 64);
    checkActorList(save, "ListIndexR", "RlistX", "RlistY", 64);
    if (save.get("MeMode") == 0) {
        const auto plane = save.get("MePlane");
        const auto x = save.get("MeLocX");
        const auto y = save.get("MeLocY");
        const auto direction = save.get("MeDir");
        if (plane < 0 || plane > 3 || x < 0 || x >= (plane <= 1 ? 128 : 64) || y < 0 || y >= 64 ||
            direction < 0 || direction >= 8)
            throw std::runtime_error("The controlled ant is outside its DOS save plane.");
    }
}

class PendingSave {
  public:
    PendingSave(const fs::path &directory, std::span<const std::uint8_t> bytes) {
        static std::atomic<std::uint64_t> sequence{};
        for (int attempt = 0; attempt < 16; ++attempt) {
            path_ = directory / (".dos-save-" + std::to_string(storage::processId()) + "-" +
                                 std::to_string(sequence.fetch_add(1, std::memory_order_relaxed)) + ".tmp");
            if (storage::create(path_, bytes)) return;
        }
        throw std::runtime_error("Could not reserve a temporary DOS save name.");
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
            throw std::runtime_error("The DOS save destination was created during the write.");
        path_.clear();
    }

  private:
    fs::path path_;
};
} // namespace

DosSimSave::DosSimSave() {
    set("CurGameType", 1); // Quick Game
    set("WaterTable", 64);
    set("CurYardPnt", (8 << 16) | 11);
    set("YMapPnt", (8 << 16) | 11);
    set("MePlane", 2);
    set("MeType", 0x10);
    set("MeLocX", 32);
    set("MeLocY", 1);
    set("MeDir", 2);
    set("MapPlane", 2);
    set("MapMode", 2);
    set("GameSpeed", 1);
    for (std::size_t i = 0; i < 6; ++i)
        set("OptionStates", i == 0 ? 0 : 1, i); // Native defaults for newly created games.
    for (const auto name : {"MapB", "MapR"}) {
        auto map = record(name);
        std::ranges::fill(map, std::uint8_t{0x2e});
        for (std::size_t x = 0; x < 64; ++x)
            map[x * 64] = 0x1c;
        map[32 * 64 + 1] = 0;
    }
    for (const auto name : {"ExitMapB", "ExitMapR"}) {
        auto map = record(name);
        for (std::size_t x = 0; x < 64; ++x)
            map[x * 64] = 0xff;
    }
}

const DosSimRecord &DosSimSave::descriptor(std::string_view name) {
    const auto found = std::ranges::lower_bound(fields, name, {}, &DosSimRecord::name);
    if (found == fields.end() || found->name != name)
        throw std::out_of_range("Unknown DOS save record: " + std::string(name));
    return *found;
}

std::span<std::uint8_t> DosSimSave::record(std::string_view name) {
    const auto &field = descriptor(name);
    return std::span{bytes_}.subspan(field.offset, field.elementSize * field.elementCount);
}

std::span<const std::uint8_t> DosSimSave::record(std::string_view name) const {
    const auto &field = descriptor(name);
    return std::span{bytes_}.subspan(field.offset, field.elementSize * field.elementCount);
}

std::int32_t DosSimSave::get(std::string_view name, std::size_t index) const {
    const auto &field = descriptor(name);
    const auto offset = elementOffset(field, index);
    std::uint32_t value{};
    for (std::size_t byte = 0; byte < field.elementSize; ++byte)
        value |= static_cast<std::uint32_t>(bytes_[offset + byte]) << (byte * 8);
    if (field.elementSize == 1)
        return static_cast<std::int32_t>(value);
    if (field.elementSize == 2)
        return std::bit_cast<std::int16_t>(static_cast<std::uint16_t>(value));
    return std::bit_cast<std::int32_t>(value);
}

void DosSimSave::set(std::string_view name, std::int32_t value, std::size_t index) {
    const auto &field = descriptor(name);
    const auto offset = elementOffset(field, index);
    if (field.elementSize < 4) {
        const auto limit = std::int32_t{1} << (field.elementSize * 8);
        if (value < -limit / 2 || value >= limit)
            throw std::out_of_range("The value does not fit its DOS save record.");
    }
    const auto raw = static_cast<std::uint32_t>(value);
    for (std::size_t byte = 0; byte < field.elementSize; ++byte)
        bytes_[offset + byte] = static_cast<std::uint8_t>(raw >> (byte * 8));
}

DosSimSave loadDosSimSave(const fs::path &path) {
    checkFilename(path);
    DosSimSave save;
    std::uintmax_t length{};
    const auto count = storage::read(path, save.bytes_, &length);
    checkLength(length);
    if (count != save.bytes_.size())
        throw std::runtime_error("The DOS save was truncated during reading.");
    checkSafetyFields(save);
    return save;
}

void saveDosSimSave(const fs::path &path, const DosSimSave &save) {
    checkFilename(path);
    checkSafetyFields(save);
    const auto destination = fs::absolute(path);
    static std::mutex writer;
    const std::scoped_lock lock(writer);
    const auto kind = storage::kind(destination);
    if (kind != storage::PathKind::Missing && kind != storage::PathKind::File)
        throw std::runtime_error("Choose a regular DOS save instead of a link or special file.");
    if (kind == storage::PathKind::File) {
        std::uintmax_t length{};
        static_cast<void>(storage::read(destination, {}, &length));
        checkLength(length);
    }
    PendingSave pending(destination.parent_path(), save.bytes());
    pending.publish(destination, kind == storage::PathKind::File);
}

} // namespace antcolonysim

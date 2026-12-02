#include "DosSimSave.h"

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <Windows.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <fstream>
#include <iterator>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
using namespace antcolonysim;
namespace fs = std::filesystem;

void require(bool condition, const char *message) {
    if (!condition)
        throw std::runtime_error(message);
}

template <typename Operation> void rejects(Operation operation) {
    try {
        operation();
    } catch (const std::exception &) {
        return;
    }
    throw std::runtime_error("The DOS save codec accepted malformed or protected input");
}

class FixtureDirectory {
  public:
    FixtureDirectory() {
        const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
        path = fs::temp_directory_path() /
               (L"dos-ant-save-test-" + std::to_wstring(GetCurrentProcessId()) + L"-" +
                std::to_wstring(stamp));
        require(fs::create_directory(path), "Could not reserve the DOS save fixture directory");
    }
    ~FixtureDirectory() {
        std::error_code error;
        for (const auto &entry : fs::directory_iterator(path, error))
            fs::remove(entry.path(), error);
        fs::remove(path, error);
    }
    fs::path path;
};

class ReadLock {
  public:
    explicit ReadLock(const fs::path &path)
        : handle_(CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                              FILE_ATTRIBUTE_NORMAL, nullptr)) {
        require(handle_ != INVALID_HANDLE_VALUE, "Could not hold the DOS save for the lock test");
    }
    ~ReadLock() {
        CloseHandle(handle_);
    }
    ReadLock(const ReadLock &) = delete;
    ReadLock &operator=(const ReadLock &) = delete;

  private:
    HANDLE handle_;
};

void writeBytes(const fs::path &path, const std::vector<std::uint8_t> &bytes) {
    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    file.write(reinterpret_cast<const char *>(bytes.data()),
               static_cast<std::streamsize>(bytes.size()));
    file.close();
    require(static_cast<bool>(file), "Could not write the raw DOS fixture");
}

std::vector<std::uint8_t> readBytes(const fs::path &path) {
    std::ifstream file(path, std::ios::binary);
    require(static_cast<bool>(file), "Could not read the raw DOS fixture");
    std::vector<std::uint8_t> bytes;
    for (char value : std::vector<char>(std::istreambuf_iterator<char>(file), {}))
        bytes.push_back(static_cast<std::uint8_t>(value));
    return bytes;
}

void checkRecords() {
    DosSimSave save;
    constexpr std::array anchors{
        DosSimRecord{"MapA", 0, 1, 8192},
        DosSimRecord{"MapB", 8192, 1, 4096},
        DosSimRecord{"MapR", 12'288, 1, 4096},
        DosSimRecord{"YMapSeeds", 45'328, 2, 192},
        DosSimRecord{"CurYardPnt", 45'792, 4, 1},
        DosSimRecord{"CastePopR", 46'558, 2, 6},
        DosSimRecord{"GameSpeed", 48'104, 2, 1},
    };
    for (const auto &[name, offset, width, count] : anchors) {
        const auto &desc = DosSimSave::descriptor(name);
        const auto view = save.record(name);
        require(desc.offset == offset && desc.elementSize == width && desc.elementCount == count &&
                    view.data() == save.bytes().data() + offset && view.size() == width * count,
                "The named DOS save view disagrees with its wire position");
    }
    require(save.bytes().size() == 48'386, "The English DOS save length changed");

    save.set("MapA", 0xe9, 17);
    save.set("MeLocX", -2);
    save.set("YMapSeeds", 0xfffe, 191);
    save.set("CurYardPnt", 0x00100022);
    require(save.get("MapA", 17) == 0xe9 && save.get("MeLocX") == -2 &&
                save.get("YMapSeeds", 191) == -2 && save.get("CurYardPnt") == 0x00100022 &&
                save.record("MeLocX")[0] == 0xfe && save.record("YMapSeeds")[382] == 0xfe &&
                save.record("CurYardPnt")[0] == 0x22 && save.record("CurYardPnt")[2] == 0x10,
            "The DOS save did not preserve little-endian values or signed flags");
    rejects([&] { static_cast<void>(save.record("No such record")); });
    rejects([&] { save.set("YMapSeeds", 1, 192); });
    rejects([&] { save.set("YMapSeeds", 65536); });
    rejects([&] { save.set("MapA", -129); });
    require(save.get("WaterTable") == 64 && save.get("MePlane") == 2 && save.get("GameSpeed") == 1,
            "The default raw state did not establish safe no-flood and player-plane metadata");
}

void checkFiles() {
    const FixtureDirectory temp;
    const auto original = temp.path / L"A.ANT";
    const auto copy = temp.path / L"COPY.SIM";
    const auto invalid = temp.path / L"short.ant";
    const auto oversize = temp.path / L"long.ant";
    // This pattern exercises both named fields and the spaces between them.
    std::vector<std::uint8_t> fixture(48'386);
    for (std::size_t i = 0; i < fixture.size(); ++i)
        fixture[i] = static_cast<std::uint8_t>((i * 31) ^ (i >> 7));
    const DosSimSave defaults;
    for (const auto name :
         {"GameSpeed", "CurGameType", "CurYardPnt", "WaterTable", "ListIndexA", "ListIndexB",
          "ListIndexR", "MeMode", "MeLocX", "MeLocY", "MeDir", "MePlane"}) {
        const auto &desc = DosSimSave::descriptor(name);
        std::ranges::copy(defaults.record(name), fixture.begin() + desc.offset);
    }
    for (const auto name : {"AlistX", "AlistY", "BlistX", "BlistY", "RlistX", "RlistY"})
        fixture[DosSimSave::descriptor(name).offset] = 0;
    writeBytes(original, fixture);
    const auto loaded = loadDosSimSave(original);
    require(std::ranges::equal(loaded.bytes(), fixture), "Loading changed an opaque DOS record");
    saveDosSimSave(copy, loaded);
    require(readBytes(copy) == fixture && loadDosSimSave(copy) == loaded,
            "The whole DOS save did not round-trip without a header or trailer");
    auto edited = loaded;
    edited.set("GameSpeed", 2);
    auto expected = fixture;
    expected[48'104] = 2;
    saveDosSimSave(copy, edited);
    require(readBytes(copy) == expected, "Changing a named field modified opaque DOS save bytes");
    saveDosSimSave(copy, loaded);

    const auto badIndex = temp.path / L"badindex.ant";
    auto forged = fixture;
    forged[DosSimSave::descriptor("GameSpeed").offset] = 7;
    writeBytes(badIndex, forged);
    rejects([&] { static_cast<void>(loadDosSimSave(badIndex)); });
    auto wrong = loaded;
    wrong.set("AlistX", 128, 0);
    rejects([&] { saveDosSimSave(copy, wrong); });
    require(readBytes(copy) == fixture, "Invalid actor data overwrote the valid DOS save");

    fixture.pop_back();
    writeBytes(invalid, fixture);
    rejects([&] { static_cast<void>(loadDosSimSave(invalid)); });
    rejects([&] { saveDosSimSave(invalid, loaded); });
    require(readBytes(invalid) == fixture, "A failed DOS save clobbered an unrelated file");
    fixture.push_back(0);
    fixture.push_back(0);
    writeBytes(oversize, fixture);
    rejects([&] { static_cast<void>(loadDosSimSave(oversize)); });
    rejects([&] { saveDosSimSave(temp.path / L"journal.saj", loaded); });

    auto updated = loaded;
    updated.set("MeLocX", 25);
    {
        const ReadLock lock(original);
        rejects([&] { saveDosSimSave(original, updated); });
    }
    require(loadDosSimSave(original) == loaded, "A blocked write damaged the prior DOS save");
    saveDosSimSave(original, updated);
    require(loadDosSimSave(original) == updated, "Replacement DOS save did not publish");
}
} // namespace

void checkDosSimSave() {
    checkRecords();
    checkFiles();
}

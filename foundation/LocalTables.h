#pragma once

#include <array>
#include <cstdint>
#include <filesystem>

namespace antcolonysim {

struct MapTables {
    std::array<std::uint8_t, 144> CTab;
    std::array<std::uint8_t, 208> HTab;
    std::array<std::uint8_t, 48> LTab;
    std::array<std::uint8_t, 40> CTabR;
    std::array<std::uint8_t, 64> TurnTab;
};

struct RockTables {
    std::array<std::uint8_t, 150> large;
    std::array<std::uint8_t, 54> small;
};

struct YardTables {
    struct Pose { int x, y, frame; };
    struct Sequence { int first, count; };
    std::array<Pose, 127> poses;
    std::array<Sequence, 22> sequences;
    std::array<int, 22> nodeNext0, nodeNext1, nodeNext2;
    std::array<int, 9> outF;
    std::array<int, 10> outX, outY, outChance, outNext;
    std::array<int, 12> frameDir;
    std::array<int, 4> stepAnim, footDx, footDy;
    std::array<int, 116> offsets;
};

struct SpiderTables {
    struct Point { int x, y; };
    struct Leg { Point attachment, joint, foot; };
    std::array<Point, 8> bodyOffset;
    std::array<std::array<Leg, 8>, 8> northLegs;
};

struct RoomTables {
    std::array<std::array<std::uint8_t, 5>, 4> verticalPlug;
    std::array<std::array<std::uint8_t, 4>, 5> horizontalPlug;
    std::array<std::array<std::uint8_t, 5>, 5> knob;
    std::array<std::array<std::uint8_t, 3>, 3> penny, paperClip;
};

struct RuleTables {
    struct SampleNote { std::uint8_t octave; int tuning; };
    struct PayoffPosition { int x, y; };
    std::array<std::uint8_t, 16> combatOdds, combatLevels;
    std::array<std::array<std::uint8_t, 8>, 6> redCastes;
    std::array<std::uint8_t, 8> sowTiles, pitRing, holeBorder;
    std::array<std::uint8_t, 16> wallShapes;
    std::array<std::uint8_t, 14> initialPrograms;
    std::array<SampleNote, 55> sampleNotes;
    std::array<PayoffPosition, 6> payoffPositions;
};

struct LocalTables {
    MapTables map;
    RockTables rock;
    YardTables yard;
    SpiderTables spider;
    RoomTables room;
    RuleTables rules;
};

inline constexpr wchar_t localTableFilename[] = L"NATIVE-TABLES.BIN";

[[nodiscard]] LocalTables readLocalTables(const std::filesystem::path& file);

// A process binds one immutable prepared data directory. Calling again with that
// same directory is harmless. No source or packaged binary contains default tables.
void configureLocalTables(const std::filesystem::path& dataDirectory);
[[nodiscard]] const LocalTables& localTables();

} // namespace antcolonysim

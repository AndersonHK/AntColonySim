#pragma once
#include "QuickGame.h"
#include "../foundation/SnapshotFiles.h"

namespace antcolonysim {
class GameDesktop;

struct LoadedSession {
    std::unique_ptr<QuickGame> game;
    std::vector<std::uint8_t> options;
    std::unique_ptr<DosSimSave> imported;
    void applyOptions(GameDesktop &desktop, QuickGame &loaded) const;
};

LoadedSession loadSessionFile(const Resources &resources, const std::filesystem::path &path);
}

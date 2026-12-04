#include "SessionFiles.h"
#include "GameDesktop.h"
#include <stdexcept>

namespace antcolonysim {
LoadedSession loadSessionFile(const Resources &resources, const std::filesystem::path &path) {
    LoadedSession result;
    if (isNativeSavePath(path)) {
        result.game = QuickGame::fromNative(resources, loadNativeFile(path), 0, &result.options);
        GameDesktop::validateNativeOptions(result.options);
    } else if (isDosSavePath(path)) {
        result.imported = std::make_unique<DosSimSave>(loadDosSimSave(path));
        result.game = QuickGame::fromDos(resources, *result.imported);
    } else {
        throw std::invalid_argument("Choose an .antx or .colony native save, or a DOS .ANT or .SIM save.");
    }
    return result;
}

void LoadedSession::applyOptions(GameDesktop &desktop, QuickGame &loaded) const {
    if (imported) desktop.readDosOptions(loaded, *imported);
    else desktop.applyNativeOptions(loaded, options);
}
}

#pragma once

#include "Display.h"

#include <array>
#include <filesystem>
#include <optional>
#include <utility>

namespace antcolonysim {

class DisplayScaleSettings {
  public:
    // Zero follows the current display. Manual values are percentages.
    static constexpr std::array choices{0, 75, 100, 125, 150, 175, 200, 250, 300, 400};
    explicit DisplayScaleSettings(std::filesystem::path directory = {});
    [[nodiscard]] int load() const noexcept;
    [[nodiscard]] bool save(int percent) const noexcept;
    [[nodiscard]] std::optional<std::pair<int, int>> loadWindowedSize() const noexcept;
    [[nodiscard]] bool saveWindowedSize(int width, int height) const noexcept;
    [[nodiscard]] std::optional<WindowedExtent> loadWindowedExtent() const noexcept;
    [[nodiscard]] bool saveWindowedExtent(WindowedExtent size) const noexcept;

  private:
    std::filesystem::path directory_;
};

} // namespace antcolonysim

#pragma once

#include <filesystem>

namespace antcolonysim {

class AudioSettings final {
  public:
    // An empty directory selects this application's folder within Local AppData.
    explicit AudioSettings(std::filesystem::path directory = {}) noexcept;

    [[nodiscard]] std::filesystem::path directory() const {
        return file_.parent_path();
    }
    [[nodiscard]] unsigned loadVolumePercent() const noexcept;
    [[nodiscard]] bool saveVolumePercent(unsigned percent) const noexcept;

  private:
    std::filesystem::path file_;
    std::filesystem::path legacyFile_;
};

} // namespace antcolonysim

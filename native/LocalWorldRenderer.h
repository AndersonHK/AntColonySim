#pragma once
#include "Tiles.h"

#include <array>
#include <memory>
#include <span>
#include <vector>

namespace antcolonysim {
class QuickGame;
struct YellowPose;
struct CombatPosition;

class LocalWorldRenderer {
  public:
    LocalWorldRenderer(const Resources &resources, bool preloadHouse);
    void setHouse(bool house);
    [[nodiscard]] std::span<const std::uint8_t, Tiles::heatIndexCount> heatTileIndices() const noexcept {
        return heatIndices_;
    }
    void render(const QuickGame &game, std::span<std::uint32_t> frame, int width, int height,
                int columns, int rows, int yellowEggStage, int scentLayer, const YellowPose *pose,
                bool firstBrood, const CombatPosition *deathAt) const;

  private:
    const Tiles &activeTiles() const;
    void cacheGroundTiles();
    const Resources &resources_;
    Tiles tiles_;
    std::unique_ptr<Tiles> houseTiles_;
    Palette palette_;
    std::vector<std::array<std::uint32_t, 256>> groundImages_;
    Tiles::HeatIndices heatIndices_;
    std::array<IndexedPicture, 8> spiderBodies_;
    bool house_{};
};
} // namespace antcolonysim

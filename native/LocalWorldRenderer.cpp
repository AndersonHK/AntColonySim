#include "LocalWorldRenderer.h"
#include "IndexedCompositeFrame.h"

#include "LocalWorldScene.h"
#include "QuickGame.h"
#include "SpiderView.h"
#include "../foundation/LocalTables.h"

#include <algorithm>
#include <stdexcept>

namespace antcolonysim {

LocalWorldRenderer::LocalWorldRenderer(const Resources &resources, bool preloadHouse)
    : resources_(resources), tiles_(resources), palette_(resources.palette()), groundImages_(256) {
    if (preloadHouse)
        houseTiles_ = std::make_unique<Tiles>(resources_, Tiles::Terrain::House);
    cacheGroundTiles();
    for (std::size_t direction = 0; direction < spiderBodies_.size(); ++direction)
        spiderBodies_[direction] = resources_.picture(static_cast<std::int16_t>(1000 + direction));
}

void LocalWorldRenderer::setHouse(bool house) {
    if (house == house_)
        return;
    if (house && !houseTiles_)
        houseTiles_ = std::make_unique<Tiles>(resources_, Tiles::Terrain::House);
    house_ = house;
    cacheGroundTiles();
}

const Tiles &LocalWorldRenderer::activeTiles() const {
    return house_ ? *houseTiles_ : tiles_;
}

void LocalWorldRenderer::cacheGroundTiles() {
    const auto &bank = activeTiles();
    for (unsigned tile = 0; tile < groundImages_.size(); ++tile)
        bank.draw(groundImages_[tile], static_cast<std::uint8_t>(tile));
    heatIndices_ = bank.buildHeatIndices();
}

void LocalWorldRenderer::render(const QuickGame &game, std::span<std::uint32_t> frame,
                                int width, int height, int columns, int rows, int yellowEggStage, int scentLayer,
                                const YellowPose *pose, bool firstBrood, const CombatPosition *deathAt) const {
    constexpr int side = Tiles::side;
    if (!IndexedCompositeFrame::validExtent(width, height) ||
        frame.size() != IndexedCompositeFrame::pixelsFor(width, height))
        throw std::invalid_argument("Invalid Quick Game framebuffer or viewport size.");
    columns = std::min(columns, width / side);
    rows = std::min(rows, height / side);

    const auto [left, top] = game.viewOrigin();
    const auto cellCount = static_cast<std::size_t>(columns * rows);
    std::vector<LocalWorldCell> cells(cellCount);
    LocalWorldScene scene{{left, top}, columns, rows, cells, {}};
    describeLocalWorld(game, scene, yellowEggStage, scentLayer, pose, firstBrood, deathAt);

    const auto &bank = activeTiles();
    std::array<std::uint32_t, Tiles::pixelCount> composed;
    for (int row = 0; row < rows; ++row) {
        for (int col = 0; col < columns; ++col) {
            const auto &cell = scene.cells[row * columns + col];
            const auto *image = &groundImages_[cell.ground];
            if (cell.scent) {
                bank.packScent(composed, *cell.scent, cell.sprite, cell.brood, cell.corpse);
                image = &composed;
            } else if (cell.sprite || cell.brood || cell.corpse) {
                bank.compose(composed, cell.ground, cell.sprite, cell.brood, cell.corpse);
                image = &composed;
            }
            const auto topLeft = frame.begin() + row * side * width + col * side;
            for (int line = 0; line < side; ++line)
                std::copy_n(image->begin() + line * side, side, topLeft + line * width);
        }
    }

    if (scene.spider) {
        const auto &spider = *scene.spider;
        const auto direction = static_cast<unsigned>(spider.direction);
        const auto &rig = localTables().spider;
        const auto point = [](SpiderTables::Point p) { return SpiderPoint{p.x, p.y}; };
        SpiderLegs rest{};
        const auto &frameRig = rig.northLegs[spider.frame % rig.northLegs.size()];
        std::ranges::transform(frameRig, rest.begin(), [&](const auto &leg) {
            return SpiderLeg{point(leg.attachment), point(leg.joint), point(leg.foot)};
        });
        const auto legs = articulateSpider(rest, direction, 0, 0);
        drawSpider(frame, width, height, {0, 0, columns * side, rows * side, {left, top}, side},
                   {spider.cell.x * side, spider.cell.y * side}, spiderBodies_[direction],
                   point(rig.bodyOffset[direction]), legs, palette_, palette_[15]);
    }
}
} // namespace antcolonysim

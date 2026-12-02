#pragma once

#include "../foundation/Nest.h"
#include "../foundation/SurfaceWorld.h"

#include <algorithm>
#include <array>
#include <optional>

namespace antcolonysim {

class LocalView {
  public:
    static constexpr int width = 640, height = 480;
    bool underground() const noexcept { return underground_; }
    Nest::Colony colony() const noexcept { return colony_; }
    int columns() const noexcept { return columns_; }
    int rows() const noexcept { return rows_; }
    bool tracking() const noexcept { return tracking_; }

    void setTracking(bool enabled) noexcept { tracking_ = enabled; }
    void select(bool underground, Nest::Colony colony) noexcept {
        underground_ = underground;
        colony_ = colony;
    }

    bool viewing(const Nest::Ant &ant) const noexcept {
        return underground_ == ant.underground && (!underground_ || colony_ == ant.colony);
    }

    void resize(int columns, int rows, Nest::Ant ant, bool playerActive) noexcept {
        columns = std::clamp(columns, 1, width / 16);
        rows = std::clamp(rows, 1, height / 16);
        if (columns_ == columns && rows_ == rows)
            return;
        const auto resizeAxis = [](int origin, int oldSize, int newSize, int mapSize) {
            if (origin == 0)
                return 0;
            if (origin + oldSize == mapSize)
                return mapSize - newSize;
            return origin + oldSize / 2 - newSize / 2;
        };
        const auto adjust = [&](Camera &camera, int mapWidth, int mapHeight) {
            camera.place(resizeAxis(camera.left, columns_, columns, mapWidth),
                         resizeAxis(camera.top, rows_, rows, mapHeight), mapWidth - columns,
                         mapHeight - rows);
        };
        adjust(nest_, Nest::width, Nest::height);
        adjust(surface_, SurfaceWorld::width, SurfaceWorld::height);
        columns_ = columns;
        rows_ = rows;
        if (tracking_ && playerActive && viewing(ant)) {
            centerAt(ant.x, ant.y);
            if (underground_ && ant.y < rows_)
                nest_.top = 0;
        }
    }

    void centerAt(int x, int y) noexcept {
        scrollTo(std::int64_t{x} - columns_ / 2, std::int64_t{y} - rows_ / 2);
    }
    void pan(int dx, int dy) noexcept {
        const auto [left, top] = origin();
        scrollTo(std::int64_t{left} + dx, std::int64_t{top} + dy);
    }
    void keepVisible(GridPoint point) noexcept {
        const auto [left, top] = origin();
        if (point.x < left || point.x >= left + columns_ || point.y < top ||
            point.y >= top + rows_)
            centerAt(point.x, point.y);
    }

    std::array<int, 2> origin() const noexcept {
        const auto &camera = underground_ ? nest_ : surface_;
        return {camera.left, camera.top};
    }
    std::optional<GridPoint> tileAt(int x, int y) const noexcept {
        if (x < 0 || x >= columns_ * 16 || y < 0 || y >= rows_ * 16)
            return {};
        const auto [left, top] = origin();
        return GridPoint{left + x / 16, top + y / 16};
    }
    GridPoint center(bool underground) const noexcept {
        const auto &camera = underground ? nest_ : surface_;
        return {camera.left + columns_ / 2, camera.top + rows_ / 2};
    }
    void restoreCenters(GridPoint surface, GridPoint nest) noexcept {
        surface_.place(surface.x - columns_ / 2, surface.y - rows_ / 2,
                       SurfaceWorld::width - columns_, SurfaceWorld::height - rows_);
        nest_.place(nest.x - columns_ / 2, nest.y - rows_ / 2, Nest::width - columns_,
                    Nest::height - rows_);
    }

  private:
    struct Camera {
        int left{}, top{};
        void place(std::int64_t x, std::int64_t y, int maxLeft, int maxTop) noexcept {
            left = static_cast<int>(std::clamp(x, std::int64_t{0}, std::int64_t{maxLeft}));
            top = static_cast<int>(std::clamp(y, std::int64_t{0}, std::int64_t{maxTop}));
        }
    };
    void scrollTo(std::int64_t left, std::int64_t top) noexcept {
        if (underground_)
            nest_.place(left, top, Nest::width - columns_, Nest::height - rows_);
        else
            surface_.place(left, top, SurfaceWorld::width - columns_, SurfaceWorld::height - rows_);
    }

    Camera nest_;
    Camera surface_{(SurfaceWorld::width - width / 16) / 2,
                    (SurfaceWorld::height - height / 16) / 2};
    bool underground_ = true, tracking_{};
    Nest::Colony colony_ = Nest::Colony::Black;
    int columns_ = width / 16, rows_ = height / 16;
};

} // namespace antcolonysim

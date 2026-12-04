#pragma once

#include "../foundation/NativeSnapshot.h"
#include "../foundation/Nest.h"
#include "../foundation/SurfaceWorld.h"

#include <algorithm>
#include <array>
#include <optional>

namespace antcolonysim {

class LocalView {
  public:
    static constexpr int width = 640, height = 480;
    void readSnapshot(SnapshotReader &reader) {
        columns_ = reader.i32();
        rows_ = reader.i32();
        underground_ = reader.boolean();
        colony_ = reader.enumeration(Nest::Colony::Red);
        tracking_ = reader.boolean();
        if (columns_ < 1 || columns_ > SurfaceWorld::width || rows_ < 1 || rows_ > SurfaceWorld::height)
            throw SnapshotError("Invalid local viewport size");

        const auto camera = [&](int maxLeft, int maxTop) {
            const auto at = reader.point();
            if (at.x < 0 || at.x > maxLeft || at.y < 0 || at.y > maxTop)
                throw SnapshotError("Invalid local camera origin");
            return Camera{at.x, at.y};
        };
        nest_ = camera(Nest::width - planeColumns(true), Nest::height - rows_);
        surface_ = camera(SurfaceWorld::width - columns_, SurfaceWorld::height - rows_);
    }
    void writeSnapshot(SnapshotWriter &writer) const {
        writer.i32(columns_);
        writer.i32(rows_);
        writer.boolean(underground_);
        writer.enumeration(colony_);
        writer.boolean(tracking_);
        writer.point({nest_.left, nest_.top});
        writer.point({surface_.left, surface_.top});
    }
    bool underground() const noexcept { return underground_; }
    Nest::Colony colony() const noexcept { return colony_; }
    int columns() const noexcept { return planeColumns(underground_); }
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

    bool contains(GridPoint point) const noexcept {
        const auto [left, top] = origin();
        return point.x >= left && point.x < left + columns() && point.y >= top && point.y < top + rows_;
    }

    void resize(int columns, int rows, Nest::Ant ant, bool playerActive) noexcept {
        columns = std::clamp(columns, 1, SurfaceWorld::width);
        rows = std::clamp(rows, 1, SurfaceWorld::height);
        if (columns_ == columns && rows_ == rows)
            return;
        const bool keepPlayer = tracking_ && playerActive && viewing(ant) && contains({ant.x, ant.y});
        const auto resizeAxis = [](int origin, int oldSize, int newSize, int mapSize) {
            if (origin == 0)
                return 0;
            if (origin + oldSize == mapSize)
                return mapSize - newSize;
            return origin + oldSize / 2 - newSize / 2;
        };
        const auto adjust = [&](Camera &camera, int mapWidth, int mapHeight) {
            const int oldWidth = std::min(columns_, mapWidth);
            const int newWidth = std::min(columns, mapWidth);
            camera.place(resizeAxis(camera.left, oldWidth, newWidth, mapWidth),
                         resizeAxis(camera.top, rows_, rows, mapHeight), mapWidth - newWidth,
                         mapHeight - rows);
        };
        adjust(nest_, Nest::width, Nest::height);
        adjust(surface_, SurfaceWorld::width, SurfaceWorld::height);
        columns_ = columns;
        rows_ = rows;
        if (keepPlayer) {
            const auto [left, top] = origin();
            scrollTo(std::clamp(left, ant.x - this->columns() + 1, ant.x),
                     std::clamp(top, ant.y - rows_ + 1, ant.y));
        }
    }

    void centerAt(int x, int y) noexcept {
        scrollTo(std::int64_t{x} - columns() / 2, std::int64_t{y} - rows_ / 2);
    }
    void pan(int dx, int dy) noexcept {
        const auto [left, top] = origin();
        scrollTo(std::int64_t{left} + dx, std::int64_t{top} + dy);
    }
    void followStep(GridPoint from, GridPoint to) noexcept {
        const int dx = to.x - from.x, dy = to.y - from.y;
        if (!contains(from) || dx < -1 || dx > 1 || dy < -1 || dy > 1)
            return;
        const auto [left, top] = origin();
        const auto adjust = [](int start, int size, int at, int movement) {
            const int ahead = std::min(2, size / 2);
            if (movement > 0)
                return std::max(start, at + ahead - size + 1);
            if (movement < 0)
                return std::min(start, at - ahead);
            return start;
        };
        scrollTo(adjust(left, columns(), to.x, dx), adjust(top, rows_, to.y, dy));
    }

    std::array<int, 2> origin() const noexcept {
        const auto &camera = underground_ ? nest_ : surface_;
        return {camera.left, camera.top};
    }
    std::optional<GridPoint> tileAt(int x, int y) const noexcept {
        if (x < 0 || x >= columns() * 16 || y < 0 || y >= rows_ * 16)
            return {};
        const auto [left, top] = origin();
        return GridPoint{left + x / 16, top + y / 16};
    }
    GridPoint center(bool underground) const noexcept {
        const auto &camera = underground ? nest_ : surface_;
        return {camera.left + planeColumns(underground) / 2, camera.top + rows_ / 2};
    }
    void restoreCenters(GridPoint surface, GridPoint nest) noexcept {
        surface_.place(surface.x - columns_ / 2, surface.y - rows_ / 2,
                       SurfaceWorld::width - columns_, SurfaceWorld::height - rows_);
        const int nestColumns = planeColumns(true);
        nest_.place(nest.x - nestColumns / 2, nest.y - rows_ / 2, Nest::width - nestColumns,
                    Nest::height - rows_);
    }

  private:
    int planeColumns(bool underground) const noexcept {
        return underground ? std::min(columns_, Nest::width) : columns_;
    }
    struct Camera {
        int left{}, top{};
        void place(std::int64_t x, std::int64_t y, int maxLeft, int maxTop) noexcept {
            left = static_cast<int>(std::clamp(x, std::int64_t{0}, std::int64_t{maxLeft}));
            top = static_cast<int>(std::clamp(y, std::int64_t{0}, std::int64_t{maxTop}));
        }
    };
    void scrollTo(std::int64_t left, std::int64_t top) noexcept {
        if (underground_)
            nest_.place(left, top, Nest::width - columns(), Nest::height - rows_);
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

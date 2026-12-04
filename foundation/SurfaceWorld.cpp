#include "SurfaceWorld.h"
#include "DistanceField.h"
#include "LocalTables.h"
#include <algorithm>
#include <stdexcept>

namespace antcolonysim {
namespace {
constexpr std::array dx{0,1,1,1,0,-1,-1,-1};
constexpr std::array dy{-1,-1,0,1,1,1,0,-1};

constexpr bool isFoodTile(std::uint8_t tile) {
    return tile >= 0x48 && tile <= 0x4b;
}

constexpr bool inSurface(int x, int y) noexcept {
    return x >= 0 && x < SurfaceWorld::width && y >= 0 && y < SurfaceWorld::height;
}

constexpr bool houseFood(std::uint8_t tile) noexcept {
    return tile >= 0x18 && tile <= 0x27;
}

constexpr std::uint8_t houseFloor(std::uint8_t food) noexcept {
    return static_cast<std::uint8_t>((food - 0x18) / 4);
}

bool addHouseFood(std::uint8_t &tile) noexcept {
    if (houseFood(tile)) {
        if ((tile & 3u) == 3)
            return false;
        ++tile;
        return true;
    }
    if (tile >= 4 && (tile < 8 || tile >= 0x18))
        return false;
    const int floor = tile < 4 ? tile : (tile - 8) / 4;
    tile = static_cast<std::uint8_t>(0x18 + floor * 4);
    return true;
}

bool addYardFood(std::uint8_t &tile) noexcept {
    if (tile < 0x18)
        tile = 0x48;
    else if (isFoodTile(tile) && tile < 0x4b)
        ++tile;
    else
        return false;
    return true;
}

class FoodProjection {
  public:
    explicit FoodProjection(std::span<const std::uint8_t> samples) {
        if (samples.size() < 128)
            throw std::runtime_error("Truncated fractional sine table");
        for (std::size_t i = 0; i + 1 < quarterWave_.size(); ++i)
            quarterWave_[i] = 256 * samples[i * 2] + samples[i * 2 + 1];
        quarterWave_.back() = scale;
    }

    GridPoint offset(int angle, int distance) const {
        return {distance * component(angle + 64) / scale, distance * component(angle) / scale};
    }

  private:
    static constexpr int scale = 32767;
    std::array<int, 65> quarterWave_{};

    int component(int angle) const {
        const int quadrant = angle / 64 % 4;
        const int phase = angle % 64;
        const int sample = quarterWave_[(quadrant & 1) ? 64 - phase : phase];
        return quadrant < 2 ? sample : -sample;
    }
};

constexpr std::uint8_t houseHoleTile(std::uint8_t tile) noexcept {
    if (tile >= 0x5e && tile <= 0x61)
        return static_cast<std::uint8_t>(tile + 0x22);
    switch (tile) {
    case 0:
        return 0x86;
    case 2:
    case 3:
        return 0x8a;
    case 0x66:
        return 0x85;
    case 0x68:
        return 0x84;
    default:
        return 0;
    }
}
} // namespace

SurfaceWorld::SurfaceWorld(std::uint16_t seed, int houseLayout)
    : random_(seed), house_(houseLayout >= 0) {
    if (!seed) throw std::invalid_argument("The surface generator requires a nonzero LFSR seed.");
    if (house_) {
        dropDirection_ = houseDropDirection(houseLayout);
        buildHouse(houseLayout);
        return;
    }
    buildYard();
}

bool SurfaceWorld::bareFloor(int x, int y) const noexcept {
    return inSurface(x, y) && ground_[x][y] < (house_ ? 4 : 16);
}

bool SurfaceWorld::walkable(int x, int y) const noexcept {
    return inSurface(x, y) && ground_[x][y] <= (house_ ? 0x90 : 0x53);
}

bool SurfaceWorld::antWalkable(int x, int y) const noexcept {
    return inSurface(x, y) && ground_[x][y] <= (house_ ? 0x90 : 0x50);
}

bool SurfaceWorld::isEntrance(int x, int y) const noexcept {
    if (!inSurface(x, y))
        return false;
    const auto tile = ground_[x][y];
    if (!house_)
        return tile == 0x50;
    return (tile >= 0x80 && tile <= 0x8f) ||
           (tile == 0x59 && x != 0 && (entrances_[0][y] == x || entrances_[1][y] == x));
}

int SurfaceWorld::foodUnitsForTile(std::uint8_t tile) const noexcept {
    if (house_)
        return houseFood(tile) ? static_cast<int>(tile & 3u) + 1 : 0;
    return isFoodTile(tile) ? tile - 0x47 : 0;
}

int SurfaceWorld::foodAt(int x, int y) const noexcept {
    return inSurface(x, y) ? foodUnitsForTile(ground_[x][y]) : 0;
}

bool SurfaceWorld::clear(Position at) const {
    return at.x >= 0 && at.y >= 0 && at.x < width && at.y < height &&
           ground_[at.x][at.y] < 16 && life_[at.x][at.y] == 0;
}

bool SurfaceWorld::sowBugOccupies(Position at) const noexcept {
    return !house_ && std::ranges::any_of(bugs_, [&](const SowBug &bug) {
        return bug.position.x == at.x && bug.position.y == at.y;
    });
}

void SurfaceWorld::restoreDosGround(int x, int y, std::uint8_t ground) {
    auto &tile = ground_.at(x).at(y);
    if (tile == ground)
        return;
    foodUnits_ -= foodUnitsForTile(tile);
    tile = ground;
    foodUnits_ += foodUnitsForTile(tile);
    ++terrainRevision_;
}
void SurfaceWorld::advanceSowBugs() {
    if (house_)
        return;
    const auto& bugTile = localTables().rules.sowTiles;
    bool terrainChanged = false;
    for (auto& bug : bugs_) {
        if (draw(4) == 0)
            continue;
        const bool turned = draw(4) == 0;
        if (turned)
            bug.direction = (bug.direction + draw(3) + 7) % 8;
        const auto [x, y] = bug.position;
        const auto [nextX, nextY] = gridNeighbor({x, y}, clockwiseDirections[bug.direction]);
        const auto pose = bugTile[bug.direction];
        auto &origin = ground_[x][y];
        if (clear({nextX, nextY})) {
            auto &destination = ground_[nextX][nextY];
            origin = bug.ground;
            bug.ground = destination;
            destination = pose;
            bug.position = {nextX, nextY};
            terrainChanged = true;
        } else if (turned) {
            terrainChanged |= origin != pose;
            origin = pose;
        }
    }
    if (terrainChanged) ++terrainRevision_;
}

void SurfaceWorld::populateStartingAnts(int black, int redCount) {
    for (const bool red : {false, true}) {
        std::array<std::uint8_t, 16> casteByRoll{};
        const int commonCasteEnd = draw(6) + 7;
        const int reservedRollsBegin = 15 - draw(2);
        std::fill_n(casteByRoll.begin(), commonCasteEnd, std::uint8_t{0x10});
        std::fill(casteByRoll.begin() + commonCasteEnd, casteByRoll.begin() + reservedRollsBegin,
                  std::uint8_t{0x30});
        constexpr std::array<std::uint8_t, 2> reservedCastes{0x40, 0x20};
        const int sideTileOffset = red ? 0x80 : 0;
        int freeRetries = 49;
        int remaining = red ? redCount : black;
        while (remaining > 0) {
            const int lateral = draw(width);
            const int fromEdge = std::min(lateral, draw(width));
            const int x = red ? width - 1 - fromEdge : fromEdge;
            const int y = draw(height);
            auto &occupant = life_[x][y];
            if (ground_[x][y] < 0x50) {
                if (!occupant) {
                    auto caste = casteByRoll[draw(static_cast<int>(casteByRoll.size()))];
                    if (!caste)
                        caste = reservedCastes[draw(static_cast<int>(reservedCastes.size()))];
                    occupant = static_cast<std::uint8_t>(sideTileOffset + caste + draw(8));
                } else if (freeRetries > 0) {
                    --freeRetries;
                    continue;
                }
            }
            --remaining;
        }
    }
}

bool SurfaceWorld::foundingSiteClear(bool red, int x, int y) const noexcept {
    if (x < 1 || x >= width - 1 || y < 8 || y > height - 10 || (x >= width / 2) != red ||
        entrances_[red ? 1 : 0][y])
        return false;
    if (house_) {
        const auto life = life_[x][y];
        return (!life || life == 0xff) && (bareFloor(x, y) || houseHoleTile(ground_[x][y]));
    }
    for (int sx = x - 1; sx <= x + 1; ++sx)
        for (int sy = y - 1; sy <= y + 1; ++sy) {
            const int life = life_[sx][sy];
            if (ground_[sx][sy] >= 16 || (life && life != 0xff) || sowBugOccupies({sx, sy}))
                return false;
        }
    return true;
}
bool SurfaceWorld::placeEntranceAt(bool red, int x, int y) {
    if (!foundingSiteClear(red, x, y))
        return false;
    stampEntrance(red, x, y);
    return true;
}

bool SurfaceWorld::paintBarrier(int x, int y, bool erase, bool pebble) {
    if (house_ || !inSurface(x, y) || sowBugOccupies({x, y}))
        return false;
    auto &tile = ground_[x][y];
    auto &underlay = barrierUnderlay_[x][y];
    if (erase) {
        if (tile <= 0x50 || tile >= 0x68)
            return false;
        tile = underlay ? static_cast<std::uint8_t>(underlay - 1)
                        : static_cast<std::uint8_t>(draw(16));
        underlay = 0;
    } else {
        if (tile >= 0x50 || life_[x][y])
            return false;
        if (isFoodTile(tile))
            foodUnits_ -= tile - 0x47;
        underlay = tile < 16 ? static_cast<std::uint8_t>(tile + 1) : 1;
        tile = pebble ? static_cast<std::uint8_t>(0x51 + draw(3)) : 0x60;
    }
    const auto& shape = localTables().rules.wallShapes;
    const auto wall = [&](int xx, int yy) {
        return xx >= 0 && yy >= 0 && xx < width && yy < height && ground_[xx][yy] >= 0x60 &&
               ground_[xx][yy] <= 0x67;
    };
    for (const auto at :
         std::array<Position, 5>{{{x, y}, {x - 1, y}, {x + 1, y}, {x, y - 1}, {x, y + 1}}}) {
        if (!wall(at.x, at.y))
            continue;
        const auto mask = 8 * wall(at.x - 1, at.y) + 4 * wall(at.x, at.y + 1) +
                          2 * wall(at.x + 1, at.y) + wall(at.x, at.y - 1);
        ground_[at.x][at.y] = shape[mask];
    }
    ++terrainRevision_;
    return true;
}

bool SurfaceWorld::editFood(int x, int y, bool erase) {
    if (!inSurface(x, y) || sowBugOccupies({x, y}))
        return false;
    auto &tile = ground_[x][y];
    if (erase) {
        const int units = foodUnitsForTile(tile);
        if (!units)
            return false;
        foodUnits_ -= units;
        tile = house_ ? houseFloor(tile) : static_cast<std::uint8_t>(draw(8));
    } else {
        if (!(house_ ? addHouseFood(tile) : addYardFood(tile)))
            return false;
        ++foodUnits_;
    }
    ++terrainRevision_;
    return true;
}

bool SurfaceWorld::placeEntrance(bool red, int nestX) {
    return placeMappedEntrance(red, nestX, false);
}

bool SurfaceWorld::placeMappedEntrance(bool red, int column, bool allowCrowded) {
    if (column < 0 || column >= height)
        throw std::out_of_range("Nest entrance column");
    if (column == 0 || column == height - 1)
        return false;
    const auto &links = entrances_[red ? 1 : 0];
    if (links[column])
        return true;

    // Keep the shared random stream aligned with the original entrance attempt.
    draw(31);
    const int areaStart = red ? width / 2 : 0;
    const int areaEnd = areaStart + width / 2 - 1;
    const int first = std::max(1, areaStart);
    const int last = std::min(width - 2, areaEnd);
    Position left{areaStart, 0};
    Position right{areaEnd, height - 1};
    int largestLeftX = first - 1;
    int smallestRightX = last + 1;
    for (int other = 1; other < height - 1; ++other) {
        const int x = links[other];
        if (x < first || x > last)
            continue;
        if (other < column) {
            left = {x, other};
            largestLeftX = std::max(largestLeftX, x);
        } else {
            if (right.y == height - 1)
                right = {x, other};
            smallestRightX = std::min(smallestRightX, x);
        }
    }
    // Imported maps can contain intersecting links from random placement.
    // Keep those mouths and use the adjacent links where they define a range.
    if (largestLeftX >= smallestRightX) {
        largestLeftX = left.y == 0 ? first - 1 : left.x;
        smallestRightX = right.y == height - 1 ? last + 1 : right.x;
        if (largestLeftX >= smallestRightX) {
            largestLeftX = first - 1;
            smallestRightX = last + 1;
        }
    }
    if (largestLeftX + 1 == smallestRightX)
        return false;

    int target = areaStart + column;
    if (left.x <= right.x) {
        const int span = right.y - left.y;
        target = left.x + ((column - left.y) * (right.x - left.x) + span / 2) / span;
    }
    const int low = largestLeftX + 1;
    const int high = smallestRightX - 1;
    target = std::clamp(target, low, high);
    const auto available = [&](int x, int y) {
        const auto tile = ground_[x][y];
        return life_[x][y] == 0 && antWalkable(x, y) && !isEntrance(x, y) &&
               (house_ || tile < 0x30 || tile > 0x3e) && !sowBugOccupies({x, y});
    };
    const auto fits = [&](int x) {
        if (house_) {
            const auto hole = houseHoleTile(ground_[x][column]);
            if (!allowCrowded)
                return hole != 0;
            if (!hole && !bareFloor(x, column))
                return false;
        } else if (!allowCrowded) {
            if (!clear({x, column}))
                return false;
            for (std::size_t i = 0; i < dx.size(); ++i)
                if (!clear({x + dx[i], column + dy[i]}))
                    return false;
            return true;
        }

        if (!available(x, column) || foodAt(x, column))
            return false;
        for (std::size_t i = 0; i < dx.size(); ++i)
            if (available(x + dx[i], column + dy[i]))
                return true;
        return false;
    };
    for (int distance = 0; distance <= std::max(target - low, high - target); ++distance) {
        for (const int x : {target - distance, target + distance}) {
            if (x < low || x > high || !fits(x))
                continue;
            stampEntrance(red, x, column);
            return true;
        }
    }
    return false;
}

void SurfaceWorld::stampEntrance(bool red, int x, int y) {
    if (house_) {
        const auto tile = houseHoleTile(ground_[x][y]);
        ground_[x][y] = tile ? tile : std::uint8_t{0x86};
    } else {
        const auto& border = localTables().rules.holeBorder;
        ground_[x][y] = 0x50;
        for (int d = 0; d < 8; ++d) {
            const int nx = x + dx[d], ny = y + dy[d];
            if (ground_[nx][ny] < 0x30 && life_[nx][ny] == 0)
                ground_[nx][ny] = border[d];
        }
    }
    const int side = red ? 1 : 0;
    entrances_[side][y] = x;
    lastEntranceColumns_[side] = y;
    ++terrainRevision_;
}

bool SurfaceWorld::placeStartingEntrance(bool red, int nestX) {
    return placeMappedEntrance(red, nestX, true);
}

int SurfaceWorld::entranceX(bool red, int nestX) const {
    return entrances_[red ? 1 : 0].at(nestX);
}

int SurfaceWorld::lastEntranceColumn(bool red) const {
    return lastEntranceColumns_[red ? 1 : 0];
}

bool SurfaceWorld::takeFood(int x, int y) {
    auto &tile = ground_.at(x).at(y);
    const int units = foodUnitsForTile(tile);
    if (!units)
        return false;
    if (units > 1)
        --tile;
    else
        tile = house_ ? houseFloor(tile) : static_cast<std::uint8_t>(draw(16));
    --foodUnits_;
    if (units == 1)
        ++terrainRevision_;
    return true;
}

bool SurfaceWorld::dropHouseFood(int x, int y) {
    const auto direction = static_cast<std::size_t>(dropDirection_ * 2);
    while (inSurface(x, y)) {
        if (bareFloor(x, y) && !life_[x][y]) {
            auto &tile = ground_[x][y];
            tile = static_cast<std::uint8_t>(0x18 + tile * 4);
            ++foodUnits_;
            ++terrainRevision_;
            return true;
        }
        x += dx[direction];
        y += dy[direction];
    }
    return false;
}

bool SurfaceWorld::putFood(int x, int y) {
    auto &tile = ground_.at(x).at(y);
    if (sowBugOccupies({x, y}))
        return false;
    if (house_) {
        const bool onPile = houseFood(tile);
        if (!addHouseFood(tile))
            return tile < 0x40 && dropHouseFood(x, y);
        ++foodUnits_;
        if (!onPile)
            ++terrainRevision_;
        return true;
    }
    if (tile >= 0x48 && tile < 0x4b) {
        ++tile;
        ++foodUnits_;
        return true;
    }
    if (tile >= 16)
        return false;
    tile = 0x48;
    ++foodUnits_;
    ++terrainRevision_;
    return true;
}

void SurfaceWorld::setPitFrame(int x, int y, int frame) {
    auto &tile = ground_.at(x).at(y);
    if (tile >= 0x38 && tile <= 0x3e)
        tile = static_cast<std::uint8_t>(0x38 + frame);
}

void SurfaceWorld::moveYellowMarker(int x, int y, bool present) {
    auto& occupant = life_.at(x).at(y);
    if (present && occupant == 0) occupant = 0xff;
    if (!present && occupant == 0xff) occupant = 0;
}

void SurfaceWorld::placeStartingFood(std::span<const std::uint8_t> sineTable) {
    scatterFood(sineTable, true);
}
void SurfaceWorld::replenishFood(std::span<const std::uint8_t> sineTable) {
    scatterFood(sineTable, false);
}
void SurfaceWorld::scatterFood(std::span<const std::uint8_t> sineTable, bool initial) {
    const FoodProjection projection(sineTable);
    const GridPoint center{initial ? width / 2 : draw(width),
                           initial ? draw(height - 16) + 8 : draw(height)};
    const int radius = draw(8) + 5;
    constexpr int maxSamples = 200;
    const int samples = initial ? maxSamples : 150;
    std::array<int, maxSamples> hits{};
    auto end = hits.begin();
    for (int i = 0; i < samples; ++i) {
        const int angle = draw(256);
        const auto [relativeX, relativeY] = projection.offset(angle, draw(radius));
        const int x = center.x + relativeX;
        const int y = center.y + relativeY;
        if (inSurface(x, y) && !life_[x][y])
            *end++ = x * height + y;
    }

    // Samples affect only their own cell, so commit all rations for each cell together.
    std::ranges::sort(hits.begin(), end);
    for (auto at = hits.begin(); at != end;) {
        const int index = *at;
        auto next = at + 1;
        while (next != end && *next == index)
            ++next;
        const int rations = static_cast<int>(next - at);
        at = next;

        auto &tile = ground_[index / height][index % height];
        const int existing = foodUnitsForTile(tile);
        const bool newPile = existing == 0;
        if (newPile && !(house_ ? addHouseFood(tile) : addYardFood(tile)))
            continue;
        const int accepted = std::min(rations, 4 - existing);
        tile = static_cast<std::uint8_t>(tile + accepted - (newPile ? 1 : 0));
        foodUnits_ += accepted;
    }
    ++terrainRevision_;
}
}


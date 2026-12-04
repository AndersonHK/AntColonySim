#include "Nest.h"
#include "FounderPlacement.h"
#include "NestConstruction.h"
#include "NestExcavation.h"
#include "NestRouting.h"
#include "DistanceField.h"

#include "SurfaceWorld.h"

#include <algorithm>
#include <stdexcept>

namespace antcolonysim {
namespace {

constexpr std::uint8_t solidDirt = 0x2e;
constexpr std::uint8_t floodedFloor = 0x4e;
constexpr std::uint8_t submergedSoilOffset = 0x2f;
constexpr std::uint8_t tunnelMouth = 0x18;
constexpr std::uint8_t connectingTunnel = 0x14;
constexpr std::uint8_t yellowLife = 0xff;
constexpr int startingEntrance = 32;
constexpr std::array searchOffsets{0, 1, -1, 2, -2, 3, -3, 4};

bool dirt(int tile)
{
    return tile >= 0x20 && tile <= solidDirt;
}

bool grass(int tile)
{
    return tile >= 0x1c && tile <= 0x1f;
}

Nest::Colony opposite(Nest::Colony colony)
{
    return colony == Nest::Colony::Black ? Nest::Colony::Red : Nest::Colony::Black;
}

} // namespace

Nest::Nest(SurfaceWorld &surface) : Nest(surface, Start{}) {}

Nest::Nest(SurfaceWorld &surface, Start start) : surface_(surface), playerActive_(start.player) {
    auto& random = surface_.random();
    for (int x = 0; x < width; ++x) {
        black_.ground[x].fill(solidDirt);
        red_.ground[x].fill(solidDirt);
        const auto topTile = [&] {
            if (start.houseLayout < 0)
                return 0x1c + random.draw(4);
            return start.houseLayout % 16 > 3 ? 0x1c + random.draw(2) : 0x1e;
        };
        black_.ground[x][0] = static_cast<std::uint8_t>(topTile());
        red_.ground[x][0] = static_cast<std::uint8_t>(topTile());
    }

    const int blackSize = start.black + start.black / 4;
    const int redSize = start.red + start.red / 4;
    surface_.populateStartingAnts(blackSize, redSize);
    if (start.black && surface_.placeStartingEntrance(false, startingEntrance)) {
        dig(Colony::Black, {startingEntrance, 1});
    }
    if (start.red && surface_.placeStartingEntrance(true, startingEntrance)) {
        dig(Colony::Red, {startingEntrance, 1});
    }

    if (blackSize > 1)
        digEstablishedNest(Colony::Black, blackSize);
    if (redSize > 1)
        digEstablishedNest(Colony::Red, redSize);
    if (start.red)
        placeQueen(Colony::Red, startingEntrance);
    if (start.black)
        placeQueen(Colony::Black, startingEntrance);
    if (playerActive_ && start.black) {
        black_.life[yellow_.x][yellow_.y] = yellowLife;
        birthplace_ = yellow_;
    } else if (playerActive_) {
        controlledCaste_ = Caste::NewQueen;
        const auto site = chooseFounderSite(random, [&](GridPoint at) {
            return surface_.bareFloor(at.x, at.y) && !surface_.life(at.x, at.y);
        });
        if (!site)
            throw std::runtime_error("No surface site for the founding queen");
        yellow_ = {site->x, site->y, 2, Colony::Black, false};
        surface_.moveYellowMarker(site->x, site->y, true);
    }
}

void Nest::clearPlayerMarker() {
    if (!yellow_.underground) {
        surface_.moveYellowMarker(yellow_.x, yellow_.y, false);
        return;
    }
    auto &marker = layer(yellow_.colony).life[yellow_.x][yellow_.y];
    if (marker == yellowLife)
        marker = 0;
}

void Nest::relocatePlayer(Pose destination) {
    clearPlayerMarker();
    yellow_ = destination;
    if (destination.underground)
        layer(destination.colony).life[destination.x][destination.y] = yellowLife;
    else
        surface_.moveYellowMarker(destination.x, destination.y, true);
}

int Nest::controlledType() const noexcept {
    if (controlledCaste_ == Caste::Egg)
        return controlledEggStage_;
    if (carriedEgg_)
        return 0x08;
    if (carryingSoil_)
        return static_cast<int>(controlledCaste_) + 0x18;
    return static_cast<int>(controlledCaste_) + (body_.hasWholeRation() ? 8 : 0);
}

bool Nest::rebirth() {
    if (!playerActive_)
        return false;
    Position at{birthplace_.x,birthplace_.y};
    if (flooded(at.y) || (black_.life[at.x][at.y] != 0 && black_.life[at.x][at.y] != yellowLife)) {
        bool found=false;
        for(int radius=1;radius<width && !found;++radius)
            for(int y=std::max(1,birthplace_.y-radius);y<=std::min(height-1,birthplace_.y+radius) && !found;++y)
                for(int x=std::max(0,birthplace_.x-radius);x<=std::min(width-1,birthplace_.x+radius);++x)
                    if (!flooded(y) && !black_.life[x][y] && black_.ground[x][y] < 0x20) {
                        at = {x, y};
                        found = true;
                        break;
                    }
        if(!found) return false;
    }
    stop();
    auto destination = birthplace_;
    destination.x = at.x;
    destination.y = at.y;
    relocatePlayer(destination);
    controlledCaste_ = Caste::Worker;
    carriedEgg_.reset();
    carryingSoil_ = false;
    controlledEggStage_ = 0;
    body_ = Nourishment{};
    return true;
}

bool Nest::digFoundingHole() {
    if (!playerActive_ || !body_.alive() || controlledCaste_ != Caste::NewQueen ||
        yellow_.underground || flooded(1) || black_.life[yellow_.y][1])
        return false;
    const Position at{yellow_.x, yellow_.y};
    surface_.moveYellowMarker(at.x, at.y, false);
    if (!surface_.placeEntranceAt(false, at.x, at.y)) {
        surface_.moveYellowMarker(at.x, at.y, true);
        return false;
    }
    stop();
    black_.ground[at.y][0] = tunnelMouth;
    return enterNest(at);
}

bool Nest::commandFoundingHole(int x, int y) noexcept {
    if (!playerActive_ || !body_.alive() || controlledCaste_ != Caste::NewQueen ||
        yellow_.underground || !surface_.foundingSiteClear(false, x, y) || !command(x, y))
        return false;
    command_ = Command{{x, y}, Action::Dig, {yellow_.x, yellow_.y}};
    return true;
}

bool Nest::startBrood() {
    if (!playerActive_ || !body_.alive() || controlledCaste_ != Caste::NewQueen ||
        !yellow_.underground || yellow_.colony != Colony::Black || yellow_.y < 3 ||
        flooded(yellow_.y))
        return false;
    const Position at{yellow_.x, yellow_.y};
    const int facing = yellow_.direction;
    const int oppositeFacing = (facing + 4) % 8;
    const Position tail = neighbor(at, oppositeFacing);
    const Position worker = neighbor(tail, oppositeFacing);
    const auto available = [&](Position cell) {
        if (!valid(cell) || cell.y < 1 || flooded(cell.y) || black_.life[cell.x][cell.y])
            return false;
        const auto tile = black_.ground[cell.x][cell.y];
        return tile < 0x20 || dirt(tile);
    };
    if (!available(tail) || !available(worker))
        return false;

    stop();
    for (const auto cell : {tail, worker})
        if (dirt(black_.ground[cell.x][cell.y]))
            dig(Colony::Black, cell);
    black_.life[at.x][at.y] = static_cast<std::uint8_t>(0x60 + facing);
    black_.life[tail.x][tail.y] = static_cast<std::uint8_t>(0x68 + facing);
    relocatePlayer({worker.x, worker.y, oppositeFacing, Colony::Black});
    birthplace_ = yellow_;
    controlledCaste_ = Caste::Worker;
    carriedEgg_.reset();
    carryingSoil_ = false;
    controlledEggStage_ = 0;
    body_ = Nourishment{};
    return true;
}

bool Nest::editTunnel(int x, int y, Colony colony, bool fill) {
    if (!valid({x, y}) || y < 2 || flooded(y))
        return false;
    auto &room = layer(colony);
    auto &tile = room.ground[x][y];
    if (room.life[x][y] || room.brood[x][y] || (fill ? tile >= 0x20 : !dirt(tile)))
        return false;
    if (!fill) {
        dig(colony, {x, y});
        return true;
    }
    if (tile == connectingTunnel)
        return false;
    if (tile >= 0x10 && tile <= 0x13)
        room.foodUnits -= tile - 0x10 + 1;
    room.firstDig[x][y] = 0;
    tile = solidDirt;
    for (const int direction : {0, 2, 4, 6})
        smooth(colony, neighbor({x, y}, direction));
    return true;
}

std::uint8_t Nest::tile(int x, int y, Colony colony) const {
    const auto dry = terrainTile(x, y, colony);
    if (!flooded(y))
        return dry;
    return dry < 0x20 ? floodedFloor : static_cast<std::uint8_t>(dry + submergedSoilOffset);
}

std::uint8_t Nest::terrainTile(int x, int y, Colony colony) const {
    return layer(colony).ground.at(x).at(y);
}

std::optional<Nest::Position> Nest::chamberCenter(Colony colony) const {
    Position sum{};
    int area = 0;
    for (int y = 1; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            if (tile(x, y, colony) >= 0x20)
                continue;
            sum.x += x;
            sum.y += y;
            ++area;
        }
    }
    if (area == 0)
        return std::nullopt;
    return Position{sum.x / area, sum.y / area};
}

std::uint8_t Nest::life(int x, int y, Colony colony) const
{
    const auto &room = layer(colony);
    const auto adult = room.life.at(x).at(y);
    return adult ? adult : room.brood.at(x).at(y);
}

bool Nest::valid(Position at) noexcept
{
    return at.x >= 0 && at.x < width && at.y >= 0 && at.y < height;
}

Nest::Position Nest::neighbor(Position from, int direction) noexcept
{
    constexpr std::array<Position, 8> offsets{{
        {0, -1}, {1, -1}, {1, 0}, {1, 1}, {0, 1}, {-1, 1}, {-1, 0}, {-1, -1},
    }};
    return {from.x + offsets[direction].x, from.y + offsets[direction].y};
}

int Nest::distanceSquared(Position first, Position second) noexcept
{
    const int dx = first.x - second.x;
    const int dy = first.y - second.y;
    return dx * dx + dy * dy;
}

int Nest::directionTo(Position first, Position second) noexcept
{
    const Position nearest{
        first.x + std::clamp(second.x - first.x, -1, 1),
        first.y + std::clamp(second.y - first.y, -1, 1),
    };
    for (int direction = 0; direction < 8; ++direction) {
        if (neighbor(first, direction) == nearest) {
            return direction;
        }
    }
    return 0;
}

Nest::Layer& Nest::layer(Colony colony) noexcept
{
    return colony == Colony::Black ? black_ : red_;
}

const Nest::Layer& Nest::layer(Colony colony) const noexcept
{
    return colony == Colony::Black ? black_ : red_;
}

void Nest::digEstablishedNest(Colony colony, int size) {
    auto &room = layer(colony);
    const bool red = colony == Colony::Red;
    const auto draw = [&](int range) { return surface_.random().draw(range); };
    const auto terrain = [&](construction::Cell at) { return room.ground[at.column][at.row]; };
    const auto enter = [&](construction::Cell at) { dig(colony, {at.column, at.row}); };
    const auto open = [&](construction::Cell at) {
        room.ground[at.column][at.row] = static_cast<std::uint8_t>(draw(8));
        ++room.excavated;
        for (const int axis : {0, 2, 4, 6})
            smooth(colony, neighbor({at.column, at.row}, axis));
    };
    const auto connect = [&](int column) {
        if (!surface_.entranceX(red, column) && surface_.placeStartingEntrance(red, column))
            room.ground[column][0] = tunnelMouth;
    };
    room.excavated = 0;
    construction::buildEstablishedNest(std::int64_t{size} * 16, draw, terrain, enter, open,
                                       connect);
}

void Nest::placeQueen(Colony colony, int entranceColumn) {
    const bool red = colony == Colony::Red;
    const auto chamber = construction::buildQueenChamber(
        red, entranceColumn, [&](int range) { return surface_.random().draw(range); },
        [&](construction::Cell at) { dig(colony, {at.column, at.row}); });
    constexpr auto east = static_cast<int>(GridDirection::East);
    if (!red)
        yellow_ = {chamber.entrance.column, chamber.entrance.row, east, colony};
    const auto marker = static_cast<unsigned>(Caste::Queen) + east + (red ? 0x80u : 0u);
    auto &occupants = layer(colony).life;
    occupants[chamber.head.column][chamber.head.row] = static_cast<std::uint8_t>(marker);
    occupants[chamber.abdomen.column][chamber.abdomen.row] = static_cast<std::uint8_t>(marker + 8);
}

void Nest::dig(Colony colony, Position at) {
    if (!valid(at))
        return;
    layer(colony).firstDig[at.x][at.y] = 0;
    const auto room = [&](bool red) -> Layer & { return red ? red_ : black_; };
    const auto terrain = [&](bool red, construction::Cell cell) -> std::uint8_t & {
        return room(red).ground[cell.column][cell.row];
    };
    const auto count = [&](bool red) -> int & { return room(red).excavated; };
    const auto entrance = [&](bool red, int column) { return surface_.entranceX(red, column) != 0; };
    const auto draw = [&](int range) { return surface_.random().draw(range); };
    construction::excavateCell(colony == Colony::Red, {at.x, at.y}, terrain, count, entrance, draw);
}

void Nest::smooth(Colony colony, Position at) {
    auto &ground = layer(colony).ground;
    const auto terrain = [&](construction::Cell cell) -> std::uint8_t & {
        return ground[cell.column][cell.row];
    };
    const auto entrance = [&](int column) { return surface_.entranceX(colony == Colony::Red, column) != 0; };
    const auto draw = [&](int range) { return surface_.random().draw(range); };
    construction::retileWalls({at.x, at.y}, terrain, entrance, draw);
}

bool Nest::validOnCurrentPlane(Position at) const noexcept
{
    const int columns = yellow_.underground ? width : SurfaceWorld::width;
    return at.x >= 0 && at.x < columns && at.y >= 0 && at.y < height;
}

std::uint8_t Nest::terrainAt(Position at) const
{
    return yellow_.underground ? layer(yellow_.colony).ground[at.x][at.y] : surface_.tile(at.x, at.y);
}

std::uint8_t Nest::occupantAt(Position at) const
{
    return yellow_.underground ? layer(yellow_.colony).life[at.x][at.y] : surface_.life(at.x, at.y);
}

bool Nest::command(int x, int y, bool alternate) noexcept
{
    if (!commandHere({x, y}, alternate)) return false;
    travel_.reset();
    return true;
}

bool Nest::commandInView(int x, int y, bool alternate, bool underground, Colony colony)
{
    if (!playerActive_)
        return false;
    if (yellow_.underground == underground && (!underground || yellow_.colony == colony)) {
        return command(x, y, alternate);
    }
    if (x < 0 || x >= (underground ? width : SurfaceWorld::width) || y < 0 || y >= height) return false;
    const auto previous = travel_;
    travel_ = TravelOrder{{x, y}, colony, underground, alternate};
    if (routeToEntrance()) return true;
    travel_ = previous;
    return false;
}

bool Nest::commandHere(Position target, bool alternate) noexcept
{
    const Position position{yellow_.x, yellow_.y};
    if (!validOnCurrentPlane(target) || (yellow_.underground && flooded(target.y))) {
        return false;
    }
    if (yellow_.underground && target.y <= 1) {
        target.x = std::clamp(target.x, 1, width - 2);
    }
    const auto terrain = terrainAt(target);
    const auto occupant = occupantAt(target);
    const auto brood = yellow_.underground ? layer(yellow_.colony).brood[target.x][target.y]
                                           : surface_.broodAt(target.x, target.y);
    const bool groundEgg = (brood & 0x7f) >= 1 && (brood & 0x7f) <= 7;
    const bool broodOrder = alternate && (carriedEgg_ ||
        (groundEgg && !body_.hasWholeRation() && !carryingSoil_ && controlledCaste_ == Caste::Worker));
    if (occupant != 0 && occupant != yellowLife) {
        return false;
    }
    Action action = Action::Move;
    if (yellow_.underground && (dirt(terrain) || grass(terrain)))
        action = Action::Dig;
    if (alternate) {
        const bool food = yellow_.underground ? terrain >= 0x10 && terrain <= 0x13
                                              : surface_.foodAt(target.x, target.y) > 0;
        if (broodOrder)
            action = Action::Brood;
        else if (action != Action::Dig && (body_.hasWholeRation() || food))
            action = Action::Food;
        else if (yellow_.underground) action = Action::Dig;
    }
    if (yellow_.underground && target.y == 0 && terrain != tunnelMouth &&
        (action != Action::Dig || !grass(terrain)))
        return false;
    const bool enteringAtCurrentTile =
        !yellow_.underground && surface_.isEntrance(target.x, target.y);
    if (target == position && action != Action::Food && action != Action::Brood && !enteringAtCurrentTile) command_.reset();
    else command_ = Command{target, action, position};
    return true;
}

bool Nest::routeToEntrance()
{
    const bool red = (yellow_.underground ? yellow_.colony : travel_->colony) == Colony::Red;
    const auto previous = command_;
    const Position current{yellow_.x, yellow_.y};
    const auto tryColumn = [&](int column) {
        if (column == 0) return false;
        const int surfaceX = surface_.entranceX(red, column);
        if (surfaceX == 0 || !surface_.isEntrance(surfaceX, column)) return false;
        const Position waypoint = yellow_.underground ? Position{column, 0} : Position{surfaceX, column};
        return commandHere(waypoint, false) && (waypoint == current || routeHeading(current) >= 0);
    };
    const int newest = surface_.lastEntranceColumn(red);
    if (tryColumn(newest)) return true;
    for (int column = 1; column < width - 1; ++column) {
        if (column != newest && tryColumn(column)) return true;
    }
    command_ = previous;
    return false;
}

Nest::StepResult Nest::finishTransition(bool crossed)
{
    if (!crossed) {
        travel_.reset();
        return StepResult::Rejected;
    }
    if (!travel_) return StepResult::Moved;
    const auto order = *travel_;
    if (yellow_.underground == order.underground && (!order.underground || yellow_.colony == order.colony)) {
        travel_.reset();
        if (!commandHere(order.destination, order.alternate))
            return StepResult::Rejected;
        if (command_ && order.destinationAction)
            command_->action = *order.destinationAction;
        return StepResult::Moved;
    }
    if (routeToEntrance()) return StepResult::Moved;
    travel_.reset();
    return StepResult::Rejected;
}

bool Nest::canMove(Position at) const noexcept
{
    if (!validOnCurrentPlane(at) || (yellow_.underground && flooded(at.y))) {
        return false;
    }
    const int tile = terrainAt(at);
    const int occupant = occupantAt(at);
    if (occupant != 0 && occupant != yellowLife) {
        return false;
    }
    if (!yellow_.underground)
        return surface_.walkable(at.x, at.y);
    if (at.y == 0)
        return at == command_->target &&
               (tile == tunnelMouth || (command_->action == Action::Dig && grass(tile)));
    if (tile <= tunnelMouth || tile == 0x30 || tile == 0x31) {
        return true;
    }
    return command_->action == Action::Dig && (dirt(tile) || grass(tile)) &&
        (at.y > 1 || at.x == command_->target.x);
}

bool Nest::atGoal(Position at) const noexcept
{
    if (command_->action == Action::Food || command_->action == Action::Brood) {
        return distanceSquared(at, command_->target) <= 2;
    }
    return at == command_->target;
}

int Nest::routeHeading(Position from) const {
    if (atGoal(from))
        return -1;
    const auto target = command_->target;
    const int columns = yellow_.underground ? width : SurfaceWorld::width;
    const auto canTraverse = [&](construction::Cell, construction::Cell next) {
        return canMove({next.column, next.row});
    };
    const auto reachesGoal = [&](construction::Cell next) {
        return atGoal({next.column, next.row});
    };
    return routing::selectHeading({from.x, from.y}, {target.x, target.y}, columns, height,
                                  canTraverse, reachesGoal).value_or(-2);
}

bool Nest::exitNest(int nestColumn)
{
    const bool red = yellow_.colony == Colony::Red;
    int surfaceX = surface_.entranceX(red, nestColumn);
    if (surfaceX == 0 && surface_.placeStartingEntrance(red, nestColumn)) {
        surfaceX = surface_.entranceX(red, nestColumn);
    }
    if (surfaceX == 0 || !surface_.isEntrance(surfaceX, nestColumn)) return false;

    const Position hole{surfaceX, nestColumn};
    Position destination = hole;
    int direction = red ? 6 : 2;
    for (const int offset : searchOffsets) {
        const int candidateDirection = (direction + offset + 8) % 8;
        const auto candidate = neighbor(hole, candidateDirection);
        if (candidate.x >= 0 && candidate.x < SurfaceWorld::width && candidate.y >= 0 &&
            candidate.y < SurfaceWorld::height && surface_.walkable(candidate.x, candidate.y) &&
            surface_.life(candidate.x, candidate.y) == 0) {
            destination = candidate;
            direction = candidateDirection;
            break;
        }
    }
    if (surface_.life(destination.x, destination.y) != 0) return false;
    relocatePlayer({destination.x, destination.y, direction, yellow_.colony, false});
    return true;
}

bool Nest::enterNest(Position hole)
{
    const bool redHalf = hole.x >= SurfaceWorld::width / 2;
    const bool red = surface_.entranceX(redHalf, hole.y) == hole.x ? redHalf : !redHalf;
    if (hole.x == 0 || surface_.entranceX(red, hole.y) != hole.x)
        return false;
    const auto colony = red ? Colony::Red : Colony::Black;
    auto& destination = layer(colony);
    if (flooded(1) || destination.life[hole.y][1] != 0)
        return false;
    const auto ground = destination.ground[hole.y][1];
    if (dirt(ground) || grass(ground)) dig(colony, {hole.y, 1});
    relocatePlayer({hole.y, 1, 4, colony});
    return true;
}

bool Nest::placeFood(Position at)
{
    const auto occupant = validOnCurrentPlane(at) ? occupantAt(at) : 1;
    if (occupant != 0 && occupant != yellowLife) return false;
    if (!yellow_.underground) return surface_.putFood(at.x, at.y);
    return storeFood(at.x, at.y, yellow_.colony);
}

void Nest::excavate(int x, int y, Colony colony) {
    if (valid({x, y}) && y > 0 && !flooded(y))
        dig(colony, {x, y});
}

Nest::DigResult Nest::digStep(Colony side, Position at, bool linkSurface) {
    if (!valid(at) || flooded(std::max(1, at.y)) || (at.y == 0 && !linkSurface))
        return DigResult::Blocked;
    auto &room = layer(side);
    auto &tile = room.ground[at.x][at.y];
    if (!dirt(tile) && !grass(tile))
        return DigResult::Blocked;
    auto &firstDig = room.firstDig[at.x][at.y];
    if (!firstDig) {
        firstDig = 1;
        return DigResult::Digging;
    }
    if (linkSurface && at.y <= 1) {
        const bool red = side == Colony::Red;
        if (surface_.entranceX(red, at.x) || surface_.placeStartingEntrance(red, at.x)) {
            room.ground[at.x][0] = tunnelMouth;
            room.firstDig[at.x][0] = 0;
        } else if (at.y == 0) {
            return DigResult::Blocked;
        }
    }
    firstDig = 0;
    if (at.y == 0) {
        if (dirt(room.ground[at.x][1]))
            dig(side, {at.x, 1});
    } else {
        if (grass(tile))
            tile = solidDirt;
        dig(side, at);
    }
    return DigResult::Dug;
}

Nest::DigResult Nest::excavateWorker(Colony side, Position at) {
    const auto [x, y] = at;
    if (x <= 0 || x >= width - 1 || y < 0 || y >= height)
        return DigResult::Blocked;
    const auto &map = layer(side).ground;
    if ((y + 1 < height && !dirt(map[x][y + 1])) || (y > 2 && !dirt(map[x][y - 1])))
        return DigResult::Blocked;
    return digStep(side, at, true);
}

bool Nest::editFood(int x, int y, Colony side, bool erase) {
    if (!valid({x, y}) || y < 1 || flooded(y))
        return false;
    auto &room = layer(side);
    auto &tile = room.ground[x][y];
    if (erase) {
        if (tile < 0x10 || tile > 0x13)
            return false;
        room.foodUnits -= tile - 0x0f;
        tile = room.foodUnderlay[x][y];
        return true;
    }
    if (tile >= 0x10 && tile < 0x13)
        ++tile;
    else if (tile < 0x10 || (tile >= 0x14 && tile < 0x18)) {
        room.foodUnderlay[x][y] = tile;
        tile = 0x10;
    } else
        return false;
    ++room.foodUnits;
    return true;
}
bool Nest::storeFood(int x, int y, Colony colony) {
    auto& room = layer(colony);
    auto& tile = room.ground.at(x).at(y);
    if (flooded(y))
        return false;
    if (tile >= 0x10 && tile < 0x13) {
        ++tile;
        ++room.foodUnits;
        return true;
    }
    if (tile >= 8 && tile != 0x38) return false;
    room.foodUnderlay[x][y] = tile;
    tile = 0x10;
    ++room.foodUnits;
    return true;
}

bool Nest::takeFood(int x, int y, Colony colony) {
    auto& room = layer(colony);
    auto& tile = room.ground.at(x).at(y);
    if (flooded(y) || tile < 0x10 || tile > 0x13)
        return false;
    tile = static_cast<std::uint8_t>(tile == 0x10 ? surface_.random().draw(8) : tile - 1);
    --room.foodUnits;
    return true;
}
bool Nest::handleFood(Position from, Position target)
{
    const int direction = from == target ? yellow_.direction : directionTo(from, target);
    if (!body_.hasWholeRation()) {
        const bool hungry = wantsFood();
        if (!hungry && (carryingSoil_ || carriedEgg_ ||
                        (controlledCaste_ != Caste::Worker && controlledCaste_ != Caste::Soldier)))
            return false;
        if (yellow_.underground) {
            if (!takeFood(target.x, target.y, yellow_.colony)) return false;
        } else if (!surface_.takeFood(target.x, target.y)) {
            return false;
        }
        if (hungry) {
            playerNestMeal_ = yellow_.underground;
            yellowMealSurplus_ += body_.health();
            body_.eatMeal();
        } else {
            body_.takeRation();
        }
        yellow_.direction = direction;
        return true;
    }

    for (const int offset : searchOffsets) {
        const int candidate = (direction + offset + 8) % 8;
        if (placeFood(neighbor(from, candidate))) {
            yellow_.direction = candidate;
            body_.dropWholeRation();
            return true;
        }
    }
    if (!placeFood(from)) return false;
    yellow_.direction = direction;
    body_.dropWholeRation();
    return true;
}

Nest::StepResult Nest::step()
{
    playerNestMeal_ = false;
    if (!command_) {
        return StepResult::Idle;
    }
    const Position from{yellow_.x, yellow_.y};
    const Position target = command_->target;
    const auto finishFoundingDig = [&] {
        if (digFoundingHole())
            return StepResult::Dug;
        stop();
        return StepResult::Rejected;
    };
    if (command_->action == Action::Food && atGoal(from)) {
        command_.reset();
        return handleFood(from, target) ? StepResult::FoodHandled : StepResult::Rejected;
    }
    if (!yellow_.underground && command_->action == Action::Dig && from == target)
        return finishFoundingDig();
    if (!yellow_.underground && from == target && surface_.isEntrance(from.x, from.y)) {
        command_.reset();
        return finishTransition(enterNest(target));
    }
    const auto diggingTarget = std::exchange(command_->diggingTarget, std::nullopt);
    const int direction = diggingTarget && canMove(*diggingTarget)
                              ? directionTo(from, *diggingTarget)
                              : routeHeading(from);
    if (direction < 0) {
        if (direction == -2 && command_->action == Action::Dig && command_->blockedTicks++ < 16)
            return StepResult::Idle;
        command_.reset();
        travel_.reset();
        return direction == -2 ? StepResult::Rejected : StepResult::Idle;
    }

    command_->blockedTicks = 0;
    const Position next = neighbor(from, direction);
    if (!yellow_.underground) {
        if (next == target && command_->action != Action::Food &&
            surface_.isEntrance(next.x, next.y)) {
            command_.reset();
            return finishTransition(enterNest(next));
        }
        relocatePlayer({next.x, next.y, direction, yellow_.colony, false});
        command_->last = from;
        if (next == target && command_->action == Action::Dig)
            return finishFoundingDig();
        if (next == target && command_->action != Action::Food) command_.reset();
        return StepResult::Moved;
    }
    const auto &current = layer(yellow_.colony);
    const int tile = current.ground[next.x][next.y];
    const bool diggingRoof = command_->action == Action::Dig && target.y == 0;
    if (dirt(tile) || grass(tile)) {
        yellow_.direction = direction;
        const bool linkSurface = !diggingRoof || next.y != 1 || next.x != target.x;
        switch (digStep(yellow_.colony, next, linkSurface)) {
        case DigResult::Digging:
            command_->diggingTarget = next;
            return StepResult::Digging;
        case DigResult::Dug:
            if (next.y == 0)
                command_.reset();
            else
                command_->diggingTarget = next;
            return StepResult::Dug;
        case DigResult::Blocked:
            stop();
            return StepResult::Rejected;
        }
    }
    if (next.y == 0) {
        command_.reset();
        if (diggingRoof)
            return StepResult::Idle;
        return finishTransition(exitNest(next.x));
    }

    auto destination = yellow_.colony;
    command_->last = from;
    if (next == target && command_->action != Action::Food) {
        const auto other = opposite(yellow_.colony);
        if (current.ground[next.x][next.y] == connectingTunnel && layer(other).life[next.x][next.y] == 0) {
            destination = other;
        }
        command_.reset();
    }
    relocatePlayer({next.x, next.y, direction, destination});
    return StepResult::Moved;
}

} // namespace antcolonysim

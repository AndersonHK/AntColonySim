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
    // Choosing a preference or rejecting a blocked site does not advance the simulation RNG.
    auto entranceRandom = random;
    const auto openEntrance = [&](Colony colony) {
        const int firstColumn = construction::minimumShaftColumn;
        const int lastColumn = construction::maximumShaftColumn;
        const int columnCount = lastColumn - firstColumn + 1;
        const int preference = entranceRandom.draw(columnCount);
        const auto before = random;
        for (int offset = 0; offset < columnCount; ++offset) {
            const int column = firstColumn + (preference + offset) % columnCount;
            if (surface_.placeStartingEntrance(colony == Colony::Red, column)) {
                dig(colony, {column, 1});
                return column;
            }
            random = before;
        }
        throw std::runtime_error("No surface site for the starting nest entrance");
    };
    const int blackEntrance = start.black ? openEntrance(Colony::Black) : 0;
    const int redEntrance = start.red ? openEntrance(Colony::Red) : 0;

    if (blackSize > 1)
        digEstablishedNest(Colony::Black, blackSize, blackEntrance);
    if (redSize > 1)
        digEstablishedNest(Colony::Red, redSize, redEntrance);
    if (start.red)
        placeQueen(Colony::Red, redEntrance);
    if (start.black)
        placeQueen(Colony::Black, blackEntrance);
    if (start.black)
        birthplace_ = yellow_;
    if (playerActive_ && start.black) {
        black_.life[yellow_.x][yellow_.y] = yellowLife;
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
    if (at.y < 1 || flooded(at.y) || black_.ground[at.x][at.y] >= 0x20 ||
        (black_.life[at.x][at.y] != 0 && black_.life[at.x][at.y] != yellowLife)) {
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
        yellow_.underground || flooded(1) || yellow_.x >= width || black_.life[yellow_.x][1])
        return false;
    const Position at{yellow_.x, yellow_.y};
    surface_.moveYellowMarker(at.x, at.y, false);
    if (!surface_.placeEntranceAt(false, at.x, at.y)) {
        surface_.moveYellowMarker(at.x, at.y, true);
        return false;
    }
    stop();
    black_.ground[at.x][0] = tunnelMouth;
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
    const auto adult = adultAt(x, y, colony);
    return adult ? adult : broodAt(x, y, colony);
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

bool Nest::turnToward(Position from, Position target) noexcept {
    if (from == target)
        return false;
    const int direction = directionTo(from, target);
    if (yellow_.direction == direction)
        return false;
    yellow_.direction = direction;
    return true;
}

Nest::Layer& Nest::layer(Colony colony) noexcept
{
    return colony == Colony::Black ? black_ : red_;
}

const Nest::Layer& Nest::layer(Colony colony) const noexcept
{
    return colony == Colony::Black ? black_ : red_;
}

void Nest::digEstablishedNest(Colony colony, int size, int entranceColumn) {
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
    construction::buildEstablishedNest(entranceColumn, std::int64_t{size} * 16, draw, terrain,
                                       enter, open, connect);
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

bool Nest::settleQueen(Colony colony) {
    constexpr int chamberRow = 6;
    constexpr int east = static_cast<int>(GridDirection::East);
    if (flooded(chamberRow))
        return false;

    const bool red = colony == Colony::Red;
    auto &room = layer(colony);
    auto random = surface_.random();
    constexpr int first = construction::minimumShaftColumn;
    constexpr int count = construction::maximumShaftColumn - first + 1;
    const int preferred = random.draw(count);
    for (int offset = 0; offset < count; ++offset) {
        const int column = first + (preferred + offset) % count;
        const auto vacant = [&](int x, int y) {
            return !room.life[x][y] && !room.brood[x][y] &&
                   (room.ground[x][y] < 0x20 || dirt(room.ground[x][y]));
        };
        bool shaftVacant = true;
        for (int row = 1; row <= chamberRow; ++row)
            shaftVacant &= vacant(column, row);
        if (!shaftVacant || !vacant(column + 1, chamberRow) || !vacant(column + 2, chamberRow))
            continue;
        const auto mouth = surface_.entrance(red, column);
        if (mouth && (!surface_.isEntrance(mouth->x, mouth->y) || surface_.life(mouth->x, mouth->y) ||
                      surface_.broodAt(mouth->x, mouth->y)))
            continue;
        if (!mouth && !surface_.placeStartingEntrance(red, column))
            continue;

        room.ground[column][0] = tunnelMouth;
        for (int row = 1; row <= chamberRow; ++row)
            if (dirt(room.ground[column][row]))
                dig(colony, {column, row});
        for (int dx = 1; dx <= 2; ++dx)
            if (dirt(room.ground[column + dx][chamberRow]))
                dig(colony, {column + dx, chamberRow});
        const auto marker = static_cast<unsigned>(Caste::Queen) + east + (red ? 0x80u : 0u);
        room.life[column + 2][chamberRow] = static_cast<std::uint8_t>(marker);
        room.life[column + 1][chamberRow] = static_cast<std::uint8_t>(marker + 8);
        if (!red)
            birthplace_ = {column, chamberRow, east, colony};
        return true;
    }
    return false;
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
    const auto brood = yellow_.underground ? layer(yellow_.colony).brood[target.x][target.y]
                                           : surface_.broodAt(target.x, target.y);
    const bool groundEgg = (brood & 0x7f) >= 1 && (brood & 0x7f) <= 7;
    const bool broodOrder = alternate && (carriedEgg_ ||
        (groundEgg && !body_.hasWholeRation() && !carryingSoil_ && controlledCaste_ == Caste::Worker));
    const auto terrain = terrainAt(target);
    const auto occupant = occupantAt(target);
    const bool surfaceMouth = !yellow_.underground && surface_.isEntrance(target.x, target.y);
    if (occupant != 0 && occupant != yellowLife && !surfaceMouth) {
        return false;
    }
    Action action = Action::Move;
    if (yellow_.underground && (dirt(terrain) || grass(terrain)))
        action = Action::Dig;
    if (alternate && !surfaceMouth) {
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

bool Nest::eggDropFloor(Position at, bool underground, Colony colony) const {
    if (underground)
        return at.y > 0 && tile(at.x, at.y, colony) < 0x14;
    return surface_.bareFloor(at.x, at.y) || surface_.foodAt(at.x, at.y) > 0;
}

bool Nest::holdEggDropMove() noexcept {
    if (!carriedEgg_)
        return false;
    if (travel_) {
        travel_->holdArrival = !travel_->alternate &&
            eggDropFloor(travel_->destination, travel_->underground, travel_->colony);
        return travel_->holdArrival;
    }
    if (!command_ || command_->action != Action::Move)
        return false;
    command_->holdArrival = eggDropFloor(command_->target, yellow_.underground, yellow_.colony);
    return command_->holdArrival;
}

void Nest::releaseEggDropMove(bool cancel) noexcept {
    if (cancel && ((command_ && command_->holdArrival) || (travel_ && travel_->holdArrival))) {
        stop();
        return;
    }
    if (command_)
        command_->holdArrival = false;
    if (travel_)
        travel_->holdArrival = false;
}

bool Nest::routeToEntrance()
{
    const bool red = (yellow_.underground ? yellow_.colony : travel_->colony) == Colony::Red;
    const auto previous = command_;
    const Position current{yellow_.x, yellow_.y};
    const auto tryColumn = [&](int column) {
        const auto hole = surface_.entrance(red, column);
        if (!hole || !surface_.isEntrance(hole->x, hole->y)) return false;
        const Position waypoint = yellow_.underground ? Position{column, 0} : Position{hole->x, hole->y};
        return commandHere(waypoint, false) && (waypoint == current || routeHeading(current) >= 0);
    };
    const int newest = surface_.lastEntranceColumn(red);
    if (tryColumn(newest)) return true;
    for (int column = 0; column < width; ++column) {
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
        if (command_) {
            if (order.destinationAction)
                command_->action = *order.destinationAction;
            command_->holdArrival = order.holdArrival && command_->action == Action::Move;
        }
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
    if (occupant != 0 && occupant != yellowLife &&
        !(!yellow_.underground && at == command_->target && surface_.isEntrance(at.x, at.y))) {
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
    auto entrance = surface_.entrance(red, nestColumn);
    if (!entrance && surface_.placeStartingEntrance(red, nestColumn)) {
        entrance = surface_.entrance(red, nestColumn);
    }
    if (!entrance || !surface_.isEntrance(entrance->x, entrance->y)) return false;

    const Position hole{entrance->x, entrance->y};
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
    bool red = redHalf;
    auto column = surface_.entranceColumnAt(red, {hole.x, hole.y});
    if (!column) {
        red = !red;
        column = surface_.entranceColumnAt(red, {hole.x, hole.y});
    }
    if (!column)
        return false;
    const auto colony = red ? Colony::Red : Colony::Black;
    auto& destination = layer(colony);
    if (flooded(1))
        return false;
    if (destination.life[*column][1]) {
        for (const int offset : searchOffsets) {
            const Position open = neighbor({*column, 1}, (4 + offset + 8) % 8);
            if (valid(open) && open.y > 0 && !flooded(open.y) &&
                destination.ground[open.x][open.y] <= 0x14 && !destination.life[open.x][open.y]) {
                relocatePlayer({open.x, open.y, 4, colony});
                return true;
            }
        }
        return false;
    }
    const auto ground = destination.ground[*column][1];
    if (dirt(ground) || grass(ground)) dig(colony, {*column, 1});
    relocatePlayer({*column, 1, 4, colony});
    return true;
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
        const bool opened = at.y == 0 ? surface_.placeDugEntrance(red, at.x)
                                      : surface_.placeStartingEntrance(red, at.x);
        if (opened) {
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
bool Nest::canStoreFood(Position at, Colony colony) const {
    const auto tile = terrainTile(at.x, at.y, colony);
    return !flooded(at.y) && (tile < 8 || tile == 0x38 || (tile >= 0x10 && tile < 0x13));
}

bool Nest::storeFood(int x, int y, Colony colony) {
    if (!canStoreFood({x, y}, colony))
        return false;
    auto &room = layer(colony);
    auto &tile = room.ground[x][y];
    if (tile >= 0x10 && tile < 0x13) {
        ++tile;
    } else {
        room.foodUnderlay[x][y] = tile;
        tile = 0x10;
    }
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
bool Nest::takePlayerFood(Position from, Position target)
{
    const bool hungry = wantsFood();
    if (!hungry && (carryingSoil_ || carriedEgg_ ||
                    (controlledCaste_ != Caste::Worker && controlledCaste_ != Caste::Soldier)))
        return false;
    const bool tookFood = yellow_.underground ? takeFood(target.x, target.y, yellow_.colony)
                                              : surface_.takeFood(target.x, target.y);
    if (!tookFood)
        return false;
    if (hungry) {
        playerNestMeal_ = yellow_.underground;
        yellowMealSurplus_ += body_.health();
        body_.eatMeal();
    } else {
        body_.takeRation();
    }
    static_cast<void>(turnToward(from, target));
    return true;
}

Nest::StepResult Nest::dropFood(Position from, Position target) {
    const auto tryDrop = [&](Position at) {
        if (!validOnCurrentPlane(at))
            return StepResult::Rejected;
        const auto occupant = occupantAt(at);
        if (occupant && occupant != yellowLife)
            return StepResult::Rejected;
        if (yellow_.underground) {
            if (!canStoreFood(at, yellow_.colony))
                return StepResult::Rejected;
            if (turnToward(from, at))
                return StepResult::Turned;
            if (!storeFood(at.x, at.y, yellow_.colony))
                return StepResult::Rejected;
        } else {
            const auto placement = surface_.foodPlacement(at.x, at.y);
            if (!placement)
                return StepResult::Rejected;
            if (turnToward(from, {placement->at.x, placement->at.y}))
                return StepResult::Turned;
            surface_.placeFood(*placement);
        }
        body_.dropWholeRation();
        return StepResult::FoodHandled;
    };

    const bool ownTile = from == target;
    if (ownTile) {
        const auto result = tryDrop(from);
        if (result != StepResult::Rejected)
            return result;
    }
    const int direction = ownTile ? yellow_.direction : directionTo(from, target);
    for (const int offset : searchOffsets) {
        const auto at = neighbor(from, (direction + offset + 8) % 8);
        const auto result = tryDrop(at);
        if (result == StepResult::Turned)
            command_->target = at;
        if (result != StepResult::Rejected)
            return result;
    }
    return ownTile ? StepResult::Rejected : tryDrop(from);
}

Nest::StepResult Nest::step()
{
    playerNestMeal_ = false;
    if (!command_) {
        return StepResult::Idle;
    }
    const Position from{yellow_.x, yellow_.y};
    const Position target = command_->target;
    if (command_->holdArrival && distanceSquared(from, target) <= 2)
        return StepResult::Idle;
    const auto finishFoundingDig = [&] {
        if (digFoundingHole())
            return StepResult::Dug;
        stop();
        return StepResult::Rejected;
    };
    if (command_->action == Action::Food && atGoal(from)) {
        auto result = StepResult::Rejected;
        if (body_.hasWholeRation())
            result = dropFood(from, target);
        else if (takePlayerFood(from, target))
            result = StepResult::FoodHandled;
        if (result != StepResult::Turned)
            command_.reset();
        return result;
    }
    if (!yellow_.underground && command_->action == Action::Dig && from == target)
        return finishFoundingDig();
    const auto enterAtTarget = [&] {
        const bool crossed = enterNest(target);
        if (!crossed && !flooded(1) &&
            (surface_.entranceColumnAt(false, {target.x, target.y}) ||
             surface_.entranceColumnAt(true, {target.x, target.y})))
            return StepResult::Idle; // Keep the order while traffic clears the landing.
        command_.reset();
        return finishTransition(crossed);
    };
    if (!yellow_.underground && from == target && surface_.isEntrance(from.x, from.y)) {
        return enterAtTarget();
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
            return enterAtTarget();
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

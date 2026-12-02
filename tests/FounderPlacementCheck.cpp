#include "FounderPlacement.h"

#include <algorithm>
#include <array>
#include <stdexcept>

namespace {
using namespace antcolonysim;

void require(bool condition, const char *message) {
    if (!condition)
        throw std::runtime_error(message);
}

template <std::size_t N>
void checkOpening(std::uint16_t initial, const std::array<GridPoint, N> &open,
                  std::optional<GridPoint> expected, std::uint16_t ending) {
    GameRandom random(initial);
    const auto site = chooseFounderSite(random, [&](GridPoint at) {
        return std::ranges::find(open, at) != open.end();
    });
    require(site == expected && random.state() == ending, "Founder opening or RNG cursor changed");
}
} // namespace

void checkFounderPlacement() {
    constexpr std::uint16_t firstCursor = 18168;
    constexpr std::uint16_t secondCursor = 36336;
    constexpr std::uint16_t firstExhausted = 18258;
    constexpr std::uint16_t secondExhausted = 36516;

    GameRandom openYard(firstCursor);
    require(chooseFounderSite(openYard, [](GridPoint) { return true; }) == GridPoint{37, 34} &&
                openYard.state() == 84,
            "Founder draw order changed when the first tile was open");
    GameRandom occupiedFirst(firstCursor);
    require(chooseFounderSite(occupiedFirst, [](GridPoint at) { return at != GridPoint{37, 34}; }) ==
                    GridPoint{24, 32} &&
                occupiedFirst.state() == 1344,
            "Founder did not try the next point after the first was occupied");

    checkOpening(secondCursor, std::array{GridPoint{1, 8}, GridPoint{27, 34}},
                 GridPoint{27, 34}, secondExhausted);
    checkOpening(firstCursor, std::array{GridPoint{18, 45}, GridPoint{40, 18}},
                 GridPoint{40, 18}, firstExhausted);
    checkOpening(secondCursor, std::array{GridPoint{40, 54}, GridPoint{18, 54}},
                 GridPoint{18, 54}, secondExhausted);
    checkOpening(secondCursor, std::array{GridPoint{1, 8}}, GridPoint{1, 8}, secondExhausted);
    checkOpening(secondCursor, std::array{GridPoint{63, 54}}, GridPoint{63, 54}, secondExhausted);
    checkOpening(secondCursor, std::array{GridPoint{0, 8}, GridPoint{64, 8},
                                          GridPoint{1, 7}, GridPoint{1, 55}},
                 std::nullopt, secondExhausted);
    checkOpening(firstCursor, std::array<GridPoint, 0>{}, std::nullopt, firstExhausted);
}

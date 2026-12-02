#pragma once

#include "Tiles.h"

#include <cstddef>

namespace antcolonysim::tileArchive {

// Layout and selectors of the installed DOS planar banks.
inline constexpr int houseGround = 9, yardGround = 10, nestLife = 13, surfaceLife = 14;
inline constexpr std::size_t side = Tiles::side, planes = 4;
inline constexpr std::size_t groundRowBytes = planes * 2;
inline constexpr std::size_t lifeRowBytes = groundRowBytes + 4;
inline constexpr std::size_t groundBytes = groundRowBytes * side;
inline constexpr std::size_t lifeBytes = lifeRowBytes * side;

} // namespace antcolonysim::tileArchive

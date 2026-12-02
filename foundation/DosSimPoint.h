#pragma once

#include "DistanceField.h"
#include "DosSimSave.h"

#include <bit>
#include <stdexcept>
#include <utility>

namespace antcolonysim {

// DOS stores a Point as one dword made up of two signed little-endian words.
inline GridPoint readDosPoint(const DosSimSave &save, std::string_view name) {
    const auto &field = DosSimSave::descriptor(name);
    if (field.elementSize != 4 || field.elementCount != 1)
        throw std::invalid_argument("DOS point requires one dword record");
    const auto packed = static_cast<std::uint32_t>(save.get(name));
    return {std::bit_cast<std::int16_t>(static_cast<std::uint16_t>(packed)),
            std::bit_cast<std::int16_t>(static_cast<std::uint16_t>(packed >> 16))};
}

inline void writeDosPoint(DosSimSave &save, std::string_view name, GridPoint point) {
    const auto &field = DosSimSave::descriptor(name);
    if (field.elementSize != 4 || field.elementCount != 1)
        throw std::invalid_argument("DOS point requires one dword record");
    if (!std::in_range<std::int16_t>(point.x) || !std::in_range<std::int16_t>(point.y))
        throw std::out_of_range("DOS point is outside the signed word range");
    const auto x = static_cast<std::uint32_t>(static_cast<std::uint16_t>(point.x));
    const auto y = static_cast<std::uint32_t>(static_cast<std::uint16_t>(point.y));
    save.set(name, std::bit_cast<std::int32_t>(x | (y << 16)));
}

} // namespace antcolonysim

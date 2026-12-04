#pragma once

#include "DistanceField.h"

#include <bit>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <span>
#include <stdexcept>
#include <type_traits>
#include <utility>
#include <vector>

namespace antcolonysim {

class SnapshotError : public std::runtime_error {
  public:
    using std::runtime_error::runtime_error;
};

class UnsupportedSnapshotVersion : public SnapshotError {
  public:
    using SnapshotError::SnapshotError;
};

class SnapshotWriter {
  public:
    void u8(std::uint8_t value) { data_.push_back(value); }
    void u16(std::uint16_t value) { unsignedValue(value, 2); }
    void u32(std::uint32_t value) { unsignedValue(value, 4); }
    void u64(std::uint64_t value) { unsignedValue(value, 8); }
    void i8(std::int8_t value) { u8(std::bit_cast<std::uint8_t>(value)); }
    void i16(std::int16_t value) { u16(std::bit_cast<std::uint16_t>(value)); }
    void i32(std::int32_t value) { u32(std::bit_cast<std::uint32_t>(value)); }
    void i64(std::int64_t value) { u64(std::bit_cast<std::uint64_t>(value)); }
    void boolean(bool value) { u8(value); }
    void point(GridPoint value) {
        i32(value.x);
        i32(value.y);
    }
    template <class Enum> void enumeration(Enum value) {
        const auto encoded = static_cast<std::underlying_type_t<Enum>>(value);
        if (!std::in_range<std::uint8_t>(encoded))
            throw SnapshotError("Native snapshot enumeration exceeds one byte");
        u8(static_cast<std::uint8_t>(encoded));
    }
    void count(std::size_t value) {
        if (value > std::numeric_limits<std::uint32_t>::max())
            throw SnapshotError("Native snapshot item count is too large");
        u32(static_cast<std::uint32_t>(value));
    }
    void bytes(std::span<const std::uint8_t> value) {
        data_.insert(data_.end(), value.begin(), value.end());
    }
    void reserve(std::size_t bytes) { data_.reserve(bytes); }
    [[nodiscard]] std::span<const std::uint8_t> data() const noexcept { return data_; }
    [[nodiscard]] std::vector<std::uint8_t> take() && { return std::move(data_); }

  private:
    void unsignedValue(std::uint64_t value, unsigned width) {
        for (unsigned byte = 0; byte < width; ++byte) {
            u8(static_cast<std::uint8_t>(value));
            value >>= 8;
        }
    }
    std::vector<std::uint8_t> data_;
};

class SnapshotReader {
  public:
    explicit SnapshotReader(std::span<const std::uint8_t> data) : data_(data) {}

    [[nodiscard]] std::uint8_t u8() { return bytes(1).front(); }
    [[nodiscard]] std::uint16_t u16() { return static_cast<std::uint16_t>(unsignedValue(2)); }
    [[nodiscard]] std::uint32_t u32() { return static_cast<std::uint32_t>(unsignedValue(4)); }
    [[nodiscard]] std::uint64_t u64() { return unsignedValue(8); }
    [[nodiscard]] std::int8_t i8() { return std::bit_cast<std::int8_t>(u8()); }
    [[nodiscard]] std::int16_t i16() { return std::bit_cast<std::int16_t>(u16()); }
    [[nodiscard]] std::int32_t i32() { return std::bit_cast<std::int32_t>(u32()); }
    [[nodiscard]] std::int64_t i64() { return std::bit_cast<std::int64_t>(u64()); }
    [[nodiscard]] bool boolean() {
        const auto value = u8();
        if (value > 1)
            throw SnapshotError("Invalid native snapshot boolean");
        return value != 0;
    }
    [[nodiscard]] GridPoint point() { return {i32(), i32()}; }
    template <class Enum> [[nodiscard]] Enum enumeration(Enum maximum) {
        const auto value = u8();
        if (value > static_cast<std::underlying_type_t<Enum>>(maximum))
            throw SnapshotError("Invalid native snapshot enumeration");
        return static_cast<Enum>(value);
    }
    [[nodiscard]] std::size_t count(std::size_t maximum) {
        const auto value = u32();
        if (value > maximum)
            throw SnapshotError("Invalid native snapshot item count");
        return value;
    }
    [[nodiscard]] std::span<const std::uint8_t> bytes(std::size_t size) {
        if (size > data_.size())
            throw SnapshotError("Truncated native snapshot section");
        const auto result = data_.first(size);
        data_ = data_.subspan(size);
        return result;
    }
    [[nodiscard]] std::size_t remaining() const noexcept { return data_.size(); }
    void finish() const {
        if (!data_.empty())
            throw SnapshotError("Unexpected trailing bytes in native snapshot section");
    }

  private:
    [[nodiscard]] std::uint64_t unsignedValue(unsigned width) {
        std::uint64_t result = 0;
        unsigned shift = 0;
        for (const auto byte : bytes(width)) {
            result |= std::uint64_t{byte} << shift;
            shift += 8;
        }
        return result;
    }
    std::span<const std::uint8_t> data_;
};

// Sections refer to the input bytes. A reader must keep that buffer alive.
class NativeSnapshot {
  public:
    static constexpr std::uint16_t schemaVersion = 1;
    static constexpr std::uint16_t rulesVersion = 2;
    static constexpr std::size_t maxPatchSections = 192;
    static constexpr std::size_t maxSectionSize = 2 * 1024 * 1024;
    static constexpr std::size_t maxFileSize = (maxPatchSections + 1) * maxSectionSize + 4096;

    struct Section {
        std::uint16_t index;
        std::span<const std::uint8_t> bytes;
    };

    [[nodiscard]] static std::vector<std::uint8_t> write(std::span<const std::uint8_t> yard,
                                                         std::span<const Section> patches);
    [[nodiscard]] static NativeSnapshot read(std::span<const std::uint8_t> bytes);
    [[nodiscard]] std::uint16_t storedRules() const noexcept { return storedRules_; }
    [[nodiscard]] static bool recognizes(std::span<const std::uint8_t> bytes) noexcept;
    [[nodiscard]] std::span<const std::uint8_t> yard() const noexcept { return yard_; }
    [[nodiscard]] std::span<const Section> patches() const noexcept { return patches_; }

  private:
    [[nodiscard]] static NativeSnapshot readV1(SnapshotReader reader, std::span<const std::uint8_t> file);
    std::uint16_t storedRules_ = rulesVersion;

    std::span<const std::uint8_t> yard_;
    std::vector<Section> patches_;
};

} // namespace antcolonysim

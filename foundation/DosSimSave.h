#pragma once

#include <array>
#include <cstdint>
#include <filesystem>
#include <span>
#include <string_view>

namespace antcolonysim {

inline constexpr std::wstring_view DosSimSaveExtension = L".ant";

struct DosSimRecord {
    std::string_view name;
    std::size_t offset;
    std::size_t elementSize;
    std::size_t elementCount;
};

class DosSimSave {
  public:
    static constexpr std::size_t wireSize = 48'386;

    DosSimSave();
    [[nodiscard]] static DosSimSave fromBytes(std::span<const std::uint8_t> bytes);
    // Named views cover the fields used by the native DOS save adapters.
    [[nodiscard]] static const DosSimRecord &descriptor(std::string_view name);
    [[nodiscard]] std::span<std::uint8_t> record(std::string_view name);
    [[nodiscard]] std::span<const std::uint8_t> record(std::string_view name) const;
    // The complete DOS file, including fields that have no native view.
    [[nodiscard]] std::span<const std::uint8_t, wireSize> bytes() const noexcept {
        return bytes_;
    }

    // Scalars are little-endian. Bytes read unsigned, while words and dwords read signed.
    [[nodiscard]] std::int32_t get(std::string_view name, std::size_t index = 0) const;
    void set(std::string_view name, std::int32_t value, std::size_t index = 0);

    bool operator==(const DosSimSave &) const = default;

  private:
    std::array<std::uint8_t, wireSize> bytes_{};
    friend DosSimSave loadDosSimSave(const std::filesystem::path &path);
};

[[nodiscard]] bool isDosSavePath(const std::filesystem::path &path);
[[nodiscard]] DosSimSave loadDosSimSave(const std::filesystem::path &path);
void saveDosSimSave(const std::filesystem::path &path, const DosSimSave &save);

// MeHealth, HealthB/R and H_BHeal/H_RHeal are signed 16-bit whole-point fields.
// A zero reserve stays zero. A positive Q8.8 reserve rounds to at least one point.
[[nodiscard]] std::uint16_t decodeDOSHealth(std::int32_t points) noexcept;
[[nodiscard]] std::int32_t encodeDOSHealth(unsigned reserve) noexcept;

} // namespace antcolonysim

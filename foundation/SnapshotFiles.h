#pragma once
#include <cstdint>
#include <filesystem>
#include <span>
#include <vector>

namespace antcolonysim {
bool isCurrentNativeSavePath(const std::filesystem::path &path);
bool isNativeSavePath(const std::filesystem::path &path);
std::filesystem::path nativeSavePath(std::filesystem::path selected);
std::vector<std::uint8_t> loadNativeFile(const std::filesystem::path &path);
void saveNativeFile(const std::filesystem::path &path, std::span<const std::uint8_t> bytes, bool replace = true);
}

#include "SnapshotFiles.h"
#include "NativeSnapshot.h"
#include "../platform/SaveFiles.h"
#include <stdexcept>

namespace antcolonysim {
namespace {
std::u8string normalizedExtension(const std::filesystem::path &path) {
    auto ext = path.extension().u8string();
    for (auto &c : ext)
        if (c >= u8'A' && c <= u8'Z') c = static_cast<char8_t>(c + (u8'a' - u8'A'));
    return ext;
}
} // namespace

bool isCurrentNativeSavePath(const std::filesystem::path &path) {
    return normalizedExtension(path) == u8".antx";
}

bool isNativeSavePath(const std::filesystem::path &path) {
    const auto ext = normalizedExtension(path);
    return ext == u8".antx" || ext == u8".colony";
}

std::filesystem::path nativeSavePath(std::filesystem::path path) {
    using Character = std::filesystem::path::value_type;
    if (path.has_filename() && path.filename() != "." && path.filename() != ".." && path.extension().empty())
        path += ".antx";
    if (!isCurrentNativeSavePath(path) || path.native().find(Character{}) != std::filesystem::path::string_type::npos ||
        path.filename().native().find(static_cast<Character>(':')) != std::filesystem::path::string_type::npos)
        throw std::runtime_error("Choose an .antx filename for the native save.");
    return path;
}

std::vector<std::uint8_t> loadNativeFile(const std::filesystem::path &path) {
    std::uintmax_t length{};
    (void)storage::read(path, {}, &length);
    if (!length || length > NativeSnapshot::maxFileSize) throw SnapshotError("Invalid native save size");
    std::vector<std::uint8_t> data(static_cast<std::size_t>(length));
    if (storage::read(path, data, &length) != data.size() || length != data.size())
        throw SnapshotError("Native save changed during reading");
    (void)NativeSnapshot::read(data);
    return data;
}

void saveNativeFile(const std::filesystem::path &path, std::span<const std::uint8_t> bytes, bool replace) {
    const auto target = nativeSavePath(path);
    (void)NativeSnapshot::read(bytes);
    storage::writeAtomic(target, bytes, replace);
}
}

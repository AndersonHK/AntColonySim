#pragma once

#include <cstdint>
#include <filesystem>
#include <memory>
#include <span>

namespace antcolonysim::storage {

enum class PathKind { Missing, File, Directory, Other };

[[nodiscard]] PathKind kind(const std::filesystem::path& path);
// Opens the file once, rejects links and other special files, and reads up to the supplied capacity.
[[nodiscard]] std::size_t read(const std::filesystem::path& path, std::span<std::uint8_t> bytes,
                               std::uintmax_t* length = nullptr);
[[nodiscard]] bool create(const std::filesystem::path& path, std::span<const std::uint8_t> bytes);
[[nodiscard]] bool publish(const std::filesystem::path& from, const std::filesystem::path& to, bool replace);
void remove(const std::filesystem::path& path);
void checkReplaceable(const std::filesystem::path& path);
void writeAtomic(const std::filesystem::path &path, std::span<const std::uint8_t> bytes, bool replace = true);
[[nodiscard]] unsigned long long processId() noexcept;

class DirectoryLock {
public:
    explicit DirectoryLock(const std::filesystem::path& file);
    ~DirectoryLock();
    [[nodiscard]] bool acquired() const noexcept { return static_cast<bool>(handle_); }

private:
    struct Handle;
    std::unique_ptr<Handle> handle_;
};

} // namespace antcolonysim::storage

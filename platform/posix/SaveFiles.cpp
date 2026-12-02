#include "../SaveFiles.h"

#include <fcntl.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <limits>
#include <stdexcept>

namespace antcolonysim::storage {
namespace {

[[noreturn]] void fail(const char* operation, int code = errno) {
    throw std::system_error(code, std::generic_category(), operation);
}

bool missing(int code) noexcept { return code == ENOENT || code == ENOTDIR; }

struct File {
    explicit File(int handle) noexcept : value(handle) {}
    ~File() { if (open()) ::close(value); }
    File(const File&) = delete;
    File& operator=(const File&) = delete;
    [[nodiscard]] bool open() const noexcept { return value != -1; }
    int value;
};

struct stat requireRegular(const File& file) {
    struct stat info{};
    if (::fstat(file.value, &info) == -1) fail("Inspect file");
    if (!S_ISREG(info.st_mode)) throw std::runtime_error("Choose a regular disk file.");
    return info;
}

void syncDirectory(const std::filesystem::path& path) {
    const File directory(::open(path.empty() ? "." : path.c_str(), O_RDONLY | O_CLOEXEC | O_DIRECTORY));
    if (!directory.open()) fail("Open parent directory for synchronization");
    if (::fsync(directory.value) == -1 && errno != EINVAL && errno != ENOTSUP)
        fail("Synchronize parent directory");
}

constexpr auto maxIo = static_cast<std::size_t>(std::numeric_limits<ssize_t>::max());

} // namespace

PathKind kind(const std::filesystem::path& path) {
    struct stat info{};
    if (::lstat(path.c_str(), &info) == -1) {
        if (missing(errno)) return PathKind::Missing;
        fail("Inspect file path");
    }
    if (S_ISREG(info.st_mode)) return PathKind::File;
    if (S_ISDIR(info.st_mode)) return PathKind::Directory;
    return PathKind::Other;
}

std::size_t read(const std::filesystem::path& path, std::span<std::uint8_t> bytes, std::uintmax_t* length) {
    const File file(::open(path.c_str(), O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK));
    if (!file.open()) fail("Open file");
    const auto info = requireRegular(file);
    if (length) *length = static_cast<std::uintmax_t>(info.st_size);
    std::size_t readBytes = 0;
    while (readBytes < bytes.size()) {
        const auto count = ::read(file.value, bytes.data() + readBytes, std::min(bytes.size() - readBytes, maxIo));
        if (count == -1 && errno == EINTR) continue;
        if (count == -1) fail("Read file");
        if (count == 0) break;
        readBytes += static_cast<std::size_t>(count);
    }
    return readBytes;
}

bool create(const std::filesystem::path& path, std::span<const std::uint8_t> bytes) {
    const File file(::open(path.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC | O_NOFOLLOW, 0600));
    if (!file.open()) {
        if (errno == EEXIST) return false;
        fail("Create file");
    }
    try {
        while (!bytes.empty()) {
            const auto count = ::write(file.value, bytes.data(), std::min(bytes.size(), maxIo));
            if (count == -1 && errno == EINTR) continue;
            if (count == -1) fail("Write file");
            if (count == 0) throw std::runtime_error("The complete file could not be written.");
            bytes = bytes.subspan(static_cast<std::size_t>(count));
        }
        if (::fsync(file.value) == -1) fail("Flush file");
    } catch (...) {
        ::unlink(path.c_str());
        throw;
    }
    return true;
}

bool publish(const std::filesystem::path& from, const std::filesystem::path& to, bool replace) {
    if (replace) {
        if (::rename(from.c_str(), to.c_str()) == -1) fail("Publish file");
    } else {
        if (::link(from.c_str(), to.c_str()) == -1) {
            if (errno == EEXIST) return false;
            fail("Publish new file");
        }
        if (::unlink(from.c_str()) == -1) fail("Retire staged file");
    }
    syncDirectory(to.parent_path());
    if (from.parent_path() != to.parent_path()) syncDirectory(from.parent_path());
    return true;
}

void remove(const std::filesystem::path& path) {
    if (::unlink(path.c_str()) == -1) {
        if (missing(errno)) return;
        fail("Remove file");
    }
    syncDirectory(path.parent_path());
}

void checkReplaceable(const std::filesystem::path& path) {
    const File file(::open(path.c_str(), O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK));
    if (!file.open()) fail("Check file for replacement");
    if (!(requireRegular(file).st_mode & (S_IWUSR | S_IWGRP | S_IWOTH)))
        throw std::runtime_error("The file is read-only.");
}

unsigned long long processId() noexcept { return static_cast<unsigned long long>(::getpid()); }

struct DirectoryLock::Handle {
    explicit Handle(const std::filesystem::path& path)
        : file(::open(path.c_str(), O_RDWR | O_CREAT | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK, 0600)) {}
    File file;
};

DirectoryLock::DirectoryLock(const std::filesystem::path& file) {
    auto candidate = std::make_unique<Handle>(file);
    if (!candidate->file.open()) fail("Open save directory lock");
    requireRegular(candidate->file);
    if (::flock(candidate->file.value, LOCK_EX | LOCK_NB) == -1) {
        if (errno == EWOULDBLOCK || errno == EAGAIN) return;
        fail("Lock save directory");
    }
    handle_ = std::move(candidate);
}

DirectoryLock::~DirectoryLock() = default;

} // namespace antcolonysim::storage

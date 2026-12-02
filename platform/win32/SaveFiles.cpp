#include "../SaveFiles.h"

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <Windows.h>

#include <algorithm>
#include <stdexcept>

namespace antcolonysim::storage {
namespace {

[[noreturn]] void fail(const char* operation, DWORD code = GetLastError()) {
    throw std::system_error(static_cast<int>(code), std::system_category(), operation);
}

bool missing(DWORD code) noexcept { return code == ERROR_FILE_NOT_FOUND || code == ERROR_PATH_NOT_FOUND; }
bool exists(DWORD code) noexcept { return code == ERROR_FILE_EXISTS || code == ERROR_ALREADY_EXISTS; }

struct File {
    explicit File(HANDLE handle) noexcept : value(handle) {}
    ~File() { if (open()) CloseHandle(value); }
    File(const File&) = delete;
    File& operator=(const File&) = delete;
    [[nodiscard]] bool open() const noexcept { return value != INVALID_HANDLE_VALUE; }
    HANDLE value;
};

DWORD requireRegular(const File& file) {
    BY_HANDLE_FILE_INFORMATION info{};
    if (!GetFileInformationByHandle(file.value, &info)) fail("Inspect file");
    if ((info.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) != 0 ||
        GetFileType(file.value) != FILE_TYPE_DISK) throw std::runtime_error("Choose a regular disk file.");
    return info.dwFileAttributes;
}

} // namespace

PathKind kind(const std::filesystem::path& path) {
    const DWORD attrs = GetFileAttributesW(path.c_str());
    if (attrs == INVALID_FILE_ATTRIBUTES) {
        const auto error = GetLastError();
        if (missing(error)) return PathKind::Missing;
        fail("Inspect file path", error);
    }
    if ((attrs & FILE_ATTRIBUTE_REPARSE_POINT) != 0) return PathKind::Other;
    return (attrs & FILE_ATTRIBUTE_DIRECTORY) != 0 ? PathKind::Directory : PathKind::File;
}

std::size_t read(const std::filesystem::path& path, std::span<std::uint8_t> bytes, std::uintmax_t* length) {
    const File file(CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE,
                                nullptr, OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, nullptr));
    if (!file.open()) fail("Open file");
    requireRegular(file);
    if (length) {
        LARGE_INTEGER size{};
        if (!GetFileSizeEx(file.value, &size)) fail("Read file length");
        *length = static_cast<std::uintmax_t>(size.QuadPart);
    }
    std::size_t readBytes = 0;
    while (readBytes < bytes.size()) {
        DWORD count{};
        const auto size = static_cast<DWORD>(std::min<std::size_t>(bytes.size() - readBytes, MAXDWORD));
        if (!ReadFile(file.value, bytes.data() + readBytes, size, &count, nullptr)) fail("Read file");
        if (count == 0) break;
        readBytes += count;
    }
    return readBytes;
}

bool create(const std::filesystem::path& path, std::span<const std::uint8_t> bytes) {
    File file(CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW,
                          FILE_ATTRIBUTE_NORMAL, nullptr));
    if (!file.open()) {
        const auto error = GetLastError();
        if (exists(error)) return false;
        fail("Create file", error);
    }
    try {
        while (!bytes.empty()) {
            DWORD count{};
            const auto size = static_cast<DWORD>(std::min<std::size_t>(bytes.size(), MAXDWORD));
            if (!WriteFile(file.value, bytes.data(), size, &count, nullptr)) fail("Write file");
            if (count == 0) throw std::runtime_error("The complete file could not be written.");
            bytes = bytes.subspan(count);
        }
        if (!FlushFileBuffers(file.value)) fail("Flush file");
    } catch (...) {
        CloseHandle(file.value);
        file.value = INVALID_HANDLE_VALUE;
        DeleteFileW(path.c_str());
        throw;
    }
    return true;
}

bool publish(const std::filesystem::path& from, const std::filesystem::path& to, bool replace) {
    if (MoveFileExW(from.c_str(), to.c_str(), MOVEFILE_WRITE_THROUGH | (replace ? MOVEFILE_REPLACE_EXISTING : 0)))
        return true;
    const auto error = GetLastError();
    if (!replace && exists(error)) return false;
    fail("Publish file", error);
}

void remove(const std::filesystem::path& path) {
    if (!DeleteFileW(path.c_str()) && !missing(GetLastError())) fail("Remove file");
}

void checkReplaceable(const std::filesystem::path& path) {
    const File file(CreateFileW(path.c_str(), DELETE, FILE_SHARE_READ | FILE_SHARE_DELETE,
                                nullptr, OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, nullptr));
    if (!file.open()) fail("Check file for replacement");
    if ((requireRegular(file) & FILE_ATTRIBUTE_READONLY) != 0) throw std::runtime_error("The file is read-only.");
}

unsigned long long processId() noexcept { return GetCurrentProcessId(); }

struct DirectoryLock::Handle {
    explicit Handle(const std::filesystem::path& path)
        : file(CreateFileW(path.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_ALWAYS,
                           FILE_FLAG_OPEN_REPARSE_POINT, nullptr)) {}
    File file;
};

DirectoryLock::DirectoryLock(const std::filesystem::path& file) {
    auto candidate = std::make_unique<Handle>(file);
    if (!candidate->file.open()) {
        const auto error = GetLastError();
        if (error == ERROR_SHARING_VIOLATION || error == ERROR_LOCK_VIOLATION) return;
        fail("Lock save directory", error);
    }
    requireRegular(candidate->file);
    handle_ = std::move(candidate);
}

DirectoryLock::~DirectoryLock() = default;

} // namespace antcolonysim::storage

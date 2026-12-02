#include "BuildIdentity.h"
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <bcrypt.h>
#include <array>
#include <filesystem>
#include <fstream>
#include <vector>

namespace antcolonysim {
std::filesystem::path executablePath() {
    std::vector<wchar_t> name(32768);
    const auto length = GetModuleFileNameW(nullptr, name.data(), static_cast<DWORD>(name.size()));
    if (!length || length >= name.size())
        return {};
    return std::filesystem::path(name.data());
}
std::string executableSha256() {
    std::ifstream file(executablePath(), std::ios::binary);
    if (!file)
        return {};
    BCRYPT_HASH_HANDLE hash{};
    if (BCryptCreateHash(BCRYPT_SHA256_ALG_HANDLE, &hash, nullptr, 0, nullptr, 0, 0) < 0)
        return {};
    struct HashOwner {
        BCRYPT_HASH_HANDLE handle;
        ~HashOwner() {
            BCryptDestroyHash(handle);
        }
    } owner{hash};
    std::array<unsigned char, 16384> block;
    while (file) {
        file.read(reinterpret_cast<char *>(block.data()), block.size());
        if (file.gcount() &&
            BCryptHashData(hash, block.data(), static_cast<ULONG>(file.gcount()), 0) < 0)
            return {};
    }
    std::array<unsigned char, 32> digest{};
    if (!file.eof() ||
        BCryptFinishHash(hash, digest.data(), static_cast<ULONG>(digest.size()), 0) < 0)
        return {};
    constexpr char hex[] = "0123456789abcdef";
    std::string result;
    result.reserve(64);
    for (const auto b : digest) {
        result += hex[b >> 4];
        result += hex[b & 15];
    }
    return result;
}
} // namespace antcolonysim

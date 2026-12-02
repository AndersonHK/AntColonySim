#pragma once
#include <string>
#include <filesystem>
namespace antcolonysim {
std::filesystem::path executablePath();
std::string executableSha256();
}

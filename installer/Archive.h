#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

// What the installer carries: every file, compressed as one block (LZMS,
// Windows' own compressor) behind a SHA-256 of that block.
namespace spatialae::setup {

struct ArchiveFile
{
    std::wstring path; // relative, with '\': "app\SpatialAe.exe"
    std::vector<std::uint8_t> data;
};

// Throws std::runtime_error when a file cannot be read or compressed.
std::vector<std::uint8_t> packFolder(const std::filesystem::path &folder);

// Throws std::runtime_error when the archive is damaged or names a file
// outside its folder.
std::vector<ArchiveFile> unpack(const std::uint8_t *data, std::size_t size);

} // namespace spatialae::setup

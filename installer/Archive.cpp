#include "Archive.h"

#include <windows.h>

#include <bcrypt.h>
#include <compressapi.h>

#include <algorithm>
#include <array>
#include <cstring>
#include <fstream>
#include <stdexcept>

namespace spatialae::setup {

namespace {

constexpr std::uint32_t kMagic = 0x31415053; // "SPA1"
constexpr std::size_t kHashSize = 32;
constexpr std::size_t kHeaderSize = 4 + 8 + kHashSize; // magic, unpacked size, hash

using Bytes = std::vector<std::uint8_t>;

std::array<std::uint8_t, kHashSize> sha256(const std::uint8_t *data, std::size_t size)
{
    std::array<std::uint8_t, kHashSize> hash{};
    if (BCryptHash(BCRYPT_SHA256_ALG_HANDLE, nullptr, 0, const_cast<PUCHAR>(data), static_cast<ULONG>(size),
                   hash.data(), static_cast<ULONG>(hash.size())) != 0)
        throw std::runtime_error("SHA-256 is not available");
    return hash;
}

template <typename T> void put(Bytes &out, T value)
{
    const auto *p = reinterpret_cast<const std::uint8_t *>(&value);
    out.insert(out.end(), p, p + sizeof(T));
}

struct Reader
{
    const std::uint8_t *at;
    std::size_t left;

    const std::uint8_t *take(std::uint64_t n)
    {
        if (n > left)
            throw std::runtime_error("the installer is damaged");
        const std::uint8_t *p = at;
        at += n;
        left -= static_cast<std::size_t>(n);
        return p;
    }
    template <typename T> T get()
    {
        T value;
        std::memcpy(&value, take(sizeof(T)), sizeof(T));
        return value;
    }
};

bool safePath(const std::wstring &p)
{
    if (p.empty() || p.front() == L'\\' || p.find_first_of(L":/") != std::wstring::npos)
        return false;
    const std::filesystem::path path(p);
    return !path.is_absolute() && std::none_of(path.begin(), path.end(), [](const auto &part) { return part == L".."; });
}

} // namespace

Bytes packFolder(const std::filesystem::path &folder)
{
    namespace fs = std::filesystem;
    std::vector<fs::path> files;
    for (const auto &entry : fs::recursive_directory_iterator(folder))
        if (entry.is_regular_file())
            files.push_back(entry.path());
    std::sort(files.begin(), files.end());

    Bytes plain;
    put(plain, static_cast<std::uint32_t>(files.size()));
    for (const fs::path &file : files) {
        std::ifstream in(file, std::ios::binary);
        const Bytes data((std::istreambuf_iterator<char>(in)), {});
        if (!in.good() && !in.eof())
            throw std::runtime_error("cannot read " + file.string());
        const std::wstring name = fs::relative(file, folder).wstring();
        put(plain, static_cast<std::uint32_t>(name.size()));
        const auto *text = reinterpret_cast<const std::uint8_t *>(name.data());
        plain.insert(plain.end(), text, text + name.size() * sizeof(wchar_t));
        put(plain, static_cast<std::uint64_t>(data.size()));
        plain.insert(plain.end(), data.begin(), data.end());
    }

    COMPRESSOR_HANDLE compressor = nullptr;
    if (!CreateCompressor(COMPRESS_ALGORITHM_LZMS, nullptr, &compressor))
        throw std::runtime_error("the compressor is not available");
    DWORD block = 64u * 1024 * 1024; // matches across files as far apart as this
    SetCompressorInformation(compressor, COMPRESS_INFORMATION_CLASS_BLOCK_SIZE, &block, sizeof(block));
    SIZE_T size = 0;
    Compress(compressor, plain.data(), plain.size(), nullptr, 0, &size);
    Bytes packed(size);
    const BOOL ok = Compress(compressor, plain.data(), plain.size(), packed.data(), packed.size(), &size);
    CloseCompressor(compressor);
    if (!ok)
        throw std::runtime_error("the files could not be compressed");
    packed.resize(size);

    Bytes out;
    put(out, kMagic);
    put(out, static_cast<std::uint64_t>(plain.size()));
    const auto hash = sha256(packed.data(), packed.size());
    out.insert(out.end(), hash.begin(), hash.end());
    out.insert(out.end(), packed.begin(), packed.end());
    return out;
}

std::vector<ArchiveFile> unpack(const std::uint8_t *data, std::size_t size)
{
    Reader header{data, size};
    if (size < kHeaderSize || header.get<std::uint32_t>() != kMagic)
        throw std::runtime_error("the installer is damaged");
    const auto plainSize = header.get<std::uint64_t>();
    const std::uint8_t *expected = header.take(kHashSize);
    const auto hash = sha256(header.at, header.left);
    if (std::memcmp(expected, hash.data(), hash.size()) != 0 || plainSize > 2ull * 1024 * 1024 * 1024)
        throw std::runtime_error("the installer is damaged; download it again");

    DECOMPRESSOR_HANDLE decompressor = nullptr;
    if (!CreateDecompressor(COMPRESS_ALGORITHM_LZMS, nullptr, &decompressor))
        throw std::runtime_error("the decompressor is not available");
    Bytes plain(static_cast<std::size_t>(plainSize));
    SIZE_T got = 0;
    const BOOL ok = Decompress(decompressor, header.at, header.left, plain.data(), plain.size(), &got);
    CloseDecompressor(decompressor);
    if (!ok || got != plain.size())
        throw std::runtime_error("the installer is damaged; download it again");

    Reader r{plain.data(), plain.size()};
    const auto count = r.get<std::uint32_t>();
    std::vector<ArchiveFile> files;
    for (std::uint32_t i = 0; i < count; ++i) {
        ArchiveFile f;
        const auto length = r.get<std::uint32_t>();
        const std::uint8_t *name = r.take(static_cast<std::uint64_t>(length) * sizeof(wchar_t));
        f.path.resize(length);
        std::memcpy(f.path.data(), name, length * sizeof(wchar_t));
        if (!safePath(f.path))
            throw std::runtime_error("the installer is damaged");
        const auto bytes = r.get<std::uint64_t>();
        const std::uint8_t *content = r.take(bytes);
        f.data.assign(content, content + bytes);
        files.push_back(std::move(f));
    }
    return files;
}

} // namespace spatialae::setup

// Makes the setup program: pack <files folder> <setup without files> <output>.
// The files become a resource of a copy of the setup program.

#include "Archive.h"

#include <windows.h>

#include <cstdio>
#include <exception>

int wmain(int argc, wchar_t **argv)
{
    if (argc != 4) {
        std::fputs("usage: spatialae_setup_pack <folder> <setup.exe> <output.exe>\n", stderr);
        return 2;
    }
    try {
        const auto archive = spatialae::setup::packFolder(argv[1]);
        const auto files = spatialae::setup::unpack(archive.data(), archive.size()); // it reads back
        const HANDLE update = CopyFileW(argv[2], argv[3], FALSE) ? BeginUpdateResourceW(argv[3], FALSE) : nullptr;
        if (!update ||
            !UpdateResourceW(update, MAKEINTRESOURCEW(10) /*RT_RCDATA*/, L"PAYLOAD", 0,
                             const_cast<std::uint8_t *>(archive.data()), static_cast<DWORD>(archive.size())) ||
            !EndUpdateResourceW(update, FALSE)) {
            std::fprintf(stderr, "could not write the setup program (error %lu)\n", GetLastError());
            return 1;
        }
        std::printf("%zu files, %.1f MB\n", files.size(), double(archive.size()) / 1e6);
        return 0;
    } catch (const std::exception &e) {
        std::fprintf(stderr, "%s\n", e.what());
        return 1;
    }
}

#pragma once

// Minimal PNG encoding for the Bridge's layer snapshots (ae.renderLayerFrame).
//
// Standard C++ only (no SDK, no Qt) so it is unit-tested on its own
// (tests/unit/tst_pngwriter.cpp). The image data is stored, not compressed:
// a snapshot is a short-lived temp file SpatialAe reads once and re-encodes
// into its own cache, so encoding speed matters more than size.

#include <cstdint>
#include <string>
#include <vector>

namespace spatialae::bridge::png {

// RGBA, 8 bits per channel, straight (not premultiplied) alpha, rows top to
// bottom without padding: width * height * 4 bytes.
struct Image
{
    int width = 0;
    int height = 0;
    std::vector<std::uint8_t> rgba;
};

// The whole PNG file. Empty when the image is empty or inconsistent.
std::vector<std::uint8_t> encode(const Image &image);

// Area-average downscale so neither side exceeds maxSide (aspect kept, each
// side at least 1). Alpha-weighted, so transparent pixels do not darken
// edges. Returns the image unchanged when it already fits.
Image fit(const Image &image, int maxSide);

std::uint32_t crc32(const std::uint8_t *data, std::size_t size, std::uint32_t crc = 0);
std::uint32_t adler32(const std::uint8_t *data, std::size_t size);

} // namespace spatialae::bridge::png

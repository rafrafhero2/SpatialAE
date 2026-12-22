#include "PngWriter.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace spatialae::bridge::png {

namespace {

const std::array<std::uint32_t, 256> &crcTable()
{
    static const std::array<std::uint32_t, 256> table = [] {
        std::array<std::uint32_t, 256> t{};
        for (std::uint32_t n = 0; n < 256; ++n) {
            std::uint32_t c = n;
            for (int k = 0; k < 8; ++k)
                c = (c & 1) ? 0xEDB88320u ^ (c >> 1) : c >> 1;
            t[n] = c;
        }
        return t;
    }();
    return table;
}

void put32(std::vector<std::uint8_t> &out, std::uint32_t v)
{
    out.push_back(static_cast<std::uint8_t>(v >> 24));
    out.push_back(static_cast<std::uint8_t>(v >> 16));
    out.push_back(static_cast<std::uint8_t>(v >> 8));
    out.push_back(static_cast<std::uint8_t>(v));
}

void chunk(std::vector<std::uint8_t> &out, const char type[4], const std::vector<std::uint8_t> &data)
{
    put32(out, static_cast<std::uint32_t>(data.size()));
    const std::size_t start = out.size();
    out.insert(out.end(), type, type + 4);
    out.insert(out.end(), data.begin(), data.end());
    put32(out, crc32(out.data() + start, out.size() - start));
}

} // namespace

std::uint32_t crc32(const std::uint8_t *data, std::size_t size, std::uint32_t crc)
{
    const auto &t = crcTable();
    crc = ~crc;
    for (std::size_t i = 0; i < size; ++i)
        crc = t[(crc ^ data[i]) & 0xFF] ^ (crc >> 8);
    return ~crc;
}

std::uint32_t adler32(const std::uint8_t *data, std::size_t size)
{
    std::uint32_t a = 1, b = 0;
    for (std::size_t i = 0; i < size; ++i) {
        a = (a + data[i]) % 65521u;
        b = (b + a) % 65521u;
    }
    return (b << 16) | a;
}

std::vector<std::uint8_t> encode(const Image &image)
{
    if (image.width <= 0 || image.height <= 0 ||
        image.rgba.size() != static_cast<std::size_t>(image.width) * static_cast<std::size_t>(image.height) * 4u)
        return {};

    // Raw scanlines: filter byte 0 (none) + the row.
    const std::size_t rowBytes = static_cast<std::size_t>(image.width) * 4u;
    std::vector<std::uint8_t> raw;
    raw.reserve((rowBytes + 1) * static_cast<std::size_t>(image.height));
    for (int y = 0; y < image.height; ++y) {
        raw.push_back(0);
        const auto *row = image.rgba.data() + static_cast<std::size_t>(y) * rowBytes;
        raw.insert(raw.end(), row, row + rowBytes);
    }

    // zlib stream of stored deflate blocks (at most 65535 bytes each).
    std::vector<std::uint8_t> z;
    z.reserve(raw.size() + raw.size() / 65535 * 5 + 16);
    z.push_back(0x78);
    z.push_back(0x01);
    std::size_t pos = 0;
    do {
        const std::size_t n = std::min<std::size_t>(65535, raw.size() - pos);
        const bool last = pos + n == raw.size();
        z.push_back(last ? 1 : 0);
        z.push_back(static_cast<std::uint8_t>(n));
        z.push_back(static_cast<std::uint8_t>(n >> 8));
        z.push_back(static_cast<std::uint8_t>(~n));
        z.push_back(static_cast<std::uint8_t>(~n >> 8));
        z.insert(z.end(), raw.begin() + static_cast<std::ptrdiff_t>(pos),
                 raw.begin() + static_cast<std::ptrdiff_t>(pos + n));
        pos += n;
    } while (pos < raw.size());
    put32(z, adler32(raw.data(), raw.size()));

    std::vector<std::uint8_t> out = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n'};
    std::vector<std::uint8_t> ihdr;
    put32(ihdr, static_cast<std::uint32_t>(image.width));
    put32(ihdr, static_cast<std::uint32_t>(image.height));
    ihdr.insert(ihdr.end(), {8, 6, 0, 0, 0}); // 8 bits, RGBA, deflate, adaptive filter, no interlace
    chunk(out, "IHDR", ihdr);
    chunk(out, "IDAT", z);
    chunk(out, "IEND", {});
    return out;
}

Image fit(const Image &image, int maxSide)
{
    if (maxSide < 1 || image.width <= 0 || image.height <= 0 ||
        (image.width <= maxSide && image.height <= maxSide))
        return image;
    const double s = static_cast<double>(maxSide) / std::max(image.width, image.height);
    Image out;
    out.width = std::max(1, static_cast<int>(std::lround(image.width * s)));
    out.height = std::max(1, static_cast<int>(std::lround(image.height * s)));
    out.rgba.assign(static_cast<std::size_t>(out.width) * static_cast<std::size_t>(out.height) * 4u, 0);
    const double sx = static_cast<double>(image.width) / out.width;
    const double sy = static_cast<double>(image.height) / out.height;
    for (int y = 0; y < out.height; ++y) {
        const int y0 = static_cast<int>(y * sy);
        const int y1 = std::max(y0 + 1, std::min(image.height, static_cast<int>(std::ceil((y + 1) * sy))));
        for (int x = 0; x < out.width; ++x) {
            const int x0 = static_cast<int>(x * sx);
            const int x1 = std::max(x0 + 1, std::min(image.width, static_cast<int>(std::ceil((x + 1) * sx))));
            double r = 0, g = 0, b = 0, a = 0;
            int n = 0;
            for (int yy = y0; yy < y1; ++yy) {
                for (int xx = x0; xx < x1; ++xx) {
                    const auto *p = image.rgba.data() +
                                    (static_cast<std::size_t>(yy) * static_cast<std::size_t>(image.width) +
                                     static_cast<std::size_t>(xx)) * 4u;
                    const double w = p[3];
                    r += p[0] * w;
                    g += p[1] * w;
                    b += p[2] * w;
                    a += w;
                    ++n;
                }
            }
            auto *q = out.rgba.data() +
                      (static_cast<std::size_t>(y) * static_cast<std::size_t>(out.width) + static_cast<std::size_t>(x)) * 4u;
            if (a > 0) {
                q[0] = static_cast<std::uint8_t>(std::lround(r / a));
                q[1] = static_cast<std::uint8_t>(std::lround(g / a));
                q[2] = static_cast<std::uint8_t>(std::lround(b / a));
            }
            q[3] = static_cast<std::uint8_t>(std::lround(a / std::max(n, 1)));
        }
    }
    return out;
}

} // namespace spatialae::bridge::png

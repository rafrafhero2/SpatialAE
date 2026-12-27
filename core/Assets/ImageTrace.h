#pragma once

// An image as flat vector shapes: closed outlines of what is not background,
// split into a light fill and dark lines (docs/image-to-3d.md). Works on raw
// pixels; decoding the file is the UI layer's.
//
// The steps and their numbers are those of the After Effects script this was
// ported from (ImageTo3D.jsx): nearest-pixel reduction to `maxSize`, alpha or
// background colour distance, luminance split, pixel-edge loops, straight
// points merged, Douglas-Peucker on the closed loop, specks dropped.

#include "Math/Vec3.h"

#include <QtCore/QList>
#include <QtCore/QSize>

#include <cstdint>
#include <vector>

namespace spatialae::assets {

struct TracePoint
{
    double x = 0.0; // image pixels from the image's centre, +Y down (as in AE)
    double y = 0.0;
    bool operator==(const TracePoint &) const = default;
};
using TraceLoop = QList<TracePoint>; // closed; the shape is on its right (+Y down)

inline constexpr int kTraceMaxSize = 320;        // longer side traced at, pixels
inline constexpr int kTraceDarkThreshold = 115;  // luminance below: a line
inline constexpr int kTraceAlpha = 128;          // from here a pixel is there
inline constexpr int kTraceBackground = 45;      // colour distance from the corner
inline constexpr int kTraceMinPixels = 15;       // more of both: fill and lines
inline constexpr double kTraceMinArea = 4.0;     // square image pixels
inline constexpr double kTraceMinSimplify = 0.2, kTraceMaxSimplify = 4.0;

// Pixels, 4 bytes each: red, green, blue, alpha (not premultiplied), no
// padding; reduced to `maxSize`, and the size the image had.
struct TraceImage
{
    int width = 0;
    int height = 0;
    QSize original;
    std::vector<uint8_t> rgba;
    [[nodiscard]] bool isValid() const
    {
        return width > 0 && height > 0 && original.width() > 0 && original.height() > 0 &&
               rgba.size() == static_cast<size_t>(width) * static_cast<size_t>(height) * 4;
    }
};

// The nearest pixel's reduction of `rgba` (bytesPerLine apart) to at most
// `maxSize` on its longer side.
TraceImage reduceForTrace(const uint8_t *rgba, int width, int height, qsizetype bytesPerLine,
                          int maxSize = kTraceMaxSize);

struct TraceOptions
{
    double simplify = 1.2; // Douglas-Peucker distance, image pixels
    bool detectLines = true;
    int darkThreshold = kTraceDarkThreshold;
};

struct ImageTrace
{
    QSize size; // the image's own
    QList<TraceLoop> fill;
    QList<TraceLoop> lines;    // empty: no separate dark lines
    math::Vec3 fillColor{1, 1, 1}; // 0-1, as the pixels are (sRGB)
    math::Vec3 lineColor{0, 0, 0};
    [[nodiscard]] bool isEmpty() const { return fill.isEmpty() && lines.isEmpty(); }
    [[nodiscard]] qsizetype loopCount() const { return fill.size() + lines.size(); }
    [[nodiscard]] qsizetype pointCount() const;
};

ImageTrace traceImage(const TraceImage &image, const TraceOptions &options = {});

// The steps, for tests.
TraceLoop mergeCollinear(const TraceLoop &loop);
TraceLoop simplifyClosed(const TraceLoop &loop, double epsilon);
double loopArea(const TraceLoop &loop);
// The closed pixel-edge loops of a mask (row by row, 1: inside), in mask
// pixels from its top left corner; nothing merged, simplified or dropped.
QList<TraceLoop> traceMask(const std::vector<uint8_t> &mask, int width, int height);

} // namespace spatialae::assets

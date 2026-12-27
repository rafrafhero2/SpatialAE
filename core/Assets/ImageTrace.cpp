#include "Assets/ImageTrace.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>

namespace spatialae::assets {

namespace {

double distanceToLine(const TracePoint &p, const TracePoint &a, const TracePoint &b)
{
    const double dx = b.x - a.x, dy = b.y - a.y;
    const double lengthSquared = dx * dx + dy * dy;
    if (lengthSquared < 1e-9)
        return std::hypot(p.x - a.x, p.y - a.y);
    return std::abs(dy * p.x - dx * p.y + b.x * a.y - b.y * a.x) / std::sqrt(lengthSquared);
}

// Douglas-Peucker on an open run; marks the points kept (the ends are). Its
// own stack: a long outline must not use up the thread's.
void douglasPeucker(const TraceLoop &pts, qsizetype first, qsizetype last, double epsilon, std::vector<char> &keep)
{
    std::vector<std::pair<qsizetype, qsizetype>> todo{{first, last}};
    while (!todo.empty()) {
        const auto [a, b] = todo.back();
        todo.pop_back();
        double farthest = 0.0;
        qsizetype at = -1;
        for (qsizetype i = a + 1; i < b; ++i) {
            const double d = distanceToLine(pts[i], pts[a], pts[b]);
            if (d > farthest) {
                farthest = d;
                at = i;
            }
        }
        if (at < 0 || farthest <= epsilon)
            continue;
        keep[static_cast<size_t>(at)] = 1;
        todo.emplace_back(a, at);
        todo.emplace_back(at, b);
    }
}

} // namespace

qsizetype ImageTrace::pointCount() const
{
    qsizetype n = 0;
    for (const auto *list : {&fill, &lines})
        for (const TraceLoop &l : *list)
            n += l.size();
    return n;
}

TraceImage reduceForTrace(const uint8_t *rgba, int width, int height, qsizetype bytesPerLine, int maxSize)
{
    TraceImage out;
    if (!rgba || width <= 0 || height <= 0 || maxSize <= 0 || bytesPerLine < static_cast<qsizetype>(width) * 4)
        return out;
    int w = width, h = height;
    if (std::max(width, height) > maxSize) {
        const double scale = static_cast<double>(maxSize) / std::max(width, height);
        w = std::max(1, static_cast<int>(std::lround(width * scale)));
        h = std::max(1, static_cast<int>(std::lround(height * scale)));
    }
    out.width = w;
    out.height = h;
    out.original = {width, height};
    out.rgba.resize(static_cast<size_t>(w) * static_cast<size_t>(h) * 4);
    uint8_t *to = out.rgba.data();
    for (int y = 0; y < h; ++y) {
        const int sy = std::min(height - 1, static_cast<int>((y + 0.5) * height / h));
        const uint8_t *row = rgba + sy * bytesPerLine;
        for (int x = 0; x < w; ++x, to += 4) {
            const int sx = std::min(width - 1, static_cast<int>((x + 0.5) * width / w));
            std::copy_n(row + static_cast<qsizetype>(sx) * 4, 4, to);
        }
    }
    return out;
}

QList<TraceLoop> traceMask(const std::vector<uint8_t> &mask, int width, int height)
{
    QList<TraceLoop> loops;
    if (width <= 0 || height <= 0 || mask.size() != static_cast<size_t>(width) * static_cast<size_t>(height))
        return loops;
    struct Edge
    {
        int x1, y1, x2, y2;
    };
    std::vector<Edge> edges;
    // Edges by their first point, in the order made: at most two leave one.
    std::vector<std::array<int, 2>> leaving(static_cast<size_t>(width + 1) * static_cast<size_t>(height + 1), {-1, -1});
    const auto corner = [&](int x, int y) -> std::array<int, 2> & {
        return leaving[static_cast<size_t>(y) * static_cast<size_t>(width + 1) + static_cast<size_t>(x)];
    };
    const auto inside = [&](int x, int y) {
        return x >= 0 && y >= 0 && x < width && y < height &&
               mask[static_cast<size_t>(y) * static_cast<size_t>(width) + static_cast<size_t>(x)] != 0;
    };
    const auto add = [&](int x1, int y1, int x2, int y2) {
        std::array<int, 2> &at = corner(x1, y1);
        at[at[0] < 0 ? 0 : 1] = static_cast<int>(edges.size());
        edges.push_back({x1, y1, x2, y2});
    };
    for (int y = 0; y < height; ++y)
        for (int x = 0; x < width; ++x) {
            if (!inside(x, y))
                continue;
            if (!inside(x, y - 1))
                add(x, y, x + 1, y);
            if (!inside(x + 1, y))
                add(x + 1, y, x + 1, y + 1);
            if (!inside(x, y + 1))
                add(x + 1, y + 1, x, y + 1);
            if (!inside(x - 1, y))
                add(x, y + 1, x, y);
        }
    std::vector<char> used(edges.size(), 0);
    for (size_t i = 0; i < edges.size(); ++i) {
        if (used[i])
            continue;
        TraceLoop loop;
        const int startX = edges[i].x1, startY = edges[i].y1;
        for (int at = static_cast<int>(i); at >= 0 && !used[static_cast<size_t>(at)];) {
            used[static_cast<size_t>(at)] = 1;
            const Edge &e = edges[static_cast<size_t>(at)];
            loop.append({static_cast<double>(e.x1), static_cast<double>(e.y1)});
            if (e.x2 == startX && e.y2 == startY)
                break;
            at = -1;
            for (const int next : corner(e.x2, e.y2))
                if (next >= 0 && !used[static_cast<size_t>(next)]) {
                    at = next;
                    break;
                }
        }
        if (loop.size() >= 3)
            loops.append(loop);
    }
    return loops;
}

TraceLoop mergeCollinear(const TraceLoop &loop)
{
    const qsizetype n = loop.size();
    if (n < 3)
        return loop;
    TraceLoop out;
    for (qsizetype i = 0; i < n; ++i) {
        const TracePoint &before = loop[(i + n - 1) % n], &at = loop[i], &after = loop[(i + 1) % n];
        const double cross = (at.x - before.x) * (after.y - at.y) - (at.y - before.y) * (after.x - at.x);
        if (std::abs(cross) > 1e-6)
            out.append(at);
    }
    return out;
}

TraceLoop simplifyClosed(const TraceLoop &loop, double epsilon)
{
    if (loop.size() <= 4)
        return loop;
    // Two runs: from the first point to the one farthest from it, and back.
    qsizetype far = loop.size() / 2;
    double distance = -1.0;
    for (qsizetype i = 1; i < loop.size(); ++i) {
        const double dx = loop[i].x - loop[0].x, dy = loop[i].y - loop[0].y;
        if (const double d = dx * dx + dy * dy; d > distance) {
            distance = d;
            far = i;
        }
    }
    TraceLoop closed = loop;
    closed.append(loop[0]);
    std::vector<char> keep(static_cast<size_t>(closed.size()), 0);
    keep.front() = 1;
    keep[static_cast<size_t>(far)] = 1;
    douglasPeucker(closed, 0, far, epsilon, keep);
    douglasPeucker(closed, far, closed.size() - 1, epsilon, keep);
    TraceLoop out;
    for (qsizetype i = 0; i < loop.size(); ++i)
        if (keep[static_cast<size_t>(i)])
            out.append(loop[i]);
    return out;
}

double loopArea(const TraceLoop &loop)
{
    double area = 0.0;
    for (qsizetype i = 0; i < loop.size(); ++i) {
        const TracePoint &a = loop[i], &b = loop[(i + 1) % loop.size()];
        area += a.x * b.y - b.x * a.y;
    }
    return std::abs(area) * 0.5;
}

ImageTrace traceImage(const TraceImage &image, const TraceOptions &options)
{
    ImageTrace out;
    if (!image.isValid())
        return out;
    out.size = image.original;
    const size_t count = static_cast<size_t>(image.width) * static_cast<size_t>(image.height);
    const uint8_t *px = image.rgba.data();
    bool hasAlpha = false;
    for (size_t i = 0; i < count && !hasAlpha; ++i)
        hasAlpha = px[i * 4 + 3] < 240;
    const int bg[3] = {px[0], px[1], px[2]};
    std::vector<uint8_t> all(count, 0), light(count, 0), dark(count, 0);
    double lightSum[3] = {}, darkSum[3] = {};
    qint64 lightCount = 0, darkCount = 0;
    for (size_t i = 0; i < count; ++i) {
        const uint8_t *p = px + i * 4;
        const bool there = hasAlpha ? p[3] >= kTraceAlpha
                                    : std::abs(p[0] - bg[0]) + std::abs(p[1] - bg[1]) + std::abs(p[2] - bg[2]) >
                                          kTraceBackground;
        if (!there)
            continue;
        all[i] = 1;
        const bool isDark = 0.299 * p[0] + 0.587 * p[1] + 0.114 * p[2] < options.darkThreshold;
        (isDark ? dark : light)[i] = 1;
        ++(isDark ? darkCount : lightCount);
        for (int c = 0; c < 3; ++c)
            (isDark ? darkSum : lightSum)[c] += p[c];
    }
    const auto average = [](const double *sum, qint64 n) {
        const double k = 1.0 / (static_cast<double>(n) * 255.0);
        return math::Vec3{sum[0] * k, sum[1] * k, sum[2] * k};
    };
    if (lightCount > 0)
        out.fillColor = average(lightSum, lightCount);
    else if (darkCount > 0)
        out.fillColor = average(darkSum, darkCount);
    if (darkCount > 0)
        out.lineColor = average(darkSum, darkCount);

    const double sx = static_cast<double>(image.original.width()) / image.width;
    const double sy = static_cast<double>(image.original.height()) / image.height;
    const double halfW = image.original.width() * 0.5, halfH = image.original.height() * 0.5;
    const auto shapes = [&](const std::vector<uint8_t> &mask) {
        QList<TraceLoop> loops;
        for (TraceLoop loop : traceMask(mask, image.width, image.height)) {
            for (TracePoint &p : loop)
                p = {p.x * sx - halfW, p.y * sy - halfH};
            loop = mergeCollinear(loop);
            if (options.simplify > 0.05)
                loop = simplifyClosed(loop, options.simplify);
            if (loop.size() >= 3 && loopArea(loop) >= kTraceMinArea)
                loops.append(loop);
        }
        return loops;
    };
    const bool split = options.detectLines && darkCount > kTraceMinPixels && lightCount > kTraceMinPixels;
    out.fill = shapes(split ? light : all);
    if (split)
        out.lines = shapes(dark);
    return out;
}

} // namespace spatialae::assets

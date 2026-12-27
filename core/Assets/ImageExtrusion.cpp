#include "Assets/ImageExtrusion.h"

#include <QtCore/QFileInfo>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>

namespace spatialae::assets {

namespace {

double clamped(double v, double lo, double hi, double fallback)
{
    return std::isfinite(v) ? std::clamp(v, lo, hi) : fallback;
}

// The solids' faces a hair apart where they lie on each other, in the order
// After Effects paints them: lines, fill, then the stroke underneath.
constexpr double kFillInset = 0.1, kStrokeInset = 0.2;

struct Normal2
{
    double x = 0.0, y = 0.0;
};

// Into the shape: it is on the right of its loops' direction, +Y down.
Normal2 inward(const TracePoint &a, const TracePoint &b)
{
    const double dx = b.x - a.x, dy = b.y - a.y;
    const double length = std::hypot(dx, dy);
    return length > 1e-12 ? Normal2{-dy / length, dx / length} : Normal2{};
}

// The loop drawn in by `distance`: corners mitred, but no farther than their
// shorter side allows.
TraceLoop drawnIn(const TraceLoop &loop, double distance)
{
    const qsizetype n = loop.size();
    TraceLoop out;
    out.reserve(n);
    for (qsizetype i = 0; i < n; ++i) {
        const TracePoint &before = loop[(i + n - 1) % n], &at = loop[i], &after = loop[(i + 1) % n];
        const Normal2 a = inward(before, at), b = inward(at, after);
        double x = a.x + b.x, y = a.y + b.y;
        const double length = std::hypot(x, y);
        if (length < 1e-6) { // the outline turns back on itself
            out.append(at);
            continue;
        }
        x /= length;
        y /= length;
        const double side = std::min(std::hypot(at.x - before.x, at.y - before.y), std::hypot(after.x - at.x, after.y - at.y));
        const double cosine = std::max(0.35, x * b.x + y * b.y);
        const double by = std::min(distance / cosine, std::max(0.5 * side, 0.5 * distance));
        out.append({at.x + x * by, at.y + y * by});
    }
    return out;
}

void addCap(SolidMesh &m, const std::vector<TracePoint> &triangles, double z, float nz)
{
    const uint32_t base = static_cast<uint32_t>(m.vertices.size());
    for (const TracePoint &p : triangles)
        m.vertices.push_back({float(p.x), float(p.y), float(z), 0.0f, 0.0f, nz});
    for (uint32_t i = 0; i + 2 < triangles.size(); i += 3) {
        const bool flip = nz < 0.0f; // the triangles face away from the viewer
        m.indices.insert(m.indices.end(), {base + i, base + i + (flip ? 2u : 1u), base + i + (flip ? 1u : 2u)});
    }
}

// The walls between a loop at two depths. Neighbouring sides that meet
// almost straight share their normal (a traced curve looks round); real
// corners stay sharp. `nz`: how much the walls face the front (-) or back.
void addWalls(SolidMesh &m, const TraceLoop &front, double z0, const TraceLoop &back, double z1, double nz,
              const QList<Normal2> &normals)
{
    const qsizetype n = front.size();
    const double flat = std::sqrt(std::max(0.0, 1.0 - nz * nz));
    constexpr double kSmooth = 0.82; // cosine of about 35 degrees
    for (qsizetype i = 0; i < n; ++i) {
        const qsizetype j = (i + 1) % n;
        const Normal2 &here = normals[i];
        const auto at = [&](const Normal2 &other) {
            Normal2 r = here;
            if (here.x * other.x + here.y * other.y > kSmooth) {
                const double x = here.x + other.x, y = here.y + other.y, l = std::hypot(x, y);
                r = {x / l, y / l};
            }
            return Normal2{-r.x * flat, -r.y * flat}; // outwards
        };
        const Normal2 a = at(normals[(i + n - 1) % n]), b = at(normals[j]);
        const uint32_t base = static_cast<uint32_t>(m.vertices.size());
        const auto put = [&](const TracePoint &p, double z, const Normal2 &normal) {
            m.vertices.push_back({float(p.x), float(p.y), float(z), float(normal.x), float(normal.y), float(nz)});
        };
        put(front[i], z0, a);
        put(front[j], z0, b);
        put(back[j], z1, b);
        put(back[i], z1, a);
        m.indices.insert(m.indices.end(), {base, base + 1, base + 2, base, base + 2, base + 3});
    }
}

SolidMesh extrudeLoops(const QList<TraceLoop> &loops, double depth, double bevel, double inset)
{
    SolidMesh m;
    if (loops.isEmpty())
        return m;
    const double front = inset, back = std::max(inset + 0.1, depth - inset);
    bevel = std::clamp(bevel, 0.0, 0.5 * (back - front));
    const bool bevelled = bevel > 0.01;
    QList<TraceLoop> caps;
    for (const TraceLoop &loop : loops) {
        QList<Normal2> normals;
        for (qsizetype i = 0; i < loop.size(); ++i)
            normals.append(inward(loop[i], loop[(i + 1) % loop.size()]));
        const TraceLoop cap = bevelled ? drawnIn(loop, bevel) : loop;
        if (bevelled) {
            const double slope = std::numbers::sqrt2 / 2.0;
            addWalls(m, cap, front, loop, front + bevel, -slope, normals);
            addWalls(m, loop, back - bevel, cap, back, slope, normals);
        }
        if (back - front > 2.0 * bevel + 1e-6)
            addWalls(m, loop, front + bevel, loop, back - bevel, 0.0, normals);
        caps.append(cap);
    }
    const std::vector<TracePoint> triangles = triangulateEvenOdd(caps);
    addCap(m, triangles, front, -1.0f);
    addCap(m, triangles, back, 1.0f);
    return m;
}

// Every side as a box and every corner as a round post: together the stroke
// with round joins. They overlap inside, where nobody sees it.
SolidMesh extrudeStroke(const QList<TraceLoop> &loops, double width, double depth)
{
    SolidMesh m;
    const double r = 0.5 * width, front = kStrokeInset, back = std::max(kStrokeInset + 0.1, depth - kStrokeInset);
    const int sides = std::clamp(static_cast<int>(std::ceil(4.0 + r)), 6, 14);
    const auto post = [&](const TraceLoop &shape) {
        QList<Normal2> normals;
        for (qsizetype i = 0; i < shape.size(); ++i)
            normals.append(inward(shape[i], shape[(i + 1) % shape.size()]));
        addWalls(m, shape, front, shape, back, 0.0, normals);
        std::vector<TracePoint> fan;
        for (qsizetype i = 1; i + 1 < shape.size(); ++i)
            fan.insert(fan.end(), {shape[0], shape[i], shape[i + 1]});
        addCap(m, fan, front, -1.0f);
        addCap(m, fan, back, 1.0f);
    };
    for (const TraceLoop &loop : loops)
        for (qsizetype i = 0; i < loop.size(); ++i) {
            const TracePoint &a = loop[i], &b = loop[(i + 1) % loop.size()];
            const Normal2 n = inward(a, b);
            if (n.x != 0.0 || n.y != 0.0)
                post({{a.x - n.x * r, a.y - n.y * r}, {b.x - n.x * r, b.y - n.y * r},
                      {b.x + n.x * r, b.y + n.y * r}, {a.x + n.x * r, a.y + n.y * r}});
            TraceLoop round;
            for (int k = 0; k < sides; ++k) {
                const double t = 2.0 * std::numbers::pi * k / sides;
                round.append({a.x + r * std::cos(t), a.y + r * std::sin(t)});
            }
            post(round);
        }
    return m;
}

} // namespace

void clampExtrusion(ExtrusionSettings &s)
{
    const ExtrusionSettings d;
    s.depth = clamped(s.depth, 5.0, 150.0, d.depth);
    s.bevel = clamped(s.bevel, 0.0, 10.0, d.bevel);
    s.simplify = clamped(s.simplify, kTraceMinSimplify, kTraceMaxSimplify, d.simplify);
    s.strokeWidth = clamped(s.strokeWidth, 1.0, 20.0, d.strokeWidth);
    s.spin = clamped(s.spin, -720.0, 720.0, 0.0);
    s.sourceLayer = std::max<qint64>(0, s.sourceLayer);
}

QString extrusionTag(const ExtrusionSettings &s)
{
    const QJsonObject o{{QStringLiteral("image"), s.image},
                        {QStringLiteral("source"), static_cast<double>(s.sourceLayer)},
                        {QStringLiteral("depth"), s.depth},
                        {QStringLiteral("bevel"), s.bevel},
                        {QStringLiteral("simplify"), s.simplify},
                        {QStringLiteral("lines"), s.detectLines},
                        {QStringLiteral("stroke"), s.stroke},
                        {QStringLiteral("strokeWidth"), s.strokeWidth},
                        {QStringLiteral("spin"), s.spin}};
    return QLatin1String(kExtrusionTag) + QString::fromUtf8(QJsonDocument(o).toJson(QJsonDocument::Compact));
}

std::optional<ExtrusionSettings> extrusionFromTags(const QStringList &flags)
{
    const QLatin1String prefix(kExtrusionTag);
    for (const QString &f : flags) {
        if (!f.startsWith(prefix))
            continue;
        const QJsonObject o = QJsonDocument::fromJson(f.mid(prefix.size()).toUtf8()).object();
        ExtrusionSettings s;
        s.image = o.value(QStringLiteral("image")).toString();
        if (s.image.isEmpty())
            return std::nullopt;
        const auto number = [&](const char *key, double fallback) { return o.value(QLatin1String(key)).toDouble(fallback); };
        const double source = number("source", 0.0);
        s.sourceLayer = source > 0.0 && source < 9e15 ? static_cast<qint64>(source) : 0;
        s.depth = number("depth", s.depth);
        s.bevel = number("bevel", s.bevel);
        s.simplify = number("simplify", s.simplify);
        s.detectLines = o.value(QStringLiteral("lines")).toBool(true);
        s.stroke = o.value(QStringLiteral("stroke")).toBool(false);
        s.strokeWidth = number("strokeWidth", s.strokeWidth);
        s.spin = number("spin", 0.0);
        clampExtrusion(s);
        return s;
    }
    return std::nullopt;
}

QStringList withExtrusionTag(QStringList tags, const ExtrusionSettings &s)
{
    tags.removeIf([](const QString &t) { return t.startsWith(QLatin1String(kExtrusionTag)); });
    tags << extrusionTag(s);
    return tags;
}

bool isTraceableImage(const QString &path)
{
    static const QStringList suffixes{QStringLiteral("png"), QStringLiteral("jpg"), QStringLiteral("jpeg"),
                                      QStringLiteral("bmp")};
    return suffixes.contains(QFileInfo(path).suffix().toLower());
}

QString imageFileFilter()
{
    return QStringLiteral("Images (*.png *.jpg *.jpeg *.bmp)");
}

QString whyNotExtrudable(const ImageTrace &trace)
{
    if (trace.fill.isEmpty())
        return QStringLiteral("no shapes were found in the image: it needs a transparent background, or one plain "
                              "background colour that differs from the picture");
    if (trace.loopCount() > kExtrusionMaxLoops || trace.pointCount() > kExtrusionMaxPoints)
        return QStringLiteral("the image has too much detail (%1 shapes, %2 points; at most %3 and %4): raise Simplify, "
                              "or use a cleaner picture such as a logo or icon")
            .arg(trace.loopCount())
            .arg(trace.pointCount())
            .arg(kExtrusionMaxLoops)
            .arg(kExtrusionMaxPoints);
    return {};
}

std::vector<TracePoint> triangulateEvenOdd(const QList<TraceLoop> &loops)
{
    // A sweep down the shape: between two heights where nothing starts, ends
    // or crosses, every second gap between the edges is inside. A gap that
    // goes on between the same two edges stays one piece, so there are about
    // as many pieces as points.
    struct Edge
    {
        double x0, y0, x1, y1; // y0 < y1
        [[nodiscard]] double at(double y) const
        {
            return y <= y0 ? x0 : y >= y1 ? x1 : x0 + (x1 - x0) * (y - y0) / (y1 - y0);
        }
    };
    std::vector<Edge> edges;
    std::vector<double> heights;
    for (const TraceLoop &loop : loops)
        for (qsizetype i = 0; i < loop.size(); ++i) {
            const TracePoint &a = loop[i], &b = loop[(i + 1) % loop.size()];
            if (!std::isfinite(a.x) || !std::isfinite(a.y))
                return {};
            heights.push_back(a.y);
            if (a.y != b.y)
                edges.push_back(a.y < b.y ? Edge{a.x, a.y, b.x, b.y} : Edge{b.x, b.y, a.x, a.y});
        }
    std::sort(edges.begin(), edges.end(), [](const Edge &a, const Edge &b) { return a.y0 < b.y0; });
    std::sort(heights.begin(), heights.end());
    heights.erase(std::unique(heights.begin(), heights.end()), heights.end());

    std::vector<TracePoint> out;
    struct Piece
    {
        int left, right;
        double from;
    };
    std::vector<Piece> open, next;
    const auto close = [&](const Piece &p, double y) {
        const Edge &l = edges[static_cast<size_t>(p.left)], &r = edges[static_cast<size_t>(p.right)];
        const TracePoint a{l.at(p.from), p.from}, b{r.at(p.from), p.from}, c{r.at(y), y}, d{l.at(y), y};
        if (b.x - a.x > 1e-9)
            out.insert(out.end(), {a, b, c});
        if (c.x - d.x > 1e-9)
            out.insert(out.end(), {a, c, d});
    };
    std::vector<int> active;
    size_t started = 0;
    for (size_t h = 0; h + 1 < heights.size(); ++h) {
        const double top = heights[h], bottom = heights[h + 1];
        std::erase_if(active, [&](int e) { return edges[static_cast<size_t>(e)].y1 <= top; });
        for (; started < edges.size() && edges[started].y0 <= top; ++started)
            active.push_back(static_cast<int>(started));
        // Edges that cross inside this band split it where they do.
        for (double y = top; y < bottom;) {
            double to = bottom;
            for (int guard = 0; guard < 64; ++guard) {
                const double middle = 0.5 * (y + to);
                std::sort(active.begin(), active.end(), [&](int a, int b) {
                    const double xa = edges[static_cast<size_t>(a)].at(middle), xb = edges[static_cast<size_t>(b)].at(middle);
                    return xa != xb ? xa < xb : a < b;
                });
                double crossing = to;
                for (size_t i = 0; i + 1 < active.size(); ++i) {
                    const Edge &a = edges[static_cast<size_t>(active[i])], &b = edges[static_cast<size_t>(active[i + 1])];
                    const double before = b.at(y) - a.at(y), after = b.at(to) - a.at(to);
                    if (before < -1e-9 || after < -1e-9) {
                        const double t = before / (before - after);
                        const double at = y + std::clamp(t, 0.0, 1.0) * (to - y);
                        if (at > y + 1e-7 && at < to - 1e-7)
                            crossing = std::min(crossing, at);
                    }
                }
                if (crossing >= to)
                    break;
                to = crossing;
            }
            next.clear();
            for (size_t i = 0; i + 1 < active.size(); i += 2)
                next.push_back({active[i], active[i + 1], y});
            for (const Piece &p : open) {
                const auto same = std::find_if(next.begin(), next.end(),
                                               [&](const Piece &n) { return n.left == p.left && n.right == p.right; });
                if (same != next.end())
                    same->from = p.from;
                else
                    close(p, y);
            }
            open.swap(next);
            y = to;
        }
    }
    for (const Piece &p : open)
        close(p, heights.back());
    return out;
}

ExtrusionSolid extrudeTrace(const ImageTrace &trace, const ExtrusionSettings &settings)
{
    ExtrusionSettings s = settings;
    clampExtrusion(s);
    ExtrusionSolid out;
    out.lines = extrudeLoops(trace.lines, s.depth, s.bevel, 0.0);
    out.fill = extrudeLoops(trace.fill, s.depth, s.bevel, trace.lines.isEmpty() ? 0.0 : kFillInset);
    if (s.stroke) // on the lines when there are any, as the script did
        out.stroke = extrudeStroke(trace.lines.isEmpty() ? trace.fill : trace.lines, s.strokeWidth, s.depth);
    return out;
}

} // namespace spatialae::assets

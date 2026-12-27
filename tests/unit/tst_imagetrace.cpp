// An image made 3D: tracing (assets::traceImage, a port of ImageTo3D.jsx),
// the solid the viewport draws, the settings' tag, and the script the Bridge
// makes the After Effects shape layer with.
#include "Assets/ImageExtrusion.h"
#include "Json.h"
#include "ShapeScript.h"
#include "Sync/AeEdits.h"

#include <QtCore/QElapsedTimer>
#include <QtCore/QJsonArray>
#include <QtCore/QJsonDocument>
#include <QtTest/QtTest>

#include <algorithm>
#include <cmath>
#include <numbers>

using namespace spatialae;
using namespace spatialae::assets;

namespace {

struct Pixel
{
    int r, g, b, a = 255;
};

// An image from a function of its pixels, reduced as the application does.
template<typename F> TraceImage picture(int w, int h, F color, int maxSize = kTraceMaxSize)
{
    std::vector<uint8_t> px(static_cast<size_t>(w) * static_cast<size_t>(h) * 4);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const Pixel p = color(x, y);
            uint8_t *to = px.data() + (static_cast<size_t>(y) * static_cast<size_t>(w) + static_cast<size_t>(x)) * 4;
            to[0] = uint8_t(p.r), to[1] = uint8_t(p.g), to[2] = uint8_t(p.b), to[3] = uint8_t(p.a);
        }
    return reduceForTrace(px.data(), w, h, w * 4, maxSize);
}

constexpr Pixel kClear{0, 0, 0, 0}, kYellow{250, 200, 40}, kInk{20, 20, 30}, kWhite{255, 255, 255};

bool in(int v, int lo, int hi)
{
    return v >= lo && v < hi;
}

double triangleArea(const std::vector<TracePoint> &t)
{
    double sum = 0.0;
    for (size_t i = 0; i + 2 < t.size(); i += 3)
        sum += std::abs((t[i + 1].x - t[i].x) * (t[i + 2].y - t[i].y) - (t[i + 2].x - t[i].x) * (t[i + 1].y - t[i].y)) / 2.0;
    return sum;
}

// The volume the triangles enclose; only right when they all face outwards.
double volume(const SolidMesh &m)
{
    double sum = 0.0;
    for (size_t i = 0; i + 2 < m.indices.size(); i += 3) {
        const SolidVertex &a = m.vertices[m.indices[i]], &b = m.vertices[m.indices[i + 1]], &c = m.vertices[m.indices[i + 2]];
        sum += (double(a.x) * (double(b.y) * c.z - double(b.z) * c.y) - double(a.y) * (double(b.x) * c.z - double(b.z) * c.x) +
                double(a.z) * (double(b.x) * c.y - double(b.y) * c.x)) / 6.0;
    }
    return sum;
}

TraceLoop box(double x0, double y0, double x1, double y1, bool hole = false)
{
    TraceLoop l{{x0, y0}, {x1, y0}, {x1, y1}, {x0, y1}};
    if (hole)
        std::reverse(l.begin(), l.end());
    return l;
}

ipc::Json jsonFrom(const QJsonObject &o)
{
    const QByteArray bytes = QJsonDocument(o).toJson(QJsonDocument::Compact);
    return ipc::parseJson(std::string_view(bytes.constData(), static_cast<size_t>(bytes.size()))).value.value();
}

} // namespace

class TestImageTrace : public QObject
{
    Q_OBJECT
private slots:
    void alphaMask();
    void backgroundColour();
    void linesAndFill();
    void holesAndTouchingCorners();
    void collinearPoints();
    void simplifiesClosedLoops();
    void dropsSpecks();
    void reducesLargeImages();
    void emptyAndBrokenImages();

    void triangles();
    void trianglesOfCrossingLoops();
    void solidIsClosed();
    void bevelTakesTheCornersOff();
    void strokeSurroundsTheShape();
    void isFastEnoughToDrag();

    void settingsTag();
    void tooMuchDetailIsRefused();
    void shapeForTheBridge();
    void scriptBuildsTheLayer();
    void scriptRefusesBadShapes();
    void scriptResults();
};

void TestImageTrace::alphaMask()
{
    // A 40 x 20 bar in a 100 x 60 clear image; half see-through counts from 128.
    const auto image = picture(100, 60, [](int x, int y) {
        if (in(x, 30, 70) && in(y, 20, 40))
            return kYellow;
        return in(x, 70, 75) && in(y, 20, 40) ? Pixel{250, 200, 40, 127} : kClear;
    });
    const ImageTrace t = traceImage(image);
    QCOMPARE(t.size, QSize(100, 60));
    QVERIFY(t.lines.isEmpty());
    QCOMPARE(t.fill.size(), 1);
    // From the image's centre, clockwise on screen from the top left.
    QCOMPARE(t.fill[0], (TraceLoop{{-20, -10}, {20, -10}, {20, 10}, {-20, 10}}));
    QVERIFY(std::abs(t.fillColor.x - 250.0 / 255.0) < 1e-9);
    QVERIFY(std::abs(t.fillColor.z - 40.0 / 255.0) < 1e-9);
}

void TestImageTrace::backgroundColour()
{
    // No alpha: what differs from the corner's colour by more than 45.
    const auto image = picture(80, 80, [](int x, int y) {
        if (in(x, 10, 40) && in(y, 10, 40))
            return Pixel{200, 60, 60};
        return in(x, 50, 70) && in(y, 50, 70) ? Pixel{240, 240, 241} : kWhite; // 44 away: background
    });
    const ImageTrace t = traceImage(image);
    QCOMPARE(t.fill.size(), 1);
    QCOMPARE(loopArea(t.fill[0]), 900.0);
    QVERIFY(std::abs(t.fillColor.x - 200.0 / 255.0) < 1e-9);
}

void TestImageTrace::linesAndFill()
{
    // A yellow square with a dark border.
    const auto color = [](int x, int y) {
        if (!in(x, 10, 90) || !in(y, 10, 90))
            return kClear;
        return in(x, 20, 80) && in(y, 20, 80) ? kYellow : kInk;
    };
    const ImageTrace t = traceImage(picture(100, 100, color));
    QCOMPARE(t.lines.size(), 2); // its outside and its inside
    QCOMPARE(t.fill.size(), 1);
    QCOMPARE(loopArea(t.fill[0]), 3600.0);
    QVERIFY(std::abs(triangleArea(triangulateEvenOdd(t.lines)) - (6400.0 - 3600.0)) < 1e-6);
    QVERIFY(std::abs(t.lineColor.x - 20.0 / 255.0) < 1e-9);
    QVERIFY(std::abs(t.fillColor.y - 200.0 / 255.0) < 1e-9); // the light part's alone
    // Turned off: one shape, in the light part's colour as the script had it.
    const ImageTrace one = traceImage(picture(100, 100, color), {1.2, false, kTraceDarkThreshold});
    QVERIFY(one.lines.isEmpty());
    QCOMPARE(one.fill.size(), 1);
    QCOMPARE(loopArea(one.fill[0]), 6400.0);
    // The threshold is on luminance.
    QVERIFY(traceImage(picture(100, 100, color), {1.2, true, 10}).lines.isEmpty());
    // All dark: no split, and the dark colour fills it.
    const ImageTrace ink = traceImage(picture(50, 50, [](int x, int) { return in(x, 10, 40) ? kInk : kClear; }));
    QVERIFY(ink.lines.isEmpty());
    QVERIFY(std::abs(ink.fillColor.x - 20.0 / 255.0) < 1e-9);
    // 15 dark pixels are not lines; 16 are.
    const auto dots = [](int n) {
        return traceImage(picture(60, 60, [n](int x, int y) {
            return y == 30 && in(x, 20, 20 + n) ? kInk : in(x, 5, 55) && in(y, 5, 55) ? kYellow : kClear;
        }));
    };
    QVERIFY(dots(15).lines.isEmpty());
    QCOMPARE(dots(16).lines.size(), 1);
}

void TestImageTrace::holesAndTouchingCorners()
{
    const auto ring = traceImage(picture(60, 60, [](int x, int y) {
        return in(x, 10, 50) && in(y, 10, 50) && !(in(x, 20, 40) && in(y, 20, 40)) ? kYellow : kClear;
    }));
    QCOMPARE(ring.fill.size(), 2);
    QCOMPARE(triangleArea(triangulateEvenOdd(ring.fill)), 1200.0);
    // Two squares that meet in a corner: all of both, however they are linked.
    const std::vector<uint8_t> mask{1, 1, 0, 0, 1, 1, 0, 0, 0, 0, 1, 1, 0, 0, 1, 1};
    const QList<TraceLoop> loops = traceMask(mask, 4, 4);
    QVERIFY(!loops.isEmpty());
    QCOMPARE(triangleArea(triangulateEvenOdd(loops)), 8.0);
}

void TestImageTrace::collinearPoints()
{
    const TraceLoop stairs{{0, 0}, {1, 0}, {2, 0}, {4, 0}, {4, 3}, {4, 5}, {0, 5}, {0, 1}};
    QCOMPARE(mergeCollinear(stairs), (TraceLoop{{0, 0}, {4, 0}, {4, 5}, {0, 5}}));
    QCOMPARE(mergeCollinear({{0, 0}, {1, 1}}).size(), 2); // nothing to do
}

void TestImageTrace::simplifiesClosedLoops()
{
    // A circle: every point left out is within the distance of what remains.
    TraceLoop circle;
    for (int i = 0; i < 200; ++i) {
        const double a = 2.0 * std::numbers::pi * i / 200.0;
        circle.append({100.0 * std::cos(a), 100.0 * std::sin(a)});
    }
    qsizetype last = circle.size() + 1;
    for (const double epsilon : {0.2, 1.2, 4.0}) {
        const TraceLoop s = simplifyClosed(circle, epsilon);
        QVERIFY(s.size() >= 3 && s.size() < last);
        last = s.size();
        for (const TracePoint &p : circle) {
            double nearest = 1e9;
            for (qsizetype i = 0; i < s.size(); ++i) {
                const TracePoint a = s[i], b = s[(i + 1) % s.size()];
                const double dx = b.x - a.x, dy = b.y - a.y;
                const double u = std::clamp(((p.x - a.x) * dx + (p.y - a.y) * dy) / (dx * dx + dy * dy), 0.0, 1.0);
                nearest = std::min(nearest, std::hypot(a.x + u * dx - p.x, a.y + u * dy - p.y));
            }
            QVERIFY2(nearest <= epsilon + 1e-9, qPrintable(QStringLiteral("%1 for %2").arg(nearest).arg(epsilon)));
        }
        for (const TracePoint &p : s)
            QVERIFY(circle.contains(p)); // only points left out, none moved
    }
    // Four points stay as they are.
    QCOMPARE(simplifyClosed(box(0, 0, 1, 1), 4.0).size(), 4);
}

void TestImageTrace::dropsSpecks()
{
    const auto image = picture(100, 100, [](int x, int y) {
        const bool speck = x == 5 && in(y, 5, 8);          // 3 square pixels
        const bool small = in(x, 90, 92) && in(y, 90, 92); // 4: kept
        return speck || small || (in(x, 20, 80) && in(y, 20, 80)) ? kYellow : kClear;
    });
    QCOMPARE(traceImage(image).fill.size(), 2);
}

void TestImageTrace::reducesLargeImages()
{
    const auto image = picture(1000, 500, [](int x, int y) { return in(x, 250, 750) && in(y, 125, 375) ? kYellow : kClear; });
    QCOMPARE(image.width, 320);
    QCOMPARE(image.height, 160);
    const ImageTrace t = traceImage(image);
    QCOMPARE(t.size, QSize(1000, 500));
    QCOMPARE(t.fill.size(), 1);
    QCOMPARE(t.fill[0], (TraceLoop{{-250, -125}, {250, -125}, {250, 125}, {-250, 125}})); // in the image's own pixels
    QCOMPARE(picture(200, 100, [](int, int) { return kYellow; }).width, 200); // small ones as they are
    // Extreme shapes keep at least a pixel.
    QCOMPARE(picture(4000, 2, [](int, int) { return kYellow; }).height, 1);
}

void TestImageTrace::emptyAndBrokenImages()
{
    QVERIFY(traceImage({}).isEmpty());
    QVERIFY(!reduceForTrace(nullptr, 10, 10, 40).isValid());
    TraceImage wrong;
    wrong.width = wrong.height = 10;
    wrong.original = {10, 10};
    wrong.rgba.resize(7);
    QVERIFY(traceImage(wrong).isEmpty());
    const ImageTrace clear = traceImage(picture(20, 20, [](int, int) { return kClear; }));
    QVERIFY(clear.isEmpty());
    QVERIFY(!whyNotExtrudable(clear).isEmpty());
    QVERIFY(traceImage(picture(20, 20, [](int, int) { return kWhite; })).isEmpty()); // all background
    QCOMPARE(traceImage(picture(1, 1, [](int, int) { return Pixel{9, 9, 9, 200}; })).fill.size(), 0);
}

void TestImageTrace::triangles()
{
    // Nested: a square, a hole in it, an island in the hole.
    const QList<TraceLoop> nested{box(0, 0, 100, 100), box(20, 20, 80, 80, true), box(40, 40, 60, 60)};
    QVERIFY(std::abs(triangleArea(triangulateEvenOdd(nested)) - (10000.0 - 3600.0 + 400.0)) < 1e-6);
    // Slanted and concave: a star.
    TraceLoop star;
    for (int i = 0; i < 10; ++i) {
        const double a = std::numbers::pi * i / 5.0, r = i % 2 ? 40.0 : 100.0;
        star.append({r * std::sin(a), -r * std::cos(a)});
    }
    QVERIFY(std::abs(triangleArea(triangulateEvenOdd({star})) - loopArea(star)) < 1e-6);
    // About as many triangles as points.
    QVERIFY(triangulateEvenOdd({star}).size() / 3 <= 24);
    QVERIFY(triangulateEvenOdd({}).empty());
    QVERIFY(triangulateEvenOdd({{{0, 0}, {5, 5}, {10, 10}}}).empty()); // flat
}

void TestImageTrace::trianglesOfCrossingLoops()
{
    // A bow tie: two triangles of 2500. Two overlapping squares: their
    // overlap is outside (even-odd).
    QVERIFY(std::abs(triangleArea(triangulateEvenOdd({{{0, 0}, {100, 100}, {100, 0}, {0, 100}}})) - 5000.0) < 1e-3);
    QVERIFY(std::abs(triangleArea(triangulateEvenOdd({box(0, 0, 10, 10), box(5, 5, 15, 15)})) - 150.0) < 1e-6);
}

void TestImageTrace::solidIsClosed()
{
    ImageTrace t;
    t.fill = {box(-50, -30, 50, 30), box(-20, -10, 20, 10, true)};
    ExtrusionSettings s;
    s.depth = 40.0;
    s.bevel = 0.0;
    const SolidMesh m = extrudeTrace(t, s).fill;
    const double area = 6000.0 - 800.0;
    QVERIFY2(std::abs(volume(m) - area * 40.0) < 1.0, qPrintable(QString::number(volume(m))));
    for (size_t i = 0; i + 2 < m.indices.size(); i += 3) { // every face the way its normals point
        const SolidVertex &a = m.vertices[m.indices[i]], &b = m.vertices[m.indices[i + 1]], &c = m.vertices[m.indices[i + 2]];
        const math::Vec3 u{double(b.x - a.x), double(b.y - a.y), double(b.z - a.z)};
        const math::Vec3 v{double(c.x - a.x), double(c.y - a.y), double(c.z - a.z)};
        QVERIFY(u.cross(v).dot({double(a.nx), double(a.ny), double(a.nz)}) > 0.0);
    }
    for (const SolidVertex &v : m.vertices) {
        QVERIFY(v.z >= 0.0f && v.z <= 40.0f);
        QVERIFY(std::abs(std::sqrt(v.nx * v.nx + v.ny * v.ny + v.nz * v.nz) - 1.0f) < 1e-4f);
    }
}

void TestImageTrace::bevelTakesTheCornersOff()
{
    ImageTrace t;
    t.fill = {box(-50, -50, 50, 50)};
    ExtrusionSettings s;
    s.depth = 30.0;
    s.bevel = 5.0;
    const SolidMesh m = extrudeTrace(t, s).fill;
    // Two frustums of height 5 from 90 x 90 to 100 x 100, and the middle.
    const double frustum = 5.0 / 3.0 * (8100.0 + 10000.0 + 9000.0);
    QVERIFY2(std::abs(volume(m) - (2.0 * frustum + 20.0 * 10000.0)) < 5.0, qPrintable(QString::number(volume(m))));
    float front = 0.0f;
    for (const SolidVertex &v : m.vertices)
        if (v.z == 0.0f)
            front = std::max(front, std::abs(v.x));
    QCOMPARE(front, 45.0f);
    // Never past the middle of a thin solid.
    s.depth = 5.0;
    s.bevel = 10.0;
    for (const SolidVertex &v : extrudeTrace(t, s).fill.vertices)
        QVERIFY(v.z >= 0.0f && v.z <= 5.0f && std::isfinite(v.x));
}

void TestImageTrace::strokeSurroundsTheShape()
{
    ImageTrace t;
    t.fill = {box(-50, -50, 50, 50)};
    ExtrusionSettings s;
    QVERIFY(extrudeTrace(t, s).stroke.isEmpty());
    s.stroke = true;
    s.strokeWidth = 8.0;
    float far = 0.0f;
    for (const SolidVertex &v : extrudeTrace(t, s).stroke.vertices)
        far = std::max(far, std::abs(v.x));
    QVERIFY(std::abs(far - 54.0f) < 0.3f);
}

void TestImageTrace::isFastEnoughToDrag()
{
    // A busy picture at full trace size: what a drag of Simplify costs.
    const auto image = picture(320, 320, [](int x, int y) {
        const double d = std::sin(x * 0.11) + std::cos(y * 0.13) + std::sin((x + y) * 0.05);
        return d > 0.5 ? kYellow : d > 0.1 ? kInk : kClear;
    });
    QElapsedTimer clock;
    clock.start();
    const ImageTrace t = traceImage(image);
    const double traced = clock.nsecsElapsed() / 1e6;
    clock.restart();
    ExtrusionSettings s;
    s.stroke = true;
    const ExtrusionSolid solid = extrudeTrace(t, s);
    const double made = clock.nsecsElapsed() / 1e6;
    qInfo("%lld shapes, %lld points: traced in %.1f ms, made solid in %.1f ms (%zu vertices)",
          static_cast<long long>(t.loopCount()), static_cast<long long>(t.pointCount()), traced, made,
          solid.fill.vertices.size() + solid.lines.vertices.size() + solid.stroke.vertices.size());
    QVERIFY(!solid.fill.isEmpty() && !solid.lines.isEmpty());
}

void TestImageTrace::settingsTag()
{
    ExtrusionSettings s;
    s.image = QStringLiteral("C:\\art\\\u05dc\u05d5\u05d2\u05d5 \"1\".png");
    s.sourceLayer = 1234;
    s.depth = 55.5;
    s.stroke = true;
    s.spin = -36.0;
    const QStringList flags = withExtrusionTag({QStringLiteral("native"), extrusionTag({})}, s);
    QCOMPARE(flags.size(), 2); // replaced, not added
    const auto back = extrusionFromTags(flags);
    QVERIFY(back.has_value());
    QCOMPARE(*back, s);
    QVERIFY(!extrusionFromTags({QStringLiteral("native")}));
    QVERIFY(!extrusionFromTags({QStringLiteral("spatialae:image3d={broken")}));
    // Out of range values are brought in.
    const auto odd = extrusionFromTags({QStringLiteral("spatialae:image3d={\"image\":\"a.png\",\"depth\":1e9,\"bevel\":-3,\"simplify\":\"x\"}")});
    QVERIFY(odd.has_value());
    QCOMPARE(odd->depth, 150.0);
    QCOMPARE(odd->bevel, 0.0);
    QCOMPARE(odd->simplify, 1.2);
}

void TestImageTrace::tooMuchDetailIsRefused()
{
    ImageTrace t;
    for (int i = 0; i < kExtrusionMaxLoops; ++i)
        t.fill.append(box(i * 10, 0, i * 10 + 5, 5));
    QCOMPARE(whyNotExtrudable(t), QString());
    t.fill.append(box(0, 20, 5, 25));
    QVERIFY(whyNotExtrudable(t).contains(QStringLiteral("too much detail")));
}

void TestImageTrace::shapeForTheBridge()
{
    ImageTrace t;
    t.fill = {{{-10.123456, 0}, {10, 0}, {0, 10}}};
    t.lines = {box(-20, -20, 20, 20)};
    t.fillColor = {0.98765, 0.5, 0.0};
    ExtrusionSettings s;
    s.stroke = true;
    const QJsonObject o = sync::aeExtrusionShape(t, s);
    const QJsonArray groups = o.value(QStringLiteral("groups")).toArray();
    QCOMPARE(groups.size(), 2);
    QCOMPARE(groups[0].toObject().value(QStringLiteral("name")).toString(), QStringLiteral("Stroke / Outline")); // on top
    QCOMPARE(groups[1].toObject().value(QStringLiteral("name")).toString(), QStringLiteral("Fill"));
    QCOMPARE(groups[1].toObject().value(QStringLiteral("color")).toArray()[0].toDouble(), 0.988);
    QCOMPARE(groups[1].toObject().value(QStringLiteral("paths")).toArray()[0].toArray(), (QJsonArray{-10.12, 0, 10, 0, 0, 10}));
    QCOMPARE(o.value(QStringLiteral("strokeWidth")).toDouble(), 4.0);
    s.stroke = false;
    QVERIFY(!sync::aeExtrusionShape(t, s).contains(QStringLiteral("strokeWidth")));
}

void TestImageTrace::scriptBuildsTheLayer()
{
    ImageTrace t;
    t.fill = {box(-5, -5, 5, 5)};
    t.lines = {box(-9, -9, 9, 9)};
    ExtrusionSettings s;
    s.depth = 42.0;
    s.spin = 36.0;
    // A name that tries to leave its quotes, and one outside ASCII.
    const std::string name = "a\"); alert('x'); //\n \xd7\x90 \xf0\x9f\x98\x80";
    const bridge::ShapeScript made = bridge::buildShapeScript(jsonFrom(sync::aeExtrusionShape(t, s)), name, 77, 12);
    QCOMPARE(made.error, std::string());
    QCOMPARE(made.depth, 42.0);
    const QString script = QString::fromStdString(made.script);
    for (const QChar c : script)
        QVERIFY(c.unicode() < 0x80);
    QVERIFY(!script.contains(QStringLiteral("alert(")));
    QVERIFY(script.contains(QStringLiteral("name:\"a\\u0022\\u0029\\u003B alert\\u0028")));
    QVERIFY(script.contains(QStringLiteral("\\u05D0 \\uD83D\\uDE00\"")));
    QVERIFY(script.contains(QStringLiteral("comp:77,above:12")));
    QVERIFY(script.contains(QStringLiteral("depth:42,bevel:2,spin:36,stroke:0,ownRotationY:false")));
    // Exactly what was asked for, and never the renderer that crashed.
    for (const char *part :
         {"\"ADBE Advanced 3D\"", "ADBE Root Vectors Group", "ADBE Vector Group", "\"ADBE Vector Fill Rule\").setValue(2)",
          "\"ADBE Vector Stroke Line Join\").setValue(2)", "\"Extrusion Depth\"", "\"Bevel Depth\"", "\"Spin Speed (deg/sec)\"",
          "[0, 0, Math.max(1, effect(\"Extrusion Depth\")(\"Slider\")) / 2];",
          "time * effect(\"Spin Speed (deg/sec)\")(\"Slider\");", "'Math.max(1, effect(\"Extrusion Depth\")(\"Slider\"));'",
          "\"ADBE Bevel Style\").setValue(2)", "'effect(\"Bevel Depth\")(\"Slider\");'", "layer.moveBefore(image)"})
        QVERIFY2(script.contains(QLatin1String(part)), part);
    QVERIFY(!script.contains(QStringLiteral("Picasso")));
    // With a Y Rotation of its own, the expression the Bridge writes under.
    QJsonObject turned = sync::aeExtrusionShape(t, s);
    turned.insert(QStringLiteral("ownRotationY"), true);
    const std::string own = bridge::buildShapeScript(jsonFrom(turned), name, 77, 12).script;
    QVERIFY(own.find("ownRotationY:true") != std::string::npos);
    QVERIFY(own.find("(data.ownRotationY ? \"value + \" : \"\") + 'time * effect(\"Spin Speed (deg/sec)\")(\"Slider\");'") != std::string::npos);
    QCOMPARE(std::string(bridge::kSpinOnOwnRotation), std::string("value + time * effect(\"Spin Speed (deg/sec)\")(\"Slider\");"));
}

void TestImageTrace::scriptRefusesBadShapes()
{
    ImageTrace t;
    t.fill = {box(-5, -5, 5, 5)};
    const QJsonObject good = sync::aeExtrusionShape(t, {});
    QVERIFY(bridge::buildShapeScript(jsonFrom(good), "x", 1, 0).error.empty());
    const auto refused = [&](const QString &key, const QJsonValue &v) {
        QJsonObject o = good;
        o.insert(key, v);
        const bridge::ShapeScript s = bridge::buildShapeScript(jsonFrom(o), "x", 1, 0);
        return !s.error.empty() && s.script.empty();
    };
    QVERIFY(refused(QStringLiteral("depth"), QStringLiteral("1; app.quit()")));
    QVERIFY(refused(QStringLiteral("depth"), 1e12));
    QVERIFY(refused(QStringLiteral("spin"), QJsonValue::Null));
    QVERIFY(refused(QStringLiteral("groups"), QJsonArray{}));
    QVERIFY(refused(QStringLiteral("strokeWidth"), 0));
    QVERIFY(refused(QStringLiteral("ownRotationY"), 1));
    const auto path = [&](const QJsonArray &p) {
        QJsonObject g = good.value(QStringLiteral("groups")).toArray()[0].toObject();
        g.insert(QStringLiteral("paths"), QJsonArray{p});
        return refused(QStringLiteral("groups"), QJsonArray{g});
    };
    QVERIFY(path({1, 2, 3, 4}));
    QVERIFY(path({1, 2, 3, 4, 5, 6, 7}));
    QVERIFY(path({1, 2, 3, 4, 5, QStringLiteral("6")}));
    QVERIFY(!bridge::buildShapeScript(jsonFrom(good), "\xff\xfe", 1, 0).error.empty());
    QVERIFY(!bridge::buildShapeScript(ipc::Json(), "x", 1, 0).error.empty());
}

void TestImageTrace::scriptResults()
{
    QCOMPARE(bridge::readShapeScriptResult("OK:91").layerId, 91);
    QCOMPARE(bridge::readShapeScriptResult("ERROR:no").error, std::string("no"));
    for (const char *odd : {"", "OK:", "OK:12x", "OK:-4", "undefined"})
        QVERIFY(!bridge::readShapeScriptResult(odd).error.empty());
}

QTEST_APPLESS_MAIN(TestImageTrace)
#include "tst_imagetrace.moc"

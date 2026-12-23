// Camera paths (camera/CameraPath): timing, eases, tangents, presets and
// JSON. The previewed movement is sampled from the same keys a commit
// writes, so these check the keys themselves.

#include "Camera/CameraPath.h"
#include "Camera/CameraSetup.h"

#include <QtTest/QtTest>

#include <cmath>

using namespace spatialae;
using namespace spatialae::camera;
using math::Vec3;

namespace {

constexpr double kFrame = 1.0 / 25.0;

CameraPath line(double duration = 4.0)
{
    CameraPath p;
    p.id = QStringLiteral("p1");
    p.name = QStringLiteral("Line");
    p.duration = duration;
    p.start = 1.0;
    for (int i = 0; i < 3; ++i) {
        PathPoint pt;
        pt.position = {1000.0 * i, 0, 0};
        p.points.append(pt);
    }
    p.target = {1000, 0, 2000};
    return p;
}

double speedAt(const PathKeys &k, double t, double dt = 1e-4)
{
    return (samplePath(k, t + dt).position - samplePath(k, t - dt).position).length() / (2 * dt);
}

PresetStart start()
{
    return {Vec3{960, 540, -2000}, Vec3{960, 540, 0}, 2000.0, 0.0, 4.0};
}

} // namespace

class TstCameraPath : public QObject
{
    Q_OBJECT

private slots:
    void keysPassThroughThePointsOnFrames()
    {
        const CameraPath p = line();
        const PathKeys k = pathKeys(p, kFrame, 2000);
        QCOMPARE(k.position.size(), 3);
        QCOMPARE(k.start(), 1.0);
        QVERIFY(std::abs(k.end() - 5.0) < 1e-9);
        for (const anim::Keyframe &key : k.position) {
            const double frames = key.time / kFrame;
            QVERIFY(std::abs(frames - std::round(frames)) < 1e-9);
            QVERIFY(fuzzyEqual(samplePath(k, key.time).position,
                               Vec3{key.value.v[0], key.value.v[1], key.value.v[2]}, 1e-6));
        }
        // Clamped outside the path.
        QVERIFY(fuzzyEqual(samplePath(k, 0.0).position, Vec3{0, 0, 0}));
        QVERIFY(fuzzyEqual(samplePath(k, 9.0).position, Vec3{2000, 0, 0}, 1e-9));
        QCOMPARE(samplePath(k, 2.0).zoom, 2000.0);
    }

    void constantSpeedWithEasedEnds()
    {
        CameraPath p = line();
        const PathKeys k = pathKeys(p, 0.0, 2000);
        // Eased: at rest at both ends.
        QVERIFY(speedAt(k, k.start() + 1e-3) < 30.0);
        QVERIFY(speedAt(k, k.end() - 1e-3) < 30.0);
        // Cruise: the same speed around the middle key, and never faster.
        const double v = speedAt(k, k.position[1].time);
        double fastest = 0.0;
        for (double t = k.start() + 0.01; t < k.end() - 0.01; t += 0.01)
            fastest = std::max(fastest, speedAt(k, t));
        QVERIFY2(fastest <= v * 1.001, qPrintable(QStringLiteral("%1 > %2").arg(fastest).arg(v)));
        // Four points: the middle segment is cruise throughout.
        CameraPath four = line();
        four.points.append(four.points.back());
        four.points.back().position = {3000, 0, 0};
        const PathKeys k4 = pathKeys(four, 0.0, 2000);
        const double v4 = speedAt(k4, k4.position[1].time);
        for (double t = k4.position[1].time; t <= k4.position[2].time; t += 0.05)
            QVERIFY2(std::abs(speedAt(k4, t) - v4) < v4 * 1e-3, qPrintable(QString::number(speedAt(k4, t))));
        double fastest4 = 0.0;
        for (double t = k4.start() + 0.01; t < k4.end() - 0.01; t += 0.01)
            fastest4 = std::max(fastest4, speedAt(k4, t));
        QVERIFY(fastest4 <= v4 * 1.001);

        // No ease: constant speed from start to end.
        p.easeIn = p.easeOut = 0.0;
        const PathKeys flat = pathKeys(p, 0.0, 2000);
        for (double t = flat.start() + 0.05; t < flat.end() - 0.05; t += 0.25)
            QVERIFY(std::abs(speedAt(flat, t) - 500.0) < 0.5);
    }

    void manualTiming()
    {
        CameraPath p = line();
        p.timing = PathTiming::Manual;
        p.points[1].time = 0.6;
        p.points[2].time = 3.0;
        const QList<double> times = pathPointTimes(p, kFrame);
        QCOMPARE(times.size(), 3);
        QVERIFY(std::abs(times[1] - 1.6) < 1e-9);
        QVERIFY(std::abs(times[2] - 4.0) < 1e-9);
        QCOMPARE(p.end(), 4.0);
        // Times that do not increase are pushed a frame apart.
        p.points[2].time = 0.2;
        const QList<double> pushed = pathPointTimes(p, kFrame);
        QVERIFY(std::abs(pushed[2] - (pushed[1] + kFrame)) < 1e-9);
    }

    void tangents()
    {
        CameraPath p = line();
        p.points[1].position = {1000, -500, 0};
        auto [in, out] = resolvedTangents(p, 1);
        QVERIFY(std::abs(in.y) < 1e-9 && std::abs(out.y) < 1e-9); // along prev -> next
        QVERIFY(in.x < 0 && out.x > 0);
        QVERIFY(resolvedTangents(p, 0).first.length() == 0.0);
        p.points[1].tangents = PathTangents::Corner;
        QCOMPARE(resolvedTangents(p, 1).second.length(), 0.0);
        p.points[1].tangents = PathTangents::Manual;
        p.points[1].outTangent = {0, 0, 300};
        QCOMPARE(resolvedTangents(p, 1).second, (Vec3{0, 0, 300}));
        // The path bends through the manual handle.
        const PathKeys k = pathKeys(p, 0.0, 2000);
        QCOMPARE(k.position[1].outTangent, (Vec3{0, 0, 300}));
        const QList<Vec3> poly = pathPolyline(k, 16);
        QCOMPARE(poly.size(), 33);
        QVERIFY(std::any_of(poly.cbegin(), poly.cend(), [](const Vec3 &v) { return v.z > 50; }));
    }

    void aims()
    {
        CameraPath p = line();
        PathKeys k = pathKeys(p, 0.0, 2000);
        for (double t = k.start(); t <= k.end(); t += 0.5)
            QVERIFY(fuzzyEqual(samplePath(k, t).pointOfInterest, p.target, 1e-6));
        p.aim = PathAim::AlongPath;
        p.lookAhead = 400;
        k = pathKeys(p, 0.0, 2000);
        const PathPose mid = samplePath(k, k.position[1].time);
        QVERIFY(fuzzyEqual(mid.pointOfInterest - mid.position, Vec3{400, 0, 0}, 1e-6));
    }

    void orbitPreset()
    {
        const CameraPath p = makePresetPath(PathPreset::Orbit, start(), 90.0);
        QCOMPARE(p.points.size(), 3); // two 45 degree arcs
        const PathKeys k = pathKeys(p, kFrame, 2000);
        for (double t = k.start(); t <= k.end(); t += 0.05) {
            const PathPose pose = samplePath(k, t);
            const double r = std::hypot(pose.position.x - 960, pose.position.z);
            QVERIFY2(std::abs(r - 2000.0) < 2.0, qPrintable(QString::number(r)));
            QVERIFY(std::abs(pose.position.y - 540) < 1e-9);
            QVERIFY(fuzzyEqual(pose.pointOfInterest, Vec3{960, 540, 0}, 1e-6));
        }
        QVERIFY(samplePath(k, 0.5).position.x > 960); // positive: to the camera's right
        QVERIFY(fuzzyEqual(samplePath(k, k.end()).position, Vec3{2960, 540, 0}, 1e-6));
    }

    void dollyZoomKeepsTheTargetSize()
    {
        const CameraPath p = makePresetPath(PathPreset::DollyZoom, start(), 1000.0);
        QVERIFY(p.animateZoom);
        const PathKeys k = pathKeys(p, kFrame, 2000);
        QCOMPARE(k.zoom.size(), 2);
        for (double t = k.start(); t <= k.end(); t += 0.1) {
            const PathPose pose = samplePath(k, t);
            const double d = (pose.pointOfInterest - pose.position).length();
            QVERIFY2(std::abs(pose.zoom / d - 1.0) < 1e-6, qPrintable(QString::number(pose.zoom / d)));
        }
        QVERIFY(std::abs(samplePath(k, k.end()).zoom - 1000.0) < 1e-6);
    }

    void otherPresets()
    {
        for (const PathPreset preset : kPathPresets) {
            const double amount = pathPresetDefaultAmount(preset, start());
            const CameraPath p = makePresetPath(preset, start(), amount);
            QVERIFY2(p.points.size() >= 2, qPrintable(pathPresetId(preset)));
            QCOMPARE(pathPresetFromId(pathPresetId(preset)), std::optional<PathPreset>(preset));
            QVERIFY(fuzzyEqual(p.points.front().position, start().camera));
            const PathKeys k = pathKeys(p, kFrame, 2000);
            QVERIFY(std::abs(k.end() - 4.0) < 1e-9);
            for (double t = 0; t <= 4.0; t += 0.1)
                QVERIFY(samplePath(k, t).position.isFinite() && samplePath(k, t).pointOfInterest.isFinite());
        }
        // Truck: the view direction does not change.
        const PathKeys truck = pathKeys(makePresetPath(PathPreset::Truck, start(), 500), kFrame, 2000);
        for (double t = 0; t <= 4.0; t += 0.25) {
            const PathPose pose = samplePath(truck, t);
            QVERIFY(fuzzyEqual(pose.pointOfInterest - pose.position, Vec3{0, 0, 2000}, 1e-6));
        }
        QVERIFY(fuzzyEqual(samplePath(truck, 4).position, Vec3{1460, 540, -2000}, 1e-6));
        // Pedestal up: AE's -Y.
        QVERIFY(samplePath(pathKeys(makePresetPath(PathPreset::Pedestal, start(), 300), kFrame, 2000), 4)
                    .position.y < 540 - 299);
        // Dolly in stops short of the target.
        const CameraPath dolly = makePresetPath(PathPreset::DollyIn, start(), 99999);
        QVERIFY(dolly.points.back().position.z < 0);
    }

    void json()
    {
        // A path is a rig in Path mode; it keeps its points through JSON.
        CameraSetup s;
        CameraPath p = makePresetPath(PathPreset::Spiral, start(), 600);
        p.points[2].tangents = PathTangents::Corner;
        p.animateRoll = true;
        p.points[1].roll = 15;
        CameraRig r;
        r.id = QStringLiteral("abc");
        r.name = QStringLiteral("Spiral 1");
        r.mode = RigMode::Path;
        p.id = r.id;
        p.name = r.name;
        r.path = p;
        s.rigs << r;
        const CameraSetupParse back = cameraSetupFromJson(cameraSetupToJson(s));
        QVERIFY2(back.problems.isEmpty(), qPrintable(back.problems.join(QStringLiteral("; "))));
        QCOMPARE(back.setup.rigs.size(), 1);
        QCOMPARE(back.setup.rigs.front().path, p);
        QVERIFY(back.setup.path(QStringLiteral("abc")));

        // A path that cannot be read leaves a Free rig, and says so.
        QJsonObject bad = cameraSetupToJson(s);
        QJsonArray rigs = bad.value(QStringLiteral("rigs")).toArray();
        QJsonObject rig = rigs[0].toObject();
        QJsonObject path = rig.value(QStringLiteral("path")).toObject();
        QJsonArray points = path.value(QStringLiteral("points")).toArray();
        QJsonObject pt = points[0].toObject();
        pt.insert(QStringLiteral("position"), QJsonArray{1, 2});
        points[0] = pt;
        path.insert(QStringLiteral("points"), points);
        rig.insert(QStringLiteral("path"), path);
        rigs[0] = rig;
        bad.insert(QStringLiteral("rigs"), rigs);
        const CameraSetupParse refused = cameraSetupFromJson(bad);
        QCOMPARE(refused.setup.rigs.size(), 1);
        QCOMPARE(refused.setup.rigs.front().mode, RigMode::Free);
        QVERIFY(!refused.setup.path(QStringLiteral("abc")));
        QCOMPARE(refused.problems.size(), 2); // the path, and the mode
    }

    void presetSpansStayInTheComp()
    {
        double start = 2.0, duration = 5.0;
        fitPathSpan(10.0, start, duration); // fits: unchanged
        QCOMPARE(start, 2.0);
        QCOMPARE(duration, 5.0);
        start = 8.0;
        duration = 5.0;
        fitPathSpan(10.0, start, duration); // ends at the comp's end
        QCOMPARE(start, 8.0);
        QCOMPARE(duration, 2.0);
        start = 9.5;
        duration = 5.0;
        fitPathSpan(10.0, start, duration); // under a second left: starts earlier
        QCOMPARE(start, 5.0);
        QCOMPARE(duration, 5.0);
        start = 1.0;
        duration = 30.0;
        fitPathSpan(10.0, start, duration); // never longer than the comp
        QCOMPARE(start, 1.0);
        QCOMPARE(duration, 9.0);
        start = 8.0;
        duration = 5.0;
        fitPathSpan(0.0, start, duration); // no comp duration: as asked
        QCOMPARE(start, 8.0);
        QCOMPARE(duration, 5.0);
    }

    void version1PathsBecomePathRigs()
    {
        // Version 1 kept paths in a list of their own.
        CameraPath p = makePresetPath(PathPreset::Orbit, start(), 90);
        p.id = QStringLiteral("old");
        p.name = QStringLiteral("Old Orbit");
        const QJsonObject v1{{QStringLiteral("version"), 1},
                             {QStringLiteral("rigs"), QJsonArray{}},
                             {QStringLiteral("bookmarks"), QJsonArray{}},
                             {QStringLiteral("paths"), QJsonArray{cameraPathToJson(p)}}};
        const CameraSetupParse back = cameraSetupFromJson(v1);
        QVERIFY2(back.problems.isEmpty(), qPrintable(back.problems.join(QStringLiteral("; "))));
        QCOMPARE(back.setup.rigs.size(), 1);
        const CameraRig &r = back.setup.rigs.front();
        QCOMPARE(r.id, QStringLiteral("old"));
        QCOMPARE(r.name, QStringLiteral("Old Orbit"));
        QCOMPARE(r.mode, RigMode::Path);
        QCOMPARE(r.path, p);
        // Written back as the current version: no "paths" list.
        const QJsonObject v2 = cameraSetupToJson(back.setup);
        QCOMPARE(v2.value(QStringLiteral("version")).toInt(), kCameraSetupVersion);
        QVERIFY(!v2.contains(QStringLiteral("paths")));
        QCOMPARE(cameraSetupFromJson(v2).setup, back.setup);
    }
};

QTEST_GUILESS_MAIN(TstCameraPath)
#include "tst_camerapath.moc"

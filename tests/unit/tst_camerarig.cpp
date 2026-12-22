// Camera rigs: pose math per mode, placing and mode changes that keep the
// view, navigation, targets that follow layers, ranges, and saving.

#include "Camera/CameraRig.h"
#include "Camera/CameraSetup.h"
#include "Scene/SceneData.h"

#include <QtCore/QJsonArray>
#include <QtTest/QTest>

#include <cmath>

using namespace spatialae;
using namespace spatialae::camera;
using math::Quat;
using math::Vec3;

namespace {

constexpr double kEps = 1e-6;

bool near(const Vec3 &a, const Vec3 &b, double eps = kEps)
{
    return (a - b).length() <= eps * std::max(1.0, b.length());
}

// Same rotation (q and -q are the same).
bool sameRotation(const Quat &a, const Quat &b, double eps = 1e-7)
{
    const double dot = a.w * b.w + a.x * b.x + a.y * b.y + a.z * b.z;
    return std::abs(std::abs(dot) - 1.0) <= eps;
}

Vec3 forwardOf(const Quat &q)
{
    return q.rotate({0, 0, -1});
}

// A scene with one layer (AE id 42) whose anchor point is at `at`.
scene::SceneData sceneWithLayer(const Vec3 &at)
{
    scene::SceneData s;
    const auto r = s.createObject(scene::ObjectType::Layer, QStringLiteral("Card"));
    math::Transform t;
    t.position = at;
    t.pivot = {50, 25, 0};
    s.setLocalTransform(r.id, t);
    scene::SyncInfo sync;
    sync.hostLayerId = 42;
    s.setSyncInfo(r.id, sync);
    return s;
}

CameraRig rigOf(RigMode mode)
{
    CameraRig r;
    r.id = QStringLiteral("r1");
    r.name = QStringLiteral("Rig 1");
    r.mode = mode;
    return r;
}

} // namespace

class TestCameraRig : public QObject
{
    Q_OBJECT

private slots:
    void anglesConventions()
    {
        // 0 looks down -Z (AE's default camera); pan +90 turns left (to -X);
        // tilt +30 looks up.
        QVERIFY(near(forwardFromAngles(0, 0), {0, 0, -1}));
        QVERIFY(near(forwardFromAngles(90, 0), {-1, 0, 0}));
        QVERIFY(forwardFromAngles(0, 30).y > 0.49);
        // Positive roll leans the camera's up to the left (image turns clockwise).
        QVERIFY(rotationFromAngles(0, 0, 10).rotate({0, 1, 0}).x < 0.0);
        // Round trips.
        for (const double pan : {-170.0, -45.0, 0.0, 30.0, 135.0})
            for (const double tilt : {-80.0, -10.0, 0.0, 45.0, 89.0})
                for (const double roll : {-120.0, 0.0, 15.0}) {
                    const Angles a = anglesFromRotation(rotationFromAngles(pan, tilt, roll));
                    QVERIFY2(std::abs(a.pan - pan) < 1e-6 && std::abs(a.tilt - tilt) < 1e-6 &&
                                 std::abs(a.roll - roll) < 1e-6,
                             qPrintable(QStringLiteral("%1 %2 %3").arg(pan).arg(tilt).arg(roll)));
                }
        QVERIFY(!anglesFromForward({0, 0, 0}).has_value());
    }

    void orbitPose()
    {
        CameraRig r = rigOf(RigMode::Orbit);
        r.distance = 1000;
        const Vec3 target{100, 50, -20};
        RigPose p = rigPose(r, target);
        QVERIFY(near(p.position, target + Vec3{0, 0, 1000}));
        QVERIFY(near(forwardOf(p.rotation), {0, 0, -1}));
        QVERIFY(p.aimed);
        // Above the target, looking down at it.
        r.elevation = 30;
        p = rigPose(r, target);
        QVERIFY(std::abs(p.position.y - (50 + 500)) < 1e-6);
        QVERIFY(near(forwardOf(p.rotation), (target - p.position).normalized()));
        QVERIFY(std::abs((p.position - target).length() - 1000) < 1e-6);
        // Azimuth 90: at +X looking towards -X.
        r.elevation = 0;
        r.azimuth = 90;
        p = rigPose(r, target);
        QVERIFY(near(p.position, target + Vec3{1000, 0, 0}));
        // Roll turns the view, not the place.
        r.roll = 25;
        QVERIFY(near(rigPose(r, target).position, p.position));
        QVERIFY(near(forwardOf(rigPose(r, target).rotation), forwardOf(p.rotation)));
    }

    void advancedPose()
    {
        CameraRig a = rigOf(RigMode::Advanced);
        CameraRig o = rigOf(RigMode::Orbit);
        a.azimuth = o.azimuth = 40;
        a.elevation = o.elevation = 20;
        a.distance = o.distance = 800;
        const Vec3 target{10, 20, 30};
        // No offsets: the Orbit camera.
        QVERIFY(near(rigPose(a, target).position, rigPose(o, target).position));
        QVERIFY(sameRotation(rigPose(a, target).rotation, rigPose(o, target).rotation));
        QVERIFY(rigPose(a, target).aimed);
        // Truck moves the camera to the boom's right, keeping its direction.
        a.truck = 200;
        const RigPose t = rigPose(a, target);
        const Vec3 right = rigPose(o, target).rotation.rotate({1, 0, 0});
        QVERIFY(near(t.position, rigPose(o, target).position + right * 200));
        QVERIFY(sameRotation(t.rotation, rigPose(o, target).rotation));
        QVERIFY(!t.aimed);
        // The head turns the view, not the place.
        a.truck = 0;
        a.headPan = 15;
        a.headTilt = -10;
        const RigPose h = rigPose(a, target);
        QVERIFY(near(h.position, rigPose(o, target).position));
        QVERIFY(!near(forwardOf(h.rotation), forwardOf(rigPose(o, target).rotation), 1e-3));
    }

    void freePoseAndLookAt()
    {
        CameraRig f = rigOf(RigMode::Free);
        f.position = {0, 0, 500};
        f.pan = 90;
        QVERIFY(near(forwardOf(rigPose(f, {}).rotation), {-1, 0, 0}));
        QVERIFY(!rigPose(f, {}).aimed);
        f.lookAt = true;
        const Vec3 target{300, 100, -200};
        const RigPose p = rigPose(f, target);
        QVERIFY(p.aimed);
        QVERIFY(near(forwardOf(p.rotation), (target - f.position).normalized()));
        // Aiming at its own position: keeps its angles.
        QVERIFY(near(forwardOf(rigPose(f, f.position).rotation), {-1, 0, 0}));
    }

    // Placing a rig at a view reproduces it, and changing mode keeps it.
    void placeAndModeChangeKeepTheView()
    {
        const Vec3 position{-400, 250, 1800};
        const Quat rotation = rotationFromAngles(-25, -12, 7);
        for (const RigMode mode : {RigMode::Free, RigMode::Orbit, RigMode::Advanced}) {
            CameraRig r = rigOf(mode);
            placeRig(r, position, rotation, 1500, 1234, {});
            const RigPose p = rigPose(r, resolveTarget(r.target, nullptr).point);
            QVERIFY2(near(p.position, position), qPrintable(rigModeName(mode)));
            QVERIFY2(sameRotation(p.rotation, rotation), qPrintable(rigModeName(mode)));
            QCOMPARE(r.zoom, 1234.0);
            if (mode != RigMode::Free) {
                QVERIFY(std::abs(r.distance - 1500) < 1e-6);
                QVERIFY(near(r.target.point, position + forwardOf(rotation) * 1500));
            }
        }
        // Free -> Orbit -> Advanced -> Free: the same view throughout.
        CameraRig r = rigOf(RigMode::Free);
        placeRig(r, position, rotation, 1000, 0, {});
        r.target.point = position + forwardOf(rotation) * 900;
        for (const RigMode mode : {RigMode::Orbit, RigMode::Advanced, RigMode::Free, RigMode::Orbit}) {
            const RigPose before = rigPose(r, r.target.point);
            r = withMode(r, mode, r.target.point);
            QCOMPARE(r.mode, mode);
            const RigPose after = rigPose(r, r.target.point);
            QVERIFY2(near(after.position, before.position), qPrintable(rigModeName(mode)));
            QVERIFY2(sameRotation(after.rotation, before.rotation), qPrintable(rigModeName(mode)));
        }
    }

    void targetFollowsALayer()
    {
        const scene::SceneData s = sceneWithLayer({300, 200, -100});
        RigTarget t;
        t.layerId = 42;
        t.point = {0, 10, 0}; // an offset from the layer
        ResolvedTarget r = resolveTarget(t, &s);
        QVERIFY(r.found);
        QVERIFY(near(r.point, {300, 210, -100}));
        // A layer the comp does not have: reported, the offset used as a point.
        t.layerId = 7;
        r = resolveTarget(t, &s);
        QVERIFY(!r.found);
        QVERIFY(near(r.point, {0, 10, 0}));

        // An Orbit rig placed at a view keeps aiming at its layer.
        CameraRig o = rigOf(RigMode::Orbit);
        o.target.layerId = 42;
        const Vec3 layer = resolveTarget(o.target, &s).point;
        placeRig(o, {0, 0, 2000}, Quat::identity(), 1000, 0, layer);
        const RigPose p = rigPose(o, layer);
        QVERIFY(near(p.position, {0, 0, 2000}));
        QVERIFY(near(forwardOf(p.rotation), (layer - p.position).normalized()));
        // As a Free rig it keeps looking at the layer, from the same place.
        const CameraRig f = withMode(o, RigMode::Free, layer);
        QVERIFY(f.lookAt);
        QVERIFY(near(rigPose(f, layer).position, p.position));
        QVERIFY(sameRotation(rigPose(f, layer).rotation, p.rotation));
    }

    void navigation()
    {
        const Vec3 target{0, 0, 0};
        // Orbit: swinging keeps the distance and the aim.
        CameraRig o = rigOf(RigMode::Orbit);
        o.distance = 1000;
        orbitRig(o, 30, -20, target);
        QCOMPARE(o.azimuth, 30.0);
        QCOMPARE(o.elevation, 20.0);
        RigPose p = rigPose(o, target);
        QVERIFY(std::abs(p.position.length() - 1000) < 1e-6);
        QVERIFY(near(forwardOf(p.rotation), (target - p.position).normalized()));
        orbitRig(o, 0, -500, target); // elevation stops short of straight down
        QCOMPARE(o.elevation, kRigMaxTiltDegrees);
        // Pan moves the target, and the camera with it.
        o = rigOf(RigMode::Orbit);
        const Vec3 before = rigPose(o, target).position;
        panRig(o, 50, -20, target);
        QVERIFY(near(o.target.point, {50, -20, 0}));
        QVERIFY(near(rigPose(o, o.target.point).position, before + Vec3{50, -20, 0}));
        // Dolly: 15 % closer per step.
        o.distance = 1000;
        dollyRig(o, 1, target);
        QVERIFY(std::abs(o.distance - 850) < 1e-9);

        // Free: looking around does not move it; dolly flies along the view.
        CameraRig f = rigOf(RigMode::Free);
        f.position = {0, 0, 500};
        orbitRig(f, 90, 0, target);
        QVERIFY(near(f.position, {0, 0, 500}));
        QCOMPARE(f.pan, 90.0);
        dollyRig(f, 2, target);
        QVERIFY(near(f.position, {-200, 0, 500}));
        flyRig(f, 0, 1, 0, target); // one step to its right (+Z, it looks along -X)
        QVERIFY(near(f.position, {-200, 0, 400}));
        // Free with lookAt circles its target and never passes it.
        f = rigOf(RigMode::Free);
        f.lookAt = true;
        f.position = {0, 0, 1000};
        orbitRig(f, 90, 0, target);
        QVERIFY(std::abs(f.position.length() - 1000) < 1e-6);
        QVERIFY(near(f.position, {1000, 0, 0}));
        for (int i = 0; i < 200; ++i)
            dollyRig(f, 1, target);
        QVERIFY(f.position.length() >= kRigMinDistance - 1e-9);
        QVERIFY(f.position.x > 0.0);

        // Advanced: pan trucks and pedestals, the head turns on its own.
        CameraRig a = rigOf(RigMode::Advanced);
        panRig(a, 30, 40, target);
        QCOMPARE(a.truck, 30.0);
        QCOMPARE(a.pedestal, 40.0);
        QVERIFY(near(a.target.point, {}));
        turnHead(a, 10, 5, target);
        QCOMPARE(a.headPan, 10.0);
        QCOMPARE(a.headTilt, 5.0);
        QCOMPARE(a.azimuth, 0.0);
    }

    void rangesAreKept()
    {
        CameraRig r = rigOf(RigMode::Orbit);
        r.position = {qQNaN(), 0, 0};
        r.tilt = 200;
        r.pan = 540;
        r.roll = -190;
        r.elevation = 765;
        r.distance = -5;
        r.zoom = qInf();
        r.flyStep = 0;
        r.target.layerId = -3;
        r.inPoint = -2.0;
        r.outPoint = 5.0;
        clampRig(r);
        QCOMPARE(r.position, CameraRig{}.position);
        QCOMPARE(r.tilt, 200.0);
        QCOMPARE(r.pan, 540.0);
        QCOMPARE(r.roll, -190.0);
        QCOMPARE(r.elevation, 765.0);
        QCOMPARE(r.distance, kRigMinDistance);
        QCOMPARE(r.zoom, CameraRig{}.zoom);
        QVERIFY(r.flyStep > 0.0);
        QCOMPARE(r.target.layerId, qint64(0));
        QCOMPARE(r.inPoint, 0.0);
        QCOMPARE(r.outPoint, 5.0);
    }

    void multiRevolutionMathAndSpan()
    {
        QCOMPARE(splitRotation(0.0), (RotationParts{0, 0.0}));
        QCOMPARE(splitRotation(45.5), (RotationParts{0, 45.5}));
        QCOMPARE(splitRotation(360.0), (RotationParts{1, 0.0}));
        QCOMPARE(splitRotation(765.0), (RotationParts{2, 45.0}));
        QCOMPARE(splitRotation(-360.0), (RotationParts{-1, 0.0}));
        QCOMPARE(splitRotation(-405.0), (RotationParts{-1, -45.0}));
        QCOMPARE(combineRotation(2, 45.0), 765.0);
        QCOMPARE(combineRotation(-1, -45.0), -405.0);
        // Round-trip typing high degrees
        const RotationParts rolled = splitRotation(combineRotation(1, 405.0));
        QCOMPARE(rolled.revolutions, 2);
        QCOMPARE(rolled.degrees, 45.0);
        // Effective rig layer bar span (in/out points)
        CameraRig r = rigOf(RigMode::Orbit);
        QCOMPARE(rigSpan(r, 10.0), (std::pair<double, double>{0.0, 10.0}));
        QVERIFY(rigActiveAt(r, 5.0, 10.0));
        r.inPoint = 2.0;
        r.outPoint = 6.0;
        QCOMPARE(rigSpan(r, 10.0), (std::pair<double, double>{2.0, 6.0}));
        QVERIFY(!rigActiveAt(r, 1.0, 10.0));
        QVERIFY(rigActiveAt(r, 4.0, 10.0));
        QVERIFY(!rigActiveAt(r, 7.0, 10.0));
    }

    void savingRoundTrip()
    {
        CameraSetup s;
        CameraRig a = rigOf(RigMode::Advanced);
        a.name = QStringLiteral("Crane");
        a.target = {42, {1, 2, 3}};
        a.truck = 12;
        a.headTilt = -405; // multi-revolution preserved through JSON
        a.zoom = 1500;
        a.inPoint = 1.5;
        a.outPoint = 8.25;
        a.target.placed = true;
        CameraRig f = rigOf(RigMode::Free);
        f.id = QStringLiteral("r2");
        f.lookAt = true;
        f.position = {9, 8, 7};
        s.rigs = {a, f};
        CameraBookmark b;
        b.id = QStringLiteral("b1");
        b.name = QStringLiteral("Wide");
        b.position = {1, 2, 3};
        b.rotation = rotationFromAngles(10, 20, 30);
        b.pivotDistance = 900;
        b.zoom = 2000;
        b.orthographic = true;
        s.bookmarks = {b};
        const CameraSetupParse back = cameraSetupFromJson(cameraSetupToJson(s));
        QVERIFY2(back.problems.isEmpty(), qPrintable(back.problems.join(QStringLiteral("; "))));
        QCOMPARE(back.setup.rigs.size(), 2);
        QCOMPARE(back.setup.rigs[0], a);
        QCOMPARE(back.setup.rigs[1], f);
        QCOMPARE(back.setup.bookmarks.size(), 1);
        QVERIFY(sameRotation(back.setup.bookmarks[0].rotation, b.rotation));
        QCOMPARE(back.setup.bookmarks[0].name, b.name);
        QCOMPARE(back.setup.bookmarks[0].orthographic, true);
        QCOMPARE(s.rig(QStringLiteral("r2"))->name, f.name);
        QCOMPARE(s.bookmarkIndex(QStringLiteral("b1")), 0);
    }

    void readingIsLenient()
    {
        QJsonObject json{
            {QStringLiteral("version"), 1},
            {QStringLiteral("rigs"),
             QJsonArray{QJsonObject{{QStringLiteral("id"), QStringLiteral("x")}, {QStringLiteral("mode"), QStringLiteral("orbit")},
                                    {QStringLiteral("elevation"), 500}, {QStringLiteral("name"), QStringLiteral("Ok")}},
                        QJsonObject{{QStringLiteral("id"), QStringLiteral("x")}, {QStringLiteral("mode"), QStringLiteral("orbit")}},
                        QJsonObject{{QStringLiteral("id"), QStringLiteral("y")}, {QStringLiteral("mode"), QStringLiteral("dolly")}},
                        QJsonObject{{QStringLiteral("mode"), QStringLiteral("free")}}}},
            {QStringLiteral("bookmarks"),
             QJsonArray{QJsonObject{{QStringLiteral("id"), QStringLiteral("b")},
                                    {QStringLiteral("position"), QJsonArray{0, 0, 0}},
                                    {QStringLiteral("rotation"), QJsonArray{0, 0, 0, 0}}}}},
        };
        const CameraSetupParse p = cameraSetupFromJson(json);
        QCOMPARE(p.setup.rigs.size(), 1);
        QCOMPARE(p.setup.rigs[0].name, QStringLiteral("Ok"));
        QCOMPARE(p.setup.rigs[0].elevation, 500.0); // multi-revolution preserved
        QCOMPARE(p.setup.bookmarks.size(), 0);
        QCOMPARE(p.problems.size(), 4);
        QVERIFY(p.problems.join(QLatin1Char(' ')).contains(QStringLiteral("dolly")));
    }

    void names()
    {
        QCOMPARE(nextFreeName({}, QStringLiteral("Orbit Rig")), QStringLiteral("Orbit Rig 1"));
        QCOMPARE(nextFreeName({QStringLiteral("Orbit Rig 1"), QStringLiteral("Orbit Rig 3")}, QStringLiteral("Orbit Rig")),
                 QStringLiteral("Orbit Rig 2"));
        QVERIFY(newCameraId() != newCameraId());
        QVERIFY(!newCameraId().contains(QLatin1Char('{')));
    }
};

QTEST_GUILESS_MAIN(TestCameraRig)
#include "tst_camerarig.moc"

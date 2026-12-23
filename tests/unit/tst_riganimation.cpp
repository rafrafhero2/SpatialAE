// Keyframed camera rig values (camera/RigAnimation): sampling, editing at a
// time, JSON, Path rigs and the keys a rig is baked into for After Effects.

#include "Camera/CameraSetup.h"
#include "Camera/RigAnimation.h"

#include <QtCore/QJsonArray>
#include <QtCore/QSet>
#include <QtTest/QtTest>

#include <cmath>

using namespace spatialae;
using namespace spatialae::camera;
using anim::Keyframe;
using anim::Value;
using math::Vec3;

namespace {

constexpr double kFrame = 1.0 / 25.0;

PathContext context()
{
    PathContext c;
    c.frame = {1920, 1080, 1.0};
    c.frameDuration = kFrame;
    c.defaultZoom = 2666.7;
    return c;
}

bool near(const Vec3 &a, const Vec3 &b, double tolerance)
{
    return (a - b).length() <= tolerance;
}

bool sameRotation(const math::Quat &a, const math::Quat &b, double tolerance = 1e-6)
{
    return std::abs(std::abs(a.w * b.w + a.x * b.x + a.y * b.y + a.z * b.z) - 1.0) < tolerance;
}

Keyframe linear(double t, double v)
{
    Keyframe k;
    k.time = t;
    k.value = Value::scalar(v);
    return k;
}

} // namespace

class TstRigAnimation : public QObject
{
    Q_OBJECT

private slots:
    void paramsGetAndSet()
    {
        CameraRig r;
        QVERIFY(rigParam(u"position"));
        QCOMPARE(rigParam(u"position")->dimensions, 3);
        QVERIFY(!rigParam(u"nope"));
        QVERIFY(setRigParamValue(r, u"azimuth", Value::scalar(30)));
        QCOMPARE(r.azimuth, 30.0);
        QVERIFY(setRigParamValue(r, u"targetPoint", Value::vec3({1, 2, 3})));
        QCOMPARE(r.target.point, (Vec3{1, 2, 3}));
        QVERIFY(!setRigParamValue(r, u"zoom", Value::scalar(qQNaN())));
        QCOMPARE(rigParamValue(r, u"focusDistance").v[0], r.focusDistance);
        // What each mode uses.
        r.mode = RigMode::Orbit;
        QVERIFY(rigParamUsed(r, u"azimuth"));
        QVERIFY(!rigParamUsed(r, u"position"));
        QVERIFY(!rigParamUsed(r, u"focusDistance"));
        r.depthOfField = true;
        QVERIFY(rigParamUsed(r, u"focusDistance"));
        r.mode = RigMode::Path;
        QVERIFY(rigParamUsed(r, u"progress"));
        QVERIFY(!rigParamUsed(r, u"zoom"));
    }

    void keysAreSampledAsAfterEffectsKeys()
    {
        CameraRig r;
        r.mode = RigMode::Free;
        setRigKey(r, u"position", 0.0, Value::vec3({0, 0, 1000}));
        setRigKey(r, u"position", 2.0, Value::vec3({200, 0, 1000}));
        QVERIFY(isRigParamAnimated(r, u"position"));
        QCOMPARE(rigKeys(r, u"position").size(), 2);
        // New keys are linear, as new AE keys.
        QVERIFY(near(rigAtTime(r, 1.0).position, {100, 0, 1000}, 1e-9));
        // Before the first and after the last key: held.
        QVERIFY(near(rigAtTime(r, -1.0).position, {0, 0, 1000}, 1e-9));
        QVERIFY(near(rigAtTime(r, 5.0).position, {200, 0, 1000}, 1e-9));
        // A key at the same time replaces the value.
        setRigKey(r, u"position", 2.0, Value::vec3({400, 0, 1000}));
        QCOMPARE(rigKeys(r, u"position").size(), 2);
        QVERIFY(near(rigAtTime(r, 1.0).position, {200, 0, 1000}, 1e-9));
        // Angles may be keyed past 360 and stay unwrapped for multi-revolution spins.
        setRigKey(r, u"azimuth", 0.0, Value::scalar(0));
        setRigKey(r, u"azimuth", 2.0, Value::scalar(720));
        QCOMPARE(rigAtTime(r, 0.5).azimuth, 180.0);
        QCOMPARE(rigAtTime(r, 0.75).azimuth, 270.0);
        double first = 0, last = 0;
        QVERIFY(rigKeyRange(r, &first, &last));
        QCOMPARE(first, 0.0);
        QCOMPARE(last, 2.0);
        QVERIFY(removeRigKey(r, u"azimuth", 2.0));
        QVERIFY(removeRigKey(r, u"azimuth", 0.0));
        QVERIFY(!isRigParamAnimated(r, u"azimuth"));
        // Keys out of order are sorted; two at one time are refused.
        Keyframe a, b;
        a.time = 1.0;
        a.value = Value::scalar(1);
        b.time = 1.0;
        b.value = Value::scalar(2);
        QVERIFY(!setRigKeys(r, u"zoom", {a, b}).isEmpty());
        QVERIFY(!isRigParamAnimated(r, u"zoom"));
    }

    void editsKeyKeyedValuesAtTheTime()
    {
        CameraRig stored;
        stored.mode = RigMode::Orbit;
        stored.distance = 1000;
        setRigKey(stored, u"azimuth", 0.0, Value::scalar(0));
        setRigKey(stored, u"azimuth", 2.0, Value::scalar(720));
        // At 1 s the rig is at 360 (unwrapped); steering adds 10 degrees.
        CameraRig edited = rigAtTime(stored, 1.0);
        QCOMPARE(edited.azimuth, 360.0);
        edited.azimuth += 10;
        edited.distance = 1500; // not keyed: changes the value itself
        const CameraRig out = rigWithEdit(stored, edited, 1.0);
        const QList<Keyframe> keys = rigKeys(out, u"azimuth");
        QCOMPARE(keys.size(), 3);
        QCOMPARE(keys[1].time, 1.0);
        QCOMPARE(keys[1].value.v[0], 370.0); // unwrapped multi-revolution preserved
        QCOMPARE(out.distance, 1500.0);
        QCOMPARE(out.azimuth, stored.azimuth); // the static value of a keyed value is kept
        // An edit that changes nothing adds no key.
        const CameraRig same = rigWithEdit(stored, rigAtTime(stored, 0.5), 0.5);
        QCOMPARE(same.animation, stored.animation);
    }

    void json()
    {
        CameraSetup s;
        CameraRig r;
        r.id = QStringLiteral("r1");
        r.name = QStringLiteral("Rig 1");
        r.mode = RigMode::Advanced;
        r.depthOfField = true;
        r.focusDistance = 1234;
        r.aperture = 40;
        setRigKey(r, u"focusDistance", 0.0, Value::scalar(1000));
        setRigKey(r, u"focusDistance", 1.0, Value::scalar(2000));
        setRigKey(r, u"targetPoint", 0.5, Value::vec3({1, 2, 3}));
        s.rigs << r;
        const CameraSetupParse back = cameraSetupFromJson(cameraSetupToJson(s));
        QVERIFY2(back.problems.isEmpty(), qPrintable(back.problems.join(QStringLiteral("; "))));
        QCOMPARE(back.setup.rigs.size(), 1);
        QCOMPARE(back.setup.rigs.front().animation, r.animation);
        QCOMPARE(back.setup.rigs.front().focusDistance, 1234.0);
        QVERIFY(back.setup.rigs.front().depthOfField);
        QCOMPARE(back.setup.rigs.front().aperture, 40.0);
    }

    void pathRigFollowsItsPathOrItsProgress()
    {
        PresetStart from;
        from.camera = {960, 540, -2000};
        from.target = {960, 540, 0};
        from.zoom = 2000;
        from.start = 1.0;
        from.duration = 4.0;
        CameraRig r;
        r.mode = RigMode::Path;
        r.path = makePresetPath(PathPreset::Orbit, from, 90);
        const PathContext c = context();
        const PathKeys keys = rigPathKeys(r, c);
        const RigPose at3 = rigPoseAt(r, {}, 3.0, c);
        const RigPose expected = pathPoseToSpatial(samplePath(keys, 3.0), c.frame);
        QVERIFY(near(at3.position, expected.position, 1e-9));
        QVERIFY(sameRotation(at3.rotation, expected.rotation));
        // Keyed progress: 0 % at 0 s to 100 % at 1 s runs the whole path in a second.
        setRigKey(r, u"progress", 0.0, Value::scalar(0));
        setRigKey(r, u"progress", 1.0, Value::scalar(100));
        const RigPose half = rigPoseAt(r, {}, 0.5, c);
        const RigPose mid =
            pathPoseToSpatial(samplePath(keys, keys.start() + 0.5 * (keys.end() - keys.start())), c.frame);
        QVERIFY(near(half.position, mid.position, 1e-9));
    }

    void bakedKeysShowWhatTheRigShows_data()
    {
        QTest::addColumn<int>("mode");
        QTest::newRow("free") << int(RigMode::Free);
        QTest::newRow("free aimed") << int(RigMode::Free) + 100;
        QTest::newRow("orbit") << int(RigMode::Orbit);
        QTest::newRow("advanced") << int(RigMode::Advanced);
    }

    void bakedKeysShowWhatTheRigShows()
    {
        QFETCH(int, mode);
        CameraRig r;
        r.mode = static_cast<RigMode>(mode % 100);
        r.lookAt = mode >= 100;
        r.position = {100, 200, 1500};
        r.target.point = {0, 50, 0};
        r.distance = 1200;
        r.headPan = 5;
        r.truck = 30;
        setRigKey(r, u"pan", 0.0, Value::scalar(-20));
        setRigKey(r, u"pan", 1.0, Value::scalar(25));
        setRigKey(r, u"tilt", 0.0, Value::scalar(10));
        setRigKey(r, u"roll", 0.0, Value::scalar(-15));
        setRigKey(r, u"roll", 1.0, Value::scalar(40));
        setRigKey(r, u"azimuth", 0.0, Value::scalar(-30));
        setRigKey(r, u"azimuth", 1.0, Value::scalar(200));
        setRigKey(r, u"elevation", 0.0, Value::scalar(20));
        setRigKey(r, u"zoom", 0.0, Value::scalar(1800));
        setRigKey(r, u"zoom", 1.0, Value::scalar(2600));
        setRigKey(r, u"position", 0.0, Value::vec3({0, 0, 1500}));
        setRigKey(r, u"position", 1.0, Value::vec3({400, 100, 900}));
        const PathContext c = context();
        const PathKeys keys = bakeRigKeys(r, r.target.point, c, 0.0, 1.0);
        QCOMPARE(keys.position.size(), 26); // every frame from 0 to 1 s
        QCOMPARE(keys.zoom.size(), 26);
        QCOMPARE(keys.roll.size(), 26);
        for (const Keyframe &k : keys.position)
            QCOMPARE(k.outInterpolation, anim::Interpolation::Linear);
        for (int f = 0; f <= 25; ++f) {
            const double t = f * kFrame;
            const RigPose want = rigPoseAt(r, r.target.point, t, c);
            const RigPose got = pathPoseToSpatial(samplePath(keys, t), c.frame);
            QVERIFY2(near(got.position, want.position, 1e-6), qPrintable(QString::number(t)));
            QVERIFY2(sameRotation(got.rotation, want.rotation, 1e-9), qPrintable(QString::number(t)));
            QCOMPARE(got.zoom, want.zoom);
        }
        // Not enough time for two frames: nothing.
        QVERIFY(bakeRigKeys(r, {}, c, 0.0, 0.01).position.isEmpty());
    }

    void bakedDepthOfField()
    {
        CameraRig r;
        r.depthOfField = true;
        setRigKey(r, u"focusDistance", 0.0, Value::scalar(500));
        setRigKey(r, u"focusDistance", 0.4, Value::scalar(900));
        r.aperture = 12;
        const PathKeys keys = bakeRigKeys(r, {}, context(), 0.0, 0.4);
        QVERIFY(keys.depthOfField);
        QCOMPARE(keys.focusDistance.size(), 11);
        QCOMPARE(keys.focusDistance.back().value.v[0], 900.0);
        QVERIFY(keys.aperture.isEmpty());
        QCOMPARE(keys.apertureValue, 12.0);
        QVERIFY(keys.zoom.isEmpty()); // not changing: a static value
    }

    // --- Motion layers ---------------------------------------------------

    void layersAddToTheValue()
    {
        CameraRig r;
        r.mode = RigMode::Orbit;
        setRigKey(r, u"azimuth", 0.0, Value::scalar(10));
        setRigKey(r, u"azimuth", 2.0, Value::scalar(30));
        const QString a = addRigMotionLayer(r, u"azimuth");
        const QString b = addRigMotionLayer(r, u"azimuth");
        QCOMPARE(rigMotionLayer(r, a)->name, QStringLiteral("Azimuth Layer 1"));
        QCOMPARE(rigMotionLayer(r, b)->name, QStringLiteral("Azimuth Layer 2"));
        QVERIFY(a != b);
        QCOMPARE(rigAtTime(r, 1.0).azimuth, 20.0); // new layers change nothing
        // Each layer has its own keys; the value is the sum.
        QCOMPARE(setRigKeys(r, a, {linear(0.0, 0.0), linear(1.0, 100.0)}), QString());
        QCOMPARE(setRigKeys(r, b, {linear(1.0, -5.0), linear(2.0, 5.0)}), QString());
        QCOMPARE(rigKeys(r, u"azimuth").size(), 2);
        QCOMPARE(rigAtTime(r, 0.5).azimuth, 15.0 + 50.0 - 5.0);
        QCOMPARE(rigAtTime(r, 1.5).azimuth, 25.0 + 100.0 + 0.0);
        QCOMPARE(rigTrackValue(r, u"azimuth", 1.5).v[0], 25.0);
        QCOMPARE(rigTrackValue(r, a, 0.5).v[0], 50.0);
        QCOMPARE(rigMotionOffset(r, u"azimuth", 0.5).v[0], 45.0);
        // Turned off, it adds nothing and keeps its keys.
        QVERIFY(setRigMotionLayerEnabled(r, a, false));
        QCOMPARE(rigAtTime(r, 0.5).azimuth, 15.0 - 5.0);
        QCOMPARE(rigKeys(r, a).size(), 2);
        QVERIFY(setRigMotionLayerEnabled(r, a, true));
        // Sampling what was sampled changes nothing.
        const CameraRig once = rigAtTime(r, 0.7);
        QCOMPARE(rigAtTime(once, 0.7), once);
        // Removing one leaves the others' keys.
        QVERIFY(removeRigMotionLayer(r, a));
        QVERIFY(!removeRigMotionLayer(r, a));
        QVERIFY(!r.animation.channel(a));
        QCOMPARE(rigAtTime(r, 0.5).azimuth, 15.0 - 5.0);
        QCOMPARE(withoutMotionLayers(r).animation.channels().size(), 1);
        // Names and what is refused.
        QVERIFY(!renameRigMotionLayer(r, b, QStringLiteral("  ")).isEmpty());
        QCOMPARE(renameRigMotionLayer(r, b, QStringLiteral(" Drift ")), QString());
        QCOMPARE(rigMotionLayer(r, b)->name, QStringLiteral("Drift"));
        QVERIFY(addRigMotionLayer(r, u"nope").isEmpty());
        QVERIFY(addRigMotionLayer(r, b).isEmpty()); // no layers on layers
        QVERIFY(!setRigKeys(r, a, {linear(0.0, 1.0)}).isEmpty()); // a layer that is gone
    }

    void vectorLayersAndEases()
    {
        CameraRig r;
        r.mode = RigMode::Free;
        r.position = {10, 20, 30};
        const QString t = addRigMotionLayer(r, u"position");
        QVERIFY(setRigParamValue(r, t, Value::vec3({1, 2, 3}))); // a static offset
        QVERIFY(near(rigAtTime(r, 0.0).position, {11, 22, 33}, 1e-12));
        Keyframe a, b;
        a.value = Value::vec3({0, 0, 0});
        b.time = 1.0;
        b.value = Value::vec3({100, -50, 0});
        a.outInterpolation = b.inInterpolation = anim::Interpolation::Bezier;
        a.outEase = b.inEase = {{0, 80}, {0, 80}, {0, 80}};
        QCOMPARE(setRigKeys(r, t, {a, b}), QString());
        QVERIFY(near(rigAtTime(r, 0.5).position, {60, -5, 30}, 1e-6)); // symmetric ease: half way
        const double early = rigAtTime(r, 0.2).position.x - 10.0;
        QVERIFY2(early > 0.0 && early < 10.0, qPrintable(QString::number(early))); // the layer's own ease
    }

    void manyLayers()
    {
        // No limit: ids and names stay unique, the sum is right.
        CameraRig r;
        r.mode = RigMode::Orbit;
        r.elevation = 3.0;
        QSet<QString> ids, names;
        for (int i = 0; i < 200; ++i) {
            const QString t = addRigMotionLayer(r, u"elevation");
            ids << t;
            names << rigMotionLayer(r, t)->name;
            QCOMPARE(setRigKeys(r, t, {linear(0.0, 0.0), linear(1.0, 0.1)}), QString());
        }
        QCOMPARE(ids.size(), 200);
        QCOMPARE(names.size(), 200);
        QVERIFY(std::abs(rigAtTime(r, 1.0).elevation - 23.0) < 1e-9);
        QVERIFY(std::abs(rigAtTime(r, 0.5).elevation - 13.0) < 1e-9);
    }

    void editsGoToTheOwnTrack()
    {
        // Steering or typing the whole value changes its own track by what is
        // left after the layers.
        CameraRig r;
        r.mode = RigMode::Orbit;
        r.azimuth = 10.0;
        const QString t = addRigMotionLayer(r, u"azimuth");
        QCOMPARE(setRigKeys(r, t, {linear(0.0, 0.0), linear(1.0, 40.0)}), QString());
        CameraRig e = rigAtTime(r, 0.5);
        QCOMPARE(e.azimuth, 30.0);
        QCOMPARE(rigWithEdit(r, e, 0.5), r); // nothing changed
        e.azimuth = 50.0;
        CameraRig out = rigWithEdit(r, e, 0.5);
        QCOMPARE(out.azimuth, 30.0);
        QCOMPARE(out.motionLayers, r.motionLayers);
        QCOMPARE(rigKeys(out, t), rigKeys(r, t));
        QCOMPARE(rigAtTime(out, 0.5).azimuth, 50.0);
        // Keyed: a key in the own track.
        setRigKey(r, u"azimuth", 0.0, Value::scalar(10));
        out = rigWithEdit(r, e, 0.5);
        QCOMPARE(rigKeys(out, u"azimuth").size(), 2);
        QCOMPARE(rigAtTime(out, 0.5).azimuth, 50.0);
        // A mode change or a new target keeps the layers too.
        CameraRig u = r;
        QVERIFY(removeRigKey(u, u"azimuth", 0.0));
        QCOMPARE(rigAtTime(rigWithTracksOf(u, e, 0.5), 0.5).azimuth, 50.0);
    }

    void progressLayers()
    {
        CameraRig r;
        r.mode = RigMode::Path;
        QVERIFY(!isPathProgressKeyed(r));
        const QString t = addRigMotionLayer(r, u"progress");
        QVERIFY(!isPathProgressKeyed(r)); // an empty layer does not take over
        QCOMPARE(setRigKeys(r, t, {linear(0.0, 0.0), linear(1.0, 80.0)}), QString());
        QVERIFY(isPathProgressKeyed(r));
        QCOMPARE(rigAtTime(r, 0.5).progress, 40.0);
        QVERIFY(setRigMotionLayerEnabled(r, t, false));
        QVERIFY(!isPathProgressKeyed(r));
    }

    void layersAreSaved()
    {
        CameraSetup s;
        CameraRig r;
        r.id = QStringLiteral("a");
        r.name = QStringLiteral("Orbit 1");
        const QString t = addRigMotionLayer(r, u"truck");
        const QString p = addRigMotionLayer(r, u"targetPoint");
        QCOMPARE(setRigKeys(r, t, {linear(0.0, 0.0), linear(1.0, 80.0)}), QString());
        QVERIFY(setRigParamValue(r, p, Value::vec3({1, 2, 3})));
        QVERIFY(setRigMotionLayerEnabled(r, p, false));
        QCOMPARE(renameRigMotionLayer(r, t, QStringLiteral("Shake")), QString());
        s.rigs << r;
        QJsonObject json = cameraSetupToJson(s);
        CameraSetupParse back = cameraSetupFromJson(json);
        QVERIFY2(back.problems.isEmpty(), qPrintable(back.problems.join(QLatin1Char(';'))));
        QCOMPARE(back.setup.rigs.first(), r);
        // A damaged layer is left out and said; its keys do not stay behind.
        QJsonArray rigs = json.value(QStringLiteral("rigs")).toArray();
        QJsonObject o = rigs[0].toObject();
        QJsonArray layers = o.value(QStringLiteral("motionLayers")).toArray();
        QJsonObject bad = layers[0].toObject();
        bad.insert(QStringLiteral("param"), QStringLiteral("nope"));
        layers[0] = bad;
        o.insert(QStringLiteral("motionLayers"), layers);
        rigs[0] = o;
        json.insert(QStringLiteral("rigs"), rigs);
        back = cameraSetupFromJson(json);
        QCOMPARE(back.problems.size(), 1);
        QCOMPARE(back.setup.rigs.first().motionLayers.size(), 1);
        QVERIFY(back.setup.rigs.first().animation.isEmpty());
    }
};

QTEST_GUILESS_MAIN(TstRigAnimation)
#include "tst_riganimation.moc"

// Camera rigs as native layers (docs/decisions/0002, D1, D2, D7):
// - layers saved as JSON read back the same (sync::aeLayerToJson /
//   parseNativeLayer, NativeCompData);
// - the store attaches data to the comp it was made in, and only to it;
// - a rig made of layers (sync::createNativeRig) reads back
//   (sync::readNativeRig) with the same controls and keys, shows the same
//   camera pose, and samples the same at other times;
// - edits (steering, keys, mode changes) are written to the layers as one
//   undo step each.
#include "Animation/Sampling.h"
#include "Camera/CameraRig.h"
#include "Camera/RigAnimation.h"
#include "Sync/AeSceneImport.h"
#include "Sync/AeTimeSampling.h"
#include "Sync/NativeRigs.h"
#include "Sync/NativeStore.h"

#include <QtCore/QFile>
#include <QtCore/QJsonArray>
#include <QtCore/QTemporaryDir>
#include <QtTest/QtTest>

#include <cmath>

using namespace spatialae;
using namespace spatialae::math;
using camera::CameraRig;
using camera::RigMode;

namespace {

sync::AeProperty prop(const char *type, QList<double> value)
{
    sync::AeProperty p;
    p.present = true;
    p.streamType = QLatin1String(type);
    p.value = std::move(value);
    p.keyframesListed = true;
    return p;
}

sync::AeCompSnapshot compSnapshot(qint64 compId, double par, const QString &projectPath = QStringLiteral("D:/p/a.aep"))
{
    sync::AeCompSnapshot s;
    s.comp.id = compId;
    s.comp.name = QStringLiteral("Rig Test");
    s.comp.width = 1920;
    s.comp.height = 1080;
    s.comp.pixelAspect = par;
    s.comp.frameRate = 25.0;
    s.comp.frameDuration = 0.04;
    s.comp.duration = 10.0;
    s.comp.frameDurationExact = sync::AeTime{1, 25};
    s.comp.currentTimeExact = sync::AeTime{0, 25};
    s.comp.layerCount = 1;
    s.comp.record = QJsonObject{
        {QStringLiteral("project"),
         QJsonObject{{QStringLiteral("name"), QStringLiteral("a.aep")}, {QStringLiteral("path"), projectPath}}}};
    sync::AeLayer l;
    l.id = 1;
    l.name = QStringLiteral("AE Null");
    l.kind = sync::AeLayerKind::Av;
    l.objectType = QStringLiteral("av");
    l.isNull = true;
    l.is3D = true;
    l.duration = 10.0;
    l.anchorPoint = prop("3d-spatial", {50, 50, 0});
    l.position = prop("3d-spatial", {960, 540, 0});
    l.scale = prop("3d", {100, 100, 100});
    l.orientation = prop("3d", {0, 0, 0});
    l.rotationX = prop("1d", {0});
    l.rotationY = prop("1d", {0});
    l.rotationZ = prop("1d", {0});
    l.opacity = prop("1d", {100});
    s.layers = {l};
    return s;
}

anim::Keyframe key(double t, double v, anim::Interpolation i = anim::Interpolation::Bezier, double speed = 0.0,
                   double influence = 33.3)
{
    anim::Keyframe k;
    k.time = t;
    k.value = anim::Value::scalar(v);
    k.inInterpolation = k.outInterpolation = i;
    if (i == anim::Interpolation::Bezier) {
        k.inEase = {{speed, influence}};
        k.outEase = {{speed, influence}};
    }
    return k;
}

CameraRig testRig(RigMode mode, bool lookAt)
{
    CameraRig rig;
    rig.id = QStringLiteral("rig-1");
    rig.name = QStringLiteral("Rig 1");
    rig.mode = mode;
    rig.lookAt = lookAt;
    rig.position = {150.0, -220.0, 1800.0};
    rig.target.point = {-300.0, 120.0, -400.0};
    rig.pan = 31.0;
    rig.tilt = -12.0;
    rig.roll = 7.5;
    rig.azimuth = -64.0;
    rig.elevation = 22.0;
    rig.distance = 1400.0;
    rig.truck = 80.0;
    rig.pedestal = -45.0;
    rig.headPan = 9.0;
    rig.headTilt = -4.0;
    rig.zoom = 1900.0;
    rig.focusDistance = 1500.0;
    rig.aperture = 30.0;
    rig.flyStep = 75.0;
    return rig;
}

struct Fixture
{
    sync::AeEditSession session;
    CompFrame comp;
    qint64 nextId = sync::AeEditSession::kNativeIdMax;
    QStringList notes;

    explicit Fixture(double par = 1.0) : comp{1920.0, 1080.0, par} { session.setBase(compSnapshot(7, par)); }

    sync::NativeRigWrite write(std::optional<sync::AeTime> now = sync::AeTime{0, 25})
    {
        return {sync::AeTime{1, 25}, now, &nextId, &notes};
    }
    std::optional<sync::NativeRig> rig(const QString &id = QStringLiteral("rig-1")) const
    {
        for (const sync::NativeRig &r : sync::nativeRigs(session.preview()))
            if (r.id == id)
                return r;
        return std::nullopt;
    }
    std::optional<CameraRig> read(double seconds = 0.0) const
    {
        const sync::AeCompSnapshot keyed = session.preview();
        const sync::AeCompSnapshot sampled = sync::aeSnapshotAtTime(keyed, seconds).snapshot;
        const std::optional<sync::NativeRig> r = rig();
        if (!r)
            return std::nullopt;
        return sync::readNativeRig(sampled, keyed, *r, comp);
    }
    std::optional<Mat4> cameraWorld(double seconds = 0.0) const
    {
        const std::optional<sync::NativeRig> r = rig();
        if (!r)
            return std::nullopt;
        const sync::AeImportResult imported =
            sync::importAeComp(sync::aeSnapshotAtTime(session.preview(), seconds).snapshot);
        if (!imported.ok())
            return std::nullopt;
        return imported.scene.worldMatrix(imported.objectForLayer.value(r->cameraLayer()));
    }
};

Mat4 poseMatrix(const camera::RigPose &p)
{
    return Mat4::translation(p.position) * Mat4::rotation(p.rotation);
}

QString compare(const Mat4 &expected, const Mat4 &actual, double tolerance = 1e-6)
{
    for (int i = 0; i < 16; ++i)
        if (std::abs(expected.m[static_cast<size_t>(i)] - actual.m[static_cast<size_t>(i)]) > tolerance)
            return QStringLiteral("element %1: expected %2, got %3")
                .arg(i)
                .arg(expected.m[static_cast<size_t>(i)], 0, 'g', 12)
                .arg(actual.m[static_cast<size_t>(i)], 0, 'g', 12);
    return {};
}

const char *controlIds[] = {"pan",      "tilt",    "roll",     "azimuth", "elevation", "distance",     "truck",
                            "pedestal", "headPan", "headTilt", "zoom",    "focusDistance", "aperture"};

QString compareControls(const CameraRig &expected, const CameraRig &actual)
{
    for (const char *id : controlIds) {
        const QString c = QLatin1String(id);
        if (!camera::rigParamUsed(expected, c))
            continue;
        const double e = camera::rigParamValue(expected, c).v[0];
        const double a = camera::rigParamValue(actual, c).v[0];
        if (std::abs(e - a) > 1e-9 * std::max(1.0, std::abs(e)))
            return QStringLiteral("%1: expected %2, got %3").arg(c).arg(e, 0, 'g', 15).arg(a, 0, 'g', 15);
    }
    for (const char *id : {"position", "targetPoint"}) {
        const QString c = QLatin1String(id);
        if (!camera::rigParamUsed(expected, c))
            continue;
        const anim::Value e = camera::rigParamValue(expected, c);
        const anim::Value a = camera::rigParamValue(actual, c);
        for (int d = 0; d < 3; ++d)
            if (std::abs(e.v[d] - a.v[d]) > 1e-9 * std::max(1.0, std::abs(e.v[d])))
                return QStringLiteral("%1[%2]: expected %3, got %4").arg(c).arg(d).arg(e.v[d]).arg(a.v[d]);
    }
    return {};
}

} // namespace

class TestNativeRigs : public QObject
{
    Q_OBJECT

private slots:
    void rigRoundTrip_data();
    void rigRoundTrip();
    void keysRoundTrip();
    void pointKeysExactWithSharedEase();
    void steeringWritesValuesAndKeys();
    void modeChangeKeepsPoseAndKeys();
    void modeChangeKeepsRootTransformAndParent();
    void renameAndTargetTags();
    void layerJsonRoundTrip();
    void nativeLayersAreNotRecoveryEdits();
    void amendedGroupIsOneStep();
    void storeAttachesToTheSameCompOnly();
    void storeFallsBackToBackup();
    void commitMakesRigLayersAeLayers();
    void deleteLayersIsPendingAndSafe();
    void deleteKeepsChildrenAndTargets();
    void expandUnifiedRigForCommit();
    void motionLayersBecomeNulls_data();
    void motionLayersBecomeNulls();
    void motionLayersWithoutLimit();
    void motionLayersOnTheCamera();
    void shakeIsBakedOnItsOwnCamera_data();
    void shakeIsBakedOnItsOwnCamera();
    void shakeAsWiggle_data();
    void shakeAsWiggle();
};

void TestNativeRigs::rigRoundTrip_data()
{
    QTest::addColumn<double>("par");
    QTest::addColumn<int>("mode");
    QTest::addColumn<bool>("lookAt");
    for (const double par : {1.0, 0.9091, 1.3333}) {
        QTest::addRow("free par%g", par) << par << int(RigMode::Free) << false;
        QTest::addRow("free look-at par%g", par) << par << int(RigMode::Free) << true;
        QTest::addRow("orbit par%g", par) << par << int(RigMode::Orbit) << false;
        QTest::addRow("advanced par%g", par) << par << int(RigMode::Advanced) << false;
    }
}

void TestNativeRigs::rigRoundTrip()
{
    QFETCH(double, par);
    QFETCH(int, mode);
    QFETCH(bool, lookAt);
    Fixture f(par);
    CameraRig rig = testRig(static_cast<RigMode>(mode), lookAt);
    rig.depthOfField = true;
    const Vec3 target = rig.target.point;
    const QString why = sync::createNativeRig(f.session, rig, target, f.comp, f.write());
    QVERIFY2(why.isEmpty(), qPrintable(why));
    QCOMPARE(f.session.editCount(), 0); // nothing for After Effects
    QVERIFY(f.session.canUndo());

    const std::optional<sync::NativeRig> info = f.rig();
    QVERIFY(info);
    QCOMPARE(info->mode, rig.mode);
    QCOMPARE(info->lookAt, lookAt);
    QCOMPARE(info->flyStep, 75.0);
    const std::optional<CameraRig> back = f.read();
    QVERIFY(back);
    QCOMPARE(back->name, rig.name);
    QCOMPARE(back->depthOfField, true);
    const QString diff = compareControls(rig, *back);
    QVERIFY2(diff.isEmpty(), qPrintable(diff));
    // The scene shows the rig's camera.
    const std::optional<Mat4> world = f.cameraWorld();
    QVERIFY(world);
    const QString poseDiff = compare(poseMatrix(camera::rigPose(rig, target)), *world);
    QVERIFY2(poseDiff.isEmpty(), qPrintable(poseDiff));
    // One undo step removes it all.
    QVERIFY(f.session.undo());
    QVERIFY(f.session.nativeLayers().isEmpty());
}

void TestNativeRigs::keysRoundTrip()
{
    // Keys of every kind on several controls read back unchanged and sample
    // to the rig's own values at every frame.
    Fixture f(0.9091);
    CameraRig rig = testRig(RigMode::Advanced, false);
    using I = anim::Interpolation;
    QVERIFY(camera::setRigKeys(rig, u"azimuth", {key(0.0, -60.0), key(2.0, 45.0, I::Bezier, 30.0, 60.0),
                                                 key(4.0, 90.0, I::Linear)})
                .isEmpty());
    QVERIFY(camera::setRigKeys(rig, u"distance", {key(1.0, 1200.0, I::Linear), key(3.0, 2600.0, I::Linear)}).isEmpty());
    QVERIFY(camera::setRigKeys(rig, u"truck", {key(0.0, 0.0), key(2.0, 300.0)}).isEmpty());
    QVERIFY(camera::setRigKeys(rig, u"zoom", {key(0.0, 1800.0, I::Hold), key(2.0, 2400.0, I::Hold)}).isEmpty());
    QVERIFY(camera::setRigKeys(rig, u"roll", {key(0.4, 0.0), key(3.6, -20.0, I::Bezier, -5.0, 80.0)}).isEmpty());
    const QString why = sync::createNativeRig(f.session, rig, rig.target.point, f.comp, f.write());
    QVERIFY2(why.isEmpty(), qPrintable(why));
    QVERIFY2(f.notes.isEmpty(), qPrintable(f.notes.join(QStringLiteral("; "))));
    const std::optional<CameraRig> back = f.read();
    QVERIFY(back);
    for (const char *id : {"azimuth", "distance", "truck", "zoom", "roll"}) {
        const QString c = QLatin1String(id);
        const QList<anim::Keyframe> e = camera::rigKeys(rig, c);
        const QList<anim::Keyframe> a = camera::rigKeys(*back, c);
        QVERIFY2(e.size() == a.size(), id);
        for (qsizetype i = 0; i < e.size(); ++i) {
            QVERIFY2(std::abs(e[i].time - a[i].time) < 1e-9, id);
            QVERIFY2(std::abs(e[i].value.v[0] - a[i].value.v[0]) < 1e-9 * std::max(1.0, std::abs(e[i].value.v[0])),
                     id);
            QCOMPARE(a[i].inInterpolation, e[i].inInterpolation);
            QCOMPARE(a[i].outInterpolation, e[i].outInterpolation);
            QCOMPARE(a[i].outEase.size(), e[i].outEase.size());
            for (qsizetype k = 0; k < e[i].outEase.size(); ++k) {
                QVERIFY2(std::abs(a[i].outEase[k].speed - e[i].outEase[k].speed) < 1e-9, id);
                QVERIFY2(std::abs(a[i].outEase[k].influence - e[i].outEase[k].influence) < 1e-9, id);
            }
        }
    }
    // Sampled through the layers at every frame: the rig's own values and pose.
    for (int frame = 0; frame <= 100; frame += 3) {
        const double t = frame / 25.0;
        const std::optional<CameraRig> at = f.read(t);
        QVERIFY(at);
        const CameraRig expected = camera::rigAtTime(rig, t);
        const QString diff = compareControls(expected, *at);
        QVERIFY2(diff.isEmpty(), qPrintable(QStringLiteral("t=%1: %2").arg(t).arg(diff)));
        const std::optional<Mat4> world = f.cameraWorld(t);
        QVERIFY(world);
        const QString poseDiff = compare(poseMatrix(camera::rigPose(expected, rig.target.point)), *world, 1e-5);
        QVERIFY2(poseDiff.isEmpty(), qPrintable(QStringLiteral("t=%1: %2").arg(t).arg(poseDiff)));
    }
}

void TestNativeRigs::pointKeysExactWithSharedEase()
{
    // Position keys whose axes share one ease become a straight AE path with
    // that ease: the same positions at every frame. Different eases per axis
    // are reported as approximate.
    Fixture f(1.0);
    CameraRig rig = testRig(RigMode::Free, false);
    anim::Keyframe a, b;
    a.time = 0.0;
    a.value = anim::Value::vec3({0.0, 0.0, 2000.0});
    b.time = 3.0;
    b.value = anim::Value::vec3({600.0, -300.0, 900.0});
    for (anim::Keyframe *k : {&a, &b}) {
        k->inInterpolation = k->outInterpolation = anim::Interpolation::Bezier;
        k->inEase = k->outEase = {{0.0, 50.0}, {0.0, 50.0}, {0.0, 50.0}};
    }
    QVERIFY(camera::setRigKeys(rig, u"position", {a, b}).isEmpty());
    QVERIFY(sync::createNativeRig(f.session, rig, {}, f.comp, f.write()).isEmpty());
    QVERIFY2(f.notes.isEmpty(), qPrintable(f.notes.join(QStringLiteral("; "))));
    for (int frame = 0; frame <= 75; frame += 5) {
        const double t = frame / 25.0;
        const std::optional<CameraRig> at = f.read(t);
        QVERIFY(at);
        const Vec3 e = camera::rigAtTime(rig, t).position;
        QVERIFY2((at->position - e).length() < 1e-6,
                 qPrintable(QStringLiteral("t=%1: %2 px off").arg(t).arg((at->position - e).length())));
    }

    Fixture g(1.0);
    b.inEase = {{0.0, 20.0}, {0.0, 80.0}, {0.0, 50.0}};
    QVERIFY(camera::setRigKeys(rig, u"position", {a, b}).isEmpty());
    QVERIFY(sync::createNativeRig(g.session, rig, {}, g.comp, g.write()).isEmpty());
    QCOMPARE(g.notes.size(), 1);
}

void TestNativeRigs::steeringWritesValuesAndKeys()
{
    Fixture f(1.0);
    CameraRig rig = testRig(RigMode::Orbit, false);
    QVERIFY(camera::setRigKeys(rig, u"elevation", {key(0.0, 10.0), key(4.0, 40.0)}).isEmpty());
    QVERIFY(sync::createNativeRig(f.session, rig, rig.target.point, f.comp, f.write()).isEmpty());
    const quint64 created = f.session.lastUndoSerial();

    // Unkeyed controls take values; a keyed one takes a key at the playhead.
    const std::optional<CameraRig> before = f.read(2.0);
    QVERIFY(before);
    CameraRig after = *before;
    after.azimuth += 25.0;
    after.distance = 2100.0;
    after.elevation = 55.0;
    after.target.point = {10.0, 20.0, 30.0};
    const QString why = sync::writeNativeRig(f.session, *f.rig(), *before, after, after.target.point, f.comp,
                                             f.write(sync::AeTime{50, 25}));
    QVERIFY2(why.isEmpty(), qPrintable(why));
    QVERIFY(f.session.lastUndoSerial() != created);
    const std::optional<CameraRig> back = f.read(2.0);
    QVERIFY(back);
    const QString diff = compareControls(after, *back);
    QVERIFY2(diff.isEmpty(), qPrintable(diff));
    QCOMPARE(camera::rigKeys(*back, u"elevation").size(), 3);
    QVERIFY(!camera::isRigParamAnimated(*back, u"azimuth"));

    // One undo step for the whole write.
    QVERIFY(f.session.undo());
    const std::optional<CameraRig> undone = f.read(2.0);
    QVERIFY(undone);
    const QString diff2 = compareControls(*before, *undone);
    QVERIFY2(diff2.isEmpty(), qPrintable(diff2));
    QCOMPARE(f.session.lastUndoSerial(), created);
    // And redo.
    QVERIFY(f.session.redo());
    QVERIFY(compareControls(after, *f.read(2.0)).isEmpty());

    // Keys from the rig's key lists (the Inspector's stopwatch, presets).
    CameraRig keyed = *f.read(0.0);
    QVERIFY(camera::setRigKeys(keyed, u"azimuth", {key(1.0, 0.0), key(2.0, 180.0)}).isEmpty());
    QVERIFY(sync::writeNativeRig(f.session, *f.rig(), *f.read(0.0), keyed, keyed.target.point, f.comp, f.write())
                .isEmpty());
    QCOMPARE(camera::rigKeys(*f.read(), u"azimuth").size(), 2);
    QVERIFY(std::abs(f.read(1.5)->azimuth - camera::rigAtTime(keyed, 1.5).azimuth) < 1e-9);
    // Removing every key leaves the value as it is now.
    CameraRig unkeyed = *f.read(0.0);
    QVERIFY(camera::setRigKeys(unkeyed, u"azimuth", {}).isEmpty());
    QVERIFY(sync::writeNativeRig(f.session, *f.rig(), *f.read(0.0), unkeyed, unkeyed.target.point, f.comp, f.write())
                .isEmpty());
    QVERIFY(!camera::isRigParamAnimated(*f.read(), u"azimuth"));
    QVERIFY(std::abs(f.read()->azimuth - unkeyed.azimuth) < 1e-9);
}

void TestNativeRigs::modeChangeKeepsPoseAndKeys()
{
    Fixture f(1.0);
    CameraRig rig = testRig(RigMode::Orbit, false);
    QVERIFY(camera::setRigKeys(rig, u"azimuth", {key(0.0, -60.0), key(2.0, 30.0)}).isEmpty());
    QVERIFY(camera::setRigKeys(rig, u"zoom", {key(0.0, 1800.0), key(2.0, 2400.0)}).isEmpty());
    QVERIFY(sync::createNativeRig(f.session, rig, rig.target.point, f.comp, f.write()).isEmpty());
    const std::optional<CameraRig> orbit = f.read(1.0);
    QVERIFY(orbit);
    const std::optional<Mat4> poseBefore = f.cameraWorld(1.0);

    CameraRig free = camera::withMode(*orbit, RigMode::Free, orbit->target.point);
    free.animation = orbit->animation;
    QVERIFY(sync::writeNativeRig(f.session, *f.rig(), *orbit, free, orbit->target.point, f.comp, f.write())
                .isEmpty());
    const std::optional<sync::NativeRig> info = f.rig();
    QVERIFY(info);
    QCOMPARE(info->mode, RigMode::Free);
    QCOMPARE(info->layers.size(), 3);
    const std::optional<CameraRig> back = f.read(1.0);
    QVERIFY(back);
    // Zoom stays keyed; azimuth keys wait for Orbit.
    QCOMPARE(camera::rigKeys(*back, u"zoom").size(), 2);
    QCOMPARE(camera::rigKeys(*back, u"azimuth").size(), 2);
    QVERIFY(info->stash.contains(QStringLiteral("azimuth")));
    // Same camera now (the Free rig is placed where the Orbit camera was).
    const std::optional<Mat4> poseAfter = f.cameraWorld(1.0);
    QVERIFY(poseBefore && poseAfter);
    QVERIFY2(compare(*poseBefore, *poseAfter, 1e-6).isEmpty(), qPrintable(compare(*poseBefore, *poseAfter, 1e-6)));

    // Back to Orbit: the azimuth keys are keys of the Azimuth null again.
    CameraRig orbitAgain = camera::withMode(*back, RigMode::Orbit, back->target.point);
    orbitAgain.animation = back->animation;
    QVERIFY(sync::writeNativeRig(f.session, *f.rig(), *back, orbitAgain, back->target.point, f.comp, f.write())
                .isEmpty());
    const std::optional<sync::NativeRig> info2 = f.rig();
    QVERIFY(info2 && info2->mode == RigMode::Orbit);
    QVERIFY(!info2->stash.contains(QStringLiteral("azimuth")));
    const sync::AeTarget az{info2->layer(sync::RigPart::Azimuth), sync::AeEditProperty::RotationY, -1};
    QCOMPARE(f.session.keyframes(az).size(), 2);
}

void TestNativeRigs::modeChangeKeepsRootTransformAndParent()
{
    // A rotated Root keeps its rotation and the camera keeps its pose.
    Fixture f(1.0);
    const CameraRig rig = testRig(RigMode::Orbit, false);
    QVERIFY(sync::createNativeRig(f.session, rig, rig.target.point, f.comp, f.write()).isEmpty());
    const qint64 root = f.rig()->layer(sync::RigPart::Root);
    QVERIFY(f.session.setValue({root, sync::AeEditProperty::RotationY, -1}, {30.0}).isEmpty());
    QVERIFY(f.session.setValue({root, sync::AeEditProperty::Scale, -1}, {120.0, 120.0, 120.0}).isEmpty());
    const std::optional<Mat4> poseBefore = f.cameraWorld();
    const std::optional<CameraRig> before = f.read();
    CameraRig advanced = camera::withMode(*before, RigMode::Advanced, before->target.point);
    QVERIFY(sync::writeNativeRig(f.session, *f.rig(), *before, advanced, before->target.point, f.comp, f.write())
                .isEmpty());
    const qint64 root2 = f.rig()->layer(sync::RigPart::Root);
    QVERIFY(root2 != root);
    const auto layerOf = [&](qint64 id) {
        const sync::AeCompSnapshot snap = f.session.preview();
        for (const sync::AeLayer &l : snap.layers)
            if (l.id == id)
                return l;
        return sync::AeLayer{};
    };
    QVERIFY(std::abs(layerOf(root2).rotationY.scalar() - 30.0) < 1e-9);
    QVERIFY((layerOf(root2).scale.vec3() - Vec3{120.0, 120.0, 120.0}).length() < 1e-9);
    const std::optional<Mat4> poseAfter = f.cameraWorld();
    QVERIFY(poseBefore && poseAfter);
    QVERIFY2(compare(*poseBefore, *poseAfter, 1e-6).isEmpty(), qPrintable(compare(*poseBefore, *poseAfter, 1e-6)));

    // A parented rig does not change mode (its target is in its parent's
    // space, which a new chain would not keep).
    QVERIFY(f.session.setParent(root2, 1, sync::AeParentMode::KeepPosition).isEmpty());
    QCOMPARE(f.rig()->parentLayer, qint64(1));
    const std::optional<CameraRig> adv = f.read();
    CameraRig orbit = camera::withMode(*adv, RigMode::Orbit, adv->target.point);
    const quint64 serial = f.session.lastUndoSerial();
    QVERIFY(!sync::writeNativeRig(f.session, *f.rig(), *adv, orbit, adv->target.point, f.comp, f.write()).isEmpty());
    QCOMPARE(f.session.lastUndoSerial(), serial);
    QCOMPARE(f.rig()->mode, RigMode::Advanced);
}

void TestNativeRigs::renameAndTargetTags()
{
    Fixture f(1.0);
    const CameraRig rig = testRig(RigMode::Orbit, false);
    QVERIFY(sync::createNativeRig(f.session, rig, rig.target.point, f.comp, f.write()).isEmpty());
    CameraRig after = *f.read();
    after.name = QStringLiteral("Hero Orbit");
    after.flyStep = 250.0;
    after.target.layerId = 1;
    const Vec3 layerPoint = aeCompPointToSpatial(f.comp, {960, 540, 0});
    QVERIFY(sync::writeNativeRig(f.session, *f.rig(), *f.read(), after, layerPoint, f.comp, f.write()).isEmpty());
    const std::optional<sync::NativeRig> info = f.rig();
    QCOMPARE(info->targetLayer, qint64(1));
    QCOMPARE(info->flyStep, 250.0);
    const std::optional<CameraRig> back = f.read();
    QCOMPARE(back->name, QStringLiteral("Hero Orbit"));
    QVERIFY((back->target.point - layerPoint).length() < 1e-9); // placed where the layer is
    QCOMPARE(f.session.nameAfterEdits(info->layer(sync::RigPart::Azimuth)), QStringLiteral("Hero Orbit Azimuth"));
    // One undo step.
    QVERIFY(f.session.undo());
    QCOMPARE(f.read()->name, QStringLiteral("Rig 1"));
}

void TestNativeRigs::layerJsonRoundTrip()
{
    Fixture f(0.9091);
    CameraRig rig = testRig(RigMode::Advanced, false);
    QVERIFY(camera::setRigKeys(rig, u"azimuth", {key(0.0, -60.0), key(2.0, 45.0, anim::Interpolation::Bezier, 12.0)})
                .isEmpty());
    QVERIFY(camera::setRigKeys(rig, u"truck", {key(0.0, 0.0), key(2.0, 300.0)}).isEmpty());
    QVERIFY(sync::createNativeRig(f.session, rig, rig.target.point, f.comp, f.write()).isEmpty());

    sync::NativeCompData data;
    data.uuid = sync::NativeStore::newUuid();
    data.fingerprint = sync::NativeCompFingerprint::of(f.session.base().comp);
    data.layers = f.session.nativeLayers();
    data.nextId = f.nextId;
    data.savedAt = QDateTime::currentDateTimeUtc();
    QString error;
    const std::optional<sync::NativeCompData> back =
        sync::nativeCompDataFromJson(sync::nativeCompDataToJson(data), &error);
    QVERIFY2(back, qPrintable(error));
    QCOMPARE(back->uuid, data.uuid);
    QCOMPARE(back->nextId, data.nextId);
    QCOMPARE(back->layers.size(), data.layers.size());
    QCOMPARE(back->fingerprint.compId, qint64(7));
    QCOMPARE(back->fingerprint.projectPath, QStringLiteral("D:/p/a.aep"));

    // Loaded into another session, the rig is the same at every time.
    Fixture g(0.9091);
    g.session.setNativeLayers(back->layers);
    for (const double t : {0.0, 0.8, 1.6, 2.4}) {
        const QString diff = compareControls(*f.read(t), *g.read(t));
        QVERIFY2(diff.isEmpty(), qPrintable(diff));
        QVERIFY(compare(*f.cameraWorld(t), *g.cameraWorld(t), 1e-9).isEmpty());
    }
    QCOMPARE(camera::rigKeys(*g.read(), u"azimuth"), camera::rigKeys(*f.read(), u"azimuth"));

    // A broken layer fails the whole file.
    QJsonObject json = sync::nativeCompDataToJson(data);
    QJsonArray layers = json.value(QStringLiteral("layers")).toArray();
    QJsonObject first = layers[0].toObject();
    first.insert(QStringLiteral("id"), 5); // not a native id
    layers[0] = first;
    json.insert(QStringLiteral("layers"), layers);
    QVERIFY(!sync::nativeCompDataFromJson(json, &error));
    QVERIFY(!error.isEmpty());
}

void TestNativeRigs::nativeLayersAreNotRecoveryEdits()
{
    Fixture f(1.0);
    const CameraRig rig = testRig(RigMode::Orbit, false);
    QVERIFY(sync::createNativeRig(f.session, rig, rig.target.point, f.comp, f.write()).isEmpty());
    QVERIFY(f.session.setValue({1, sync::AeEditProperty::RotationZ, -1}, {12.0}).isEmpty());
    const QJsonObject json = f.session.exportEdits();
    QVERIFY(json.value(QStringLiteral("created")).toArray().isEmpty());
    QCOMPARE(json.value(QStringLiteral("values")).toArray().size(), 1);
}

void TestNativeRigs::amendedGroupIsOneStep()
{
    Fixture f(1.0);
    QVERIFY(f.session.setValue({1, sync::AeEditProperty::RotationZ, -1}, {10.0}).isEmpty());
    const quint64 first = f.session.lastUndoSerial();
    f.session.beginGroup(true);
    QVERIFY(f.session.setValue({1, sync::AeEditProperty::RotationZ, -1}, {20.0}).isEmpty());
    f.session.endGroup();
    QVERIFY(f.session.lastUndoSerial() > first); // the latest change again
    QVERIFY(f.session.undo());
    QVERIFY(!f.session.canUndo());
    QVERIFY(!f.session.hasEdits());
}

void TestNativeRigs::storeAttachesToTheSameCompOnly()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    sync::NativeStore store(dir.path());
    const sync::AeComp comp = compSnapshot(7, 1.0).comp;
    QVERIFY(store.find(comp).isEmpty());
    sync::NativeCompData data;
    data.uuid = sync::NativeStore::newUuid();
    data.fingerprint = sync::NativeCompFingerprint::of(comp);
    data.savedAt = QDateTime::currentDateTimeUtc();
    QVERIFY(store.save(data).isEmpty());
    QCOMPARE(store.find(comp), data.uuid);

    sync::AeComp renamed = comp;
    renamed.name = QStringLiteral("Renamed");
    QCOMPARE(store.find(renamed), data.uuid);
    sync::AeComp project = compSnapshot(7, 1.0, QStringLiteral("D:/p/other.aep")).comp; // Save As, another project
    QVERIFY(store.find(project).isEmpty());
    sync::AeComp duplicate = compSnapshot(8, 1.0).comp; // a duplicated comp gets a new item id
    QVERIFY(store.find(duplicate).isEmpty());
    sync::AeComp resized = comp;
    resized.width = 1280;
    QVERIFY(store.find(resized).isEmpty());
    QCOMPARE(store.list().size(), 1);

    // Attach: the duplicate takes the data (the user chose it).
    QVERIFY(store.attach(data.uuid, duplicate).isEmpty());
    QCOMPARE(store.find(duplicate), data.uuid);
    QVERIFY(store.find(comp).isEmpty());
    QVERIFY(!store.attach(data.uuid, resized).isEmpty()); // other size: refused

    // Unsaved projects: this session only.
    const sync::AeComp unsaved = compSnapshot(3, 1.0, QString()).comp;
    sync::NativeCompData u;
    u.uuid = sync::NativeStore::newUuid();
    u.fingerprint = sync::NativeCompFingerprint::of(unsaved);
    QVERIFY(store.save(u).isEmpty());
    QCOMPARE(store.find(unsaved), u.uuid);
    sync::NativeStore later(dir.path());
    QVERIFY(later.find(unsaved).isEmpty());
    QCOMPARE(later.list().size(), 2); // still stored: listed, never guessed
}

void TestNativeRigs::storeFallsBackToBackup()
{
    QTemporaryDir dir;
    sync::NativeStore store(dir.path());
    const sync::AeComp comp = compSnapshot(7, 1.0).comp;
    sync::NativeCompData data;
    data.uuid = sync::NativeStore::newUuid();
    data.fingerprint = sync::NativeCompFingerprint::of(comp);
    data.nextId = sync::kAeNativeIdMax - 5;
    QVERIFY(store.save(data).isEmpty());
    data.nextId = sync::kAeNativeIdMax - 9;
    QVERIFY(store.save(data).isEmpty()); // the first version becomes the backup
    {
        QFile f(dir.filePath(data.uuid + QStringLiteral(".json")));
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("{ broken");
    }
    QString note;
    const std::optional<sync::NativeCompData> d = store.load(data.uuid, &note);
    QVERIFY(d);
    QCOMPARE(d->nextId, sync::kAeNativeIdMax - 5);
    QVERIFY(note.contains(QStringLiteral("backup")));
}

QTEST_APPLESS_MAIN(TestNativeRigs)
namespace {

// What After Effects would hold after a commit that did exactly what was
// asked: the view's preview, new layers under positive ids, without SpatialAe's
// own flags.
sync::AeCompSnapshot simulatedAe(const sync::AeEditSession &view, QHash<qint64, qint64> *created)
{
    sync::AeCompSnapshot after = view.preview();
    qint64 next = 100;
    for (const sync::AeLayer &l : after.layers)
        if (l.id < 0)
            created->insert(l.id, next++);
    for (sync::AeLayer &l : after.layers) {
        l.id = created->value(l.id, l.id);
        l.parentId = created->value(l.parentId, l.parentId);
        l.flags.removeIf([](const QString &f) { return f == QLatin1String("native") || f.startsWith(QLatin1String("spatialae:")); });
    }
    return after;
}

QStringList opNames(const sync::AeCommitPlan &plan)
{
    QStringList out;
    for (const QJsonValue &op : plan.params.value(QStringLiteral("ops")).toArray())
        out << op.toObject().value(QStringLiteral("op")).toString();
    return out;
}

} // namespace

void TestNativeRigs::commitMakesRigLayersAeLayers()
{
    // Commit sends a rig's layers as new layers with every value and key
    // (docs/decisions/0002, D1); once AE has them, the rig reads back from
    // the AE layers, and later edits are ordinary pending AE edits.
    Fixture f(1.0);
    CameraRig rig = testRig(RigMode::Advanced, false);
    using I = anim::Interpolation;
    QVERIFY(camera::setRigKeys(rig, u"azimuth", {key(0.0, -60.0), key(2.0, 45.0, I::Bezier, 30.0, 60.0)}).isEmpty());
    QVERIFY(camera::setRigKeys(rig, u"zoom", {key(0.0, 1800.0, I::Hold), key(2.0, 2400.0, I::Linear)}).isEmpty());
    QVERIFY(sync::createNativeRig(f.session, rig, rig.target.point, f.comp, f.write()).isEmpty());
    const int nativeCount = f.session.nativeLayerCount();
    QVERIFY(nativeCount > 1);
    QVERIFY(!f.session.hasEdits()); // native layers are not AE edits

    const sync::AeEditSession view = f.session.withNativeAsNew();
    QCOMPARE(view.nativeLayerCount(), 0);
    const sync::AeCommitPlan plan = view.plan(QStringLiteral("SpatialAe Edit"));
    const QStringList ops = opNames(plan);
    QCOMPARE(ops.count(QStringLiteral("createLayer")), nativeCount);
    QVERIFY(ops.contains(QStringLiteral("setKey")));
    QVERIFY(ops.contains(QStringLiteral("setInterpolation")));
    QVERIFY(ops.contains(QStringLiteral("setParent")));
    // A one-node camera is asked for as one.
    for (const QJsonValue &op : plan.params.value(QStringLiteral("ops")).toArray()) {
        const QJsonObject o = op.toObject();
        if (o.value(QStringLiteral("op")).toString() == QLatin1String("createLayer") &&
            o.value(QStringLiteral("kind")).toString() == QLatin1String("camera"))
            QCOMPARE(o.value(QStringLiteral("twoNode")).toBool(true), false);
    }

    QHash<qint64, qint64> created;
    const sync::AeCompSnapshot after = simulatedAe(view, &created);
    const sync::AeVerification v = view.verify(after, created);
    QVERIFY2(v.notApplied.isEmpty(), qPrintable(v.notApplied.join(QStringLiteral("; "))));
    QVERIFY2(v.unexpected.isEmpty(), qPrintable(v.unexpected.join(QStringLiteral("; "))));
    QVERIFY(v.ok);

    // As SceneViewModel::finishVerification: tags move to the AE layers.
    QList<sync::AeLayer> stillNative;
    const QMap<qint64, QStringList> tags =
        sync::committedLayerTags(f.session.nativeLayers(), created, after, {}, &stillNative);
    QVERIFY(stillNative.isEmpty());
    QCOMPARE(tags.size(), nativeCount);
    f.session.setBase(after);
    f.session.setNativeLayers(stillNative);
    f.session.setAeLayerTags(tags);
    QCOMPARE(f.session.nativeLayerCount(), 0);
    const std::optional<sync::NativeRig> info = f.rig();
    QVERIFY(info);
    QVERIFY(info->cameraLayer() > 0);
    const std::optional<CameraRig> back = f.read();
    QVERIFY(back);
    QVERIFY2(compareControls(camera::rigAtTime(rig, 0.0), *back).isEmpty(),
             qPrintable(compareControls(camera::rigAtTime(rig, 0.0), *back)));
    QCOMPARE(camera::rigKeys(*back, QStringLiteral("azimuth")).size(), 2);
    for (int frame = 0; frame <= 60; frame += 5) {
        const std::optional<CameraRig> at = f.read(frame / 25.0);
        QVERIFY(at);
        const QString diff = compareControls(camera::rigAtTime(rig, frame / 25.0), *at);
        QVERIFY2(diff.isEmpty(), qPrintable(diff));
    }

    // A later change is a pending AE edit on those layers.
    CameraRig edited = *back;
    edited.truck += 120.0;
    QVERIFY(sync::writeNativeRig(f.session, *info, *back, edited, rig.target.point, f.comp, f.write()).isEmpty());
    QVERIFY(f.session.hasEdits());
    QVERIFY(f.session.editCount() > 0);
    // The tags stay through Discard and a new read of the same comp.
    f.session.discard();
    QVERIFY(f.rig());
    f.session.setBase(after);
    QVERIFY(f.rig());
}

void TestNativeRigs::deleteLayersIsPendingAndSafe()
{
    // Deleting: native layers go at once; AE layers are deleted by the
    // commit (pending, undoable); a parent of a layer that stays, or a
    // locked layer, is refused.
    Fixture f(1.0);
    CameraRig rig = testRig(RigMode::Orbit, false);
    QVERIFY(sync::createNativeRig(f.session, rig, rig.target.point, f.comp, f.write()).isEmpty());
    std::optional<sync::NativeRig> info = f.rig();
    QVERIFY(info);
    QVERIFY(!f.session.deleteLayers({info->topLayer()}).isEmpty()); // its children stay
    QVERIFY(sync::removeNativeRig(f.session, *info).isEmpty());
    QCOMPARE(f.session.nativeLayerCount(), 0);
    QVERIFY(!f.rig());
    QVERIFY(f.session.undo());
    QVERIFY(f.rig());

    // An After Effects layer: pending until Commit.
    QVERIFY(f.session.deleteLayers({1}).isEmpty());
    QVERIFY(f.session.isDeleted(1));
    QVERIFY(f.session.hasEdits());
    QCOMPARE(f.session.editCount(), 1);
    const sync::AeCompSnapshot preview = f.session.preview();
    QVERIFY(std::none_of(preview.layers.cbegin(), preview.layers.cend(), [](const sync::AeLayer &l) { return l.id == 1; }));
    const sync::AeEditSession view = f.session.withNativeAsNew();
    QVERIFY(opNames(view.plan(QStringLiteral("x"))).contains(QStringLiteral("deleteLayer")));
    QHash<qint64, qint64> created;
    const sync::AeCompSnapshot after = simulatedAe(view, &created);
    const sync::AeVerification v = view.verify(after, created);
    QVERIFY2(v.ok, qPrintable((v.notApplied + v.unexpected).join(QStringLiteral("; "))));
    QVERIFY(f.session.undo());
    QVERIFY(!f.session.isDeleted(1));

    // Locked in AE: refused.
    QVERIFY(f.session.setSwitch(1, sync::AeLayerSwitch::Locked, true).isEmpty());
    QVERIFY(!f.session.deleteLayers({1}).isEmpty());
}

void TestNativeRigs::deleteKeepsChildrenAndTargets()
{
    // The Delete key: a rig part takes its rig; a deleted parent leaves its
    // children where they are, unparented; a rig aimed at a deleted layer
    // keeps aiming at the same point.
    Fixture f(1.0);
    CameraRig a = testRig(RigMode::Orbit, false);
    QVERIFY(sync::createNativeRig(f.session, a, a.target.point, f.comp, f.write()).isEmpty());
    CameraRig b = testRig(RigMode::Orbit, false);
    b.id = QStringLiteral("rig-2");
    b.name = QStringLiteral("Rig 2");
    b.target.layerId = 1;
    QVERIFY(sync::createNativeRig(f.session, b, a.target.point, f.comp, f.write()).isEmpty());
    std::optional<sync::NativeRig> ra = f.rig(), rb = f.rig(QStringLiteral("rig-2"));
    QVERIFY(ra && rb);
    QCOMPARE(rb->targetLayer, 1);
    // Rig 1 under the AE null.
    QVERIFY(f.session.setParent(ra->topLayer(), 1, sync::AeParentMode::KeepPosition).isEmpty());
    const std::optional<Mat4> before = f.cameraWorld();
    QVERIFY(before);

    QList<qint64> deleted;
    QVERIFY(sync::deleteLayersWithRigs(f.session, {1}, &deleted).isEmpty());
    QCOMPARE(deleted, QList<qint64>{1});
    QVERIFY(f.session.isDeleted(1));
    ra = f.rig();
    QVERIFY(ra);
    QCOMPARE(ra->parentLayer, 0);
    const std::optional<Mat4> after = f.cameraWorld();
    QVERIFY(after);
    QVERIFY2(compare(*before, *after, 1e-6).isEmpty(), qPrintable(compare(*before, *after, 1e-6)));
    rb = f.rig(QStringLiteral("rig-2"));
    QVERIFY(rb);
    QCOMPARE(rb->targetLayer, 0);

    // One part of rig 2 deletes all of it.
    const qsizetype layersOfB = rb->layerIds().size();
    QVERIFY(sync::deleteLayersWithRigs(f.session, {rb->cameraLayer()}, &deleted).isEmpty());
    QCOMPARE(deleted.size(), layersOfB);
    QVERIFY(!f.rig(QStringLiteral("rig-2")));
    QVERIFY(f.rig());
}

void TestNativeRigs::expandUnifiedRigForCommit()
{
    // Orbit rig with multi-revolution Azimuth expands to AE null hierarchy + camera on commit.
    {
        Fixture f(1.0);
        CameraRig rig = testRig(RigMode::Orbit, false);
        rig.azimuth = 765.0; // 2x 45.0°
        QVERIFY(camera::setRigKeys(rig, u"azimuth", {key(0.0, 0.0), key(2.0, 765.0)}).isEmpty());
        camera::PathContext ctx;
        ctx.frame = f.comp;
        ctx.frameDuration = 0.04;
        ctx.defaultZoom = 2666.7;
        QString summary;
        QVERIFY2(sync::expandRigForCommit(f.session, rig, rig.target.point, f.comp, f.write(), ctx, &summary).isEmpty(),
                 qPrintable(summary));
        QVERIFY(summary.contains(QStringLiteral("null hierarchy + camera")));
        const sync::AeEditSession view = f.session.withNativeAsNew();
        const QJsonArray ops = view.plan(QStringLiteral("commit unified rig")).params.value(QStringLiteral("ops")).toArray();
        int createdNulls = 0, createdCams = 0;
        for (const QJsonValue &v : ops) {
            const QJsonObject o = v.toObject();
            if (o.value(QStringLiteral("op")).toString() == QStringLiteral("createLayer")) {
                if (o.value(QStringLiteral("kind")).toString() == QStringLiteral("camera"))
                    ++createdCams;
                else
                    ++createdNulls;
            }
        }
        QCOMPARE(createdCams, 1);
        QCOMPARE(createdNulls, 3); // Root, Azimuth, Elevation
        QHash<qint64, qint64> created;
        const sync::AeCompSnapshot after = simulatedAe(view, &created);
        const sync::AeVerification ver = view.verify(after, created);
        QVERIFY2(ver.ok, qPrintable((ver.notApplied + ver.unexpected).join(QStringLiteral("; "))));
    }

    // Path / preset rig expands into a two-node AE camera with path keys on commit.
    {
        Fixture f(1.0);
        CameraRig rig;
        rig.id = QStringLiteral("path-1");
        rig.name = QStringLiteral("Preset Orbit");
        rig.mode = RigMode::Path;
        camera::PresetStart from;
        from.camera = {960, 540, -1500};
        from.target = {960, 540, 0};
        from.zoom = 2666.7;
        from.start = 0.0;
        from.duration = 2.0;
        rig.path = camera::makePresetPath(camera::PathPreset::Orbit, from, 90.0);
        rig.path.timing = camera::PathTiming::Manual;
        camera::PathContext ctx;
        ctx.frame = f.comp;
        ctx.frameDuration = 0.04;
        ctx.defaultZoom = 2666.7;
        QString summary;
        const QString why = sync::expandRigForCommit(f.session, rig, {}, f.comp, f.write(), ctx, &summary);
        QVERIFY2(why.isEmpty(), qPrintable(why));
        QVERIFY(summary.contains(QStringLiteral("two-node AE camera")));
        const QJsonArray ops = f.session.plan(QStringLiteral("commit preset rig")).params.value(QStringLiteral("ops")).toArray();
        QVERIFY(!ops.isEmpty());
        QCOMPARE(ops.first().toObject().value(QStringLiteral("op")).toString(), QStringLiteral("createLayer"));
    }
    // Its depth of field goes with it: a keyed Focus Distance with a stacked
    // layer, and an unkeyed Aperture.
    {
        Fixture f(1.0);
        CameraRig rig;
        rig.id = QStringLiteral("path-2");
        rig.name = QStringLiteral("Focus Path");
        rig.mode = RigMode::Path;
        camera::PresetStart from;
        from.camera = {960, 540, -1500};
        from.target = {960, 540, 0};
        from.zoom = 2666.7;
        from.duration = 2.0;
        rig.path = camera::makePresetPath(camera::PathPreset::Orbit, from, 90.0);
        rig.path.timing = camera::PathTiming::Manual;
        rig.depthOfField = true;
        rig.aperture = 40.0;
        QCOMPARE(camera::setRigKeys(rig, u"focusDistance", {key(0.0, 1000.0, anim::Interpolation::Linear), key(2.0, 2000.0, anim::Interpolation::Linear)}), QString());
        const QString layer = camera::addRigMotionLayer(rig, u"focusDistance");
        QCOMPARE(camera::setRigKeys(rig, layer, {key(0.0, 0.0, anim::Interpolation::Linear), key(1.0, 100.0, anim::Interpolation::Linear)}), QString());
        const QString fixed = camera::addRigMotionLayer(rig, u"aperture");
        camera::setRigParamValue(rig, fixed, anim::Value::scalar(5.0));
        camera::PathContext ctx;
        ctx.frame = f.comp;
        ctx.frameDuration = 0.04;
        QString summary;
        qint64 cam = 0;
        const QString why = sync::expandRigForCommit(f.session, rig, {}, f.comp, f.write(), ctx, &summary, &cam);
        QVERIFY2(why.isEmpty(), qPrintable(why));
        QVERIFY(cam != 0);
        const auto focus = f.session.keyframes({cam, sync::AeEditProperty::FocusDistance, -1});
        QCOMPARE(focus.size(), 3); // at 0, 1 and 2 s
        QCOMPARE(focus[1].value[0], 1600.0);
        QCOMPARE(focus[2].value[0], 2100.0);
        const sync::AeCompSnapshot after = f.session.preview();
        const auto made = std::find_if(after.layers.cbegin(), after.layers.cend(),
                                       [&](const sync::AeLayer &l) { return l.id == cam; });
        QVERIFY(made != after.layers.cend());
        QCOMPARE(made->depthOfField.scalar(), 1.0);
        QCOMPARE(made->aperture.scalar(), 45.0);
    }
}

void TestNativeRigs::motionLayersBecomeNulls_data()
{
    rigRoundTrip_data();
}

void TestNativeRigs::motionLayersBecomeNulls()
{
    // Every value of the mode with two eased layers: one null per layer, each
    // with that layer's own keys, and the camera where the rig has it at
    // every frame.
    QFETCH(double, par);
    QFETCH(int, mode);
    QFETCH(bool, lookAt);
    Fixture f(par);
    CameraRig rig = testRig(static_cast<RigMode>(mode), lookAt);
    if (rig.mode == RigMode::Orbit || rig.mode == RigMode::Advanced)
        QVERIFY(camera::setRigKeys(rig, u"azimuth", {key(0.0, -60.0), key(2.0, 45.0)}).isEmpty());
    using I = anim::Interpolation;
    int nulls = 0;
    QStringList stacked;
    for (const camera::RigParam &p : camera::rigParams()) {
        if (!camera::rigParamUsed(rig, p.id) || sync::isRigMotionOnCamera(rig.mode, rig.lookAt, p.id))
            continue;
        for (int n = 0; n < 2; ++n) {
            const QString t = camera::addRigMotionLayer(rig, p.id);
            QList<anim::Keyframe> keys{key(0.2 + n, 0.0, I::Bezier, 0.0, 20.0 + 30.0 * n),
                                       key(1.0 + n, 11.0 - 25.0 * n, I::Bezier, 3.0, 70.0), key(2.4, 5.0, I::Linear)};
            if (p.dimensions == 3)
                for (anim::Keyframe &k : keys) {
                    const double v = k.value.v[0];
                    k.value = anim::Value::vec3({v, -2.0 * v, 3.0 * v + 1.0});
                    if (!k.inEase.isEmpty()) // another ease per axis
                        k.inEase = k.outEase = {{0.0, 20.0}, {4.0, 50.0}, {-9.0, 33.0}};
                }
            QCOMPARE(camera::setRigKeys(rig, t, keys), QString());
            stacked << t;
            ++nulls;
        }
    }
    QVERIFY(nulls >= 2);
    // One turned off is left out.
    const QString off = camera::addRigMotionLayer(rig, camera::rigMotionLayer(rig, stacked.first())->param);
    QVERIFY(camera::setRigMotionLayerEnabled(rig, off, false));
    const bool rolls = !lookAt;
    const int tilt = rolls && rig.mode != RigMode::Orbit ? 1 : 0; // the camera's tilt, above the roll layers

    Fixture plain(par);
    camera::PathContext ctx;
    ctx.frame = f.comp;
    ctx.frameDuration = 0.04;
    const CameraRig base = camera::withoutMotionLayers(rig);
    QCOMPARE(sync::expandRigForCommit(plain.session, base, rig.target.point, plain.comp, plain.write(), ctx), QString());
    QCOMPARE(sync::expandRigForCommit(f.session, rig, rig.target.point, f.comp, f.write(), ctx), QString());
    QCOMPARE(f.session.nativeLayerCount(), plain.session.nativeLayerCount() + nulls + tilt);

    // Named after the layer, tagged as the rig's, with only its own keys.
    const sync::AeCompSnapshot snap = f.session.preview();
    for (const QString &t : std::as_const(stacked)) {
        const camera::RigMotionLayer *m = camera::rigMotionLayer(rig, t);
        int found = 0;
        for (const sync::AeLayer &l : snap.layers) {
            if (!l.flags.contains(QStringLiteral("spatialae:motionLayer=") + t))
                continue;
            ++found;
            QCOMPARE(l.name, QStringLiteral("Rig 1 ") + m->name);
            QCOMPARE(sync::nativeRigOf(l), rig.id);
            QVERIFY(!l.isCamera());
            QVERIFY(l.parentId != 0 || m->param == u"position" || m->param == u"targetPoint");
            int keyed = 0;
            for (const sync::AeEditProperty p : sync::kAeEditProperties) {
                const sync::AeProperty &x = sync::aeLayerProperty(l, p);
                keyed += x.keyframes.isEmpty() ? 0 : 1;
                for (const sync::AeDimension &d : x.dimensions)
                    keyed += d.keyframes.isEmpty() ? 0 : 1;
            }
            QCOMPARE(keyed, camera::rigParam(t)->dimensions);
        }
        QCOMPARE(found, 1);
    }

    for (int frame = 0; frame <= 75; ++frame) {
        const double t = frame / 25.0;
        const Vec3 target = camera::rigAtTime(rig, t).target.point;
        const Mat4 want = poseMatrix(camera::rigPoseAt(rig, target, t, ctx));
        const std::optional<Mat4> got = f.cameraWorld(t);
        QVERIFY(got);
        // The look-at camera's point of interest takes the layers back with
        // keys of its own: exact on frames when they were baked per frame.
        const QString diff = compare(want, *got, 1e-5);
        QVERIFY2(diff.isEmpty(), qPrintable(QStringLiteral("frame %1: %2").arg(frame).arg(diff)));
    }

    // After Effects takes it, and every layer it makes is hidden in SpatialAe.
    const sync::AeEditSession view = f.session.withNativeAsNew();
    QHash<qint64, qint64> created;
    const sync::AeCompSnapshot after = simulatedAe(view, &created);
    const sync::AeVerification ver = view.verify(after, created);
    QVERIFY2(ver.ok, qPrintable((ver.notApplied + ver.unexpected).join(QStringLiteral("; "))));
    QMap<qint64, QStringList> tags = sync::committedLayerTags(f.session.nativeLayers(), created, after, {}, nullptr);
    QCOMPARE(tags.size(), created.size());
    for (QStringList &t : tags) {
        QVERIFY(t.contains(QStringLiteral("spatialae:rig=") + rig.id));
        t << QLatin1String(sync::kBakedOutputTag); // as SceneViewModel::finishVerification
    }
    f.session.setBase(after);
    f.session.setNativeLayers({});
    f.session.setAeLayerTags(tags);
    int hidden = 0, shown = 0;
    for (const sync::AeLayer &l : f.session.preview().layers)
        (sync::isBakedOutputLayer(l) ? hidden : shown) += 1;
    QCOMPARE(hidden, plain.session.nativeLayerCount() + nulls + tilt);
    QCOMPARE(shown, 1); // the comp's own null
    // The next commit replaces all of them.
    QList<qint64> gone;
    QCOMPARE(sync::deleteLayersWithRigs(f.session, {tags.firstKey()}, &gone), QString());
    QCOMPARE(gone.size(), hidden);
}

void TestNativeRigs::shakeIsBakedOnItsOwnCamera_data()
{
    rigRoundTrip_data();
}

void TestNativeRigs::shakeIsBakedOnItsOwnCamera()
{
    // What After Effects gets shows the shaken rig on every frame, the rig's
    // own keys stay apart from it, and one op per property carries the bake.
    QFETCH(double, par);
    QFETCH(int, mode);
    QFETCH(bool, lookAt);
    Fixture f(par);
    CameraRig rig = testRig(static_cast<RigMode>(mode), lookAt);
    const QString animated = rig.mode == RigMode::Free ? QStringLiteral("position") : QStringLiteral("azimuth");
    if (rig.mode == RigMode::Free) {
        anim::Keyframe a = key(0.0, 0.0), b = key(3.0, 0.0);
        a.value = anim::Value::vec3({150, -220, 1800});
        b.value = anim::Value::vec3({-400, 60, 1500});
        a.inEase = a.outEase = b.inEase = b.outEase = {{0.0, 40.0}, {0.0, 40.0}, {0.0, 40.0}};
        QCOMPARE(camera::setRigKeys(rig, animated, {a, b}), QString());
    } else {
        QCOMPARE(camera::setRigKeys(rig, animated, {key(0.0, -60.0), key(3.0, 400.0)}), QString());
    }
    rig.shake = {true, 2.2, 18.0, 1.5, 7, camera::ShakeCommit::Bake};
    camera::PathContext ctx;
    ctx.frame = f.comp;
    ctx.frameDuration = 0.04;
    const CameraRig before = rig;
    qint64 cam = 0;
    const QString why = sync::expandRigForCommit(f.session, rig, rig.target.point, f.comp, f.write(), ctx, nullptr, &cam);
    QVERIFY2(why.isEmpty(), qPrintable(why));
    QCOMPARE(rig, before);

    const sync::AeEditSession view = f.session.withNativeAsNew();
    QHash<qint64, qint64> created;
    const sync::AeCompSnapshot after = simulatedAe(view, &created);
    const sync::AeVerification ver = view.verify(after, created);
    QVERIFY2(ver.ok, qPrintable((ver.notApplied + ver.unexpected).join(QStringLiteral("; "))));
    qint64 aeCam = 0;
    for (const sync::AeLayer &l : after.layers)
        if (l.isCamera())
            aeCam = l.id;
    QVERIFY(aeCam > 0);
    QCOMPARE(cam != 0, lookAt); // a camera that aims by itself is baked whole
    for (int frame = 0; frame <= 250; frame += 5) {
        const double t = frame * 0.04;
        const sync::AeImportResult scene = sync::importAeComp(sync::aeSnapshotAtTime(after, t).snapshot);
        QVERIFY(scene.ok());
        const std::optional<Mat4> got = scene.scene.worldMatrix(scene.objectForLayer.value(aeCam));
        QVERIFY(got);
        const Mat4 want = poseMatrix(camera::rigShownPoseAt(rig, rig.target.point, t, ctx));
        // Baked numbers are rounded to 1e-5.
        const QString diff = compare(want, *got, 2e-3);
        QVERIFY2(diff.isEmpty(), qPrintable(QStringLiteral("frame %1: %2").arg(frame).arg(diff)));
    }

    // Without setKeys the bake is far over the limit; with it, a few ops.
    QVERIFY(view.plan(QStringLiteral("x")).opCount > 1000);
    const sync::AeCommitPlan plan = view.plan(QStringLiteral("x"), {.bulkKeys = true});
    QVERIFY2(plan.opCount < 100, qPrintable(QString::number(plan.opCount)));
    int bulk = 0;
    for (const QJsonValue &v : plan.params.value(QStringLiteral("ops")).toArray()) {
        const QJsonObject o = v.toObject();
        if (o.value(QStringLiteral("op")) != QLatin1String("setKeys"))
            continue;
        ++bulk;
        QCOMPARE(o.value(QStringLiteral("values")).toArray().size(), 251);
        QCOMPARE(o.value(QStringLiteral("start")).toArray(), (QJsonArray{0, 25}));
        QCOMPARE(o.value(QStringLiteral("step")).toArray(), (QJsonArray{1, 25}));
    }
    QVERIFY(bulk >= 3);

    // Off again: the commit is the rig's, exactly as if it never had a shake.
    CameraRig off = rig, never = rig;
    off.shake.enabled = false;
    never.shake = {};
    Fixture a(par), b(par);
    QCOMPARE(sync::expandRigForCommit(a.session, off, rig.target.point, a.comp, a.write(), ctx), QString());
    QCOMPARE(sync::expandRigForCommit(b.session, never, rig.target.point, b.comp, b.write(), ctx), QString());
    QCOMPARE(a.session.withNativeAsNew().plan(QStringLiteral("x")).params,
             b.session.withNativeAsNew().plan(QStringLiteral("x")).params);
}

void TestNativeRigs::shakeAsWiggle_data()
{
    rigRoundTrip_data();
}

void TestNativeRigs::shakeAsWiggle()
{
    QFETCH(double, par);
    QFETCH(int, mode);
    QFETCH(bool, lookAt);
    Fixture f(par);
    CameraRig rig = testRig(static_cast<RigMode>(mode), lookAt);
    rig.shake = {true, 2.5, 12.0, 0.75, 3, camera::ShakeCommit::Wiggle};
    camera::PathContext ctx;
    ctx.frame = f.comp;
    ctx.frameDuration = 0.04;
    QCOMPARE(sync::expandRigForCommit(f.session, rig, rig.target.point, f.comp, f.write(), ctx), QString());
    const sync::AeEditSession view = f.session.withNativeAsNew();
    QVERIFY(view.hasWiggles());
    const sync::AeCommitPlan plan = view.plan(QStringLiteral("x"), {.bulkKeys = true});
    QStringList wiggles;
    QSet<double> seeds;
    for (const QJsonValue &v : plan.params.value(QStringLiteral("ops")).toArray()) {
        const QJsonObject o = v.toObject();
        QVERIFY(o.value(QStringLiteral("op")) != QLatin1String("setKeys"));
        if (o.value(QStringLiteral("op")) != QLatin1String("setWiggle"))
            continue;
        const QString property = o.value(QStringLiteral("property")).toString();
        wiggles << property;
        seeds << o.value(QStringLiteral("seed")).toDouble();
        QCOMPARE(o.value(QStringLiteral("frequency")).toDouble(), 2.5);
        QCOMPARE(o.value(QStringLiteral("amplitude")).toDouble(), property == u"position" ? 12.0 : 0.75);
    }
    QCOMPARE(wiggles.size(), 4); // Position, X/Y/Z Rotation
    QCOMPARE(seeds.size(), 4);   // each its own, or they would all move alike
    QCOMPARE(sync::aeWiggleExpression({2.5, 12.0, 0}), QStringLiteral("wiggle(2.5, 12)"));
    QCOMPARE(sync::aeWiggleExpression({2.5, 0.75, 13}), QStringLiteral("seedRandom(13, true); wiggle(2.5, 0.75)"));

    // The commit counts as done only when After Effects has the expressions.
    QHash<qint64, qint64> created;
    sync::AeCompSnapshot after = simulatedAe(view, &created);
    const sync::AeVerification missing = view.verify(after, created);
    QVERIFY(!missing.ok);
    QCOMPARE(missing.notApplied.size(), 4);
    for (sync::AeLayer &l : after.layers) {
        if (!l.isCamera())
            continue;
        for (sync::AeProperty *p : {&l.position, &l.rotationX, &l.rotationY, &l.rotationZ}) {
            p->hasExpression = p->expressionEnabled = true;
            p->expression = QStringLiteral("wiggle(2.5, 1)");
            p->preExpressionValue = p->value;
            for (double &v : p->value)
                v += 3.0; // what the wiggle adds now
        }
    }
    const sync::AeVerification ver = view.verify(after, created);
    QVERIFY2(ver.ok, qPrintable((ver.notApplied + ver.unexpected).join(QStringLiteral("; "))));
}

void TestNativeRigs::motionLayersWithoutLimit()
{
    Fixture f(1.0);
    CameraRig rig = testRig(RigMode::Orbit, false);
    for (int i = 0; i < 60; ++i) {
        const QString t = camera::addRigMotionLayer(rig, u"azimuth");
        QCOMPARE(camera::setRigKeys(rig, t, {key(0.0, 0.0), key(1.0 + 0.04 * i, 3.0)}), QString());
    }
    camera::PathContext ctx;
    ctx.frame = f.comp;
    ctx.frameDuration = 0.04;
    QCOMPARE(sync::expandRigForCommit(f.session, rig, rig.target.point, f.comp, f.write(), ctx), QString());
    QCOMPARE(f.session.nativeLayerCount(), 4 + 60);
    for (const double t : {0.0, 0.52, 1.2, 4.0}) {
        const QString diff = compare(poseMatrix(camera::rigPoseAt(rig, rig.target.point, t, ctx)), *f.cameraWorld(t), 1e-6);
        QVERIFY2(diff.isEmpty(), qPrintable(diff));
    }
}

void TestNativeRigs::motionLayersOnTheCamera()
{
    // Lens values have no null to go on: summed on the camera. One eased
    // track keeps its keys; straight ones keep their times; several eased
    // ones become a key per frame, which is said.
    using I = anim::Interpolation;
    const auto run = [&](const QList<QList<anim::Keyframe>> &tracks, qsizetype keys, bool said) {
        Fixture f(1.0);
        CameraRig rig = testRig(RigMode::Orbit, false);
        rig.depthOfField = true;
        QVERIFY(camera::setRigParamValue(rig, camera::addRigMotionLayer(rig, u"zoom"), anim::Value::scalar(50.0)));
        QVERIFY(camera::setRigParamValue(rig, camera::addRigMotionLayer(rig, u"focusDistance"), anim::Value::scalar(-20.0)));
        for (const QList<anim::Keyframe> &k : tracks)
            QCOMPARE(camera::setRigKeys(rig, camera::addRigMotionLayer(rig, u"zoom"), k), QString());
        camera::PathContext ctx;
        ctx.frame = f.comp;
        ctx.frameDuration = 0.04;
        QCOMPARE(sync::expandRigForCommit(f.session, rig, rig.target.point, f.comp, f.write(), ctx), QString());
        QCOMPARE(f.session.nativeLayerCount(), 4); // no nulls for them
        QCOMPARE(camera::rigKeys(*f.read(), u"zoom").size(), keys);
        QCOMPARE(!f.notes.isEmpty(), said);
        for (int frame = 0; frame <= 60; ++frame) {
            const double t = frame / 25.0;
            const double want = camera::rigAtTime(rig, t).zoom, got = f.read(t)->zoom;
            QVERIFY2(std::abs(want - got) < 1e-6, qPrintable(QStringLiteral("%1: %2 / %3").arg(t).arg(want).arg(got)));
        }
        QCOMPARE(f.read()->focusDistance, 1480.0);
    };
    run({}, 0, false);
    run({{key(0.0, 0.0), key(2.0, 300.0)}}, 2, false);
    run({{key(0.0, 0.0, I::Linear), key(2.0, 300.0, I::Linear)}, {key(0.4, 10.0, I::Linear), key(1.0, 0.0, I::Linear)}}, 4,
        false);
    run({{key(0.0, 0.0), key(2.0, 300.0)}, {key(0.4, 10.0), key(1.0, 0.0)}}, 51, true);
}

#include "tst_nativerigs.moc"

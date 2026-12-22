// Checks for docs/decisions/0002 D4: a rig as After Effects layers.
//
// V2: the camera pose of every rig mode (camera::rigPose, the formulas the
//     viewport uses) equals the composed AE layer chain (sync::rigLayerChain,
//     composed with the measured layer conventions), at pixel aspects 1.0,
//     0.9091 and 1.3333, over a grid of values.
// V1: each control's map (sync::rigControlMaps) matches the chain, and keys
//     mapped with anim::affineKeys sample to the mapped values at every
//     frame, for Linear, Bezier (any speed and influence) and Hold keys.
#include "Animation/KeyEditing.h"
#include "Animation/Sampling.h"
#include "Camera/CameraRig.h"
#include "Sync/AeRigLayers.h"
#include "Sync/AeSceneImport.h"

#include <QtTest/QtTest>

#include <cmath>
#include <numbers>

using namespace spatialae;
using namespace spatialae::math;
using camera::CameraRig;
using camera::RigMode;

namespace {

Mat4 poseMatrix(const camera::RigPose &p)
{
    return Mat4::translation(p.position) * Mat4::rotation(p.rotation);
}

Quat rotationOf(const Mat4 &m)
{
    const Vec3 c0 = m.column3(0), c1 = m.column3(1), c2 = m.column3(2);
    return Quat::fromRotationColumns(c0 / c0.length(), c1 / c1.length(), c2 / c2.length());
}

double angleBetween(const Quat &a, const Quat &b)
{
    const Quat d = a.conjugated() * b;
    return 2.0 * std::acos(std::min(1.0, std::abs(d.w))) * 180.0 / std::numbers::pi;
}

QString compare(const Mat4 &expected, const Mat4 &actual)
{
    const double dp = (expected.translationPart() - actual.translationPart()).length();
    const double da = angleBetween(rotationOf(expected), rotationOf(actual));
    // The chain's camera matrix must be a pure rotation (no scale, no shear).
    double dScale = 0.0;
    for (int c = 0; c < 3; ++c)
        dScale = std::max(dScale, std::abs(actual.column3(c).length() - 1.0));
    if (dp < 1e-6 && da < 1e-6 && dScale < 1e-9)
        return {};
    return QStringLiteral("off by %1 px, %2 deg, scale %3").arg(dp).arg(da).arg(dScale);
}

double layerValue(const sync::RigChain &chain, sync::RigPart part, sync::AeEditProperty property, int dimension,
                  bool *found)
{
    *found = false;
    for (const sync::RigChainLayer &l : chain.layers) {
        if (l.part != part)
            continue;
        const AeTransformValues &v = l.values;
        const auto pick = [&](const Vec3 &x) { return dimension == 0 ? x.x : dimension == 1 ? x.y : x.z; };
        *found = true;
        switch (property) {
        case sync::AeEditProperty::Position: return pick(v.position);
        case sync::AeEditProperty::RotationX: return v.rotation.x;
        case sync::AeEditProperty::RotationY: return v.rotation.y;
        case sync::AeEditProperty::RotationZ: return v.rotation.z;
        case sync::AeEditProperty::Zoom: return l.zoom;
        default: *found = false; return 0.0;
        }
    }
    return 0.0;
}

double *control(CameraRig &rig, const QString &id)
{
    if (id == u"pan") return &rig.pan;
    if (id == u"tilt") return &rig.tilt;
    if (id == u"roll") return &rig.roll;
    if (id == u"azimuth") return &rig.azimuth;
    if (id == u"elevation") return &rig.elevation;
    if (id == u"distance") return &rig.distance;
    if (id == u"truck") return &rig.truck;
    if (id == u"pedestal") return &rig.pedestal;
    if (id == u"headPan") return &rig.headPan;
    if (id == u"headTilt") return &rig.headTilt;
    if (id == u"zoom") return &rig.zoom;
    return nullptr;
}

anim::Keyframe key(double t, double v, anim::Interpolation in, anim::Interpolation out, double inSpeed = 0.0,
                   double inInfluence = 33.3, double outSpeed = 0.0, double outInfluence = 33.3)
{
    anim::Keyframe k;
    k.time = t;
    k.value = anim::Value::scalar(v);
    k.inInterpolation = in;
    k.outInterpolation = out;
    if (in == anim::Interpolation::Bezier)
        k.inEase = {anim::TemporalEase{inSpeed, inInfluence}};
    if (out == anim::Interpolation::Bezier)
        k.outEase = {anim::TemporalEase{outSpeed, outInfluence}};
    return k;
}

sync::AeProperty prop(const char *type, QList<double> value)
{
    sync::AeProperty p;
    p.present = true;
    p.streamType = QLatin1String(type);
    p.value = std::move(value);
    p.keyframesListed = true;
    return p;
}

// A comp as After Effects reports it, with one 3D null ("AE Null", id 1).
sync::AeCompSnapshot compSnapshot(qint64 compId, double par)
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

QList<qint64> nativeIds(int count, qint64 first = sync::AeEditSession::kNativeIdMax)
{
    QList<qint64> ids;
    for (int i = 0; i < count; ++i)
        ids.append(first - i);
    return ids;
}

QJsonArray planOps(const sync::AeEditSession &s)
{
    return s.plan(QStringLiteral("t")).params.value(QStringLiteral("ops")).toArray();
}

} // namespace

class TestRigAeLayers : public QObject
{
    Q_OBJECT

private slots:
    void chainMatchesRigPose_data();
    void chainMatchesRigPose();
    void lookAtStraightUpAndDown();
    void mapsMatchChain_data();
    void mapsMatchChain();
    void mappedKeysSampleTheSame();
    void sessionRigMatchesRigPose_data();
    void sessionRigMatchesRigPose();
    void nativeLayersStayInSpatial();
};

void TestRigAeLayers::chainMatchesRigPose_data()
{
    QTest::addColumn<double>("par");
    QTest::addColumn<int>("mode");
    QTest::addColumn<bool>("lookAt");
    for (const double par : {1.0, 0.909090909, 1.333333333}) {
        const QByteArray p = "PAR " + QByteArray::number(par, 'g', 4);
        QTest::newRow((p + " free").constData()) << par << int(RigMode::Free) << false;
        QTest::newRow((p + " free look-at").constData()) << par << int(RigMode::Free) << true;
        QTest::newRow((p + " orbit").constData()) << par << int(RigMode::Orbit) << false;
        QTest::newRow((p + " advanced").constData()) << par << int(RigMode::Advanced) << false;
    }
}

void TestRigAeLayers::chainMatchesRigPose()
{
    QFETCH(double, par);
    QFETCH(int, mode);
    QFETCH(bool, lookAt);
    const CompFrame comp{1920.0, 1080.0, par};
    int checked = 0;
    const QList<double> angles{-170.0, -89.0, -35.0, 0.0, 12.5, 60.0, 89.0, 179.0};
    for (const double a : angles) {
        for (const double b : {-80.0, -20.0, 0.0, 45.0, 85.0}) {
            for (const double roll : {0.0, -30.0, 75.0}) {
                CameraRig rig;
                rig.mode = static_cast<RigMode>(mode);
                rig.lookAt = lookAt;
                rig.position = {150.0, -220.0, 1800.0};
                rig.pan = a;
                rig.tilt = b;
                rig.roll = roll;
                rig.azimuth = a;
                rig.elevation = b;
                rig.distance = 900.0 + std::abs(a) * 3.0;
                rig.truck = b * 4.0;
                rig.pedestal = -a * 2.0;
                rig.headPan = b / 2.0;
                rig.headTilt = -a / 3.0;
                const Vec3 target{-300.0 + b, 120.0, -400.0 + a};
                const camera::RigPose pose = camera::rigPose(rig, target);
                const sync::RigChain chain = sync::rigLayerChain(rig, target, comp);
                QVERIFY(chain.ok);
                const QString why = compare(poseMatrix(pose), sync::rigChainCameraWorld(chain, comp));
                QVERIFY2(why.isEmpty(),
                         qPrintable(QStringLiteral("a %1, b %2, roll %3: %4").arg(a).arg(b).arg(roll).arg(why)));
                ++checked;
            }
        }
    }
    QCOMPARE(checked, 8 * 5 * 3);
}

void TestRigAeLayers::lookAtStraightUpAndDown()
{
    // AE's two-node rule uses x = +X when the view is exactly parallel to Y,
    // and the general rule a hair away from it. SpatialAe must give the same.
    const CompFrame comp{1920.0, 1080.0, 1.0};
    for (const double dy : {1.0, -1.0}) {
        for (const double nudge : {0.0, 1e-3}) {
            CameraRig rig;
            rig.mode = RigMode::Free;
            rig.lookAt = true;
            rig.position = {100.0, 50.0, 300.0};
            const Vec3 target = rig.position + Vec3{nudge, 500.0 * dy, 0.0};
            const sync::RigChain chain = sync::rigLayerChain(rig, target, comp);
            const QString why = compare(poseMatrix(camera::rigPose(rig, target)), sync::rigChainCameraWorld(chain, comp));
            QVERIFY2(why.isEmpty(), qPrintable(QStringLiteral("dy %1, nudge %2: %3").arg(dy).arg(nudge).arg(why)));
        }
    }
}

void TestRigAeLayers::mapsMatchChain_data()
{
    QTest::addColumn<double>("par");
    QTest::addColumn<int>("mode");
    QTest::addColumn<bool>("lookAt");
    for (const double par : {1.0, 0.909090909}) {
        const QByteArray p = "PAR " + QByteArray::number(par, 'g', 4);
        QTest::newRow((p + " free").constData()) << par << int(RigMode::Free) << false;
        QTest::newRow((p + " free look-at").constData()) << par << int(RigMode::Free) << true;
        QTest::newRow((p + " orbit").constData()) << par << int(RigMode::Orbit) << false;
        QTest::newRow((p + " advanced").constData()) << par << int(RigMode::Advanced) << false;
    }
}

void TestRigAeLayers::mapsMatchChain()
{
    QFETCH(double, par);
    QFETCH(int, mode);
    QFETCH(bool, lookAt);
    const CompFrame comp{1920.0, 1080.0, par};
    const auto maps = sync::rigControlMaps(static_cast<RigMode>(mode), lookAt, comp);
    QVERIFY(!maps.isEmpty());
    int checked = 0;
    for (const sync::RigControlMap &m : maps) {
        for (const double v : {-123.5, 0.0, 47.25}) {
            CameraRig rig;
            rig.mode = static_cast<RigMode>(mode);
            rig.lookAt = lookAt;
            rig.distance = 1500.0;
            double *c = control(rig, m.control);
            if (!c)
                continue; // focus distance, aperture: camera options, not in the chain's transform
            *c = m.control == u"distance" || m.control == u"zoom" ? 1000.0 + v : v;
            const sync::RigChain chain = sync::rigLayerChain(rig, {}, comp);
            bool found = false;
            const double ae = layerValue(chain, m.part, m.property, m.dimension, &found);
            QVERIFY2(found, qPrintable(m.control));
            QVERIFY2(std::abs(ae - (m.a * *c + m.b)) < 1e-9,
                     qPrintable(QStringLiteral("%1: layer has %2, map gives %3").arg(m.control).arg(ae).arg(m.a * *c + m.b)));
            ++checked;
        }
    }
    QVERIFY(checked > 0);
}

void TestRigAeLayers::mappedKeysSampleTheSame()
{
    using I = anim::Interpolation;
    const QList<anim::Keyframe> keys{
        key(0.0, 10.0, I::Linear, I::Bezier, 0, 33.3, 40.0, 75.0),
        key(1.0, 90.0, I::Bezier, I::Bezier, -20.0, 10.0, 120.0, 90.0), // overshooting ease
        key(2.0, -45.0, I::Bezier, I::Linear, 0.0, 33.3),
        key(3.0, 30.0, I::Linear, I::Hold),
        key(4.0, 200.0, I::Hold, I::Linear),
        key(5.0, 210.0, I::Linear, I::Linear),
    };
    for (const auto &[a, b] : {std::pair{-1.0, 0.0}, std::pair{1.0 / 0.909090909, 0.0}, std::pair{2.5, -7.0}}) {
        const QList<anim::Keyframe> mapped = anim::affineKeys(keys, a, b);
        for (int f = -10; f <= 6 * 30; ++f) {
            const double t = f / 30.0;
            const double base = anim::sampleKeyframes(keys, anim::ChannelKind::Generic, 1, t).v[0];
            const double got = anim::sampleKeyframes(mapped, anim::ChannelKind::Generic, 1, t).v[0];
            QVERIFY2(std::abs(got - (a * base + b)) < 1e-9 * std::max(1.0, std::abs(got)),
                     qPrintable(QStringLiteral("a %1, t %2: %3 vs %4").arg(a).arg(t).arg(got).arg(a * base + b)));
        }
    }
}

void TestRigAeLayers::sessionRigMatchesRigPose_data()
{
    chainMatchesRigPose_data();
}

void TestRigAeLayers::sessionRigMatchesRigPose()
{
    // End to end: native layers in an edit session, imported the way every
    // scene is (preview -> importAeComp), give the rig's camera pose.
    QFETCH(double, par);
    QFETCH(int, mode);
    QFETCH(bool, lookAt);
    sync::AeEditSession session;
    session.setBase(compSnapshot(7, par));
    const CompFrame comp{1920.0, 1080.0, par};
    CameraRig rig;
    rig.mode = static_cast<RigMode>(mode);
    rig.lookAt = lookAt;
    rig.position = {150.0, -220.0, 1800.0};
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
    const Vec3 target{-300.0, 120.0, -400.0};
    const sync::RigChain chain = sync::rigLayerChain(rig, target, comp);
    const QList<qint64> ids = nativeIds(static_cast<int>(chain.layers.size()));
    const QString why = sync::createRigLayers(session, chain, ids, QStringLiteral("Rig 1"));
    QVERIFY2(why.isEmpty(), qPrintable(why));

    const sync::AeImportResult imported = sync::importAeComp(session.preview());
    QVERIFY2(imported.ok(), qPrintable(imported.error));
    const scene::ObjectId camera = imported.objectForLayer.value(ids.last());
    QVERIFY(camera.isValid());
    const std::optional<Mat4> world = imported.scene.worldMatrix(camera);
    QVERIFY(world);
    const QString diff = compare(poseMatrix(camera::rigPose(rig, target)), *world);
    QVERIFY2(diff.isEmpty(), qPrintable(diff));
    // The camera's zoom is the rig's.
    const scene::SceneObject *o = imported.scene.object(camera);
    QVERIFY(o && o->camera());
    QCOMPARE(o->camera()->zoom, 1900.0);
    QCOMPARE(o->camera()->twoNode, lookAt);
    // A native camera is never After Effects' active camera.
    QVERIFY(!imported.activeCamera.isValid());
}

void TestRigAeLayers::nativeLayersStayInSpatial()
{
    sync::AeEditSession session;
    session.setBase(compSnapshot(7, 1.0));
    const CompFrame comp{1920.0, 1080.0, 1.0};
    CameraRig rig;
    rig.mode = RigMode::Orbit;
    const sync::RigChain chain = sync::rigLayerChain(rig, {}, comp);
    const QList<qint64> ids = nativeIds(static_cast<int>(chain.layers.size()));
    QVERIFY(sync::createRigLayers(session, chain, ids, QStringLiteral("Orbit Rig 1")).isEmpty());

    const auto hasLayer = [&](qint64 id) {
        for (const sync::AeLayer &l : session.preview().layers)
            if (l.id == id)
                return true;
        return false;
    };
    // SpatialAe's own: nothing pending for After Effects.
    QCOMPARE(session.editCount(), 0);
    QVERIFY(session.describe().isEmpty());
    QVERIFY(planOps(session).isEmpty());
    QCOMPARE(session.newLayerCount(), 0);
    QVERIFY(!session.hasEdits(ids[0]));
    QCOMPARE(session.nativeLayers().size(), ids.size());
    for (const sync::AeLayer &l : session.nativeLayers())
        QVERIFY(l.isNative());
    QCOMPARE(session.nativeLayers()[1].parentId, ids[0]); // Azimuth under Root

    // An AE edit next to them is planned alone.
    QVERIFY(session.setValue(sync::AeTarget{1, sync::AeEditProperty::Position, -1}, {100, 200, 0}).isEmpty());
    QCOMPARE(session.editCount(), 1);
    QCOMPARE(planOps(session).size(), 1);
    // An AE layer cannot be parented to a native one.
    QVERIFY(!session.setParent(1, ids[0], sync::AeParentMode::KeepValues).isEmpty());
    // A native layer can be parented to an AE layer.
    QVERIFY(session.setParent(ids[0], 1, sync::AeParentMode::KeepValues).isEmpty());
    QCOMPARE(session.editCount(), 1);

    // Discard drops the AE edit and keeps the rig, as edited.
    session.discard();
    QCOMPARE(session.editCount(), 0);
    QVERIFY(hasLayer(ids[0]) && hasLayer(ids.last()));
    QCOMPARE(session.nativeLayers()[0].parentId, qint64(1));

    // A new read of the same comp keeps them; another comp does not.
    session.setBase(compSnapshot(7, 1.0));
    QVERIFY(hasLayer(ids.last()));
    QCOMPARE(session.nativeLayers()[0].parentId, qint64(1));
    const QList<sync::AeLayer> saved = session.nativeLayers();
    session.setBase(compSnapshot(8, 1.0));
    QVERIFY(session.nativeLayers().isEmpty());
    // ... and they load back.
    session.setBase(compSnapshot(7, 1.0));
    session.setNativeLayers(saved);
    QCOMPARE(session.nativeLayers().size(), ids.size());
    QVERIFY(!session.canUndo());

    // Undo and redo of a native change.
    QVERIFY(session.setValue(sync::AeTarget{ids[1], sync::AeEditProperty::RotationY, -1}, {-45.0}).isEmpty());
    QCOMPARE(session.nativeLayers()[1].rotationY.scalar(), -45.0);
    QVERIFY(session.undo());
    QCOMPARE(session.nativeLayers()[1].rotationY.scalar(), 0.0);
    QVERIFY(session.canRedo());
    QVERIFY(session.redo());
    QCOMPARE(session.nativeLayers()[1].rotationY.scalar(), -45.0);
    QVERIFY(session.undo());
    QVERIFY(session.setValue(sync::AeTarget{ids[1], sync::AeEditProperty::RotationY, -1}, {10.0}).isEmpty());
    QVERIFY(!session.canRedo()); // a new edit clears redo

    // Removing: not the root alone (its children stay); the whole rig, yes,
    // as one undo step.
    QVERIFY(!session.removeNativeLayers({ids[0]}).isEmpty());
    QVERIFY(session.removeNativeLayers(ids).isEmpty());
    QVERIFY(session.nativeLayers().isEmpty());
    QVERIFY(session.undo());
    QCOMPARE(session.nativeLayers().size(), ids.size());

    // Native ids are kept apart from the commit's temporary ids.
    QString why;
    const qint64 temp = session.createLayer(sync::AeNewLayerKind::Null, QStringLiteral("Offset"), &why);
    QCOMPARE(temp, qint64(-1));
    QCOMPARE(session.newLayerCount(), 1);
    QVERIFY(!session.createNativeLayer(sync::AeNewLayerKind::Null, QStringLiteral("Bad"), -5).isEmpty());
}

QTEST_APPLESS_MAIN(TestRigAeLayers)
#include "tst_rigaelayers.moc"

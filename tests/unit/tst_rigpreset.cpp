// Camera rig presets (.spae, camera::RigPreset): a rig comes back as it was,
// at any time and in a comp of any size, and a file that is damaged, of
// another kind or from a newer version is refused, never half used.
#include "Animation/Sampling.h"
#include "Camera/CameraSetup.h"
#include "Camera/RigAnimation.h"
#include "Camera/RigPreset.h"

#include <QtCore/QJsonArray>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtTest/QtTest>

#include <cmath>

using namespace spatialae;
using namespace spatialae::math;
using camera::CameraRig;
using camera::RigMode;
using camera::RigPreset;

namespace {

const CompFrame kHd{1920.0, 1080.0, 1.0};
constexpr double kDuration = 10.0;

anim::Keyframe key(double t, double v, double speed, double influence)
{
    anim::Keyframe k;
    k.time = t;
    k.value = anim::Value::scalar(v);
    k.inInterpolation = k.outInterpolation = anim::Interpolation::Bezier;
    k.inEase = {{speed, influence}};
    k.outEase = {{speed * 0.5, influence * 0.8}};
    return k;
}

// Every kind of thing a rig has: eases, more than one turn, stacked layers,
// a layer turned off, a point value, lens keys and a shake.
CameraRig fullRig()
{
    CameraRig r;
    r.id = QStringLiteral("rig-id");
    r.name = QStringLiteral("Hero");
    r.mode = RigMode::Advanced;
    r.target = {42, {120.0, -60.0, 30.0}, true};
    r.distance = 1700.0;
    r.truck = 35.0;
    r.zoom = 2200.0;
    r.depthOfField = true;
    const auto set = [&](QStringView track, const QList<anim::Keyframe> &keys) {
        const QString why = camera::setRigKeys(r, track, keys);
        if (!why.isEmpty())
            qFatal("%s", qPrintable(why));
    };
    set(u"azimuth", {key(2.0, -30.0, 12.0, 60.0), key(3.5, 1125.0, 40.0, 75.0), key(5.0, 1080.0, 0.0, 33.0)});
    set(u"distance", {key(2.2, 1700.0, 0.0, 50.0), key(4.6, 900.0, -90.0, 20.0)});
    const QString a = camera::addRigMotionLayer(r, u"azimuth"), b = camera::addRigMotionLayer(r, u"azimuth");
    set(a, {key(2.0, 0.0, 5.0, 25.0), key(4.0, 15.0, 0.0, 90.0)});
    camera::setRigParamValue(r, b, anim::Value::scalar(-4.0));
    camera::renameRigMotionLayer(r, a, QStringLiteral("Drift"));
    camera::setRigMotionLayerEnabled(r, camera::addRigMotionLayer(r, u"roll"), false);
    const QString p = camera::addRigMotionLayer(r, u"targetPoint");
    camera::setRigParamValue(r, p, anim::Value::vec3({10.0, 20.0, -5.0}));
    r.shake = {true, 2.5, 14.0, 0.8, 321, camera::ShakeCommit::Wiggle};
    return r;
}

CameraRig pathRig()
{
    CameraRig r;
    r.id = QStringLiteral("p");
    r.name = QStringLiteral("Path");
    r.mode = RigMode::Path;
    camera::PresetStart from;
    from.camera = {960, 400, -2666.7};
    from.target = {960, 540, 0};
    from.zoom = 2666.7;
    from.start = 1.0;
    from.duration = 3.0;
    r.path = camera::makePresetPath(camera::PathPreset::Orbit, from, 90.0);
    r.path.points[1].ease = anim::EaseShape{anim::Interpolation::Bezier, anim::Interpolation::Bezier, 70.0, 0.4, 20.0, 1.7};
    return r;
}

QJsonObject jsonOf(const QByteArray &data)
{
    return QJsonDocument::fromJson(data).object();
}
QByteArray bytesOf(const QJsonObject &o)
{
    return QJsonDocument(o).toJson();
}

Vec3 directionOf(const camera::RigPose &p)
{
    return p.rotation.rotate({0.0, 0.0, -1.0});
}

} // namespace

class TestRigPreset : public QObject
{
    Q_OBJECT
private slots:
    void roundTrip();
    void startsAtZero();
    void placedAtATime();
    void otherCompSizes_data();
    void otherCompSizes();
    void fitsTheComp();
    void refusesWhatIsNotAPreset_data();
    void refusesWhatIsNotAPreset();
    void survivesDamagedValues();
    void anyCutOffFileIsRefused();
};

void TestRigPreset::roundTrip()
{
    for (const CameraRig &rig : {fullRig(), pathRig()}) {
        RigPreset p = camera::makeRigPreset(rig, {}, kHd, kDuration, 25.0);
        p.author = QStringLiteral("  Dana\n ");
        const QByteArray data = camera::rigPresetToJson(p);
        const camera::RigPresetParse read = camera::rigPresetFromJson(data);
        QVERIFY2(read.preset, qPrintable(read.error));
        QVERIFY2(read.problems.isEmpty(), qPrintable(read.problems.join(u' ')));
        QCOMPARE(read.preset->name, rig.name);
        QCOMPARE(read.preset->author, QStringLiteral("Dana"));
        QCOMPARE(read.preset->comp.width, 1920.0);
        QCOMPARE(read.preset->frameRate, 25.0);
        QCOMPARE(read.preset->rig.motionLayers, p.rig.motionLayers);
        QCOMPARE(read.preset->rig.animation, p.rig.animation); // values, eases, all of it
        QCOMPARE(read.preset->rig.shake, p.rig.shake);
        QCOMPARE(read.preset->rig.path.points, p.rig.path.points);
        // Written again it is the same file.
        QCOMPARE(camera::rigPresetToJson(*read.preset), data);
        // Nothing of the project it came from.
        const QJsonObject saved = jsonOf(data).value(QStringLiteral("rig")).toObject();
        QVERIFY(!saved.contains(QStringLiteral("id")));
        QCOMPARE(saved.value(QStringLiteral("target")).toObject().value(QStringLiteral("layerId")).toDouble(), 0.0);
    }
    // 1125 degrees stay more than three turns.
    const RigPreset p = camera::makeRigPreset(fullRig(), {}, kHd, kDuration, 25.0);
    const auto back = camera::rigPresetFromJson(camera::rigPresetToJson(p)).preset;
    QCOMPARE(camera::rigKeys(back->rig, u"azimuth")[1].value.v[0], 1125.0);
}

void TestRigPreset::startsAtZero()
{
    const CameraRig rig = fullRig(); // keys from 2 to 5 s
    const RigPreset p = camera::makeRigPreset(rig, {}, kHd, kDuration, 25.0);
    double first = -1.0, last = -1.0;
    QVERIFY(camera::rigKeyRange(p.rig, &first, &last));
    QCOMPARE(first, 0.0);
    QCOMPARE(last, 3.0);
    QCOMPARE(p.duration, 3.0);
    QCOMPARE(p.rig.outPoint, -1.0);
    // A trimmed rig keeps its bar: from the bar's start.
    CameraRig trimmed = rig;
    trimmed.inPoint = 1.5;
    trimmed.outPoint = 6.0;
    const RigPreset t = camera::makeRigPreset(trimmed, {}, kHd, kDuration, 25.0);
    QCOMPARE(t.duration, 4.5);
    QCOMPARE(t.rig.inPoint, 0.0);
    QCOMPARE(t.rig.outPoint, 4.5);
    QCOMPARE(camera::rigKeys(t.rig, u"azimuth").first().time, 0.5);
    // A layer it followed becomes the point where the layer was.
    CameraRig following = rig;
    following.target = {42, {}, false};
    QCOMPARE(camera::makeRigPreset(following, {5.0, 6.0, 7.0}, kHd, kDuration, 25.0).rig.target.point, (Vec3{5.0, 6.0, 7.0}));
    // One that does not move has no length.
    CameraRig still;
    still.mode = RigMode::Orbit;
    QCOMPARE(camera::makeRigPreset(still, {}, kHd, kDuration, 25.0).duration, 0.0);
}

void TestRigPreset::placedAtATime()
{
    camera::PathContext ctx;
    ctx.frame = kHd;
    ctx.frameDuration = 0.04;
    for (CameraRig rig : {fullRig(), pathRig()}) {
        rig.shake = {}; // a shake belongs to the comp's time, not the rig's
        const double from = rig.mode == RigMode::Path ? 1.0 : 2.0;
        const RigPreset p = camera::makeRigPreset(rig, {}, kHd, kDuration, 25.0);
        QStringList notes;
        const CameraRig placed = camera::placeRigPreset(p, kHd, kDuration, 4.0, &notes);
        QVERIFY(notes.isEmpty());
        for (double t = 0.0; t <= 3.0; t += 0.04) {
            const Vec3 target = camera::rigAtTime(rig, from + t).target.point;
            const camera::RigPose a = camera::rigPoseAt(rig, target, from + t, ctx);
            const camera::RigPose b = camera::rigPoseAt(placed, camera::rigAtTime(placed, 4.0 + t).target.point, 4.0 + t, ctx);
            QVERIFY2((a.position - b.position).length() < 1e-6, qPrintable(QString::number(t)));
            QVERIFY((directionOf(a) - directionOf(b)).length() < 1e-9);
            QVERIFY(std::abs(a.zoom - b.zoom) < 1e-9);
        }
    }
}

void TestRigPreset::otherCompSizes_data()
{
    QTest::addColumn<double>("width");
    QTest::addColumn<double>("height");
    QTest::addColumn<double>("par");
    QTest::addRow("4K") << 3840.0 << 2160.0 << 1.0;
    QTest::addRow("vertical") << 1080.0 << 1920.0 << 1.0;
    QTest::addRow("PAL wide") << 720.0 << 576.0 << 1.4587;
}

void TestRigPreset::otherCompSizes()
{
    // The same framing: every place is the same place relative to the comp's
    // width, the direction and the angle of view are the same.
    QFETCH(double, width);
    QFETCH(double, height);
    QFETCH(double, par);
    const CompFrame to{width, height, par};
    const double k = to.squareWidth() / kHd.squareWidth();
    camera::PathContext from, into;
    from.frame = kHd;
    into.frame = to;
    from.frameDuration = into.frameDuration = 0.04;
    from.defaultZoom = 2666.7;
    into.defaultZoom = 2666.7 * k;
    for (CameraRig rig : {fullRig(), pathRig()}) {
        rig.shake = {};
        const RigPreset p = camera::makeRigPreset(rig, {}, kHd, kDuration, 25.0);
        const CameraRig placed = camera::placeRigPreset(p, to, kDuration, 0.0);
        // Between its points a path is paced by its length in comp pixels, as
        // in After Effects: where pixels are not square it is the same curve,
        // from start to end in the same time, but not at every moment between.
        if (rig.mode == RigMode::Path && par != 1.0) {
            const auto at = [](const CameraRig &r, double t, const camera::PathContext &ctx) {
                return camera::rigPoseAt(r, r.target.point, t, ctx).position;
            };
            QVERIFY((at(p.rig, 0.0, from) * k - at(placed, 0.0, into)).length() < 1e-5);
            QVERIFY((at(p.rig, 3.0, from) * k - at(placed, 3.0, into)).length() < 1e-5);
            const double size = (at(p.rig, 3.0, from) - at(p.rig, 0.0, from)).length() * k;
            for (double t = 0.0; t <= 3.0; t += 0.2) {
                double nearest = 1e30;
                for (double u = 0.0; u <= 3.0; u += 0.001)
                    nearest = std::min(nearest, (at(p.rig, u, from) * k - at(placed, t, into)).length());
                QVERIFY2(nearest < 0.005 * size, qPrintable(QStringLiteral("%1 s: %2 of %3 px off").arg(t).arg(nearest).arg(size)));
            }
            continue;
        }
        for (double t = 0.0; t <= 3.0; t += 0.12) {
            const camera::RigPose a = camera::rigPoseAt(p.rig, camera::rigAtTime(p.rig, t).target.point, t, from);
            const camera::RigPose b = camera::rigPoseAt(placed, camera::rigAtTime(placed, t).target.point, t, into);
            QVERIFY2((a.position * k - b.position).length() < 1e-5 * std::max(1.0, k), qPrintable(QStringLiteral("%1 s, mode %2: %3 px").arg(t).arg(int(rig.mode)).arg((a.position * k - b.position).length())));
            QVERIFY((directionOf(a) - directionOf(b)).length() < 1e-8);
            QVERIFY(std::abs(a.zoom * k - b.zoom) < 1e-6);
        }
        QCOMPARE(camera::rigAtTime(placed, 1.0).focusDistance, camera::rigAtTime(p.rig, 1.0).focusDistance * k);
    }
    CameraRig shaken = fullRig();
    const CameraRig placed = camera::placeRigPreset(camera::makeRigPreset(shaken, {}, kHd, kDuration, 25.0), to, kDuration, 0.0);
    QVERIFY(std::abs(placed.shake.amplitude - 14.0 * k) < 1e-9);
    QCOMPARE(placed.shake.rotation, 0.8);
}

void TestRigPreset::fitsTheComp()
{
    const RigPreset p = camera::makeRigPreset(fullRig(), {}, kHd, kDuration, 25.0); // 3 s
    double first = 0.0, last = 0.0;
    QStringList notes;
    // It would end after the comp: it starts earlier, and that is said.
    CameraRig late = camera::placeRigPreset(p, kHd, 5.0, 4.5, &notes);
    QVERIFY(camera::rigKeyRange(late, &first, &last));
    QCOMPARE(first, 2.0);
    QCOMPARE(last, 5.0);
    QCOMPARE(notes.size(), 1);
    // Longer than the comp: the whole move, faster, with the same curves.
    notes.clear();
    CameraRig fast = camera::placeRigPreset(p, kHd, 1.5, 1.0, &notes);
    QVERIFY(camera::rigKeyRange(fast, &first, &last));
    QCOMPARE(first, 0.0);
    QCOMPARE(last, 1.5);
    QCOMPARE(notes.size(), 1);
    for (double t = 0.0; t <= 1.5; t += 0.05)
        QVERIFY(std::abs(camera::rigTrackValue(fast, u"azimuth", t).v[0] - camera::rigTrackValue(p.rig, u"azimuth", 2.0 * t).v[0]) < 1e-6);
}

void TestRigPreset::refusesWhatIsNotAPreset_data()
{
    QTest::addColumn<QByteArray>("data");
    QTest::addColumn<QString>("says");
    const QJsonObject good = jsonOf(camera::rigPresetToJson(camera::makeRigPreset(fullRig(), {}, kHd, kDuration, 25.0)));
    const auto with = [&](const char *name, const QJsonValue &v) {
        QJsonObject o = good;
        v.isUndefined() ? o.remove(QLatin1String(name)) : void(o.insert(QLatin1String(name), v));
        return bytesOf(o);
    };
    QTest::addRow("empty") << QByteArray() << QStringLiteral("damaged");
    QTest::addRow("not JSON") << QByteArray("\x89PNG\r\n") << QStringLiteral("damaged");
    QTest::addRow("a list") << QByteArray("[1, 2]") << QStringLiteral("damaged");
    QTest::addRow("other JSON") << QByteArray("{\"a\": 1}") << QStringLiteral("not a SpatialAe rig preset");
    QTest::addRow("newer") << with("version", 2) << QStringLiteral("newer SpatialAe");
    QTest::addRow("no version") << with("version", QJsonValue::Undefined) << QStringLiteral("version");
    QTest::addRow("version as text") << with("version", QStringLiteral("1")) << QStringLiteral("version");
    QTest::addRow("no rig") << with("rig", QJsonValue::Undefined) << QStringLiteral("no camera rig");
    QTest::addRow("rig is a number") << with("rig", 7) << QStringLiteral("no camera rig");
    QTest::addRow("unknown mode") << with("rig", QJsonObject{{QStringLiteral("mode"), QStringLiteral("crane")}})
                                  << QStringLiteral("unknown mode");
}

void TestRigPreset::refusesWhatIsNotAPreset()
{
    QFETCH(QByteArray, data);
    QFETCH(QString, says);
    const camera::RigPresetParse read = camera::rigPresetFromJson(data);
    QVERIFY(!read.preset);
    QVERIFY2(read.error.contains(says), qPrintable(read.error));
}

void TestRigPreset::survivesDamagedValues()
{
    // Missing and absurd values fall back, and what was lost is said.
    QJsonObject o = jsonOf(camera::rigPresetToJson(camera::makeRigPreset(fullRig(), {}, kHd, kDuration, 25.0)));
    QJsonObject rig = o.value(QStringLiteral("rig")).toObject();
    rig.insert(QStringLiteral("distance"), QStringLiteral("far"));
    rig.insert(QStringLiteral("zoom"), -1e300);
    rig.remove(QStringLiteral("target"));
    rig.insert(QStringLiteral("animation"), QJsonArray{QJsonObject{{QStringLiteral("property"), 3}}});
    rig.insert(QStringLiteral("shake"), QJsonObject{{QStringLiteral("enabled"), true}, {QStringLiteral("seed"), -1e99}});
    o.insert(QStringLiteral("rig"), rig);
    o.insert(QStringLiteral("referenceComp"), QJsonObject{{QStringLiteral("width"), 0}});
    o.insert(QStringLiteral("duration"), QStringLiteral("long"));
    const camera::RigPresetParse read = camera::rigPresetFromJson(bytesOf(o));
    QVERIFY2(read.preset, qPrintable(read.error));
    QVERIFY(read.problems.size() >= 2); // the keyframes, the comp size
    QCOMPARE(read.preset->rig.distance, CameraRig{}.distance);
    QCOMPARE(read.preset->rig.zoom, camera::kRigMinZoom);
    QCOMPARE(read.preset->rig.shake.seed, 0);
    QCOMPARE(read.preset->comp.width, 1920.0);
    const CameraRig placed = camera::placeRigPreset(*read.preset, kHd, kDuration, 1.0);
    camera::PathContext ctx;
    ctx.frame = kHd;
    ctx.frameDuration = 0.04;
    QVERIFY(camera::rigShownPoseAt(placed, placed.target.point, 1.0, ctx).position.isFinite());
}

void TestRigPreset::anyCutOffFileIsRefused()
{
    const QByteArray data = camera::rigPresetToJson(camera::makeRigPreset(pathRig(), {}, kHd, kDuration, 25.0)).trimmed();
    for (qsizetype n = 0; n < data.size(); n += 7)
        QVERIFY(!camera::rigPresetFromJson(data.first(n)).preset);
}

QTEST_APPLESS_MAIN(TestRigPreset)
#include "tst_rigpreset.moc"

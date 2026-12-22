// Pending edits to an After Effects comp (core/Sync/AeEdits): refusals,
// keyframe semantics, the ae.applyEdits request, keep-position parenting,
// verification after a commit and rebasing on a new read.
//
// Base data: "Read Test HD" read live from After Effects 26.3
// (fixtures/ae-comps), with exact times and two keyframe lists added the way
// the current Bridge sends them.

#include "Math/Mat4.h"
#include "Scene/SceneData.h"
#include "Sync/AeCompSnapshot.h"
#include "Sync/AeEdits.h"
#include "Sync/AeSceneImport.h"

#include <QtCore/QFile>
#include <QtCore/QJsonArray>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtTest/QTest>

#include <functional>

using namespace spatialae;
using namespace spatialae::sync;

namespace {

// Layer ids in the capture.
constexpr qint64 kCameraTwoNode = 42;
constexpr qint64 kCardAChild = 38;
constexpr qint64 kCardA = 36;
constexpr qint64 kCardB = 34; // separated Position, 2 keys on X
constexpr qint64 kRig = 32;
constexpr qint64 kWiggler = 30; // Position expression
constexpr qint64 kFlyer = 28;   // 2 Position keys, auto-orient
constexpr qint64 kSheared = 26;
constexpr qint64 kSquash = 24;  // scale 300, 100, 100
constexpr qint64 kTitle = 22;   // 2D text
constexpr qint64 kBackground = 16; // locked

QJsonObject key(qint64 value, qint64 scale, const QJsonValue &v)
{
    return {{QStringLiteral("t"), QJsonArray{value, scale}},
            {QStringLiteral("time"), static_cast<double>(value) / static_cast<double>(scale)},
            {QStringLiteral("value"), v},
            {QStringLiteral("in"), QStringLiteral("linear")},
            {QStringLiteral("out"), QStringLiteral("linear")},
            {QStringLiteral("inEase"), QJsonArray{QJsonObject{{QStringLiteral("speed"), 0.0},
                                                             {QStringLiteral("influence"), 16.666667}}}},
            {QStringLiteral("outEase"), QJsonArray{QJsonObject{{QStringLiteral("speed"), 0.0},
                                                              {QStringLiteral("influence"), 16.666667}}}},
            {QStringLiteral("flags"), QJsonArray{}}};
}

QJsonObject hdJson()
{
    QFile file(QString::fromUtf8(SPATIALAE_AE_COMPS_DIR) + QStringLiteral("/live-ae26.3-read-test-hd.json"));
    if (!file.open(QIODevice::ReadOnly))
        qFatal("cannot open the HD capture");
    QJsonObject json = QJsonDocument::fromJson(file.readAll()).object();
    QJsonObject comp = json.value(QStringLiteral("comp")).toObject();
    comp.insert(QStringLiteral("frameDurationExact"), QJsonArray{1, 25});
    comp.insert(QStringLiteral("currentTimeExact"), QJsonArray{0, 25});
    json.insert(QStringLiteral("comp"), comp);
    QJsonArray layers = json.value(QStringLiteral("layers")).toArray();
    for (qsizetype i = 0; i < layers.size(); ++i) {
        QJsonObject l = layers[i].toObject();
        QJsonObject t = l.value(QStringLiteral("transform")).toObject();
        QJsonObject pos = t.value(QStringLiteral("position")).toObject();
        const qint64 id = static_cast<qint64>(l.value(QStringLiteral("id")).toDouble());
        if (id == kFlyer) {
            pos.insert(QStringLiteral("keyframes"),
                       QJsonArray{key(0, 25, QJsonArray{200, 800, 0}), key(100, 25, QJsonArray{1700, 300, 0})});
        } else if (id == kCardB) {
            QJsonArray dims = pos.value(QStringLiteral("dimensions")).toArray();
            QJsonObject x = dims[0].toObject();
            x.insert(QStringLiteral("value"), -100);
            x.insert(QStringLiteral("keyframes"), QJsonArray{key(0, 25, -100), key(50, 25, 300)});
            dims[0] = x;
            QJsonObject y = dims[1].toObject();
            y.insert(QStringLiteral("value"), -150);
            y.insert(QStringLiteral("keyframes"), QJsonArray{});
            dims[1] = y;
            QJsonObject z = dims[2].toObject();
            z.insert(QStringLiteral("value"), 150);
            z.insert(QStringLiteral("keyframes"), QJsonArray{});
            dims[2] = z;
            pos.insert(QStringLiteral("dimensions"), dims);
        } else {
            continue;
        }
        t.insert(QStringLiteral("position"), pos);
        l.insert(QStringLiteral("transform"), t);
        layers[i] = l;
    }
    json.insert(QStringLiteral("layers"), layers);
    return json;
}

AeCompSnapshot hdSnapshot()
{
    const AeParseResult r = parseAeComp(hdJson());
    if (!r.snapshot)
        qFatal("%s", qPrintable(r.error));
    return *r.snapshot;
}

// The HD capture with one layer record changed as AE would send it (the
// record, not only the parsed values: recovery files store records).
AeCompSnapshot hdChanged(const std::function<void(qint64 id, QJsonObject &layer)> &change)
{
    QJsonObject json = hdJson();
    QJsonArray layers = json.value(QStringLiteral("layers")).toArray();
    for (qsizetype i = 0; i < layers.size(); ++i) {
        QJsonObject l = layers[i].toObject();
        change(static_cast<qint64>(l.value(QStringLiteral("id")).toDouble()), l);
        layers[i] = l;
    }
    json.insert(QStringLiteral("layers"), layers);
    const AeParseResult r = parseAeComp(json);
    if (!r.snapshot)
        qFatal("%s", qPrintable(r.error));
    return *r.snapshot;
}

// Sets a transform property's value in a layer record.
void setRecordValue(QJsonObject &layer, const QString &property, const QJsonArray &value)
{
    QJsonObject t = layer.value(QStringLiteral("transform")).toObject();
    QJsonObject p = t.value(property).toObject();
    p.insert(QStringLiteral("value"), value);
    t.insert(property, p);
    layer.insert(QStringLiteral("transform"), t);
}

AeLayer &layerOf(AeCompSnapshot &s, qint64 id)
{
    for (AeLayer &l : s.layers)
        if (l.id == id)
            return l;
    qFatal("no layer %lld", static_cast<long long>(id));
    return s.layers.front();
}

const AeLayer &layerOf(const AeCompSnapshot &s, qint64 id)
{
    return layerOf(const_cast<AeCompSnapshot &>(s), id);
}

QJsonArray opsOf(const AeEditSession &s)
{
    return s.plan(QStringLiteral("SpatialAe test")).params.value(QStringLiteral("ops")).toArray();
}

math::Mat4 worldOf(const AeCompSnapshot &snap, qint64 layerId)
{
    const AeImportResult r = importAeComp(snap);
    return r.scene.worldMatrix(r.objectForLayer.value(layerId)).value_or(math::Mat4{});
}

bool sameMatrix(const math::Mat4 &a, const math::Mat4 &b, double tol)
{
    for (int i = 0; i < 16; ++i)
        if (std::fabs(a.m[i] - b.m[i]) > tol)
            return false;
    return true;
}

} // namespace

class TestAeEdits : public QObject
{
    Q_OBJECT

private slots:
    void spatialTangentsAndKeyFlags()
    {
        AeEditSession s;
        s.setBase(hdSnapshot());
        const AeTarget pos{kFlyer, AeEditProperty::Position, -1};
        const AeTime t0{0, 25};
        AeKeyInterpolation i;
        i.in = i.out = QStringLiteral("bezier");
        i.inEase = {AeEase{0.0, 33.0}};
        i.outEase = {AeEase{0.0, 33.0}};
        i.inTangent = {0.0, 0.0, 0.0};
        i.outTangent = {300.0, -100.0, 0.0};
        i.spatialContinuous = false;
        i.temporalAutoBezier = false;
        QCOMPARE(s.setInterpolation(pos, t0, i), QString());
        const QList<AeKeyframe> keys = s.keyframes(pos);
        QCOMPARE(keys.first().outTangent, (QList<double>{300.0, -100.0, 0.0}));
        QVERIFY(!keys.first().flags.contains(QStringLiteral("spatialAutoBezier")));
        QJsonObject op;
        for (const QJsonValue &v : s.plan(QStringLiteral("t")).params.value(QStringLiteral("ops")).toArray())
            if (v.toObject().value(QStringLiteral("op")).toString() == QLatin1String("setInterpolation"))
                op = v.toObject();
        QCOMPARE(op.value(QStringLiteral("outTangent")).toArray().at(0).toDouble(), 300.0);
        QCOMPARE(op.value(QStringLiteral("spatialAutoBezier")).toBool(true), false);
        QCOMPARE(op.value(QStringLiteral("spatialContinuous")).toBool(true), false);
        QCOMPARE(op.value(QStringLiteral("autoBezier")).toBool(true), false);
        // The preview is what a read after the commit would show.
        AeCompSnapshot after = s.preview();
        QVERIFY2(s.verify(after).notApplied.isEmpty(), qPrintable(s.verify(after).notApplied.join(u'\n')));
        layerOf(after, kFlyer).position.keyframes.first().outTangent = {10.0, 0.0, 0.0};
        QVERIFY(!s.verify(after).notApplied.isEmpty());
        // Tangents only where there is a spatial path, one number per dimension.
        i.inTangent = {0.0, 0.0};
        i.outTangent = {0.0, 0.0};
        QVERIFY(!s.setInterpolation(pos, t0, i).isEmpty());
        QVERIFY(!s.setInterpolation({kCardB, AeEditProperty::Position, 0}, t0, i).isEmpty());
        // Recovery keeps them.
        const QJsonObject saved = s.exportEdits();
        AeEditSession r;
        QCOMPARE(r.importEdits(saved), QStringList());
        QCOMPARE(r.keyframes(pos).first().outTangent, (QList<double>{300.0, -100.0, 0.0}));
    }

    void newLayersCommitInOneStep()
    {
        AeEditSession s;
        const AeCompSnapshot base = hdSnapshot();
        s.setBase(base);
        QString why;
        const qint64 cam = s.createLayer(AeNewLayerKind::Camera, QStringLiteral("Path Cam"), &why);
        QCOMPARE(why, QString());
        QCOMPARE(cam, qint64(-1));
        const qint64 null = s.createLayer(AeNewLayerKind::Null, QStringLiteral("Offset"), &why);
        QCOMPARE(null, qint64(-2));
        QCOMPARE(s.editCount(), 2);
        // On top of the stack, newest first; the others shift down.
        AeCompSnapshot pv = s.preview();
        QCOMPARE(pv.layers.size(), base.layers.size() + 2);
        QCOMPARE(pv.layers[0].id, null);
        QCOMPARE(pv.layers[1].id, cam);
        QCOMPARE(layerOf(pv, kCameraTwoNode).index, base.layers.first().index + 2);
        QVERIFY(layerOf(pv, cam).lookAtPointOfInterest);
        QVERIFY(layerOf(pv, null).isNull && layerOf(pv, null).is3D);
        // Edited like any layer; the plan creates them first.
        QCOMPARE(s.setKey({cam, AeEditProperty::Position, -1}, AeTime{25, 25}, {100, 200, -900}), QString());
        QCOMPARE(s.setValue({null, AeEditProperty::AnchorPoint, -1}, {960, 540, 0}), QString());
        QCOMPARE(s.setParent(cam, null, AeParentMode::KeepValues), QString());
        const QJsonArray ops = s.plan(QStringLiteral("t")).params.value(QStringLiteral("ops")).toArray();
        QCOMPARE(ops[0].toObject().value(QStringLiteral("op")).toString(), QStringLiteral("createLayer"));
        QCOMPARE(ops[0].toObject().value(QStringLiteral("tempId")).toInt(), -1);
        QCOMPARE(ops[0].toObject().value(QStringLiteral("kind")).toString(), QStringLiteral("camera"));
        QCOMPARE(ops[1].toObject().value(QStringLiteral("kind")).toString(), QStringLiteral("null"));
        // Layer order edits wait for the commit.
        QVERIFY(!s.moveLayers({kCardA}, 0).isEmpty());
        // A new read keeps them (they are not in AE yet).
        const AeRebaseResult rb = s.rebase(base);
        QVERIFY(rb.empty());
        QCOMPARE(s.preview().layers.size(), base.layers.size() + 2);
        QCOMPARE(s.editCount(), 5);
        // Recovery restores them with their edits.
        AeEditSession r;
        QCOMPARE(r.importEdits(s.exportEdits()), QStringList());
        QCOMPARE(r.editCount(), 5);
        // Verified against a read where AE gave them real ids.
        AeCompSnapshot after = s.preview();
        for (AeLayer &l : after.layers) {
            if (l.id == cam)
                l.id = 501;
            else if (l.id == null)
                l.id = 502;
            else if (l.parentId == null)
                l.parentId = 502;
        }
        layerOf(after, 501).parentId = 502;
        const QHash<qint64, qint64> created{{cam, 501}, {null, 502}};
        AeVerification v = s.verify(after, created);
        QVERIFY2(v.notApplied.isEmpty(), qPrintable(v.notApplied.join(u'\n')));
        QVERIFY2(v.unexpected.isEmpty(), qPrintable(v.unexpected.join(u'\n')));
        // Without the new camera, it was not applied.
        after.layers.removeIf([](const AeLayer &l) { return l.id == 501; });
        QVERIFY(!s.verify(after, created).ok);
        // Undo takes them away again.
        while (s.canUndo())
            s.undo();
        QCOMPARE(s.preview().layers.size(), base.layers.size());
        QVERIFY(!s.hasEdits());
    }

    void parsesKeyframesAndExactTimes()
    {
        const AeCompSnapshot s = hdSnapshot();
        QVERIFY(s.comp.frameDurationExact);
        QCOMPARE(s.comp.frameDurationExact->value, 1);
        const AeLayer &flyer = layerOf(s, kFlyer);
        QCOMPARE(flyer.position.keyframes.size(), 2);
        QCOMPARE(flyer.position.keyframes[1].t, (AeTime{4, 1})); // 100/25 = 4/1, exact
        const AeLayer &cardB = layerOf(s, kCardB);
        QVERIFY(cardB.position.separated);
        QCOMPARE(cardB.position.dimensions.size(), 3);
        QCOMPARE(cardB.position.dimensions[0].keyframes.size(), 2);

        // Keyframes out of order are refused.
        QJsonObject json = hdJson();
        QJsonArray layers = json.value(QStringLiteral("layers")).toArray();
        for (qsizetype i = 0; i < layers.size(); ++i) {
            QJsonObject l = layers[i].toObject();
            if (static_cast<qint64>(l.value(QStringLiteral("id")).toDouble()) != kFlyer)
                continue;
            QJsonObject t = l.value(QStringLiteral("transform")).toObject();
            QJsonObject pos = t.value(QStringLiteral("position")).toObject();
            pos.insert(QStringLiteral("keyframes"), QJsonArray{key(100, 25, QJsonArray{1, 2, 3}),
                                                               key(0, 25, QJsonArray{1, 2, 3})});
            t.insert(QStringLiteral("position"), pos);
            l.insert(QStringLiteral("transform"), t);
            layers[i] = l;
        }
        json.insert(QStringLiteral("layers"), layers);
        const AeParseResult bad = parseAeComp(json);
        QVERIFY(!bad.snapshot);
        QVERIFY2(bad.error.contains(QStringLiteral("keyframe times must increase")), qPrintable(bad.error));
    }

    void refusals()
    {
        AeEditSession s;
        s.setBase(hdSnapshot());
        auto refused = [&](const AeTarget &t, const QList<double> &v, const char *expected) {
            const QString why = s.setValue(t, v);
            QVERIFY2(why.contains(QString::fromUtf8(expected)), qPrintable(why));
        };
        refused({kBackground, AeEditProperty::Position}, {1, 2, 0}, "locked");
        refused({kTitle, AeEditProperty::Orientation}, {0, 45, 0}, "no effect on a 2D layer");
        refused({kWiggler, AeEditProperty::Position}, {1, 2, 3}, "enabled expression");
        refused({kCardB, AeEditProperty::Position}, {1, 2, 3}, "separated dimensions");
        refused({kRig, AeEditProperty::Position}, {1, 2}, "takes 3 values");
        refused({kRig, AeEditProperty::Scale}, {1e9, 100, 100}, "between");
        refused({kRig, AeEditProperty::Position}, {qQNaN(), 0, 0}, "between");
        refused({kCameraTwoNode, AeEditProperty::Scale}, {50, 50, 50}, "have no Scale");
        refused({41 /* Camera One-Node */, AeEditProperty::AnchorPoint}, {1, 2, 3}, "point of interest");
        QCOMPARE(s.setValue({kCameraTwoNode, AeEditProperty::AnchorPoint}, {900, 600, 0}), QString());
        s.discard();
        QVERIFY(!s.hasEdits());
        // 2D layers can still be moved, scaled and rotated.
        QCOMPARE(s.setValue({kTitle, AeEditProperty::RotationZ}, {12}), QString());
        QCOMPARE(s.setValue({kTitle, AeEditProperty::Position}, {900, 200, 0}), QString());
    }

    void staticValueEditAndPlan()
    {
        AeEditSession s;
        s.setBase(hdSnapshot());
        QCOMPARE(s.setValue({kRig, AeEditProperty::Position}, {1000, 600, 200}), QString());
        QCOMPARE(s.setValue({kRig, AeEditProperty::RotationY}, {45}), QString());
        QCOMPARE(s.editCount(), 2);
        QVERIFY(s.hasEdits(kRig));
        QVERIFY(!s.hasEdits(kCardA));

        // Setting a value back to what AE has is no edit.
        QCOMPARE(s.setValue({kRig, AeEditProperty::RotationY}, {0}), QString());
        QCOMPARE(s.editCount(), 1);

        const QJsonArray ops = opsOf(s);
        QCOMPARE(ops.size(), 1);
        const QJsonObject op = ops[0].toObject();
        QCOMPARE(op.value(QStringLiteral("op")).toString(), QStringLiteral("setValue"));
        QCOMPARE(op.value(QStringLiteral("layerId")).toDouble(), double(kRig));
        QCOMPARE(op.value(QStringLiteral("property")).toString(), QStringLiteral("position"));
        QCOMPARE(op.value(QStringLiteral("value")).toArray(), (QJsonArray{1000, 600, 200}));
        const QJsonObject expect = op.value(QStringLiteral("expect")).toObject();
        QCOMPARE(expect.value(QStringLiteral("value")).toArray(), (QJsonArray{960, 600, 200}));
        QCOMPARE(expect.value(QStringLiteral("keys")).toInt(), 0);

        // Preview: the value changed; AE's matrices of the Rig and everything
        // under it are dropped (they describe the comp before the edit).
        const AeCompSnapshot pv = s.preview();
        QCOMPARE(layerOf(pv, kRig).position.value, (QList<double>{1000, 600, 200}));
        QVERIFY(!layerOf(pv, kRig).toWorld);
        QVERIFY(!layerOf(pv, kCardAChild).toWorld);
        QVERIFY(layerOf(pv, kSquash).toWorld);
        // The preview scene moves the whole rig by 40 px in AE X.
        const math::Mat4 before = worldOf(s.base(), kCardAChild), after = worldOf(pv, kCardAChild);
        QVERIFY(std::fabs((after.m[12] - before.m[12]) - 40.0) < 1e-6);
    }

    void keyedPropertyGetsAKeyAtTheCurrentTime()
    {
        AeEditSession s;
        s.setBase(hdSnapshot());
        // Flyer's Position has keys: a value change becomes a key at 0 s
        // (the comp's current time), where a key already exists.
        QCOMPARE(s.setValue({kFlyer, AeEditProperty::Position}, {250, 800, 0}), QString());
        QJsonArray ops = opsOf(s);
        QCOMPARE(ops.size(), 1);
        QJsonObject op = ops[0].toObject();
        QCOMPARE(op.value(QStringLiteral("op")).toString(), QStringLiteral("setKey"));
        QCOMPARE(op.value(QStringLiteral("time")).toArray(), (QJsonArray{0, 25}));
        QJsonObject expect = op.value(QStringLiteral("expect")).toObject();
        QCOMPARE(expect.value(QStringLiteral("keys")).toInt(), 2);
        QCOMPARE(expect.value(QStringLiteral("value")).toArray(), (QJsonArray{200, 800, 0}));
        QCOMPARE(s.keyframes({kFlyer, AeEditProperty::Position}).size(), 2);
        QVERIFY(!s.previewApproximate({kFlyer, AeEditProperty::Position}));

        // Separated X has keys, Y does not: X gets a key, Y a static value.
        QCOMPARE(s.setValue({kCardB, AeEditProperty::Position, 0}, {-90}), QString());
        QCOMPARE(s.setValue({kCardB, AeEditProperty::Position, 1}, {-140}), QString());
        ops = opsOf(s);
        QCOMPARE(ops.size(), 3);
        QCOMPARE(ops[0].toObject().value(QStringLiteral("op")).toString(), QStringLiteral("setValue"));
        QCOMPARE(ops[0].toObject().value(QStringLiteral("dimension")).toInt(), 1);
        QCOMPARE(ops[0].toObject().value(QStringLiteral("value")).toDouble(), -140.0); // 1D: a number
        bool xKey = false;
        for (const QJsonValue &v : ops) {
            const QJsonObject o = v.toObject();
            if (o.value(QStringLiteral("op")).toString() == QLatin1String("setKey") &&
                o.value(QStringLiteral("layerId")).toDouble() == double(kCardB))
                xKey = o.value(QStringLiteral("dimension")).toInt() == 0 && o.value(QStringLiteral("value")) == -90;
        }
        QVERIFY(xKey);
        const AeCompSnapshot pv = s.preview();
        QCOMPARE(layerOf(pv, kCardB).position.value[0], -90.0);
        QCOMPARE(layerOf(pv, kCardB).position.value[1], -140.0);
    }

    void keyframeLifecycle()
    {
        AeEditSession s;
        s.setBase(hdSnapshot());
        const AeTarget flyer{kFlyer, AeEditProperty::Position};
        const AeTime t2{2, 1}, t4{4, 1};
        QVERIFY(s.setKey(flyer, AeTime{11, 1}, {0, 0, 0}).contains(QStringLiteral("outside")));
        QCOMPARE(s.setKey(flyer, t2, {900, 500, 0}), QString());
        QCOMPARE(s.keyframes(flyer).size(), 3);
        QVERIFY(s.previewApproximate(flyer)); // the value at 0 s may change through the curve
        AeKeyInterpolation hold;
        hold.in = QStringLiteral("bezier");
        hold.out = QStringLiteral("hold");
        hold.inEase = {{0.0, 75.0}};
        hold.outEase = {{0.0, 33.0}};
        QCOMPARE(s.setInterpolation(flyer, t2, hold), QString());
        QCOMPARE(s.deleteKey(flyer, t4), QString());
        AeKeyInterpolation badEase = hold;
        badEase.inEase = {{0.0, 0.01}};
        QVERIFY(s.setInterpolation(flyer, t2, badEase).contains(QStringLiteral("0.1-100")));
        AeKeyInterpolation threeEases = hold;
        threeEases.inEase = {{0, 50}, {0, 50}, {0, 50}};
        threeEases.outEase = threeEases.inEase;
        QVERIFY(s.setInterpolation(flyer, t2, threeEases).contains(QStringLiteral("takes 1 ease")));
        QVERIFY(s.deleteKey(flyer, AeTime{3, 1}).contains(QStringLiteral("no keyframe")));

        // Order: deletions, then values, then interpolation.
        const QJsonArray ops = opsOf(s);
        QCOMPARE(ops.size(), 3);
        QCOMPARE(ops[0].toObject().value(QStringLiteral("op")).toString(), QStringLiteral("deleteKey"));
        QCOMPARE(ops[0].toObject().value(QStringLiteral("time")).toArray(), (QJsonArray{4, 1}));
        QCOMPARE(ops[0].toObject().value(QStringLiteral("expect")).toObject().value(QStringLiteral("value")).toArray(),
                 (QJsonArray{1700, 300, 0}));
        QCOMPARE(ops[1].toObject().value(QStringLiteral("op")).toString(), QStringLiteral("setKey"));
        // A new key: no base value to expect.
        QVERIFY(!ops[1].toObject().value(QStringLiteral("expect")).toObject().contains(QStringLiteral("value")));
        const QJsonObject interp = ops[2].toObject();
        QCOMPARE(interp.value(QStringLiteral("op")).toString(), QStringLiteral("setInterpolation"));
        QCOMPARE(interp.value(QStringLiteral("out")).toString(), QStringLiteral("hold"));
        QCOMPARE(interp.value(QStringLiteral("inEase")).toArray()[0].toObject().value(QStringLiteral("influence")),
                 75.0);

        // Deleting a key SpatialAe added just forgets it; undo walks back.
        QCOMPARE(s.deleteKey(flyer, t2), QString());
        QCOMPARE(s.keyframes(flyer).size(), 1);
        QCOMPARE(opsOf(s).size(), 1);
        QVERIFY(s.undo());
        QCOMPARE(s.keyframes(flyer).size(), 2);
        while (s.undo()) {
        }
        QVERIFY(!s.hasEdits());
        QCOMPARE(s.setKey(flyer, t2, {1, 2, 3}), QString());
        s.discard();
        QVERIFY(!s.hasEdits());
        QVERIFY(!s.canUndo());
    }

    void previewWithOneKeyOrNone()
    {
        // Card B X Position: -100 at 0 s, 300 at 2 s; the current time is 0.
        AeEditSession s;
        s.setBase(hdSnapshot());
        const AeTarget x{kCardB, AeEditProperty::Position, 0};
        QCOMPARE(s.setValue({kCardB, AeEditProperty::Position, 1}, {-140}), QString());
        QCOMPARE(s.deleteKey(x, AeTime{0, 1}), QString());
        // One key left: it holds its value at every time.
        QCOMPARE(layerOf(s.preview(), kCardB).position.value[0], 300.0);
        QVERIFY(!s.previewApproximate(x));
        // None left: AE keeps the value of the last key deleted (measured in
        // AE 26.3); the plan deletes in time order.
        QCOMPARE(s.deleteKey(x, AeTime{2, 1}), QString());
        const AeCompSnapshot pv = s.preview();
        const AeLayer &l = layerOf(pv, kCardB);
        QCOMPARE(l.position.value[0], 300.0);
        QCOMPARE(l.position.dimensions[0].value, (QList<double>{300.0}));
        QCOMPARE(l.position.dimensions[0].keys, 0);
        QCOMPARE(l.position.value[1], -140.0);
        QVERIFY(!s.previewApproximate(x));
        const QJsonArray ops = opsOf(s);
        QStringList deleted;
        for (const QJsonValue &v : ops)
            if (v.toObject().value(QStringLiteral("op")).toString() == QLatin1String("deleteKey"))
                deleted << QString::fromUtf8(QJsonDocument(v.toObject().value(QStringLiteral("time")).toArray())
                                                 .toJson(QJsonDocument::Compact));
        QCOMPARE(deleted, (QStringList{QStringLiteral("[0,1]"), QStringLiteral("[2,1]")}));
    }

    void holdSideEaseIsNotCompared()
    {
        // Measured in AE 26.3: setting a key to hold out leaves its outgoing
        // ease as it was. It has no effect there, so it is not compared.
        AeEditSession s;
        s.setBase(hdSnapshot());
        const AeTarget flyer{kFlyer, AeEditProperty::Position};
        AeKeyInterpolation interp;
        interp.in = QStringLiteral("bezier");
        interp.out = QStringLiteral("hold");
        interp.inEase = {{0.0, 75.0}};
        interp.outEase = {{0.0, 33.0}};
        QCOMPARE(s.setInterpolation(flyer, AeTime{4, 1}, interp), QString());
        AeCompSnapshot after = s.preview();
        for (AeLayer &l : after.layers)
            l.toWorld.reset();
        AeKeyframe &key = layerOf(after, kFlyer).position.keyframes[1];
        QCOMPARE(key.outEase, (QList<AeEase>{{0.0, 16.666667}})); // the preview keeps AE's
        QVERIFY(s.verify(after).ok);
        key.inEase = {{0.0, 50.0}}; // the incoming (bezier) ease is compared
        QVERIFY(!s.verify(after).ok);
    }

    void keyEditsNeedExactTiming()
    {
        QJsonObject json = hdJson();
        QJsonObject comp = json.value(QStringLiteral("comp")).toObject();
        comp.remove(QStringLiteral("frameDurationExact"));
        comp.remove(QStringLiteral("currentTimeExact"));
        json.insert(QStringLiteral("comp"), comp);
        AeEditSession s;
        s.setBase(*parseAeComp(json).snapshot);
        QVERIFY(s.setKey({kRig, AeEditProperty::Position}, AeTime{1, 1}, {1, 2, 3})
                    .contains(QStringLiteral("exact frame timing")));
        QVERIFY(!s.setValue({kFlyer, AeEditProperty::Position}, {1, 2, 3}).isEmpty());
        QCOMPARE(s.setValue({kRig, AeEditProperty::Position}, {1, 2, 3}), QString()); // static: fine
    }

    void parentKeepValues()
    {
        AeEditSession s;
        s.setBase(hdSnapshot());
        QVERIFY(s.setParent(kRig, kCardAChild, AeParentMode::KeepValues).contains(QStringLiteral("ancestor")));
        QVERIFY(s.setParent(kRig, kRig, AeParentMode::KeepValues).contains(QStringLiteral("own parent")));
        QVERIFY(s.setParent(kBackground, kRig, AeParentMode::KeepValues).contains(QStringLiteral("locked")));
        QCOMPARE(s.setParent(kTitle, kRig, AeParentMode::KeepValues), QString());
        const QJsonArray ops = opsOf(s);
        QCOMPARE(ops.size(), 1);
        const QJsonObject op = ops[0].toObject();
        QCOMPARE(op.value(QStringLiteral("op")).toString(), QStringLiteral("setParent"));
        QCOMPARE(op.value(QStringLiteral("parentId")).toDouble(), double(kRig));
        QCOMPARE(op.value(QStringLiteral("expect")).toObject().value(QStringLiteral("parentId")).toDouble(), 0.0);
        QCOMPARE(layerOf(s.preview(), kTitle).parentId, kRig);
    }

    void parentKeepPosition()
    {
        AeEditSession s;
        s.setBase(hdSnapshot());
        // Card A Child (under Card A under Rig) to the top level, keeping its
        // place: the SpatialAe world matrix must not change.
        const math::Mat4 before = worldOf(s.base(), kCardAChild);
        QCOMPARE(s.setParent(kCardAChild, 0, AeParentMode::KeepPosition), QString());
        const AeCompSnapshot pv = s.preview();
        QCOMPARE(layerOf(pv, kCardAChild).parentId, qint64(0));
        QVERIFY(sameMatrix(worldOf(pv, kCardAChild), before, 1e-6));
        // The request: parent first, then the new values.
        const QJsonArray ops = opsOf(s);
        QVERIFY(ops.size() >= 2);
        QCOMPARE(ops[0].toObject().value(QStringLiteral("op")).toString(), QStringLiteral("setParent"));
        for (qsizetype i = 1; i < ops.size(); ++i)
            QCOMPARE(ops[i].toObject().value(QStringLiteral("op")).toString(), QStringLiteral("setValue"));
        // AE stores Orientation within 0-360.
        for (const QJsonValue &v : ops) {
            const QJsonObject o = v.toObject();
            if (o.value(QStringLiteral("property")).toString() == QLatin1String("orientation"))
                for (const QJsonValue &a : o.value(QStringLiteral("value")).toArray())
                    QVERIFY(a.toDouble() >= 0.0 && a.toDouble() < 360.0);
        }

        // And back under Card A, keeping its place again.
        QCOMPARE(s.setParent(kCardAChild, kCardA, AeParentMode::KeepPosition), QString());
        QVERIFY(sameMatrix(worldOf(s.preview(), kCardAChild), before, 1e-6));

        // Sheared is rotated 30 degrees under a 300/100 scaled null: at the top
        // level it would need shear, which AE layers cannot express.
        const QString shear = s.setParent(kSheared, 0, AeParentMode::KeepPosition);
        QVERIFY2(shear.contains(QStringLiteral("shear")), qPrintable(shear));
        // Two-node cameras and auto-oriented layers are refused too.
        QVERIFY(s.setParent(kCameraTwoNode, kRig, AeParentMode::KeepPosition).contains(QStringLiteral("point of interest")));
        QVERIFY(s.setParent(kFlyer, kRig, AeParentMode::KeepPosition).contains(QStringLiteral("automatically")));
        // Keep values always works for them.
        QCOMPARE(s.setParent(kCameraTwoNode, kRig, AeParentMode::KeepValues), QString());
    }

    void verifyAfterCommit()
    {
        AeEditSession s;
        s.setBase(hdSnapshot());
        QCOMPARE(s.setValue({kRig, AeEditProperty::Position}, {1000, 600, 200}), QString());
        QCOMPARE(s.setKey({kFlyer, AeEditProperty::Position}, AeTime{2, 1}, {900, 500, 0}), QString());
        QCOMPARE(s.setParent(kTitle, kRig, AeParentMode::KeepValues), QString());

        // Nothing applied: every request is reported.
        AeVerification v = s.verify(s.base());
        QVERIFY(!v.ok);
        QCOMPARE(v.notApplied.size(), 3);
        QVERIFY(v.unexpected.isEmpty());

        // AE as it should be afterwards.
        AeCompSnapshot after = s.preview();
        for (AeLayer &l : after.layers)
            l.toWorld.reset();
        v = s.verify(after);
        QVERIFY2(v.ok, qPrintable((v.notApplied + v.unexpected).join(u'\n')));
        QCOMPARE(v.checked, 3);

        // Orientation is compared modulo 360.
        AeEditSession o;
        o.setBase(hdSnapshot());
        QCOMPARE(o.setValue({kRig, AeEditProperty::Orientation}, {0, 380, 0}), QString());
        AeCompSnapshot wrapped = o.preview();
        layerOf(wrapped, kRig).orientation.value = {0, 20, 0};
        // 20 is what AE stores for 380.
        QVERIFY2(o.verify(wrapped).notApplied.isEmpty(), qPrintable(o.verify(wrapped).notApplied.join(u'\n')));

        // Something SpatialAe did not touch changed: reported.
        AeCompSnapshot extra = after;
        layerOf(extra, kSquash).scale.value = {301, 100, 100};
        layerOf(extra, kCardB).position.dimensions[0].keyframes[1].value = {999};
        layerOf(extra, kCardA).name = QStringLiteral("Renamed");
        v = s.verify(extra);
        QVERIFY(!v.ok);
        QVERIFY(v.notApplied.isEmpty());
        QCOMPARE(v.unexpected.size(), 3);

        // A neighbouring key of an edited property changed value: reported;
        // its ease changing (AE's auto-Bezier) is not.
        AeCompSnapshot neighbour = after;
        layerOf(neighbour, kFlyer).position.keyframes[0].outEase = {{10, 40}};
        QVERIFY(s.verify(neighbour).ok);
        layerOf(neighbour, kFlyer).position.keyframes[0].value = {1, 1, 1};
        QVERIFY(!s.verify(neighbour).ok);
    }

    void rebaseFlagsConflictsAndKeepsUnrelatedEdits()
    {
        AeEditSession s;
        s.setBase(hdSnapshot());
        QCOMPARE(s.setValue({kRig, AeEditProperty::Position}, {1000, 600, 200}), QString());
        QCOMPARE(s.setValue({kSquash, AeEditProperty::RotationZ}, {10}), QString());
        QCOMPARE(s.setParent(kTitle, kRig, AeParentMode::KeepValues), QString());

        // In AE meanwhile: the Rig was moved and an unrelated layer renamed.
        AeCompSnapshot next = hdSnapshot();
        layerOf(next, kRig).position.value = {970, 600, 200};
        layerOf(next, kCardA).name = QStringLiteral("Renamed");
        const AeRebaseResult r = s.rebase(next);
        QCOMPARE(r.conflicts.size(), 1);
        QVERIFY2(r.conflicts[0].contains(QStringLiteral("Rig")) && r.conflicts[0].contains(QStringLiteral("970")),
                 qPrintable(r.conflicts[0]));
        QVERIFY(r.dropped.isEmpty());
        QCOMPARE(s.editCount(), 3); // the conflicted edit stays pending
        QVERIFY(s.isConflicted({kRig, AeEditProperty::Position}));
        QVERIFY(!s.whyNotCommittable().isEmpty());
        QCOMPARE(layerOf(s.base(), kCardA).name, QStringLiteral("Renamed"));
        // The preview still shows the user's value.
        const AeCompSnapshot pv = s.preview();
        QCOMPARE(layerOf(pv, kRig).position.value[0], 1000.0);

        // The layer locked in AE: its parent edit conflicts too.
        AeCompSnapshot locked = next;
        layerOf(locked, kTitle).locked = true;
        const AeRebaseResult r2 = s.rebase(locked);
        QCOMPARE(r2.conflicts.size(), 1);
        QCOMPARE(s.conflictCount(), 2);
        const QList<AeConflict> all = s.conflicts();
        const AeConflict title = all[0].parent ? all[0] : all[1];
        QVERIFY(title.parent);
        QVERIFY2(s.keepMine(title).contains(QStringLiteral("locked")), "a locked layer cannot keep the edit");
        s.takeAe(title);
        QCOMPARE(s.editCount(), 2);
        QCOMPARE(s.conflictCount(), 1);
    }

    void keepMineAndTakeAe()
    {
        AeEditSession s;
        s.setBase(hdSnapshot());
        const AeTarget rig{kRig, AeEditProperty::Position};
        QCOMPARE(s.setValue(rig, {1000, 600, 200}), QString());
        AeCompSnapshot next = hdSnapshot();
        layerOf(next, kRig).position.value = {970, 600, 200};
        s.rebase(next);
        const AeConflict c = s.conflicts().value(0);
        QCOMPARE(c.target, rig);
        QCOMPARE(s.keepMine(c), QString());
        QVERIFY(!s.hasConflicts());
        QVERIFY(s.whyNotCommittable().isEmpty());
        // The commit now expects what AE holds, so the Bridge will not refuse it.
        const QJsonObject op = opsOf(s)[0].toObject();
        QCOMPARE(op.value(QStringLiteral("expect")).toObject().value(QStringLiteral("value")).toArray()[0].toDouble(),
                 970.0);
        QCOMPARE(op.value(QStringLiteral("value")).toArray()[0].toDouble(), 1000.0);
        QVERIFY(s.undo()); // back to the edit before "keep mine"; its conflict was resolved
        QVERIFY(!s.hasConflicts());

        AeEditSession t;
        t.setBase(hdSnapshot());
        QCOMPARE(t.setValue(rig, {1000, 600, 200}), QString());
        t.rebase(next);
        QVERIFY(t.resolveAll(false).isEmpty());
        QCOMPARE(t.editCount(), 0);
        QVERIFY(!t.hasConflicts());
    }

    void timeChangeIsNotAConflict()
    {
        AeEditSession s;
        s.setBase(hdSnapshot());
        const AeTarget flyer{kFlyer, AeEditProperty::Position};
        QCOMPARE(s.setKey(flyer, AeTime{2, 1}, {900, 500, 0}), QString());
        QCOMPARE(s.setValue({kSquash, AeEditProperty::RotationZ}, {10}), QString());
        // AE's current time moved: keyed values sampled there changed, the
        // authored keyframes did not.
        AeCompSnapshot later = hdSnapshot();
        later.comp.currentTime = 1.0;
        later.comp.currentTimeExact = AeTime{25, 25};
        layerOf(later, kFlyer).position.value = {350, 750, 0};
        const AeRebaseResult r = s.rebase(later);
        QVERIFY2(r.empty(), qPrintable(r.conflicts.join(u'\n')));
        QVERIFY(!r.undoCleared);
        QVERIFY(s.canUndo());
        QCOMPARE(s.editCount(), 2);
    }

    void alreadyInAeAndStaleEdits()
    {
        AeEditSession s;
        s.setBase(hdSnapshot());
        QCOMPARE(s.setValue({kRig, AeEditProperty::Position}, {1000, 600, 200}), QString());
        QCOMPARE(s.setValue({kSquash, AeEditProperty::RotationZ}, {10}), QString());
        QCOMPARE(s.setParent(kCardAChild, kRig, AeParentMode::KeepValues), QString());
        QCOMPARE(s.setParent(kTitle, kSquash, AeParentMode::KeepValues), QString());
        // AE now holds the Rig value (the commit ran before SpatialAe closed),
        // the Squash layer was deleted, and Card A Child got the Rig as parent.
        AeCompSnapshot next = hdSnapshot();
        layerOf(next, kRig).position.value = {1000, 600, 200};
        layerOf(next, kCardAChild).parentId = kRig;
        next.layers.removeIf([](const AeLayer &l) { return l.id == kSquash; });
        for (int i = 0; i < next.layers.size(); ++i)
            next.layers[i].index = i;
        const AeRebaseResult r = s.rebase(next);
        QCOMPARE(r.alreadyInAe.size(), 2);
        QCOMPARE(r.dropped.size(), 2); // Squash's own edit, and Title's parent edit naming it
        QVERIFY2(r.dropped.join(u'\n').contains(QStringLiteral("deleted")), qPrintable(r.dropped.join(u'\n')));
        QVERIFY(r.conflicts.isEmpty());
        QCOMPARE(s.editCount(), 0);
        QVERIFY(r.undoCleared); // the history named layers AE changed
        QVERIFY(!s.canUndo());
    }

    void recoveryRoundTrip()
    {
        AeEditSession s;
        s.setBase(hdSnapshot());
        QCOMPARE(s.setValue({kRig, AeEditProperty::Position}, {1000, 600, 200}), QString());
        QCOMPARE(s.setKey({kFlyer, AeEditProperty::Position}, AeTime{2, 1}, {900, 500, 0}), QString());
        AeKeyInterpolation easy;
        easy.in = easy.out = QStringLiteral("bezier");
        easy.inEase = easy.outEase = {{0.0, 33.33}};
        QCOMPARE(s.setInterpolation({kFlyer, AeEditProperty::Position}, AeTime{2, 1}, easy), QString());
        QCOMPARE(s.deleteKey({kCardB, AeEditProperty::Position, 0}, AeTime{2, 1}), QString());
        QCOMPARE(s.setParent(kTitle, kRig, AeParentMode::KeepValues), QString());
        const auto rigMoved = [](qint64 id, QJsonObject &l) {
            if (id == kRig)
                setRecordValue(l, QStringLiteral("position"), QJsonArray{970, 600, 200});
        };
        const AeCompSnapshot next = hdChanged(rigMoved);
        s.rebase(next);
        QCOMPARE(s.conflictCount(), 1);

        // Written to disk as JSON and read back in a new SpatialAe.
        const QByteArray file = QJsonDocument(s.exportEdits()).toJson(QJsonDocument::Compact);
        AeEditSession restored;
        QString error;
        const QStringList failed = restored.importEdits(QJsonDocument::fromJson(file).object(), &error);
        QCOMPARE(error, QString());
        QVERIFY2(failed.isEmpty(), qPrintable(failed.join(u'\n')));
        QCOMPARE(restored.describe(), s.describe());
        QCOMPARE(restored.conflictCount(), 1);
        QCOMPARE(restored.plan(QStringLiteral("x")).params, s.plan(QStringLiteral("x")).params);

        // Meanwhile in AE (SpatialAe was closed): the Flyer's keys changed.
        AeCompSnapshot later = next;
        layerOf(later, kFlyer).position.keyframes[1].value = {1600, 300, 0};
        QCOMPARE(layerOf(restored.base(), kRig).position.value[0], 970.0);
        const AeRebaseResult r = restored.rebase(later);
        QCOMPARE(r.conflicts.size(), 1);
        QVERIFY2(r.conflicts[0].contains(QStringLiteral("Flyer")), qPrintable(r.conflicts[0]));

        QVERIFY(!restored.importEdits(QJsonObject{{QStringLiteral("format"), QStringLiteral("other")}}, &error)
                     .size());
        QVERIFY(!error.isEmpty());
    }

    void describeNamesEveryEdit()
    {
        AeEditSession s;
        s.setBase(hdSnapshot());
        QCOMPARE(s.setValue({kRig, AeEditProperty::Position}, {1000, 600, 200}), QString());
        QCOMPARE(s.deleteKey({kCardB, AeEditProperty::Position, 0}, AeTime{2, 1}), QString());
        QCOMPARE(s.setParent(kTitle, kRig, AeParentMode::KeepValues), QString());
        const QStringList d = s.describe();
        QCOMPARE(d.size(), 3);
        QVERIFY2(d.join(u'\n').contains(QStringLiteral("\"Card B\" X Position at frame 50: delete keyframe")),
                 qPrintable(d.join(u'\n')));
    }

    // --- Layer settings: name, switches, order -------------------------------

    void renameIsPendingAndValidated()
    {
        AeEditSession s;
        s.setBase(hdSnapshot());
        QCOMPARE(s.setName(kRig, QStringLiteral("Rig Main")), QString());
        QCOMPARE(s.nameAfterEdits(kRig), QStringLiteral("Rig Main"));
        QCOMPARE(layerOf(s.preview(), kRig).displayName(), QStringLiteral("Rig Main"));
        QCOMPARE(layerOf(s.base(), kRig).name, QStringLiteral("Rig")); // AE untouched
        QVERIFY(s.isSettingEdited(kRig, AeLayerSetting::Name));
        QCOMPARE(s.editCount(), 1);
        QVERIFY(!s.setName(kRig, QStringLiteral("  ")).isEmpty());
        QVERIFY(!s.setName(kRig, QStringLiteral("a\nb")).isEmpty());
        QVERIFY(!s.setName(kRig, QString(AeEditSession::kMaxNameLength + 1, QLatin1Char('x'))).isEmpty());
        QCOMPARE(s.editCount(), 1);
        // Back to AE's name: no edit.
        QCOMPARE(s.setName(kRig, QStringLiteral("Rig")), QString());
        QCOMPARE(s.editCount(), 0);
        // A layer that shows its source name: the same name is no edit.
        const QString shown = layerOf(s.base(), kCardA).displayName();
        QVERIFY(layerOf(s.base(), kCardA).name.isEmpty() && !shown.isEmpty());
        QCOMPARE(s.setName(kCardA, shown), QString());
        QCOMPARE(s.editCount(), 0);
        // A locked layer cannot be renamed.
        QVERIFY(s.setName(kBackground, QStringLiteral("BG")).contains(QStringLiteral("locked")));

        QCOMPARE(s.setName(kRig, QStringLiteral("Rig Main")), QString());
        const QJsonObject op = opsOf(s)[0].toObject();
        QCOMPARE(op.value(QStringLiteral("op")).toString(), QStringLiteral("setName"));
        QCOMPARE(op.value(QStringLiteral("name")).toString(), QStringLiteral("Rig Main"));
        QCOMPARE(op.value(QStringLiteral("expect")).toObject().value(QStringLiteral("name")).toString(),
                 QStringLiteral("Rig"));
    }

    void switchesAndLocking()
    {
        AeEditSession s;
        s.setBase(hdSnapshot());
        QCOMPARE(s.setSwitch(kRig, AeLayerSwitch::Video, false), QString());
        const AeCompSnapshot preview = s.preview();
        const AeLayer &pv = layerOf(preview, kRig);
        QVERIFY(!pv.videoActive && !pv.flags.contains(QStringLiteral("videoActive")));
        {
            const AeImportResult r = importAeComp(s.preview());
            QVERIFY(!r.scene.object(r.objectForLayer.value(kRig))->visible);
        }

        // Locked in AE: only unlocking is accepted.
        const AeTarget bg{kBackground, AeEditProperty::Position};
        QVERIFY(s.setValue(bg, {100, 100, 0}).contains(QStringLiteral("unlock")));
        QVERIFY(!s.setSwitch(kBackground, AeLayerSwitch::Video, false).isEmpty());
        QCOMPARE(s.setSwitch(kBackground, AeLayerSwitch::Locked, false), QString());
        QCOMPARE(s.setValue(bg, {100, 100, 0}), QString());
        // Locking a layer makes it refuse edits until it is unlocked again.
        QCOMPARE(s.setSwitch(kTitle, AeLayerSwitch::Locked, true), QString());
        QVERIFY(s.setValue({kTitle, AeEditProperty::RotationZ}, {5}).contains(QStringLiteral("unlock")));

        // The commit unlocks first and locks last; values sit between.
        QJsonArray ops = opsOf(s);
        auto opName = [&](int i) { return ops[i].toObject().value(QStringLiteral("op")).toString(); };
        QCOMPARE(opName(0), QStringLiteral("setSwitch"));
        QCOMPARE(ops[0].toObject().value(QStringLiteral("layerId")).toDouble(), double(kBackground));
        QCOMPARE(ops[0].toObject().value(QStringLiteral("value")).toBool(), false);
        QCOMPARE(opName(1), QStringLiteral("setValue"));
        QCOMPARE(ops[2].toObject().value(QStringLiteral("switch")).toString(), QStringLiteral("video"));
        QCOMPARE(ops[3].toObject().value(QStringLiteral("switch")).toString(), QStringLiteral("locked"));
        QCOMPARE(ops[3].toObject().value(QStringLiteral("value")).toBool(), true);
        QCOMPARE(ops.size(), 4);

        // Locked again after the edit: unlocked for the commit, locked at its end.
        QCOMPARE(s.setSwitch(kBackground, AeLayerSwitch::Locked, true), QString());
        QVERIFY(!s.isSettingEdited(kBackground, AeLayerSetting::Locked));
        ops = opsOf(s);
        QCOMPARE(opName(0), QStringLiteral("setSwitch"));
        QCOMPARE(ops[0].toObject().value(QStringLiteral("value")).toBool(), false);
        const QJsonObject last = ops.last().toObject();
        QCOMPARE(last.value(QStringLiteral("layerId")).toDouble(), double(kBackground));
        QCOMPARE(last.value(QStringLiteral("value")).toBool(), true);
        QCOMPARE(last.value(QStringLiteral("expect")).toObject().value(QStringLiteral("value")).toBool(), true);
    }

    void reorderMovesOnlyWhatWasMoved()
    {
        AeEditSession s;
        s.setBase(hdSnapshot());
        const QList<qint64> before = s.orderAfterEdits();
        QCOMPARE(before.size(), 17);
        QCOMPARE(s.moveLayers({kRig}, 0), QString());
        QCOMPARE(s.orderAfterEdits().front(), kRig);
        QCOMPARE(s.movedLayers(), QSet<qint64>{kRig});
        QVERIFY(s.isSettingEdited(kRig, AeLayerSetting::Order));
        QVERIFY(!s.isSettingEdited(kCameraTwoNode, AeLayerSetting::Order)); // shifted, not moved
        const AeCompSnapshot pv = s.preview();
        QCOMPARE(pv.layers.front().id, kRig);
        QCOMPARE(layerOf(pv, kRig).index, 0);
        QCOMPARE(layerOf(pv, kCameraTwoNode).index, 1);
        QCOMPARE(s.editCount(), 1);

        const QJsonObject op = opsOf(s)[0].toObject();
        QCOMPARE(op.value(QStringLiteral("op")).toString(), QStringLiteral("setOrder"));
        QCOMPARE(op.value(QStringLiteral("order")).toArray().size(), 17);
        QCOMPARE(op.value(QStringLiteral("order")).toArray()[0].toDouble(), double(kRig));
        QCOMPARE(op.value(QStringLiteral("expect")).toObject().value(QStringLiteral("order")).toArray()[7].toDouble(),
                 double(kRig));

        // Locked layers stay where they are among each other; moving one is refused.
        QVERIFY(s.moveLayers({kBackground}, 0).contains(QStringLiteral("locked")));
        // Moving past a locked layer is fine.
        QCOMPARE(s.moveLayers({kTitle}, 17), QString());
        QCOMPARE(s.orderAfterEdits().back(), kTitle);
        // Back where AE has them: no edit.
        QCOMPARE(s.setOrder(before), QString());
        QCOMPARE(s.editCount(), 0);
        QVERIFY(!s.setOrder(before.mid(1)).isEmpty()); // not every layer
        // Several layers keep their relative order.
        QCOMPARE(s.moveLayers({kTitle, kCardA}, 2), QString());
        const QList<qint64> o = s.orderAfterEdits();
        QCOMPARE(o.indexOf(kCardA) + 1, o.indexOf(kTitle));
        QCOMPARE(o.indexOf(kCardA), 2);
    }

    void settingsVerifyAfterCommit()
    {
        AeEditSession s;
        s.setBase(hdSnapshot());
        QCOMPARE(s.setName(kRig, QStringLiteral("Rig Main")), QString());
        QCOMPARE(s.setSwitch(kCardB, AeLayerSwitch::Video, false), QString());
        QCOMPARE(s.moveLayers({kSquash}, 1), QString());
        // AE did exactly that.
        AeVerification v = s.verify(s.preview());
        QVERIFY2(v.ok, qPrintable((v.notApplied + v.unexpected).join(QStringLiteral("; "))));
        QVERIFY(v.checked >= 3);
        // AE did nothing.
        v = s.verify(s.base());
        QVERIFY(!v.ok);
        QCOMPARE(v.notApplied.size(), 3);
        // Something SpatialAe did not ask for changed.
        AeCompSnapshot after = s.preview();
        layerOf(after, kTitle).name = QStringLiteral("Other");
        v = s.verify(after);
        QVERIFY(!v.ok && v.unexpected.size() == 1);
    }

    void settingsRebase()
    {
        AeEditSession s;
        s.setBase(hdSnapshot());
        QCOMPARE(s.setName(kRig, QStringLiteral("Mine")), QString());
        QCOMPARE(s.setSwitch(kCardB, AeLayerSwitch::Video, false), QString());
        QCOMPARE(s.moveLayers({kSquash}, 0), QString());

        // AE renamed the same layer, turned the same switch, and reordered.
        AeCompSnapshot next = hdSnapshot();
        layerOf(next, kRig).name = QStringLiteral("Theirs");
        layerOf(next, kCardB).videoActive = false;
        std::swap(layerOf(next, kTitle).index, layerOf(next, kCardA).index);
        const AeRebaseResult r = s.rebase(next);
        QCOMPARE(r.conflicts.size(), 2); // name and order
        QVERIFY(r.alreadyInAe.join(QLatin1Char(' ')).contains(QStringLiteral("video")));
        QVERIFY(s.isSettingConflicted(kRig, AeLayerSetting::Name));
        QVERIFY(s.isSettingConflicted(0, AeLayerSetting::Order));
        QVERIFY(!s.whyNotCommittable().isEmpty());
        QCOMPARE(s.nameAfterEdits(kRig), QStringLiteral("Mine")); // the preview keeps the user's

        for (const AeConflict &c : s.conflicts()) {
            QVERIFY(c.setting == AeLayerSetting::Name || c.setting == AeLayerSetting::Order);
            QCOMPARE(s.keepMine(c), QString()); // same layers: the order can be kept
        }
        QVERIFY(!s.hasConflicts());
        QCOMPARE(s.nameAfterEdits(kRig), QStringLiteral("Mine"));
        QCOMPARE(s.orderAfterEdits().front(), kSquash);

        // A layer deleted in AE: the order cannot be kept as it is.
        AeCompSnapshot fewer = next;
        fewer.layers.removeIf([](const AeLayer &l) { return l.id == kTitle; });
        for (AeLayer &l : fewer.layers)
            if (l.index > layerOf(next, kTitle).index)
                --l.index;
        s.rebase(fewer);
        const QList<AeConflict> cs = s.conflicts();
        QCOMPARE(cs.size(), 1);
        QCOMPARE(cs[0].setting, AeLayerSetting::Order);
        QVERIFY(!s.keepMine(cs[0]).isEmpty());
        s.takeAe(cs[0]);
        QVERIFY(!s.isOrderEdited());
        QVERIFY(!s.hasConflicts());

        // AE renamed it to what SpatialAe asked: done.
        AeCompSnapshot same = fewer;
        layerOf(same, kRig).name = QStringLiteral("Mine");
        const AeRebaseResult r3 = s.rebase(same);
        QVERIFY(r3.alreadyInAe.join(QLatin1Char(' ')).contains(QStringLiteral("name")));
        QVERIFY(!s.isSettingEdited(kRig, AeLayerSetting::Name));
    }

    void settingsSurviveRecovery()
    {
        AeEditSession s;
        s.setBase(hdSnapshot());
        QCOMPARE(s.setSwitch(kBackground, AeLayerSwitch::Locked, false), QString());
        QCOMPARE(s.setName(kBackground, QStringLiteral("BG")), QString());
        QCOMPARE(s.setSwitch(kRig, AeLayerSwitch::Video, false), QString());
        QCOMPARE(s.moveLayers({kTitle}, 0), QString());
        QCOMPARE(s.setSwitch(kCardA, AeLayerSwitch::Locked, true), QString());
        const QJsonObject saved = s.exportEdits();
        QCOMPARE(saved.value(QStringLiteral("version")).toInt(), 3);

        AeEditSession t;
        QString error;
        const QStringList failed = t.importEdits(saved, &error);
        QVERIFY2(failed.isEmpty() && error.isEmpty(), qPrintable(failed.join(QStringLiteral("; ")) + error));
        QCOMPARE(t.editCount(), s.editCount());
        QCOMPARE(t.nameAfterEdits(kBackground), QStringLiteral("BG"));
        QVERIFY(!t.switchAfterEdits(kBackground, AeLayerSwitch::Locked));
        QVERIFY(t.switchAfterEdits(kCardA, AeLayerSwitch::Locked));
        QVERIFY(!t.switchAfterEdits(kRig, AeLayerSwitch::Video));
        QCOMPARE(t.orderAfterEdits(), s.orderAfterEdits());
        QCOMPARE(QJsonDocument(opsOf(t)).toJson(), QJsonDocument(opsOf(s)).toJson());
    }

    // --- Opacity, camera and light options -------------------------------------

    void cameraAndLightProperties()
    {
        AeEditSession s;
        s.setBase(hdSnapshot());
        constexpr qint64 kCameraOneNode = 41, kKeyLight = 40;
        QCOMPARE(s.setValue({kCameraOneNode, AeEditProperty::Zoom}, {1500}), QString());
        QCOMPARE(s.setValue({kCameraOneNode, AeEditProperty::DepthOfField}, {1}), QString());
        QVERIFY(!s.setValue({kCameraOneNode, AeEditProperty::DepthOfField}, {0.5}).isEmpty());
        QVERIFY(!s.setValue({kCameraOneNode, AeEditProperty::Zoom}, {0}).isEmpty());
        QVERIFY(!s.setValue({kCameraOneNode, AeEditProperty::Opacity}, {50}).isEmpty());
        QVERIFY(!s.setValue({kRig, AeEditProperty::Zoom}, {1500}).isEmpty()); // not a camera
        QCOMPARE(s.setValue({kKeyLight, AeEditProperty::Intensity}, {150}), QString());
        QCOMPARE(s.setValue({kKeyLight, AeEditProperty::Color}, {1, 0.5, 0.25, 1}), QString());
        QVERIFY(!s.setValue({kKeyLight, AeEditProperty::Color}, {1, 0.5, 0.25}).isEmpty());
        QVERIFY(!s.setValue({kKeyLight, AeEditProperty::Color}, {2, 0.5, 0.25, 1}).isEmpty());
        QVERIFY(!s.setValue({kKeyLight, AeEditProperty::ConeAngle}, {200}).isEmpty());
        QCOMPARE(s.setValue({kKeyLight, AeEditProperty::ConeAngle}, {60}), QString());
        QCOMPARE(s.setValue({kKeyLight, AeEditProperty::ShadowDarkness}, {40}), QString());
        QCOMPARE(s.setValue({kRig, AeEditProperty::Opacity}, {50}), QString());
        QVERIFY(!s.setValue({kRig, AeEditProperty::Opacity}, {120}).isEmpty());
        QCOMPARE(s.setValue({kTitle, AeEditProperty::Opacity}, {25}), QString()); // 2D layers have Opacity

        const AeCompSnapshot pv = s.preview();
        QCOMPARE(layerOf(pv, kCameraOneNode).zoom.scalar(), 1500.0);
        QCOMPARE(layerOf(pv, kKeyLight).color.value, (QList<double>{1, 0.5, 0.25, 1}));
        // The scene shows the new zoom: a camera option is no placement change.
        QVERIFY(layerOf(pv, kCameraOneNode).toWorld.has_value());
        const AeImportResult r = importAeComp(pv);
        const auto *cam = std::get_if<scene::CameraData>(&r.scene.object(r.objectForLayer.value(kCameraOneNode))->data);
        QVERIFY(cam);
        QCOMPARE(cam->zoom, 1500.0);

        QStringList names;
        for (const QJsonValue &op : opsOf(s))
            names << op.toObject().value(QStringLiteral("property")).toString();
        for (const char *n : {"zoom", "depthOfField", "intensity", "color", "coneAngle", "shadowDarkness", "opacity"})
            QVERIFY2(names.contains(QLatin1String(n)), n);
        AeVerification v = s.verify(pv);
        QVERIFY2(v.ok, qPrintable((v.notApplied + v.unexpected).join(QStringLiteral("; "))));
    }
};

QTEST_GUILESS_MAIN(TestAeEdits)
#include "tst_aeedits.moc"

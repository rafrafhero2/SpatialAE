// The comp at another time than the read (sync/AeTimeSampling): keyed
// properties follow their keyframes with AE's interpolation, what SpatialAe
// cannot know (expressions, unlisted keys) keeps its read value and is
// counted, and the imported scene moves accordingly.

#include "Sync/AeCompSnapshot.h"
#include "Sync/AeSceneImport.h"
#include "Sync/AeTimeSampling.h"

#include <QtCore/QFile>
#include <QtCore/QJsonDocument>
#include <QtTest/QtTest>

using namespace spatialae;
using namespace spatialae::sync;
using math::Vec3;

namespace {

AeCompSnapshot load()
{
    QFile file(QString::fromUtf8(SPATIALAE_AE_COMPS_DIR) + QStringLiteral("/live-ae26.3-read-test-hd.json"));
    if (!file.open(QIODevice::ReadOnly))
        qFatal("cannot open the HD capture");
    const AeParseResult parsed = parseAeComp(QJsonDocument::fromJson(file.readAll()).object());
    if (!parsed.snapshot)
        qFatal("cannot parse the HD capture");
    return *parsed.snapshot;
}

AeLayer &layerOf(AeCompSnapshot &s, qint64 id)
{
    for (AeLayer &l : s.layers)
        if (l.id == id)
            return l;
    qFatal("no layer");
    Q_UNREACHABLE_RETURN(s.layers.front());
}

AeKeyframe key(double seconds, QList<double> value, QString interp = QStringLiteral("linear"))
{
    AeKeyframe k;
    k.t = AeTime{static_cast<qint64>(std::llround(seconds * 25)), 25};
    k.value = std::move(value);
    k.in = k.out = interp;
    return k;
}

void keyProperty(AeProperty &p, QList<AeKeyframe> keys)
{
    p.keyframes = std::move(keys);
    p.keys = static_cast<int>(p.keyframes.size());
    p.keyframesListed = true;
    p.varying = true;
}

const AeLayer &layerOf(const AeCompSnapshot &s, qint64 id)
{
    return layerOf(const_cast<AeCompSnapshot &>(s), id);
}

Vec3 v3(const QList<double> &v) { return {v.value(0), v.value(1), v.value(2)}; }

} // namespace

class TstAeTimeSampling : public QObject
{
    Q_OBJECT

private slots:
    void readTimeIsUnchanged()
    {
        AeCompSnapshot s = load();
        keyProperty(layerOf(s, 38).position, {key(0, {0, 0, 0}), key(2, {100, 0, 0})});
        const AeTimeSample r = aeSnapshotAtTime(s, s.comp.currentTime);
        QCOMPARE(r.snapshot.layers[0].position.value, s.layers[0].position.value);
        QCOMPARE(layerOf(r.snapshot, 38).position.value, layerOf(s, 38).position.value);
        QVERIFY(layerOf(r.snapshot, 38).toWorld.has_value() == layerOf(s, 38).toWorld.has_value());
    }

    void linearAndHold()
    {
        AeCompSnapshot s = load();
        keyProperty(layerOf(s, 38).position, {key(0, {0, 0, 0}), key(2, {100, 50, -20})});
        keyProperty(layerOf(s, 38).rotationZ, {key(0, {0}, QStringLiteral("hold")), key(1, {90}, QStringLiteral("hold"))});
        keyProperty(layerOf(s, 38).opacity, {key(0, {0}), key(4, {100})});
        const AeTimeSample r = aeSnapshotAtTime(s, 1.0, AeTime{25, 25});
        const AeLayer &l = layerOf(r.snapshot, 38);
        QVERIFY((v3(l.position.value) - Vec3{50, 25, -10}).length() < 1e-9);
        QCOMPARE(l.rotationZ.value.front(), 90.0);
        QCOMPARE(aeSnapshotAtTime(s, 0.96).snapshot.layers.isEmpty(), false);
        QCOMPARE(layerOf(aeSnapshotAtTime(s, 0.96).snapshot, 38).rotationZ.value.front(), 0.0);
        QVERIFY(std::abs(l.opacity.value.front() - 25.0) < 1e-9);
        QCOMPARE(r.snapshot.comp.currentTime, 1.0);
        QVERIFY(r.snapshot.comp.currentTimeExact.has_value());
        QVERIFY(!l.toWorld.has_value()); // AE's matrix belongs to the read time
        // Before the first and after the last key: the end values.
        QCOMPARE(v3(layerOf(aeSnapshotAtTime(s, 9.0).snapshot, 38).position.value), (Vec3{100, 50, -20}));
    }

    void spatialPathFollowsTangents()
    {
        AeCompSnapshot s = load();
        AeKeyframe a = key(0, {0, 0, 0}), b = key(2, {400, 0, 0});
        a.outTangent = {0, -300, 0};
        a.inTangent = {0, 0, 0};
        b.inTangent = {0, -300, 0};
        b.outTangent = {0, 0, 0};
        keyProperty(layerOf(s, 38).position, {a, b});
        const AeTimeSample r = aeSnapshotAtTime(s, 1.0);
        QCOMPARE(r.pathsWithoutTangents, 0);
        const Vec3 mid = v3(layerOf(r.snapshot, 38).position.value);
        // Symmetric arch: half way along it is the top, x = 200, y = -225.
        QVERIFY2(std::abs(mid.x - 200) < 1e-6 && std::abs(mid.y + 225) < 1e-6,
                 qPrintable(QStringLiteral("%1 %2").arg(mid.x).arg(mid.y)));

        // Without tangents (older reads): straight, and counted.
        AeCompSnapshot s2 = load();
        keyProperty(layerOf(s2, 38).position, {key(0, {0, 0, 0}), key(2, {400, 0, 0})});
        const AeTimeSample r2 = aeSnapshotAtTime(s2, 1.0);
        QCOMPARE(r2.pathsWithoutTangents, 1);
        QVERIFY((v3(layerOf(r2.snapshot, 38).position.value) - Vec3{200, 0, 0}).length() < 1e-6);
    }

    void separatedDimensions()
    {
        AeCompSnapshot s = load();
        AeProperty &p = layerOf(s, 38).position;
        p.separated = true;
        p.dimensions = {AeDimension{{10}, 2, false, false, {key(0, {0}), key(2, {200})}},
                        AeDimension{{20}, 0, false, false, {}}, AeDimension{{30}, 0, false, false, {}}};
        p.keys = 2;
        p.keyframesListed = true;
        p.value = {10, 20, 30};
        const AeTimeSample r = aeSnapshotAtTime(s, 0.5);
        const AeLayer &l = layerOf(r.snapshot, 38);
        QCOMPARE(l.position.value, (QList<double>{50, 20, 30}));
        QCOMPARE(l.position.dimensions[0].value, (QList<double>{50}));
    }

    void unknownsKeepTheirReadValue()
    {
        AeCompSnapshot s = load();
        const AeTimeSample plain = aeSnapshotAtTime(s, 1.0); // the capture's own expressions
        AeProperty &expr = layerOf(s, 38).position;
        keyProperty(expr, {key(0, {0, 0, 0}), key(2, {100, 0, 0})});
        expr.hasExpression = expr.expressionEnabled = true;
        AeProperty &unlisted = layerOf(s, 36).position;
        unlisted.keys = 5;
        unlisted.keyframesListed = false;
        const QList<double> exprValue = expr.value, unlistedValue = unlisted.value;
        const AeTimeSample r = aeSnapshotAtTime(s, 1.0);
        QCOMPARE(r.expressionsNotEvaluated, plain.expressionsNotEvaluated + 1);
        QCOMPARE(r.keysNotListed, plain.keysNotListed + 1);
        QCOMPARE(layerOf(r.snapshot, 38).position.value, exprValue);
        QCOMPARE(layerOf(r.snapshot, 36).position.value, unlistedValue);
    }

    void importedCameraMovesWithTime()
    {
        AeCompSnapshot s = load();
        AeLayer &cam = layerOf(s, 42);
        const Vec3 start = v3(cam.position.value);
        keyProperty(cam.position, {key(0, cam.position.value), key(4, {start.x + 800, start.y, start.z})});
        keyProperty(cam.zoom, {key(0, {2000}), key(4, {3000})});
        const AeImportResult at0 = importAeComp(aeSnapshotAtTime(s, 0.0).snapshot);
        const AeImportResult at2 = importAeComp(aeSnapshotAtTime(s, 2.0).snapshot);
        QVERIFY(at0.ok() && at2.ok());
        const auto eye = [](const AeImportResult &r) {
            return r.scene.worldMatrix(r.objectForLayer.value(42))->mapPoint({0, 0, 0});
        };
        QVERIFY(std::abs((eye(at2) - eye(at0)).x - 400.0) < 1e-6); // AE +X is SpatialAe +X
        QCOMPARE(at2.scene.object(at2.objectForLayer.value(42))->camera()->zoom, 2500.0);
        QCOMPARE(at2.sampleTime, 2.0);
    }
};

QTEST_GUILESS_MAIN(TstAeTimeSampling)
#include "tst_aetimesampling.moc"

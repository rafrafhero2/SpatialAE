// After Effects comp import: parsing ae.readComp data (AeCompSnapshot) and
// building SceneData from it (AeSceneImport).
//
// The layer matrices ("toWorld") come from real After Effects measurements
// (tests/fixtures/ae-measurements), so the import's own check against AE's
// matrix is exercised with AE's numbers, not with values derived from SpatialAe code.

#include "Math/AeCoordinates.h"
#include "Math/Mat4.h"
#include "Scene/SceneData.h"
#include "Sync/AeCompSnapshot.h"
#include "Sync/AeSceneImport.h"

#include <QtCore/QFile>
#include <QtCore/QJsonArray>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtTest/QTest>

#include <cmath>
#include <optional>

using namespace spatialae;
using namespace spatialae::sync;
using math::Mat4;
using math::Vec3;
using scene::ObjectId;
using scene::ObjectType;

namespace {

QJsonObject loadResults(const QString &fileName)
{
    QFile file(QString::fromUtf8(SPATIALAE_AE_FIXTURES_DIR) + QLatin1Char('/') + fileName);
    if (!file.open(QIODevice::ReadOnly))
        return {};
    return QJsonDocument::fromJson(file.readAll()).object();
}

Vec3 vecFrom(const QJsonValue &value)
{
    const QJsonArray a = value.toArray();
    return a.size() == 3 ? Vec3{a.at(0).toDouble(), a.at(1).toDouble(), a.at(2).toDouble()} : Vec3{};
}

// AE's layer-to-comp matrix as measured (origin and unit axes), in the wire
// format the Bridge sends: AEGP A_Matrix4, row-major, row vectors.
QJsonArray measuredToWorld(const QJsonObject &results, const QString &key)
{
    const QString k = key + QLatin1Char('.');
    const Vec3 o = vecFrom(results.value(k + QLatin1Char('o')));
    const Vec3 axes[3] = {vecFrom(results.value(k + QLatin1Char('x'))) - o,
                          vecFrom(results.value(k + QLatin1Char('y'))) - o,
                          vecFrom(results.value(k + QLatin1Char('z'))) - o};
    QJsonArray a;
    for (const Vec3 &axis : axes)
        a << axis.x << axis.y << axis.z << 0.0;
    a << o.x << o.y << o.z << 1.0;
    return a;
}

QJsonArray vec(double x, double y, double z)
{
    return {x, y, z};
}

QJsonObject prop(const QJsonValue &value, const QString &type = QStringLiteral("3d-spatial"))
{
    return {{QStringLiteral("streamType"), type}, {QStringLiteral("value"), value},
            {QStringLiteral("varying"), false}, {QStringLiteral("keys"), 0}};
}

struct LayerSpec
{
    qint64 id = 0;
    QString name;
    QString objectType = QStringLiteral("av");
    QStringList flags{QStringLiteral("videoActive"), QStringLiteral("is3D")};
    qint64 parentId = 0;
    QJsonArray anchor = vec(0, 0, 0);
    QJsonArray position = vec(0, 0, 0);
    QJsonArray scale = vec(100, 100, 100);
    QJsonArray orientation = vec(0, 0, 0);
    double rx = 0, ry = 0, rz = 0;
    QJsonArray toWorld;
    QJsonObject extra; // merged into the record
};

QJsonObject layerRecord(const LayerSpec &s, int index)
{
    QJsonObject t{{QStringLiteral("anchorPoint"), prop(s.anchor)},
                  {QStringLiteral("position"), prop(s.position)},
                  {QStringLiteral("scale"), prop(s.scale, QStringLiteral("3d"))},
                  {QStringLiteral("orientation"), prop(s.orientation)},
                  {QStringLiteral("rotationX"), prop(s.rx, QStringLiteral("1d"))},
                  {QStringLiteral("rotationY"), prop(s.ry, QStringLiteral("1d"))},
                  {QStringLiteral("rotationZ"), prop(s.rz, QStringLiteral("1d"))},
                  {QStringLiteral("opacity"), prop(100.0, QStringLiteral("1d"))}};
    QJsonObject o{{QStringLiteral("index"), index},
                  {QStringLiteral("id"), s.id},
                  {QStringLiteral("name"), s.name},
                  {QStringLiteral("sourceName"), QString()},
                  {QStringLiteral("objectType"), s.objectType},
                  {QStringLiteral("flags"), QJsonArray::fromStringList(s.flags)},
                  {QStringLiteral("parentId"), s.parentId},
                  {QStringLiteral("inPoint"), 0.0},
                  {QStringLiteral("duration"), 10.0},
                  {QStringLiteral("transform"), t}};
    if (!s.toWorld.isEmpty())
        o.insert(QStringLiteral("toWorld"), s.toWorld);
    for (auto it = s.extra.begin(); it != s.extra.end(); ++it)
        o.insert(it.key(), it.value());
    return o;
}

QJsonObject compJson(const QList<LayerSpec> &layers, int width = 1920, int height = 1080, double par = 1.0)
{
    QJsonArray records;
    for (int i = 0; i < layers.size(); ++i)
        records << layerRecord(layers[i], i);
    const QJsonObject comp{{QStringLiteral("id"), 42},
                           {QStringLiteral("name"), QStringLiteral("Main Comp")},
                           {QStringLiteral("width"), width},
                           {QStringLiteral("height"), height},
                           {QStringLiteral("pixelAspect"), par},
                           {QStringLiteral("frameRate"), 25.0},
                           {QStringLiteral("frameDuration"), 0.04},
                           {QStringLiteral("duration"), 10.0},
                           {QStringLiteral("currentTime"), 2.0},
                           {QStringLiteral("defaultCameraDistance"), 2666.67},
                           {QStringLiteral("layerCount"), static_cast<int>(layers.size())}};
    return {{QStringLiteral("comp"), comp}, {QStringLiteral("layers"), records}};
}

AeCompSnapshot parseOk(const QJsonObject &json)
{
    AeParseResult r = parseAeComp(json);
    if (!r.snapshot)
        qWarning("parse failed: %s", qPrintable(r.error));
    return r.snapshot.value_or(AeCompSnapshot{});
}

QString issuesText(const AeImportResult &r)
{
    QStringList lines;
    for (const AeImportIssue &i : r.issues)
        lines << i.message;
    return lines.join(QLatin1Char('\n'));
}

} // namespace

class TestAeSceneImport : public QObject
{
    Q_OBJECT

    QJsonObject m_r1, m_r2, m_r3;

private slots:
    void initTestCase()
    {
        m_r1 = loadResults(QStringLiteral("results1.json"));
        m_r2 = loadResults(QStringLiteral("results2.json"));
        m_r3 = loadResults(QStringLiteral("results3.json"));
        QVERIFY(!m_r1.isEmpty() && !m_r2.isEmpty() && !m_r3.isEmpty());
    }

    // --- Parsing ---------------------------------------------------------------

    void parsesCompAndLayers()
    {
        LayerSpec a{.id = 7, .name = QStringLiteral("Solid")};
        a.extra.insert(QStringLiteral("source"),
                       QJsonObject{{QStringLiteral("id"), 9}, {QStringLiteral("name"), QStringLiteral("Red Solid 1")},
                                   {QStringLiteral("kind"), QStringLiteral("solid")}, {QStringLiteral("width"), 500},
                                   {QStringLiteral("height"), 300}, {QStringLiteral("color"), vec(1, 0, 0)}});
        a.extra.insert(QStringLiteral("readErrors"), QJsonArray{QStringLiteral("AEGP_GetLayerMaskedBounds failed")});
        const AeParseResult r = parseAeComp(compJson({a}));
        QVERIFY2(r.snapshot, qPrintable(r.error));
        const AeCompSnapshot &s = *r.snapshot;
        QCOMPARE(s.comp.id, 42);
        QCOMPARE(s.comp.name, QStringLiteral("Main Comp"));
        QCOMPARE(s.comp.width, 1920);
        QCOMPARE(s.comp.frameRate, 25.0);
        QCOMPARE(s.comp.currentTime, 2.0);
        QCOMPARE(s.comp.defaultCameraDistance.value_or(0), 2666.67);
        QCOMPARE(s.layers.size(), 1);
        const AeLayer &l = s.layers[0];
        QCOMPARE(l.id, 7);
        QCOMPARE(l.kind, AeLayerKind::Av);
        QVERIFY(l.videoActive && l.is3D && !l.locked && !l.isNull);
        QVERIFY(l.source.has_value());
        QCOMPARE(l.source->width, 500);
        QVERIFY(l.source->solidColor.has_value());
        QCOMPARE(l.scale.vec3(), Vec3(100, 100, 100));
        QCOMPARE(l.readErrors.size(), 1);
        QVERIFY(l.record.contains(QStringLiteral("source"))); // the raw record is kept whole
    }

    void displayNameFallsBackToSource()
    {
        LayerSpec a{.id = 1};
        a.extra.insert(QStringLiteral("sourceName"), QStringLiteral("clip.mov"));
        const AeCompSnapshot s = parseOk(compJson({a}));
        QCOMPARE(s.layers.value(0).displayName(), QStringLiteral("clip.mov"));
    }

    void propertyExpressionsAndSeparation()
    {
        LayerSpec a{.id = 1};
        QJsonObject json = compJson({a});
        QJsonArray layers = json.value(QStringLiteral("layers")).toArray();
        QJsonObject layer = layers[0].toObject();
        QJsonObject t = layer.value(QStringLiteral("transform")).toObject();
        QJsonObject pos = t.value(QStringLiteral("position")).toObject();
        pos.insert(QStringLiteral("separated"), true);
        pos.insert(QStringLiteral("keys"), 4);
        pos.insert(QStringLiteral("dimensions"),
                   QJsonArray{QJsonObject{{QStringLiteral("keys"), 4}},
                              QJsonObject{{QStringLiteral("keys"), 0},
                                          {QStringLiteral("expression"),
                                           QJsonObject{{QStringLiteral("text"), QStringLiteral("wiggle(2, 50)")},
                                                       {QStringLiteral("enabled"), true}}}},
                              QJsonObject{{QStringLiteral("keys"), 0}}});
        t.insert(QStringLiteral("position"), pos);
        QJsonObject rz = t.value(QStringLiteral("rotationZ")).toObject();
        rz.insert(QStringLiteral("expression"),
                  QJsonObject{{QStringLiteral("text"), QStringLiteral("time * 10")}, {QStringLiteral("enabled"), false}});
        rz.insert(QStringLiteral("preExpressionValue"), 5.0);
        t.insert(QStringLiteral("rotationZ"), rz);
        layer.insert(QStringLiteral("transform"), t);
        layers[0] = layer;
        json.insert(QStringLiteral("layers"), layers);

        const AeCompSnapshot s = parseOk(json);
        const AeLayer &l = s.layers.value(0);
        QVERIFY(l.position.separated);
        QCOMPARE(l.position.keys, 4);
        QVERIFY(l.position.hasExpression && l.position.expressionEnabled); // from a dimension
        QVERIFY(l.position.animated());
        QVERIFY(l.rotationZ.hasExpression);
        QVERIFY(!l.rotationZ.expressionEnabled);
        QVERIFY(!l.rotationZ.animated()); // a disabled expression does not drive the value
        QCOMPARE(l.rotationZ.expression, QStringLiteral("time * 10"));
        QCOMPARE(l.rotationZ.preExpressionValue.value(0), 5.0);
    }

    void absentPropertiesAreNotPresent()
    {
        LayerSpec a{.id = 1};
        QJsonObject json = compJson({a});
        QJsonArray layers = json.value(QStringLiteral("layers")).toArray();
        QJsonObject layer = layers[0].toObject();
        QJsonObject t = layer.value(QStringLiteral("transform")).toObject();
        t.remove(QStringLiteral("orientation"));
        t.insert(QStringLiteral("rotationX"), QJsonValue::Null); // AE: not legal for this layer
        layer.insert(QStringLiteral("transform"), t);
        layers[0] = layer;
        json.insert(QStringLiteral("layers"), layers);
        const AeLayer l = parseOk(json).layers.value(0);
        QVERIFY(!l.orientation.present);
        QVERIFY(!l.rotationX.present);
        QVERIFY(l.position.present);
    }

    void rejectsInvalidData_data()
    {
        QTest::addColumn<QJsonObject>("json");
        QTest::addColumn<QString>("errorPart");

        const QJsonObject good = compJson({LayerSpec{.id = 1}, LayerSpec{.id = 2, .parentId = 1}});
        const auto withComp = [&](const QString &key, const QJsonValue &v) {
            QJsonObject j = good;
            QJsonObject c = j.value(QStringLiteral("comp")).toObject();
            if (v.isUndefined())
                c.remove(key);
            else
                c.insert(key, v);
            j.insert(QStringLiteral("comp"), c);
            return j;
        };
        const auto withLayer = [&](int i, const QString &key, const QJsonValue &v) {
            QJsonObject j = good;
            QJsonArray ls = j.value(QStringLiteral("layers")).toArray();
            QJsonObject l = ls[i].toObject();
            l.insert(key, v);
            ls[i] = l;
            j.insert(QStringLiteral("layers"), ls);
            return j;
        };

        QTest::newRow("no comp") << QJsonObject{} << QStringLiteral("comp: missing");
        QTest::newRow("zero width") << withComp(QStringLiteral("width"), 0) << QStringLiteral("comp.width");
        QTest::newRow("huge height") << withComp(QStringLiteral("height"), 40000) << QStringLiteral("comp.height");
        QTest::newRow("bad par") << withComp(QStringLiteral("pixelAspect"), 0) << QStringLiteral("comp.pixelAspect");
        QTest::newRow("no frame rate") << withComp(QStringLiteral("frameRate"), QJsonValue::Undefined)
                                       << QStringLiteral("comp.frameRate: missing");
        QTest::newRow("count mismatch") << withComp(QStringLiteral("layerCount"), 3)
                                        << QStringLiteral("changed while it was read");
        QTest::newRow("duplicate id") << withLayer(1, QStringLiteral("id"), 1) << QStringLiteral("appears twice");
        QTest::newRow("index order") << withLayer(1, QStringLiteral("index"), 5)
                                     << QStringLiteral("layers[1].index: expected 1");
        QTest::newRow("foreign parent") << withLayer(1, QStringLiteral("parentId"), 99)
                                        << QStringLiteral("not a layer of this comp");
        QTest::newRow("self parent") << withLayer(0, QStringLiteral("parentId"), 1)
                                     << QStringLiteral("not a layer of this comp");
        QTest::newRow("short matrix") << withLayer(0, QStringLiteral("toWorld"), QJsonArray{1, 0, 0})
                                      << QStringLiteral("layers[0].toWorld");
        QTest::newRow("flags not names") << withLayer(0, QStringLiteral("flags"), 5) << QStringLiteral("flags");
        QTest::newRow("no object type") << withLayer(0, QStringLiteral("objectType"), 3)
                                        << QStringLiteral("objectType");
        QTest::newRow("layer not object") << [&] {
            QJsonObject j = good;
            QJsonArray ls = j.value(QStringLiteral("layers")).toArray();
            ls[0] = QStringLiteral("x");
            j.insert(QStringLiteral("layers"), ls);
            return j;
        }() << QStringLiteral("layers[0]: must be an object");
    }

    void rejectsInvalidData()
    {
        QFETCH(QJsonObject, json);
        QFETCH(QString, errorPart);
        const AeParseResult r = parseAeComp(json);
        QVERIFY(!r.snapshot.has_value());
        QVERIFY2(r.error.contains(errorPart), qPrintable(r.error));
    }

    void rejectsNonFiniteValues()
    {
        // JSON cannot carry NaN; a Qt-built object can.
        LayerSpec a{.id = 1};
        a.position = QJsonArray{std::nan(""), 0.0, 0.0};
        const AeParseResult r = parseAeComp(compJson({a}));
        QVERIFY(!r.snapshot.has_value());
        QVERIFY2(r.error.contains(QStringLiteral("position.value")), qPrintable(r.error));
    }

    // --- Import ----------------------------------------------------------------

    void mapsLayerTypes()
    {
        QList<LayerSpec> specs;
        specs << LayerSpec{.id = 1, .name = QStringLiteral("Cam"), .objectType = QStringLiteral("camera")};
        specs << LayerSpec{.id = 2, .name = QStringLiteral("Key"), .objectType = QStringLiteral("light")};
        specs << LayerSpec{.id = 3,
                           .name = QStringLiteral("Null"),
                           .flags = {QStringLiteral("videoActive"), QStringLiteral("is3D"), QStringLiteral("null")}};
        specs << LayerSpec{.id = 4, .name = QStringLiteral("Title"), .objectType = QStringLiteral("text")};
        specs << LayerSpec{.id = 5, .name = QStringLiteral("Shape"), .objectType = QStringLiteral("shape")};
        specs << LayerSpec{.id = 6, .name = QStringLiteral("Model"), .objectType = QStringLiteral("3d-model")};
        specs << LayerSpec{.id = 7, .name = QStringLiteral("Future"), .objectType = QStringLiteral("hologram")};
        specs[1].extra.insert(QStringLiteral("light"),
                              QJsonObject{{QStringLiteral("lightType"), QStringLiteral("spot")},
                                          {QStringLiteral("intensity"), prop(150.0, QStringLiteral("1d"))},
                                          {QStringLiteral("color"), prop(QJsonArray{1, 0.5, 0.25, 1}, QStringLiteral("color"))},
                                          {QStringLiteral("coneAngle"), prop(60.0, QStringLiteral("1d"))},
                                          {QStringLiteral("coneFeather"), prop(20.0, QStringLiteral("1d"))},
                                          {QStringLiteral("castsShadows"), prop(1.0, QStringLiteral("1d"))}});
        specs[3].extra.insert(QStringLiteral("bounds"), QJsonArray{-10, -40, 290, 20});

        const AeImportResult r = importAeComp(parseOk(compJson(specs)));
        QVERIFY2(r.ok(), qPrintable(r.error));
        const auto obj = [&](qint64 layerId) { return r.scene.object(r.objectForLayer.value(layerId)); };
        QCOMPARE(obj(1)->type, ObjectType::Camera);
        QCOMPARE(obj(2)->type, ObjectType::Light);
        QCOMPARE(obj(3)->type, ObjectType::Null);
        QCOMPARE(obj(4)->type, ObjectType::Layer);
        QCOMPARE(obj(5)->type, ObjectType::Layer);
        QCOMPARE(obj(6)->type, ObjectType::Model);
        QCOMPARE(obj(7)->type, ObjectType::Layer); // unknown: kept as a plain layer, record preserved

        const auto *light = std::get_if<scene::LightData>(&obj(2)->data);
        QVERIFY(light);
        QCOMPARE(light->type, scene::LightType::Spot);
        QCOMPARE(light->intensity, 150.0);
        QCOMPARE(light->color, Vec3(1, 0.5, 0.25));
        QCOMPARE(light->coneAngle, 60.0);
        QVERIFY(light->castsShadows);

        const auto *text = std::get_if<scene::LayerData>(&obj(4)->data);
        QVERIFY(text);
        QCOMPARE(text->left, -10.0);
        QCOMPARE(text->top, -40.0);
        QCOMPARE(text->width, 300.0);
        QCOMPARE(text->height, 60.0);

        QVERIFY(r.scene.validateIntegrity().isEmpty());
        QVERIFY(!r.scene.pendingChanges().reset || r.scene.pendingChanges().changed.isEmpty());
    }

    void compSettingsAndLinks()
    {
        LayerSpec a{.id = 11, .name = QStringLiteral("A")};
        a.extra.insert(QStringLiteral("effectCount"), 3); // SpatialAe does not model effects
        const AeCompSnapshot snap = parseOk(compJson({a}, 1280, 720, 0.9));
        const AeImportResult r = importAeComp(snap);
        QVERIFY2(r.ok(), qPrintable(r.error));
        const scene::SceneSettings &s = r.scene.settings();
        QCOMPARE(s.name, QStringLiteral("Main Comp"));
        QCOMPARE(s.width, 1280);
        QCOMPARE(s.height, 720);
        QCOMPARE(s.pixelAspect, 0.9);
        QCOMPARE(s.frameRate, 25.0);
        QCOMPARE(s.duration, 10.0);
        QCOMPARE(s.hostCompId, 42);
        QCOMPARE(r.sampleTime, 2.0);

        const scene::SceneObject *o = r.scene.object(r.objectForLayer.value(11));
        QCOMPARE(o->sync.status, scene::SyncStatus::Linked);
        QCOMPARE(o->sync.hostLayerId, 11);
        QCOMPARE(o->sync.syncedRevision, o->revision); // nothing local to send back
        // Everything AE reported is kept, including what SpatialAe ignores.
        QCOMPARE(o->sync.preservedHostData, snap.layers[0].record);
        QCOMPARE(o->sync.preservedHostData.value(QStringLiteral("effectCount")).toInt(), 3);
    }

    void visibilityLockAnd2D()
    {
        LayerSpec hidden{.id = 1, .name = QStringLiteral("Hidden"), .flags = {QStringLiteral("locked"), QStringLiteral("is3D")}};
        LayerSpec flat{.id = 2, .name = QStringLiteral("Flat"), .flags = {QStringLiteral("videoActive")}};
        flat.position = vec(100, 200, 500); // AE ignores Z on 2D layers
        flat.orientation = vec(10, 20, 30);
        flat.rx = 45;
        flat.rz = 90;
        const AeImportResult r = importAeComp(parseOk(compJson({hidden, flat})));
        QVERIFY2(r.ok(), qPrintable(r.error));
        const scene::SceneObject *h = r.scene.object(r.objectForLayer.value(1));
        QVERIFY(!h->visible);
        QVERIFY(h->locked);
        QVERIFY(h->is3D);
        const scene::SceneObject *f = r.scene.object(r.objectForLayer.value(2));
        QVERIFY(f->visible);
        QVERIFY(!f->is3D);
        const Mat4 w = *r.scene.worldMatrix(f->id);
        const Vec3 p = w.translationPart();
        QVERIFY(std::abs(p.z) < 1e-9);
        // Only Z rotation: the layer's normal still faces the viewer.
        const Vec3 normal = w.mapDirection({0, 0, 1}).normalized();
        QVERIFY(std::abs(normal.z - 1.0) < 1e-9);
    }

    void hierarchyFollowsAeOrderAndParents()
    {
        // Measured in AE (results2.json): parent P, child C, grandchild G.
        LayerSpec p{.id = 30, .name = QStringLiteral("P"), .anchor = vec(5, -5, 10), .position = vec(960, 540, 100),
                    .scale = vec(150, 150, 150), .orientation = vec(0, 30, 0), .rz = 20};
        LayerSpec c{.id = 20, .name = QStringLiteral("C"), .parentId = 30, .position = vec(100, 0, 0),
                    .scale = vec(100, 200, 100), .rx = 40};
        LayerSpec g{.id = 10, .name = QStringLiteral("G"), .parentId = 20, .anchor = vec(1, 2, 3),
                    .position = vec(10, 20, -30), .scale = vec(80, 80, 120), .orientation = vec(5, 10, 15), .ry = -25};
        c.toWorld = measuredToWorld(m_r2, QStringLiteral("parentC"));
        g.toWorld = measuredToWorld(m_r2, QStringLiteral("parentG"));
        LayerSpec other{.id = 40, .name = QStringLiteral("Other")};
        LayerSpec sibling{.id = 50, .name = QStringLiteral("C2"), .parentId = 30};
        // AE order (index 0 = top): the grandchild comes before its parents.
        const AeImportResult r = importAeComp(parseOk(compJson({g, other, c, sibling, p})));
        QVERIFY2(r.ok(), qPrintable(r.error));

        const auto id = [&](qint64 layer) { return r.objectForLayer.value(layer); };
        QCOMPARE(r.scene.rootObjects(), (QList<ObjectId>{id(40), id(30)}));
        QCOMPARE(r.scene.object(id(30))->children, (QList<ObjectId>{id(20), id(50)}));
        QCOMPARE(r.scene.object(id(20))->children, (QList<ObjectId>{id(10)}));

        QCOMPARE(r.matricesChecked, 2);
        QVERIFY2(r.matricesMismatched == 0, qPrintable(issuesText(r)));
        const AeMatrixCheck check = r.matrixChecks.value(id(10));
        QVERIFY(check.checked && check.matches);
        QVERIFY(check.positionError < 1e-6);
    }

    void twoNodeCameraMatchesAe()
    {
        // Measured: two-node camera at (500, 300, -1000) aimed at the comp centre.
        LayerSpec cam{.id = 1, .name = QStringLiteral("Camera 1"), .objectType = QStringLiteral("camera"),
                      .flags = {QStringLiteral("videoActive"), QStringLiteral("is3D"),
                                QStringLiteral("lookAtPointOfInterest")},
                      .anchor = vec(960, 540, 0), .position = vec(500, 300, -1000)};
        cam.toWorld = measuredToWorld(m_r1, QStringLiteral("cam2"));
        cam.extra.insert(QStringLiteral("camera"),
                         QJsonObject{{QStringLiteral("cameraType"), QStringLiteral("perspective")},
                                     {QStringLiteral("zoom"), prop(1866.67, QStringLiteral("1d"))},
                                     {QStringLiteral("depthOfField"), prop(1.0, QStringLiteral("1d"))},
                                     {QStringLiteral("focusDistance"), prop(1200.0, QStringLiteral("1d"))},
                                     {QStringLiteral("aperture"), prop(25.0, QStringLiteral("1d"))},
                                     {QStringLiteral("blurLevel"), prop(100.0, QStringLiteral("1d"))}});
        // A camera's anchor stream is its point of interest, never a pivot;
        // its scale stream is ignored.
        cam.scale = vec(300, 300, 300);
        const AeImportResult r = importAeComp(parseOk(compJson({cam})));
        QVERIFY2(r.ok(), qPrintable(r.error));
        const ObjectId id = r.objectForLayer.value(1);
        QVERIFY2(r.matrixChecks.value(id).matches, qPrintable(issuesText(r)));
        const auto *data = std::get_if<scene::CameraData>(&r.scene.object(id)->data);
        QVERIFY(data);
        QVERIFY(data->twoNode);
        QCOMPARE(data->zoom, 1866.67);
        QVERIFY(math::fuzzyEqual(data->pointOfInterest, Vec3(0, 0, 0), 1e-9)); // comp centre
        QVERIFY(data->depthOfField.enabled);
        QCOMPARE(data->depthOfField.focusDistance, 1200.0);
        QCOMPARE(r.activeCamera, id);
    }

    void parentedTwoNodeCameraMatchesAe()
    {
        LayerSpec parent{.id = 1, .name = QStringLiteral("Rig"), .position = vec(100, 50, -200), .ry = 30};
        LayerSpec cam{.id = 2, .name = QStringLiteral("Cam"), .objectType = QStringLiteral("camera"),
                      .flags = {QStringLiteral("videoActive"), QStringLiteral("is3D"),
                                QStringLiteral("lookAtPointOfInterest")},
                      .parentId = 1, .anchor = vec(800, 500, 100), .position = vec(400, 200, -800)};
        cam.toWorld = measuredToWorld(m_r3, QStringLiteral("cam5"));
        const AeImportResult r = importAeComp(parseOk(compJson({cam, parent})));
        QVERIFY2(r.ok(), qPrintable(r.error));
        QVERIFY2(r.matricesMismatched == 0, qPrintable(issuesText(r)));
    }

    void nonSquarePixelsMatchAe()
    {
        const double par = m_r3.value(QStringLiteral("d1.par")).toDouble();
        LayerSpec full{.id = 1, .name = QStringLiteral("Full"), .anchor = vec(10, 20, 30), .position = vec(100, 200, 300),
                       .scale = vec(200, 50, 150), .orientation = vec(15, 25, 35), .rx = -20, .ry = 45, .rz = 70};
        full.toWorld = measuredToWorld(m_r3, QStringLiteral("parFull"));
        const AeImportResult r = importAeComp(parseOk(compJson({full}, 720, 480, par)));
        QVERIFY2(r.ok(), qPrintable(r.error));
        QCOMPARE(r.matricesChecked, 1);
        QVERIFY2(r.matricesMismatched == 0, qPrintable(issuesText(r)));
    }

    void mismatchIsReportedWithCause()
    {
        // AE drew the layer elsewhere (auto-orient along a path changes its
        // rotation); the import keeps AE's values and says why it differs.
        LayerSpec a{.id = 1, .name = QStringLiteral("Flyer"),
                    .flags = {QStringLiteral("videoActive"), QStringLiteral("is3D"),
                              QStringLiteral("autoOrientAlongPath")},
                    .position = vec(960, 540, 0)};
        a.toWorld = QJsonArray{0, 1, 0, 0, -1, 0, 0, 0, 0, 0, 1, 0, 960, 540, 0, 1};
        const AeImportResult r = importAeComp(parseOk(compJson({a})));
        QVERIFY2(r.ok(), qPrintable(r.error));
        QCOMPARE(r.matricesMismatched, 1);
        const AeMatrixCheck c = r.matrixChecks.value(r.objectForLayer.value(1));
        QVERIFY(c.checked && !c.matches);
        QVERIFY(c.likelyCause.contains(QStringLiteral("auto-orient")));
    }

    void activeCameraFollowsAeRule()
    {
        const QStringList on{QStringLiteral("videoActive"), QStringLiteral("is3D")};
        LayerSpec off{.id = 1, .name = QStringLiteral("Off"), .objectType = QStringLiteral("camera"),
                      .flags = {QStringLiteral("is3D")}};
        LayerSpec later{.id = 2, .name = QStringLiteral("Later"), .objectType = QStringLiteral("camera"), .flags = on};
        later.extra.insert(QStringLiteral("inPoint"), 5.0); // starts after the current time (2 s)
        LayerSpec live{.id = 3, .name = QStringLiteral("Live"), .objectType = QStringLiteral("camera"), .flags = on};
        LayerSpec below{.id = 4, .name = QStringLiteral("Below"), .objectType = QStringLiteral("camera"), .flags = on};
        const AeImportResult r = importAeComp(parseOk(compJson({off, later, live, below})));
        QVERIFY2(r.ok(), qPrintable(r.error));
        QCOMPARE(r.activeCamera, r.objectForLayer.value(3));

        const AeImportResult none = importAeComp(parseOk(compJson({off})));
        QVERIFY(!none.activeCamera.isValid());
    }

    void animationIsReportedNotImported()
    {
        LayerSpec a{.id = 1, .name = QStringLiteral("Moving")};
        QJsonObject json = compJson({a});
        QJsonArray layers = json.value(QStringLiteral("layers")).toArray();
        QJsonObject layer = layers[0].toObject();
        QJsonObject t = layer.value(QStringLiteral("transform")).toObject();
        QJsonObject pos = t.value(QStringLiteral("position")).toObject();
        pos.insert(QStringLiteral("keys"), 3);
        pos.insert(QStringLiteral("varying"), true);
        t.insert(QStringLiteral("position"), pos);
        layer.insert(QStringLiteral("transform"), t);
        layers[0] = layer;
        json.insert(QStringLiteral("layers"), layers);
        const AeImportResult r = importAeComp(parseOk(json));
        QVERIFY2(r.ok(), qPrintable(r.error));
        QVERIFY(r.scene.object(r.objectForLayer.value(1))->animation.isEmpty());
        QVERIFY2(issuesText(r).contains(QStringLiteral("keyframes are not imported")), qPrintable(issuesText(r)));
    }

    // A comp read live from After Effects 26.3 through the Bridge
    // (fixtures/ae-comps): a null parented to a two-node camera and a 2D solid.
    void liveCompMatchesAe()
    {
        QFile file(QString::fromUtf8(SPATIALAE_AE_COMPS_DIR) + QStringLiteral("/live-ae26.3-camera-null.json"));
        QVERIFY(file.open(QIODevice::ReadOnly));
        const AeParseResult parsed = parseAeComp(QJsonDocument::fromJson(file.readAll()).object());
        QVERIFY2(parsed.snapshot, qPrintable(parsed.error));
        QCOMPARE(parsed.snapshot->comp.frameRate, 59.94000244140625);
        const AeImportResult r = importAeComp(*parsed.snapshot);
        QVERIFY2(r.ok(), qPrintable(r.error));
        QCOMPARE(r.scene.objectCount(), 3);
        QCOMPARE(r.matricesChecked, 3);
        QVERIFY2(r.matricesMismatched == 0, qPrintable(issuesText(r)));

        const scene::SceneObject *cam = r.scene.object(r.objectForLayer.value(16));
        const scene::SceneObject *null = r.scene.object(r.objectForLayer.value(18));
        const scene::SceneObject *solid = r.scene.object(r.objectForLayer.value(15));
        QCOMPARE(cam->type, ObjectType::Camera);
        QCOMPARE(r.activeCamera, cam->id);
        QCOMPARE(null->type, ObjectType::Null);
        QCOMPARE(null->name, QStringLiteral("Null 1")); // AE sent an empty name: source name used
        QCOMPARE(null->parent, cam->id);
        QVERIFY(!solid->is3D);
        const auto *size = std::get_if<scene::LayerData>(&solid->data);
        QVERIFY(size && size->width == 1920 && size->height == 1080);
    }

    // "Read Test HD" (build-read-test.jsx) read live from After Effects 26.3:
    // two cameras, a spot and a point light, a parent chain, a sheared child,
    // separated dimensions, an expression, auto-orient, text and shape layers.
    void liveReadTestHdMatchesAe()
    {
        QFile file(QString::fromUtf8(SPATIALAE_AE_COMPS_DIR) + QStringLiteral("/live-ae26.3-read-test-hd.json"));
        QVERIFY(file.open(QIODevice::ReadOnly));
        const AeParseResult parsed = parseAeComp(QJsonDocument::fromJson(file.readAll()).object());
        QVERIFY2(parsed.snapshot, qPrintable(parsed.error));
        const AeImportResult r = importAeComp(*parsed.snapshot);
        QVERIFY2(r.ok(), qPrintable(r.error));
        QCOMPARE(r.scene.objectCount(), 17);
        QCOMPARE(r.matricesChecked, 17);

        // Only the auto-oriented layer differs, and the cause is named.
        QStringList differing;
        for (const AeLayer &l : parsed.snapshot->layers) {
            const AeMatrixCheck c = r.matrixChecks.value(r.objectForLayer.value(l.id));
            if (c.checked && !c.matches) {
                differing << l.displayName();
                QVERIFY(c.likelyCause.contains(QStringLiteral("auto-orient")));
            }
        }
        QCOMPARE(differing, QStringList{QStringLiteral("Flyer")});

        auto byName = [&](const QString &name) -> const scene::SceneObject * {
            for (const AeLayer &l : parsed.snapshot->layers)
                if (l.displayName() == name)
                    return r.scene.object(r.objectForLayer.value(l.id));
            return nullptr;
        };
        const scene::SceneObject *title = byName(QStringLiteral("Title"));
        QVERIFY(title && title->type == ObjectType::Layer && !title->is3D);
        const auto *rect = std::get_if<scene::LayerData>(&title->data);
        QVERIFY(rect && rect->left < 0 && rect->width > 1000); // text bounds, not a source size
        const scene::SceneObject *pointLight = byName(QStringLiteral("Fill Light"));
        QVERIFY(pointLight && pointLight->type == ObjectType::Light);
        QVERIFY(!byName(QStringLiteral("Hidden"))->visible);
        QVERIFY(byName(QStringLiteral("Background"))->locked);
        QCOMPARE(r.activeCamera, byName(QStringLiteral("Camera Two-Node"))->id);
    }

    void emptyComp()
    {
        const AeImportResult r = importAeComp(parseOk(compJson({})));
        QVERIFY2(r.ok(), qPrintable(r.error));
        QCOMPARE(r.scene.objectCount(), 0);
        QCOMPARE(r.scene.settings().width, 1920);
    }
};

QTEST_GUILESS_MAIN(TestAeSceneImport)
#include "tst_aesceneimport.moc"

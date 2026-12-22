#include "Scene/SceneData.h"
#include "Serialization/SceneSerializer.h"

#include <QtCore/QJsonArray>
#include <QtCore/QJsonDocument>
#include <QtCore/QRegularExpression>
#include <QtTest/QTest>

using namespace spatialae::scene;
using namespace spatialae;
using math::Quat;
using math::Transform;
using math::Vec3;

namespace {

#define VERIFY_INTEGRITY(scene)                                                                    \
    do {                                                                                           \
        const QStringList integrityErrors = (scene).validateIntegrity();                           \
        QVERIFY2(integrityErrors.isEmpty(), qPrintable(integrityErrors.join(QStringLiteral("\n")))); \
    } while (false)

struct Fixture
{
    SceneData scene;
    ObjectId rig, camera, light, solid, cube, emptyNull;
};

// A scene that exercises every serialized field.
void buildFixture(Fixture &f)
{
    SceneData &s = f.scene;
    SceneSettings settings;
    settings.name = QStringLiteral("Shot 010 – ünïcode");
    settings.width = 3840;
    settings.height = 2160;
    settings.pixelAspect = 1.0;
    settings.frameRate = 23.976;
    settings.duration = 12.5;
    settings.hostCompId = 42;
    QCOMPARE(s.setSettings(settings), SceneError::None);

    f.rig = s.createObject(ObjectType::Null, QStringLiteral("Camera Rig")).id;
    f.camera = s.createObject(ObjectType::Camera, QStringLiteral("Camera 1"), f.rig).id;
    f.light = s.createObject(ObjectType::Light, QStringLiteral("Key Light")).id;
    f.solid = s.createObject(ObjectType::Layer, QStringLiteral("Solid"), f.rig).id;
    f.cube = s.createObject(ObjectType::Model, QStringLiteral("Cube"), f.solid).id;
    f.emptyNull = s.createObject(ObjectType::Null, QStringLiteral("")).id;
    // A deleted object: its id must stay unused after reload.
    const ObjectId gone = s.createObject(ObjectType::Null, QStringLiteral("Gone")).id;
    QVERIFY(s.removeObject(gone).ok());

    Transform t;
    t.position = {960.5, 540.25, -1200.125};
    t.rotation = Quat::fromAxisAngleDegrees({0.3, 1, 0.2}, 37.5);
    t.scale = {1.5, 0.75, 2};
    t.pivot = {50, 25, 0};
    QCOMPARE(s.setLocalTransform(f.solid, t), SceneError::None);
    QCOMPARE(s.setVisible(f.cube, false), SceneError::None);
    QCOMPARE(s.setLocked(f.light, true), SceneError::None);
    QCOMPARE(s.reorder(f.solid, 0), SceneError::None); // non-default sibling order

    CameraData cam;
    cam.twoNode = false;
    cam.zoom = 1866.67;
    cam.pointOfInterest = {1, 2, 3};
    cam.depthOfField.enabled = true;
    cam.depthOfField.focusDistance = 1500;
    QCOMPARE(s.setData(f.camera, cam), SceneError::None);

    LightData light;
    light.type = LightType::Spot;
    light.color = {1, 0.8, 0.6};
    light.intensity = 150;
    light.coneAngle = 45;
    light.castsShadows = true;
    QCOMPARE(s.setData(f.light, light), SceneError::None);
    QCOMPARE(s.setData(f.solid, LayerData{.left = -12.5, .top = 3.25, .width = 1920, .height = 1080}),
             SceneError::None);
    QCOMPARE(s.setIs3D(f.emptyNull, false), SceneError::None);
    QCOMPARE(s.setData(f.cube, ModelData{QStringLiteral("#Sphere")}), SceneError::None);

    anim::Keyframe k0;
    k0.time = 0.0;
    k0.value = anim::Value::vec3({0, 0, 0});
    k0.outInterpolation = anim::Interpolation::Bezier;
    k0.outEase = {{120.0, 33.3}};
    k0.outTangent = {10, 0, 0};
    k0.spatialAutoBezier = true;
    anim::Keyframe k1;
    k1.time = 2.5;
    k1.value = anim::Value::vec3({500, -20, 300});
    k1.inInterpolation = anim::Interpolation::Bezier;
    k1.inEase = {{0.0, 75.0}};
    k1.inTangent = {-10, 0, 0};
    k1.roving = true;
    anim::Channel position;
    position.property = QString(anim::property::kPosition);
    position.dimensions = 3;
    position.kind = anim::ChannelKind::Spatial;
    position.keyframes = {k0, k1};
    position.expression = {QStringLiteral("wiggle(2, 10)"), true};
    position.expression.hostSamples = {{0.0, anim::Value::vec3({1, 2, 3})},
                                       {1.0 / 30.0, anim::Value::vec3({4.25, -5, 6})}};

    anim::Channel scale;
    scale.property = QString(anim::property::kScale);
    scale.dimensions = 3;
    scale.separated = true;
    anim::Keyframe s0;
    s0.time = 0.0;
    s0.value = anim::Value::scalar(100);
    s0.outInterpolation = anim::Interpolation::Hold;
    anim::Keyframe s1 = s0;
    s1.time = 1.0;
    s1.value = anim::Value::scalar(50);
    scale.separatedKeyframes = {{s0, s1}, {s0}, {}};
    scale.staticValue = anim::Value{{100, 100, 90, 0}, 3}; // the third track has no keys

    anim::Channel orientation;
    orientation.property = QString(anim::property::kOrientation);
    orientation.dimensions = 3;
    orientation.kind = anim::ChannelKind::Orientation;
    anim::Keyframe o0;
    o0.value = anim::Value::vec3({0, 0, 350});
    o0.outTangent = {350, 0, 0}; // AE reports these for Orientation; preserved
    anim::Keyframe o1;
    o1.time = 2.0;
    o1.value = anim::Value::vec3({0, 0, 10});
    orientation.keyframes = {o0, o1};

    anim::Channel unknown; // a property SpatialAe does not model: preserved as-is
    unknown.property = QStringLiteral("ae.effect.Glow.radius");
    unknown.dimensions = 1;
    unknown.expression = {QStringLiteral("time * 10"), false};
    unknown.expression.error = QStringLiteral("ReferenceError: \"time\" line 1");
    unknown.staticValue = anim::Value::scalar(12.5);

    anim::AnimationContainer container;
    QVERIFY(container.setChannel(position));
    QVERIFY(container.setChannel(scale));
    QVERIFY(container.setChannel(unknown));
    QVERIFY(container.setChannel(orientation));
    QCOMPARE(s.setAnimation(f.camera, container), SceneError::None);

    SyncInfo sync;
    sync.status = SyncStatus::Linked;
    sync.hostLayerId = 1234;
    sync.hostRevision = 0xFEDC'BA98'7654'3210ull; // above 2^53
    sync.syncedRevision = s.object(f.solid)->revision - 1;
    sync.preservedHostData = {{QStringLiteral("blendingMode"), QStringLiteral("add")},
                              {QStringLiteral("motionBlur"), true}};
    QCOMPARE(s.setSyncInfo(f.solid, sync), SceneError::None);

    QCOMPARE(s.select({f.cube, f.camera}), SceneError::None);
}

void verifySameScene(const SceneData &a, const SceneData &b)
{
    QCOMPARE(a.settings(), b.settings());
    QCOMPARE(a.nextIdValue(), b.nextIdValue());
    QCOMPARE(a.objectCount(), b.objectCount());
    QCOMPARE(a.rootObjects(), b.rootObjects());
    QCOMPARE(a.depthFirstOrder(), b.depthFirstOrder());
    QCOMPARE(a.selection(), b.selection());
    for (ObjectId id : a.depthFirstOrder()) {
        const SceneObject &x = *a.object(id);
        const SceneObject &y = *b.object(id);
        QCOMPARE(x.type, y.type);
        QCOMPARE(x.name, y.name);
        QCOMPARE(x.parent, y.parent);
        QCOMPARE(x.children, y.children);
        QVERIFY(x.transform == y.transform); // bit-exact: JSON keeps doubles exactly
        QCOMPARE(x.visible, y.visible);
        QCOMPARE(x.locked, y.locked);
        QCOMPARE(x.is3D, y.is3D);
        QVERIFY(x.data == y.data);
        QVERIFY(x.animation == y.animation);
        QVERIFY(x.sync == y.sync);
        QCOMPARE(x.revision, y.revision);
    }
}

QJsonObject fixtureJson()
{
    Fixture f;
    buildFixture(f);
    return SceneSerializer::toJson(f.scene);
}

} // namespace

class TestSceneSerializer : public QObject
{
    Q_OBJECT

private slots:
    void roundTripPreservesEverything()
    {
        Fixture f;
        buildFixture(f);
        VERIFY_INTEGRITY(f.scene);

        const QByteArray bytes = SceneSerializer::toBytes(f.scene);
        SceneData loaded;
        QString error;
        QVERIFY2(SceneSerializer::fromBytes(bytes, &loaded, &error), qPrintable(error));
        VERIFY_INTEGRITY(loaded);
        verifySameScene(f.scene, loaded);
        QVERIFY(loaded.takeChanges().reset);
    }

    void outputIsDeterministic()
    {
        Fixture f;
        buildFixture(f);
        const QByteArray first = SceneSerializer::toBytes(f.scene);
        SceneData loaded;
        QVERIFY(SceneSerializer::fromBytes(first, &loaded));
        QCOMPARE(SceneSerializer::toBytes(loaded), first);
    }

    void idsStayStableAndUnusedAfterReload()
    {
        Fixture f;
        buildFixture(f);
        SceneData loaded;
        QVERIFY(SceneSerializer::fromBytes(SceneSerializer::toBytes(f.scene), &loaded));
        QCOMPARE(loaded.object(f.camera)->name, QStringLiteral("Camera 1"));
        const ObjectId fresh = loaded.createObject(ObjectType::Null, QStringLiteral("New")).id;
        // Greater than every id ever issued, including the deleted one.
        QCOMPARE(fresh.value, f.scene.nextIdValue());
    }

    void emptyScene()
    {
        SceneData empty;
        SceneData loaded;
        QVERIFY(SceneSerializer::fromBytes(SceneSerializer::toBytes(empty), &loaded));
        QCOMPARE(loaded.objectCount(), 0);
        QCOMPARE(loaded.nextIdValue(), quint64(1));
    }

    void childrenMayAppearBeforeParents()
    {
        QJsonObject doc = fixtureJson();
        QJsonArray objects = doc.value(QStringLiteral("objects")).toArray();
        QJsonArray reversed;
        for (qsizetype i = objects.size() - 1; i >= 0; --i)
            reversed.append(objects.at(i));
        doc.insert(QStringLiteral("objects"), reversed);
        SceneData loaded;
        QString error;
        QVERIFY2(SceneSerializer::fromJson(doc, &loaded, &error), qPrintable(error));
        VERIFY_INTEGRITY(loaded);
    }

    // Each row breaks one rule. Loading must fail with a message naming the
    // problem, and must leave the target scene exactly as it was.
    void invalidDocumentsAreRejected_data()
    {
        QTest::addColumn<QByteArray>("json");
        QTest::addColumn<QString>("expectedError");

        const QJsonObject good = fixtureJson();
        auto bytes = [](const QJsonObject &o) { return QJsonDocument(o).toJson(QJsonDocument::Compact); };
        auto withObjectField = [&](qsizetype index, const QString &field, const QJsonValue &value) {
            QJsonObject doc = good;
            QJsonArray objects = doc.value(QStringLiteral("objects")).toArray();
            QJsonObject obj = objects.at(index).toObject();
            obj.insert(field, value);
            objects.replace(index, obj);
            doc.insert(QStringLiteral("objects"), objects);
            return bytes(doc);
        };
        auto with = [&](const QString &field, const QJsonValue &value) {
            QJsonObject doc = good;
            doc.insert(field, value);
            return bytes(doc);
        };
        const QJsonArray objects = good.value(QStringLiteral("objects")).toArray();
        const double firstId = objects.at(0).toObject().value(QStringLiteral("id")).toDouble();
        const double secondId = objects.at(1).toObject().value(QStringLiteral("id")).toDouble();

        QTest::newRow("not json") << QByteArray("{ nope") << QStringLiteral("invalid JSON");
        QTest::newRow("not an object") << QByteArray("[1, 2]") << QStringLiteral("JSON object");
        QTest::newRow("wrong format") << with(QStringLiteral("format"), QStringLiteral("other"))
                                      << QStringLiteral("not a SpatialAe scene");
        QTest::newRow("future version") << with(QStringLiteral("version"), 99)
                                        << QStringLiteral("unsupported version 99");
        QTest::newRow("missing objects") << [&] {
            QJsonObject d = good;
            d.remove(QStringLiteral("objects"));
            return bytes(d);
        }() << QStringLiteral("objects: missing required field");
        QTest::newRow("duplicate id") << withObjectField(1, QStringLiteral("id"), firstId)
                                      << QStringLiteral("duplicate id");
        QTest::newRow("id zero") << withObjectField(0, QStringLiteral("id"), 0)
                                 << QStringLiteral("id must be at least 1");
        QTest::newRow("id not below nextId") << withObjectField(0, QStringLiteral("id"), 1e6)
                                             << QStringLiteral("not below nextId");
        QTest::newRow("fractional id") << withObjectField(0, QStringLiteral("id"), 1.5)
                                       << QStringLiteral("non-negative integer");
        QTest::newRow("missing parent") << withObjectField(0, QStringLiteral("parent"), 999)
                                        << QStringLiteral("missing parent 999");
        QTest::newRow("self parent") << withObjectField(0, QStringLiteral("parent"), firstId)
                                     << QStringLiteral("cycle");
        QTest::newRow("unknown type") << withObjectField(0, QStringLiteral("type"), QStringLiteral("teapot"))
                                      << QStringLiteral("unknown object type 'teapot'");
        QTest::newRow("wrong field type") << withObjectField(0, QStringLiteral("visible"), QStringLiteral("yes"))
                                          << QStringLiteral("objects[0].visible: expected true or false");
        QTest::newRow("bad selection") << with(QStringLiteral("selection"), QJsonArray{777})
                                       << QStringLiteral("selection[0]");
        QTest::newRow("bad settings") << with(QStringLiteral("settings"),
                                              QJsonObject{{QStringLiteral("frameRate"), -24}})
                                      << QStringLiteral("frame rate must be positive");

        // A two-object cycle: objects[0] and objects[1] parent each other.
        {
            QJsonObject doc = good;
            QJsonArray objs = doc.value(QStringLiteral("objects")).toArray();
            QJsonObject a = objs.at(0).toObject();
            QJsonObject b = objs.at(1).toObject();
            a.insert(QStringLiteral("parent"), secondId);
            b.insert(QStringLiteral("parent"), firstId);
            objs.replace(0, a);
            objs.replace(1, b);
            doc.insert(QStringLiteral("objects"), objs);
            QTest::newRow("two-object cycle") << bytes(doc) << QStringLiteral("cycle");
        }

        // Find the camera (has data.zoom) and the animated object.
        qsizetype cameraIndex = -1;
        for (qsizetype i = 0; i < objects.size(); ++i) {
            if (objects.at(i).toObject().value(QStringLiteral("type")).toString() == QStringLiteral("camera"))
                cameraIndex = i;
        }
        QVERIFY(cameraIndex >= 0);
        const QJsonObject cameraObject = objects.at(cameraIndex).toObject();
        {
            QJsonObject data = cameraObject.value(QStringLiteral("data")).toObject();
            data.insert(QStringLiteral("zoom"), -5);
            QTest::newRow("negative zoom") << withObjectField(cameraIndex, QStringLiteral("data"), data)
                                           << QStringLiteral("camera zoom must be positive");
        }
        {
            QJsonObject transform = cameraObject.value(QStringLiteral("transform")).toObject();
            transform.insert(QStringLiteral("rotation"), QJsonArray{0, 0, 0, 0});
            QTest::newRow("zero quaternion") << withObjectField(cameraIndex, QStringLiteral("transform"), transform)
                                             << QStringLiteral("zero length");
            transform.insert(QStringLiteral("rotation"), QJsonArray{1, 0, 0});
            QTest::newRow("short quaternion") << withObjectField(cameraIndex, QStringLiteral("transform"), transform)
                                              << QStringLiteral("expected 4 to 4 numbers");
        }
        {
            QJsonArray animation = cameraObject.value(QStringLiteral("animation")).toArray();
            QJsonObject channel = animation.at(0).toObject();
            QJsonArray keys = channel.value(QStringLiteral("keyframes")).toArray();
            QJsonObject k1 = keys.at(1).toObject();
            k1.insert(QStringLiteral("time"), -1.0);
            keys.replace(1, k1);
            channel.insert(QStringLiteral("keyframes"), keys);
            animation.replace(0, channel);
            QTest::newRow("unordered keyframes") << withObjectField(cameraIndex, QStringLiteral("animation"), animation)
                                                 << QStringLiteral("strictly increasing");
            QJsonArray duplicated = cameraObject.value(QStringLiteral("animation")).toArray();
            duplicated.append(duplicated.at(0));
            QTest::newRow("duplicate channel") << withObjectField(cameraIndex, QStringLiteral("animation"), duplicated)
                                               << QStringLiteral("duplicate channel");

            QJsonObject badKind = animation.at(0).toObject();
            badKind.insert(QStringLiteral("kind"), QStringLiteral("wobbly"));
            QJsonArray withBadKind = cameraObject.value(QStringLiteral("animation")).toArray();
            withBadKind.replace(0, badKind);
            QTest::newRow("unknown channel kind")
                << withObjectField(cameraIndex, QStringLiteral("animation"), withBadKind)
                << QStringLiteral("unknown channel kind 'wobbly'");

            QJsonObject badStatic = cameraObject.value(QStringLiteral("animation")).toArray().at(0).toObject();
            badStatic.insert(QStringLiteral("value"), QJsonArray{1, 2});
            QJsonArray withBadStatic = cameraObject.value(QStringLiteral("animation")).toArray();
            withBadStatic.replace(0, badStatic);
            QTest::newRow("static value dimensions")
                << withObjectField(cameraIndex, QStringLiteral("animation"), withBadStatic)
                << QStringLiteral("static value: value has 2 dimension(s), expected 3");

            QJsonObject badSamples = cameraObject.value(QStringLiteral("animation")).toArray().at(0).toObject();
            QJsonObject expr = badSamples.value(QStringLiteral("expression")).toObject();
            QJsonArray samples = expr.value(QStringLiteral("hostSamples")).toArray();
            QJsonObject late = samples.at(1).toObject();
            late.insert(QStringLiteral("time"), -1.0);
            samples.replace(1, late);
            expr.insert(QStringLiteral("hostSamples"), samples);
            badSamples.insert(QStringLiteral("expression"), expr);
            QJsonArray withBadSamples = cameraObject.value(QStringLiteral("animation")).toArray();
            withBadSamples.replace(0, badSamples);
            QTest::newRow("unordered expression samples")
                << withObjectField(cameraIndex, QStringLiteral("animation"), withBadSamples)
                << QStringLiteral("expression sample 1: times must be strictly increasing");
        }
        {
            QJsonObject sync{{QStringLiteral("status"), QStringLiteral("linked")}};
            QTest::newRow("linked without host id") << withObjectField(0, QStringLiteral("sync"), sync)
                                                    << QStringLiteral("inconsistent sync info");
        }
    }

    // Format version 1 stored a "spatial" flag instead of "kind" and had no
    // static values or expression state; such files still load.
    void loadsFormatVersion1()
    {
        QJsonObject doc = fixtureJson();
        doc.insert(QStringLiteral("version"), 1);
        QJsonArray objects = doc.value(QStringLiteral("objects")).toArray();
        for (qsizetype i = 0; i < objects.size(); ++i) {
            QJsonObject o = objects.at(i).toObject();
            QJsonArray animation = o.value(QStringLiteral("animation")).toArray();
            for (qsizetype c = 0; c < animation.size(); ++c) {
                QJsonObject channel = animation.at(c).toObject();
                const bool spatial = channel.value(QStringLiteral("kind")).toString() == QStringLiteral("spatial");
                if (channel.value(QStringLiteral("kind")).toString() == QStringLiteral("orientation"))
                    continue; // not representable in version 1
                channel.remove(QStringLiteral("kind"));
                channel.remove(QStringLiteral("value"));
                channel.insert(QStringLiteral("spatial"), spatial);
                channel.insert(QStringLiteral("expression"),
                               QJsonObject{{QStringLiteral("text"), QStringLiteral("x")},
                                           {QStringLiteral("enabled"), false}});
                animation.replace(c, channel);
            }
            QJsonArray kept;
            for (const QJsonValue &v : animation) {
                if (v.toObject().contains(QStringLiteral("spatial")))
                    kept.append(v);
            }
            if (o.contains(QStringLiteral("animation")))
                o.insert(QStringLiteral("animation"), kept);
            objects.replace(i, o);
        }
        doc.insert(QStringLiteral("objects"), objects);

        SceneData loaded;
        QString error;
        QVERIFY2(SceneSerializer::fromJson(doc, &loaded, &error), qPrintable(error));
        bool foundSpatial = false;
        for (ObjectId id : loaded.depthFirstOrder()) {
            for (const anim::Channel &c : loaded.object(id)->animation.channels()) {
                QVERIFY(!c.staticValue.has_value());
                QVERIFY(c.expression.hostSamples.isEmpty());
                if (c.property == anim::property::kPosition) {
                    QCOMPARE(c.kind, anim::ChannelKind::Spatial);
                    foundSpatial = true;
                } else {
                    QCOMPARE(c.kind, anim::ChannelKind::Generic);
                }
            }
        }
        QVERIFY(foundSpatial);
    }

    void invalidDocumentsAreRejected()
    {
        QFETCH(QByteArray, json);
        QFETCH(QString, expectedError);

        SceneData target;
        const ObjectId existing = target.createObject(ObjectType::Null, QStringLiteral("Keep me")).id;
        const QByteArray before = SceneSerializer::toBytes(target);
        const quint64 revision = target.revision();

        QString error;
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression(QStringLiteral("^Scene load failed")));
        QVERIFY(!SceneSerializer::fromBytes(json, &target, &error));
        QVERIFY2(error.contains(expectedError),
                 qPrintable(QStringLiteral("error was: ") + error));
        QCOMPARE(SceneSerializer::toBytes(target), before);
        QCOMPARE(target.revision(), revision);
        QVERIFY(target.contains(existing));
    }
};

QTEST_APPLESS_MAIN(TestSceneSerializer)
#include "tst_sceneserializer.moc"

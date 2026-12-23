// After Effects lights as renderer lights (core/Scene/SceneLighting).
#include "Math/AeCoordinates.h"
#include "Scene/SceneData.h"
#include "Scene/SceneLighting.h"
#include "Serialization/SceneSerializer.h"
#include "Sync/AeCompSnapshot.h"
#include "Sync/AeSceneImport.h"

#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QJsonArray>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtTest/QTest>

#include <cmath>

using namespace spatialae;
using namespace spatialae::scene;
using math::Vec3;

namespace {

bool near(const Vec3 &a, const Vec3 &b, double eps = 1e-9)
{
    return (a - b).length() < eps;
}

// What the renderer does with the factors (Qt Quick 3D's formula).
double attenuation(const RenderLight &l, double d)
{
    return 1.0 / (l.constantFade + l.linearFade * 0.01 * d + l.quadraticFade * 0.0001 * d * d);
}

ObjectId addLight(SceneData &s, const LightData &d)
{
    const ObjectId id = s.createObject(ObjectType::Light, QStringLiteral("Light")).id;
    if (s.setData(id, d) != SceneError::None)
        qFatal("light data refused");
    return id;
}

QJsonObject prop(const QJsonValue &v)
{
    return {{QStringLiteral("type"), QStringLiteral("1d")}, {QStringLiteral("value"), v}, {QStringLiteral("keys"), 0}};
}

QJsonObject capture()
{
    QFile f(QString::fromUtf8(SPATIALAE_AE_COMPS_DIR) + QStringLiteral("/live-ae26.3-read-test-hd.json"));
    if (!f.open(QIODevice::ReadOnly))
        qFatal("cannot open the HD capture");
    return QJsonDocument::fromJson(f.readAll()).object();
}

} // namespace

class TestSceneLighting : public QObject
{
    Q_OBJECT

private slots:
    void kindsAndValues()
    {
        LightData l;
        l.type = LightType::Spot;
        l.intensity = 150.0;
        l.color = {1.0, 0.5, 0.25};
        l.coneAngle = 60.0;
        l.coneFeather = 25.0;
        l.castsShadows = true;
        l.shadowDarkness = 70.0;
        const auto spot = renderLight(l, math::Mat4());
        QVERIFY(spot);
        QCOMPARE(spot->kind, RenderLight::Kind::Spot);
        QCOMPARE(spot->brightness, 1.5);
        QCOMPARE(spot->color, l.color);
        QCOMPARE(spot->coneAngle, 60.0); // both are the whole angle
        QCOMPARE(spot->innerConeAngle, 45.0);
        QVERIFY(spot->castsShadow);
        QCOMPARE(spot->shadowFactor, 70.0);
        l.coneFeather = 0.0; // a hard edge still needs an inside
        QVERIFY(renderLight(l, math::Mat4())->innerConeAngle < 60.0);
        QVERIFY(renderLight(l, math::Mat4())->innerConeAngle > 59.9);
        l.coneFeather = 100.0;
        QCOMPARE(renderLight(l, math::Mat4())->innerConeAngle, 0.0);

        l.type = LightType::Parallel;
        QCOMPARE(renderLight(l, math::Mat4())->kind, RenderLight::Kind::Directional);
        l.type = LightType::Point;
        QCOMPARE(renderLight(l, math::Mat4())->kind, RenderLight::Kind::Point);
        l.intensity = -50.0; // darkens in AE: no counterpart
        QCOMPARE(renderLight(l, math::Mat4())->brightness, 0.0);
        l.intensity = 100.0;
        l.color = {2.0, 1.0, 0.0}; // 32-bit colour: same hue, brighter
        QCOMPARE(renderLight(l, math::Mat4())->color, Vec3(1.0, 0.5, 0.0));
        QVERIFY(renderLight(l, math::Mat4())->brightness > 2.0);
        l.type = LightType::Ambient;
        QVERIFY(!renderLight(l, math::Mat4()));
        l.type = LightType::Environment;
        QVERIFY(!renderLight(l, math::Mat4()));
    }

    void falloff()
    {
        LightData l;
        l.type = LightType::Point;
        l.falloffStart = 400.0;
        l.falloffDistance = 600.0;
        const auto at = [&](double d) { return attenuation(*renderLight(l, math::Mat4()), d); };
        QCOMPARE(at(10.0), 1.0); // None: the same everywhere
        QCOMPARE(at(9000.0), 1.0);
        l.falloff = LightFalloff::Smooth; // half brightness halfway: 400 + 300
        QVERIFY(std::abs(at(700.0) - 0.5) < 1e-9);
        QVERIFY(at(0.0) == 1.0 && at(400.0) > at(700.0) && at(1000.0) < 0.35);
        l.falloff = LightFalloff::InverseSquareClamped; // far away: (400 / d)^2
        QVERIFY(std::abs(at(8000.0) / (400.0 * 400.0 / (8000.0 * 8000.0)) - 1.0) < 0.01);
        QVERIFY(at(100.0) <= 1.0);
        l.falloffStart = 0.0; // never a division by zero or an overflow
        QVERIFY(std::isfinite(at(0.0)) && at(500.0) > 0.0);
        l.type = LightType::Parallel; // a directional light has no distance
        QCOMPARE(renderLight(l, math::Mat4())->quadraticFade, 0.0);
    }

    // A real After Effects comp: position and direction agree with AE's own
    // layer-to-comp matrix, through the central coordinate conversion.
    void placedAndAimedAsInAfterEffects()
    {
        const auto parsed = sync::parseAeComp(capture());
        QVERIFY2(parsed.snapshot, qPrintable(parsed.error));
        const auto imported = sync::importAeComp(*parsed.snapshot);
        QVERIFY(imported.ok());
        const SceneLighting lit = sceneLighting(imported.scene);
        QCOMPARE(lit.aeLights, 2);
        QCOMPARE(lit.lights.size(), 2);
        const math::CompFrame frame = imported.scene.settings().compFrame();
        int spots = 0;
        for (const RenderLight &l : lit.lights) {
            const sync::AeLayer *ae = nullptr;
            for (const sync::AeLayer &a : parsed.snapshot->layers) {
                if (imported.objectForLayer.value(a.id) == l.object)
                    ae = &a;
            }
            QVERIFY(ae && ae->toWorld);
            // AE lights shine along their +Z (away from the viewer).
            const Vec3 from = math::aeCompPointToSpatial(frame, ae->toWorld->mapPoint({0, 0, 0}));
            const Vec3 to = math::aeCompPointToSpatial(frame, ae->toWorld->mapPoint({0, 0, 1}));
            QVERIFY(near(l.position, from, 1e-3));
            if (l.kind == RenderLight::Kind::Spot) {
                ++spots;
                QVERIFY(near(l.rotation.rotate({0, 0, -1}), (to - from) * (1.0 / (to - from).length()), 1e-4));
                QCOMPARE(l.coneAngle, 70.0);
                QCOMPARE(l.innerConeAngle, 35.0);
            } else {
                QCOMPARE(l.brightness, 0.4);
            }
        }
        QCOMPARE(spots, 1);
    }

    void ambientEnvironmentAndLimits()
    {
        SceneData s;
        LightData l;
        l.type = LightType::Ambient;
        l.intensity = 50.0;
        const ObjectId first = addLight(s, l);
        // 50 % of white, as light: brighter than half in display values.
        QVERIFY(std::abs(sceneLighting(s).ambient.x - 0.7353) < 1e-3);
        addLight(s, l);
        addLight(s, l); // 150 %: at most white
        QVERIFY(std::abs(sceneLighting(s).ambient.x - 1.0) < 1e-9);
        QCOMPARE(sceneLighting(s).aeLights, 3);
        QVERIFY(sceneLighting(s).lights.isEmpty());
        // Off (outside its in and out points), or its Video switch off.
        QCOMPARE(sceneLighting(s, {first}).aeLights, 2);
        QCOMPARE(s.setVisible(first, false), SceneError::None);
        QCOMPARE(sceneLighting(s).aeLights, 2);

        QVERIFY(!sceneLighting(s).environment);
        l.type = LightType::Environment;
        l.intensity = 80.0;
        l.environmentImage = QStringLiteral("D:/maps/studio.hdr");
        addLight(s, l);
        l.environmentImage = QStringLiteral("D:/maps/other.hdr");
        addLight(s, l);
        QVERIFY(sceneLighting(s).environment);
        QCOMPARE(sceneLighting(s).environment->imagePath, QStringLiteral("D:/maps/studio.hdr"));
        QCOMPARE(sceneLighting(s).environment->exposure, 0.8);
        QVERIFY(isEnvironmentImage(QStringLiteral("a.HDR")));
        QVERIFY(!isEnvironmentImage(QStringLiteral("a.exr")));
        QVERIFY(!isEnvironmentImage(QString()));

        l.type = LightType::Point;
        l.castsShadows = true;
        for (int i = 0; i < kMaxRenderLights + 5; ++i)
            addLight(s, l);
        const SceneLighting many = sceneLighting(s);
        QCOMPARE(many.lights.size(), kMaxRenderLights);
        QCOMPARE(many.leftOut, 5);
        int shadows = 0;
        for (const RenderLight &r : many.lights)
            shadows += r.castsShadow ? 1 : 0;
        QCOMPARE(shadows, kMaxShadowLights);
    }

    // Falloff, shadows and the environment image from the Bridge's record to
    // the scene, and through a saved scene.
    void readAndSaved()
    {
        QJsonObject json = capture();
        QJsonArray layers = json.value(QStringLiteral("layers")).toArray();
        qint64 pointId = 0, imageId = 0;
        for (qsizetype i = 0; i < layers.size(); ++i) {
            QJsonObject o = layers[i].toObject();
            if (o.contains(QStringLiteral("source")) && imageId == 0) {
                imageId = o.value(QStringLiteral("id")).toInteger();
                QJsonObject source = o.value(QStringLiteral("source")).toObject();
                source.insert(QStringLiteral("path"), QStringLiteral("D:/maps/sky.hdr"));
                o.insert(QStringLiteral("source"), source);
                layers[i] = o;
            }
        }
        QVERIFY(imageId != 0);
        for (qsizetype i = 0; i < layers.size(); ++i) {
            QJsonObject o = layers[i].toObject();
            QJsonObject light = o.value(QStringLiteral("light")).toObject();
            if (light.value(QStringLiteral("lightType")).toString() != QLatin1String("point"))
                continue;
            pointId = o.value(QStringLiteral("id")).toInteger();
            light.insert(QStringLiteral("lightType"), QStringLiteral("environment"));
            light.insert(QStringLiteral("falloffType"), prop(3));
            light.insert(QStringLiteral("falloffStart"), prop(250.0));
            light.insert(QStringLiteral("falloffDistance"), prop(125.0));
            light.insert(QStringLiteral("shadowDarkness"), prop(60.0));
            light.insert(QStringLiteral("shadowDiffusion"), prop(8.0));
            light.insert(QStringLiteral("sourceLayerId"), imageId);
            o.insert(QStringLiteral("light"), light);
            layers[i] = o;
        }
        json.insert(QStringLiteral("layers"), layers);
        const auto parsed = sync::parseAeComp(json);
        QVERIFY2(parsed.snapshot, qPrintable(parsed.error));
        const auto imported = sync::importAeComp(*parsed.snapshot);
        QVERIFY(imported.ok());
        const ObjectId id = imported.objectForLayer.value(pointId);
        const LightData *l = imported.scene.object(id)->light();
        QVERIFY(l);
        QCOMPARE(l->type, LightType::Environment);
        QCOMPARE(l->falloff, LightFalloff::InverseSquareClamped);
        QCOMPARE(l->falloffStart, 250.0);
        QCOMPARE(l->falloffDistance, 125.0);
        QCOMPARE(l->shadowDarkness, 60.0);
        QCOMPARE(l->shadowDiffusion, 8.0);
        QCOMPARE(l->environmentImage, QStringLiteral("D:/maps/sky.hdr"));

        SceneData back;
        QString why;
        QVERIFY2(SceneSerializer::fromJson(SceneSerializer::toJson(imported.scene), &back, &why), qPrintable(why));
        QCOMPARE(*back.object(id)->light(), *l);
    }
};

QTEST_GUILESS_MAIN(TestSceneLighting)
#include "tst_scenelighting.moc"

// Focus without a renderer or After Effects: depths, the blur estimate, the
// focus plane, focus keys, and the focus tools on After Effects cameras and
// camera rigs (docs/focus.md).
#include "Animation/Sampling.h"
#include "Camera/CameraMath.h"
#include "Camera/Focus.h"
#include "CameraControls/FocusDrawing.h"
#include "FocusTools.h"
#include "SceneViewModel.h"
#include "Selection/ScenePicking.h"

#include <QtCore/QFile>
#include <QtCore/QJsonArray>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtTest/QSignalSpy>
#include <QtTest/QTest>

using namespace spatialae;
using anim::Keyframe;
using camera::FocusLens;
using math::Vec3;
using spatialae::ui::FocusTools;
using spatialae::ui::SceneViewModel;

namespace {

constexpr qint64 kTwoNode = 42; // zoom 2000, focus 2100, depth of field on
constexpr qint64 kOneNode = 41;
constexpr qint64 kCardA = 36;

QJsonObject capture()
{
    QFile file(QString::fromUtf8(SPATIALAE_AE_COMPS_DIR) + QStringLiteral("/live-ae26.3-read-test-hd.json"));
    if (!file.open(QIODevice::ReadOnly))
        qFatal("cannot open the HD capture");
    QJsonObject json = QJsonDocument::fromJson(file.readAll()).object();
    QJsonObject comp = json.value(QStringLiteral("comp")).toObject();
    // The capture predates exact times; keys need them.
    comp.insert(QStringLiteral("frameDurationExact"), QJsonArray{1, 25});
    comp.insert(QStringLiteral("currentTimeExact"), QJsonArray{0, 25});
    json.insert(QStringLiteral("comp"), comp);
    return json;
}

Keyframe key(double t, double v)
{
    Keyframe k;
    k.time = t;
    k.value = anim::Value::scalar(v);
    return k;
}

double sampled(const QList<Keyframe> &keys, double t)
{
    return anim::sampleKeyframes(keys, anim::ChannelKind::Generic, 1, t).v[0];
}

qint64 objectOf(const SceneViewModel &m, qint64 layer)
{
    return static_cast<qint64>(m.objectForLayer(layer).value);
}

double focusOf(const SceneViewModel &m, qint64 layer)
{
    return m.scene().object(m.objectForLayer(layer))->camera()->depthOfField.focusDistance;
}

} // namespace

class TestFocus : public QObject
{
    Q_OBJECT

private slots:
    void blurEstimate()
    {
        const FocusLens lens{2000, 1000, 50, 100}; // far blur 50 * 2000 / 1000
        QCOMPARE(camera::farBlur(lens), 100.0);
        QCOMPARE(camera::estimatedBlur(lens, 1000), 0.0);
        QCOMPARE(camera::estimatedBlur(lens, 2000), 50.0);
        QCOMPARE(camera::estimatedBlur(lens, 500), 100.0);
        QVERIFY(std::isinf(camera::estimatedBlur(lens, 0)));
        FocusLens none = lens;
        none.blurLevel = 0;
        QCOMPARE(camera::estimatedBlur(none, 10), 0.0);
        // The ends of the range are where the blur reaches the limit.
        const camera::SharpRange r = camera::sharpRange(lens, 1.0);
        QVERIFY(!r.farInfinite && r.nearDepth < 1000 && r.farDepth > 1000);
        QVERIFY(std::abs(camera::estimatedBlur(lens, r.nearDepth) - 1.0) < 1e-9);
        QVERIFY(std::abs(camera::estimatedBlur(lens, r.farDepth) - 1.0) < 1e-9);
        QVERIFY(camera::sharpRange(none).farInfinite);
        QVERIFY(camera::sharpRange({2000, 1000, 0.4, 100}).farInfinite); // far blur 0.8 px
    }

    // The focus plane covers the comp exactly, also with non-square pixels
    // and a turned camera, and every point on it is at the Focus Distance.
    void focusPlaneIsTheCompFrameAtTheDistance()
    {
        const math::CompFrame comp{1440, 1080, 4.0 / 3.0};
        camera::RigPose pose;
        pose.position = {100, 200, 900};
        pose.rotation = camera::rotationFromAngles(35, -20, 10);
        pose.zoom = 1800;
        const auto q = camera::frameAtDepth(pose, comp, 742.2);
        math::Mat4 world = math::Mat4::translation(pose.position) * math::Mat4::rotation(pose.rotation);
        const double corners[4][2] = {{0, 0}, {1440, 0}, {1440, 1080}, {0, 1080}};
        for (std::size_t i = 0; i < 4; ++i) {
            QVERIFY(std::abs(camera::depthOf(pose, q[i]) - 742.2) < 1e-9);
            const camera::CompProjection p = camera::projectToComp(world, pose.zoom, comp, q[i]);
            QVERIFY(p.inFront && std::abs(p.x - corners[i][0]) < 1e-6 && std::abs(p.y - corners[i][1]) < 1e-6);
        }
        QVERIFY(camera::depthOf(pose, pose.position + (pose.position - q[0])) < 0.0);
    }

    void drawing()
    {
        const math::CompFrame comp{1920, 1080, 1};
        viewport::VertexList lines, fills;
        viewport::drawFocus(lines, fills, {}, comp, {2000, 1000, 50, 100}, true);
        QCOMPARE(fills.vertexCount(), 6);
        const int with = lines.vertexCount();
        viewport::VertexList offLines, offFills;
        viewport::drawFocus(offLines, offFills, {}, comp, {2000, 1000, 50, 100}, false);
        QVERIFY(offLines.vertexCount() < with); // no sharp range: After Effects blurs nothing
        QCOMPARE(offFills.vertexCount(), 6);
    }

    void rackKeys()
    {
        QList<Keyframe> keys;
        QCOMPARE(camera::rackFocus(keys, 1.0, 500, 2.0, 900, QStringLiteral("easyEase"), false, 1e-4), QString());
        QCOMPARE(keys.size(), 2);
        QCOMPARE(sampled(keys, 0.0), 500.0);
        QCOMPARE(sampled(keys, 1.0), 500.0);
        QVERIFY(std::abs(sampled(keys, 1.5) - 700.0) < 1e-6); // symmetric ease
        QVERIFY(sampled(keys, 1.1) < 515.0);                  // starts slowly
        QCOMPARE(sampled(keys, 3.0), 900.0);
        // The next rack starts at the last one's end and leaves it as it was.
        const double before = sampled(keys, 1.7);
        QCOMPARE(camera::rackFocus(keys, 2.0, 900, 3.0, 300, QStringLiteral("linear"), false, 1e-4), QString());
        QCOMPARE(keys.size(), 3);
        QCOMPARE(sampled(keys, 1.7), before);
        QCOMPARE(sampled(keys, 2.5), 600.0);
        // Keys in between are never dropped silently.
        const QList<Keyframe> kept = keys;
        QVERIFY(!camera::rackFocus(keys, 1.5, 1, 2.5, 2, QStringLiteral("linear"), false, 1e-4).isEmpty());
        QCOMPARE(keys, kept);
        QCOMPARE(camera::rackFocus(keys, 1.5, 1, 2.5, 2, QStringLiteral("hold"), true, 1e-4), QString());
        QCOMPARE(sampled(keys, 2.4), 1.0);
        QVERIFY(!camera::rackFocus(keys, 1, 1, 1, 2, QStringLiteral("linear"), true, 1e-4).isEmpty());
        QVERIFY(!camera::rackFocus(keys, 1, 0, 2, 2, QStringLiteral("linear"), true, 1e-4).isEmpty());
    }

    void thinning()
    {
        QList<Keyframe> keys;
        for (int i = 0; i <= 50; ++i)
            keys << key(i * 0.04, i <= 25 ? i * 10.0 : 250.0 - (i - 25) * 4.0);
        const QList<Keyframe> thin = camera::thinLinearKeys(keys, 0.01);
        QCOMPARE(thin.size(), 3);
        for (const Keyframe &k : keys)
            QVERIFY(std::abs(sampled(thin, k.time) - k.value.v[0]) < 0.011);
    }

    // Focus on a layer: pending edits of the camera's Focus Distance, one undo
    // step, nothing else changed.
    void focusOnALayer()
    {
        SceneViewModel m(nullptr);
        QVERIFY(m.loadAeComp(capture()));
        FocusTools &f = *m.focus();
        m.select(objectOf(m, kTwoNode));
        QCOMPARE(f.state().value(QStringLiteral("name")).toString(), QStringLiteral("Camera Two-Node"));
        QVERIFY(f.state().value(QStringLiteral("depthOfField")).toBool());
        QCOMPARE(f.state().value(QStringLiteral("focusDistance")).toDouble(), 2100.0);

        QVERIFY(m.view()->switchTo(QStringLiteral("ae:%1").arg(kTwoNode))); // the camera stays while a layer is selected
        m.select(objectOf(m, kCardA));
        QCOMPARE(f.focusOnSelection(), QString());
        const scene::SceneObject *card = m.scene().object(m.objectForLayer(kCardA));
        const Vec3 anchor = m.scene().worldMatrix(card->id)->mapPoint(card->transform.pivot);
        const auto view = viewport::cameraViewPose(m.scene(), m.objectForLayer(kTwoNode), 1.0);
        camera::RigPose pose;
        pose.position = view->position;
        pose.rotation = view->rotation;
        QVERIFY(std::abs(focusOf(m, kTwoNode) - camera::depthOf(pose, anchor)) < 1e-6);
        QCOMPARE(m.editCount(), 1);
        QCOMPARE(m.editSummary().size(), 1);
        m.undoEdit();
        QCOMPARE(focusOf(m, kTwoNode), 2100.0);
        QCOMPARE(m.editCount(), 0);
    }

    // A click focuses on the exact point of the card under it.
    void clickToFocus()
    {
        SceneViewModel m(nullptr);
        QVERIFY(m.loadAeComp(capture()));
        m.view()->setViewportSize(1920, 1080);
        QVERIFY(m.view()->switchTo(QStringLiteral("ae:%1").arg(kTwoNode)));
        FocusTools &f = *m.focus();
        f.setPickMode(QStringLiteral("focus"));
        const viewport::ViewProjection view = m.view()->projection();
        bool clicked = false;
        for (double x = 200; x < 1900 && !clicked; x += 100) {
            for (double y = 200; y < 1000 && !clicked; y += 100) {
                const auto hit = viewport::pickObjectAt(m.scene(), view, x, y, m.drawOptions());
                if (!hit.id.isValid() || m.scene().object(hit.id)->type != scene::ObjectType::Layer)
                    continue;
                const viewport::Ray ray = view.ray(x, y);
                const Vec3 p = ray.origin + ray.direction.normalized() * hit.distance;
                QVERIFY(f.pickAt(x, y, false, {}, 0));
                camera::RigPose pose;
                pose.position = view.pose().position;
                pose.rotation = view.pose().rotation;
                QVERIFY(std::abs(focusOf(m, kTwoNode) - camera::depthOf(pose, p)) < 1e-4);
                clicked = true;
            }
        }
        QVERIFY(clicked);
        QCOMPARE(f.pickMode(), QStringLiteral("focus")); // stays on for the next click
        // Nothing there: refused with a reason, nothing changed.
        const int edits = m.editCount();
        m.view()->setViewportSize(1920, 1080);
        QVERIFY(m.view()->switchTo(QStringLiteral("free")));
        m.view()->resetToComp();
        m.view()->orbit(0, 4000); // looks away from everything
        QVERIFY(!f.pickAt(2, 2, false, {}, 0) || m.editCount() >= edits);
        QVERIFY(!f.message().isEmpty());
    }

    void rackOnAfterEffectsCamera()
    {
        SceneViewModel m(nullptr);
        QVERIFY(m.loadAeComp(capture()));
        FocusTools &f = *m.focus();
        QVERIFY(m.view()->switchTo(QStringLiteral("ae:%1").arg(kTwoNode)));
        m.setTime(1.0);
        QVERIFY(!f.createRack(1.0, QStringLiteral("easyEase"), false).isEmpty()); // no end chosen
        m.select(objectOf(m, kCardA));
        QCOMPARE(f.setRackEndToSelection(QStringLiteral("to")), QString());
        const double to = f.rackTo().value(QStringLiteral("distance")).toDouble();
        QVERIFY(to > 0.0);
        QCOMPARE(f.createRack(1.0, QStringLiteral("easyEase"), false), QString());
        QCOMPARE(f.state().value(QStringLiteral("keyed")).toBool(), true);
        QVERIFY(std::abs(focusOf(m, kTwoNode) - 2100.0) < 1e-6); // the start, at the playhead
        m.setTime(2.0);
        const double there = f.rackTo().value(QStringLiteral("distance")).toDouble();
        QVERIFY2(std::abs(focusOf(m, kTwoNode) - there) < 1e-6,
                 qPrintable(QStringLiteral("%1 / %2").arg(focusOf(m, kTwoNode), 0, 'g', 12).arg(there, 0, 'g', 12)));
        m.setTime(1.48);
        const double middle = focusOf(m, kTwoNode);
        QVERIFY(middle > std::min(2100.0, to) && middle < std::max(2100.0, to));
        QVERIFY(!f.createRack(1.0, QStringLiteral("linear"), false).isEmpty()); // the key at 2 s is in the way
        m.undoEdit(); // the rack is one step
        QCOMPARE(m.editCount(), 0);
        m.setTime(9.9);
        QVERIFY(!f.createRack(1.0, QStringLiteral("linear"), false).isEmpty()); // past the end of the comp
        QCOMPARE(m.editCount(), 0);
    }

    // Following a layer keeps it at the focus distance on every frame.
    void followOnARig()
    {
        SceneViewModel m(nullptr);
        QVERIFY(m.loadAeComp(capture()));
        FocusTools &f = *m.focus();
        const QString id = m.view()->newRig(QStringLiteral("orbit"));
        QVERIFY(!id.isEmpty());
        QCOMPARE(f.state().value(QStringLiteral("kind")).toString(), QStringLiteral("rig"));
        QVERIFY(!f.state().value(QStringLiteral("depthOfField")).toBool());
        QCOMPARE(f.setValue(QStringLiteral("depthOfField"), true), QString());
        QVERIFY(f.state().value(QStringLiteral("depthOfField")).toBool());
        // The rig pushes in over a second.
        m.setTime(0.0);
        QCOMPARE(m.view()->rigs()->setRigAnimated(id, QStringLiteral("distance"), true), QString());
        const double start = m.view()->rigs()->rigNow(id)->distance;
        m.setTime(1.0);
        QCOMPARE(m.view()->rigs()->setRigValue(id, QStringLiteral("distance"), start * 0.5), QString());
        m.setTime(0.0);
        m.select(objectOf(m, kCardA));
        QCOMPARE(f.followSelection(1.0, false), QString());
        const scene::SceneObject *card = m.scene().object(m.objectForLayer(kCardA));
        const Vec3 anchor = m.scene().worldMatrix(card->id)->mapPoint(card->transform.pivot);
        for (const double t : {0.0, 0.32, 0.68, 1.0}) {
            m.setTime(t);
            const camera::CameraRig rig = *m.view()->rigs()->rigNow(id);
            const double depth = camera::depthOf(m.view()->rigs()->pose(*m.view()->rigs()->find(id)), anchor);
            QVERIFY2(std::abs(rig.focusDistance - depth) < 0.1,
                     qPrintable(QStringLiteral("%1 s: %2 / %3").arg(t).arg(rig.focusDistance).arg(depth)));
        }
        QCOMPARE(m.editCount(), 0); // a rig is SpatialAe's own
    }

    void noCamera()
    {
        SceneViewModel m(nullptr);
        QVERIFY(!m.focus()->state().value(QStringLiteral("available")).toBool());
        QVERIFY(!m.focus()->focusOnSelection().isEmpty());
        QJsonObject json = capture();
        QJsonArray layers;
        for (const QJsonValue &l : json.value(QStringLiteral("layers")).toArray())
            if (l[QStringLiteral("objectType")].toString() != QLatin1String("camera")) {
                QJsonObject o = l.toObject();
                o.insert(QStringLiteral("index"), layers.size());
                layers << o;
            }
        json.insert(QStringLiteral("layers"), layers);
        QJsonObject comp = json.value(QStringLiteral("comp")).toObject();
        comp.insert(QStringLiteral("layerCount"), layers.size());
        json.insert(QStringLiteral("comp"), comp);
        QVERIFY(m.loadAeComp(json));
        QVERIFY(!m.focus()->state().value(QStringLiteral("available")).toBool());
        QVERIFY(m.focus()->lines().isEmpty());
        QVERIFY(!m.focus()->setValue(QStringLiteral("focusDistance"), 100).isEmpty());
    }

    // The plane is drawn only when asked for, and the shader's depth is the
    // camera's own: also from a free view beside it.
    void overlaysAndEffect()
    {
        SceneViewModel m(nullptr);
        QVERIFY(m.loadAeComp(capture()));
        FocusTools &f = *m.focus();
        m.select(objectOf(m, kOneNode));
        QVERIFY(f.lines().isEmpty());
        f.setPlaneShown(true);
        QVERIFY(!f.lines().isEmpty());
        m.view()->setViewportSize(1600, 900);
        m.view()->orbit(120, 40);
        const QVariantMap e = f.effect();
        QVERIFY(e.value(QStringLiteral("valid")).toBool());
        const Vec3 p{123, -45, 60};
        const viewport::ViewPose v = m.view()->projection().pose();
        const Vec3 local = v.rotation.conjugated().rotate(p - v.position);
        const QVector3D axis = e.value(QStringLiteral("axis")).value<QVector3D>();
        const double depth = e.value(QStringLiteral("offset")).toDouble() + axis.x() * local.x + axis.y() * local.y
                             + axis.z() * local.z;
        const auto cam = viewport::cameraViewPose(m.scene(), m.objectForLayer(kOneNode), 1.0);
        camera::RigPose pose;
        pose.position = cam->position;
        pose.rotation = cam->rotation;
        QVERIFY(std::abs(depth - camera::depthOf(pose, p)) < 0.01);
        f.setPlaneShown(false);
        QVERIFY(f.lines().isEmpty());
    }

    // Nothing shows until asked for: on no camera, no new rig of any kind.
    void aidsStartOffOnEveryCamera()
    {
        SceneViewModel m(nullptr);
        QVERIFY(m.loadAeComp(capture()));
        FocusTools &f = *m.focus();
        const auto clean = [&] {
            return !f.planeShown() && !f.peakingShown() && !f.blurMapShown() && f.lines().isEmpty() && f.fills().isEmpty()
                   && !f.label().value(QStringLiteral("visible")).toBool();
        };
        QVERIFY(clean());
        // Depth of Field was already on in After Effects: no reason to show.
        m.select(objectOf(m, kTwoNode));
        QVERIFY(f.state().value(QStringLiteral("depthOfField")).toBool());
        QVERIFY(clean());

        // Everything on for one camera; the others and new rigs stay clean.
        f.setPlaneShown(true);
        f.setPeakingShown(true);
        f.setBlurMapShown(true);
        QVERIFY(!f.lines().isEmpty());
        m.select(objectOf(m, kOneNode));
        QVERIFY(clean());
        QStringList rigs;
        for (const QString mode : {QStringLiteral("free"), QStringLiteral("orbit"), QStringLiteral("advanced")}) {
            m.select(objectOf(m, kTwoNode));
            QVERIFY(f.planeShown() && f.peakingShown() && f.blurMapShown());
            rigs << m.view()->newRig(mode);
            QVERIFY(!rigs.last().isEmpty());
            QCOMPARE(f.state().value(QStringLiteral("kind")).toString(), QStringLiteral("rig"));
            QVERIFY2(clean(), qPrintable(mode));
            QVERIFY(m.view()->switchTo(QStringLiteral("free")));
            m.view()->rigs()->setSelectedRig({});
        }
        m.select(objectOf(m, kTwoNode));
        f.setPeakingShown(false); // each switch on its own
        QVERIFY(f.planeShown() && !f.peakingShown() && f.blurMapShown());

        const QString path = m.view()->newPath(QStringLiteral("dollyIn"), qQNaN(), 2.0);
        QVERIFY(!path.isEmpty());
        QVERIFY(clean());
    }

    // Switching Depth of Field on shows the plane, and only the plane; it can
    // be hidden again. Undo and redo switch nothing on.
    void depthOfFieldShowsThePlane()
    {
        SceneViewModel m(nullptr);
        QVERIFY(m.loadAeComp(capture()));
        FocusTools &f = *m.focus();
        const QString rig = m.view()->newRig(QStringLiteral("orbit"));
        QCOMPARE(m.view()->rigs()->setRigValue(rig, QStringLiteral("depthOfField"), true), QString());
        QVERIFY(f.planeShown() && !f.lines().isEmpty());
        QVERIFY(!f.peakingShown() && !f.blurMapShown());
        f.setPlaneShown(false);
        QVERIFY(f.lines().isEmpty() && f.state().value(QStringLiteral("depthOfField")).toBool());
        m.view()->rigs()->undo();
        m.view()->rigs()->redo();
        QVERIFY(f.state().value(QStringLiteral("depthOfField")).toBool());
        QVERIFY(!f.planeShown());
    }

    void depthOfFieldOnAnAfterEffectsCamera()
    {
        SceneViewModel m(nullptr);
        QVERIFY(m.loadAeComp(capture()));
        FocusTools &f = *m.focus();
        const qint64 camera = objectOf(m, kOneNode);
        m.select(camera);
        QCOMPARE(f.setValue(QStringLiteral("depthOfField"), false), QString());
        QVERIFY(!f.planeShown());
        QCOMPARE(f.setValue(QStringLiteral("depthOfField"), true), QString());
        QVERIFY(f.planeShown() && !f.peakingShown());
        f.setPlaneShown(false);
        QCOMPARE(m.setComponents({camera}, QStringLiteral("depthOfField"), -1, 0, 0.0), QString());
        QCOMPARE(m.setComponents({camera}, QStringLiteral("depthOfField"), -1, 0, 1.0), QString()); // the Inspector
        QVERIFY(f.planeShown());
    }

    // Click to focus shows where the focus is while it is on, and leaves
    // nothing behind.
    void clickToFocusShowsThePlaneWhileActive()
    {
        SceneViewModel m(nullptr);
        QVERIFY(m.loadAeComp(capture()));
        FocusTools &f = *m.focus();
        m.select(objectOf(m, kOneNode));
        f.setPickMode(QStringLiteral("focus"));
        QVERIFY(!f.lines().isEmpty());
        f.setPickMode({});
        QVERIFY(f.lines().isEmpty() && !f.planeShown());
    }
};

QTEST_GUILESS_MAIN(TestFocus)
#include "tst_focus.moc"

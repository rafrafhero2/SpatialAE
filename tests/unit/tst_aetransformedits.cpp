// Viewport manipulations -> After Effects values (sync/AeTransformEdits).
//
// Each test computes new AE values for a layer of a comp read from After
// Effects 26.3, writes them into a copy of the read, imports it again with
// the same code the app uses, and checks the object moved, turned or scaled
// in SpatialAe world space exactly as asked.

#include "Math/Mat4.h"
#include "Math/Quat.h"
#include "Sync/AeCompSnapshot.h"
#include "Sync/AeEdits.h"
#include "Sync/AeSceneImport.h"
#include "Sync/AeTransformEdits.h"

#include <optional>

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
    for (AeLayer &l : s.layers) {
        if (l.id == id)
            return l;
    }
    qFatal("no layer %lld", static_cast<long long>(id));
    Q_UNREACHABLE_RETURN(s.layers.front());
}

void apply(AeCompSnapshot &s, const QList<AeValueChange> &changes)
{
    for (const AeValueChange &c : changes) {
        AeProperty &p = aeLayerProperty(layerOf(s, c.target.layerId), c.target.property);
        if (c.target.dimension >= 0)
            p.dimensions[c.target.dimension].value = c.value;
        else
            p.value = c.value;
    }
}

struct Pose
{
    Vec3 anchor;              // world position of the anchor point
    std::array<Vec3, 3> axes; // world directions of the local axes (unit)
    math::Mat4 world;
};

Pose poseOf(const AeImportResult &r, qint64 layerId)
{
    const scene::ObjectId id = r.objectForLayer.value(layerId);
    const math::Mat4 w = *r.scene.worldMatrix(id);
    return {w.mapPoint(r.scene.object(id)->transform.pivot),
            {w.mapDirection({1, 0, 0}).normalized(), w.mapDirection({0, 1, 0}).normalized(),
             w.mapDirection({0, 0, 1}).normalized()},
            w};
}

bool near(const Vec3 &a, const Vec3 &b, double tolerance = 1e-6)
{
    return (a - b).length() <= tolerance;
}

QString str(const Vec3 &v)
{
    return QStringLiteral("(%1, %2, %3)").arg(v.x, 0, 'g', 12).arg(v.y, 0, 'g', 12).arg(v.z, 0, 'g', 12);
}

} // namespace

class TstAeTransformEdits : public QObject
{
    Q_OBJECT

private:
    // Moves `layerId` by `offset` and checks its anchor moved by exactly that.
    void checkMove(qint64 layerId, const Vec3 &offset)
    {
        AeCompSnapshot s = load();
        const AeImportResult before = importAeComp(s);
        QVERIFY(before.ok());
        const AeTransformEdit edit = aeMoveLayer(before.scene, before.objectForLayer.value(layerId),
                                                 layerOf(s, layerId), offset);
        QVERIFY2(edit.ok(), qPrintable(edit.error));
        apply(s, edit.changes);
        const AeImportResult after = importAeComp(s);
        const Vec3 moved = poseOf(after, layerId).anchor;
        const Vec3 expected = poseOf(before, layerId).anchor + offset;
        QVERIFY2(near(moved, expected, 1e-6), qPrintable(str(moved) + QStringLiteral(" vs ") + str(expected)));
    }

    // Rotates `layerId` about a world axis and checks its world axes turned by it.
    void checkRotate(qint64 layerId, const Vec3 &axis, double degrees, double tolerance = 1e-6)
    {
        AeCompSnapshot s = load();
        const AeImportResult before = importAeComp(s);
        const AeTransformEdit edit = aeRotateLayer(before.scene, before.objectForLayer.value(layerId),
                                                   layerOf(s, layerId), axis, degrees);
        QVERIFY2(edit.ok(), qPrintable(edit.error));
        QVERIFY(!edit.changes.isEmpty());
        apply(s, edit.changes);
        const AeImportResult after = importAeComp(s);
        const math::Quat q = math::Quat::fromAxisAngleDegrees(axis.normalized(), degrees);
        const Pose a = poseOf(before, layerId);
        const Pose b = poseOf(after, layerId);
        QVERIFY2(near(b.anchor, a.anchor, 1e-6), "the anchor point must stay in place");
        for (int i = 0; i < 3; ++i) {
            const Vec3 expected = q.rotate(a.axes[i]);
            QVERIFY2(near(b.axes[i], expected, tolerance),
                     qPrintable(QStringLiteral("axis %1: %2 vs %3").arg(i).arg(str(b.axes[i]), str(expected))));
        }
    }

    // Matches camera `layerId` (optionally re-parented to `parentId` first)
    // to a pose and checks the imported camera then has exactly that pose.
    void checkMatch(qint64 layerId, qint64 parentId, const AeCameraPose &pose, double tolerance = 1e-6,
                    bool expectApproximate = false)
    {
        AeCompSnapshot s = load();
        if (parentId != 0)
            layerOf(s, layerId).parentId = parentId;
        const AeImportResult before = importAeComp(s);
        QVERIFY(before.ok());
        const AeTransformEdit edit =
            aeMatchCamera(before.scene, before.objectForLayer.value(layerId), layerOf(s, layerId), pose);
        QVERIFY2(edit.ok(), qPrintable(edit.error));
        QCOMPARE(edit.approximate, expectApproximate);
        for (const AeValueChange &c : edit.changes)
            QVERIFY2(c.target.property != AeEditProperty::Orientation, "Orientation is kept");
        apply(s, edit.changes);
        const AeImportResult after = importAeComp(s);
        QVERIFY(after.ok());
        const Pose b = poseOf(after, layerId);
        QVERIFY2(near(b.anchor, pose.position, 1e-6),
                 qPrintable(str(b.anchor) + QStringLiteral(" vs ") + str(pose.position)));
        const math::Quat q = pose.rotation.normalized();
        const Vec3 expected[3] = {q.rotate({1, 0, 0}), q.rotate({0, 1, 0}), q.rotate({0, 0, 1})};
        for (int i = 0; i < 3; ++i)
            QVERIFY2(near(b.axes[i], expected[i], tolerance),
                     qPrintable(QStringLiteral("axis %1: %2 vs %3").arg(i).arg(str(b.axes[i]), str(expected[i]))));
        const scene::SceneObject *cam = after.scene.object(after.objectForLayer.value(layerId));
        QVERIFY(cam && cam->camera());
        QCOMPARE(cam->camera()->zoom, pose.zoom);
        if (cam->camera()->twoNode) {
            // The point of interest is where it was asked to be.
            const auto parentWorld = cam->parent.isValid() ? after.scene.worldMatrix(cam->parent)
                                                           : std::optional<math::Mat4>(math::Mat4::identity());
            const Vec3 poi = parentWorld->mapPoint(cam->camera()->pointOfInterest);
            QVERIFY2(near(poi, pose.pointOfInterest, 1e-6),
                     qPrintable(str(poi) + QStringLiteral(" vs ") + str(pose.pointOfInterest)));
        }
    }

    static AeCameraPose lookingAt(const Vec3 &eye, const Vec3 &target, double rollDegrees, double zoom)
    {
        // -Z towards the target, +Y as close to world up as the roll allows.
        const Vec3 back = (eye - target).normalized();
        const Vec3 right = Vec3{0, 1, 0}.cross(back).normalized();
        const Vec3 up = back.cross(right);
        const math::Quat aim = math::Quat::fromRotationColumns(right, up, back);
        const math::Quat roll = math::Quat::fromAxisAngleDegrees({0, 0, 1}, rollDegrees);
        return {eye, (aim * roll).normalized(), zoom, target};
    }

private slots:
    void moveTopLevelLayer() { checkMove(30, {12.5, -40.0, 75.0}); }
    void moveNestedChild() { checkMove(38, {-30.0, 20.0, 10.0}); }
    void moveUnderSquashedParent() { checkMove(26, {50.0, 25.0, -5.0}); }

    void moveSeparatedPosition()
    {
        AeCompSnapshot s = load();
        AeProperty &p = layerOf(s, 30).position;
        p.separated = true;
        p.dimensions = {{{p.value[0]}}, {{p.value[1]}}, {{p.value[2]}}};
        const AeImportResult before = importAeComp(s);
        const AeTransformEdit edit =
            aeMoveLayer(before.scene, before.objectForLayer.value(30), layerOf(s, 30), {10.0, 0.0, -20.0});
        QVERIFY(edit.ok());
        // SpatialAe +X is AE +X; SpatialAe -Z is AE +Z; Y does not change.
        QCOMPARE(edit.changes.size(), 2);
        QCOMPARE(edit.changes[0].target.dimension, 0);
        QCOMPARE(edit.changes[0].value, QList<double>{410.0});
        QCOMPARE(edit.changes[1].target.dimension, 2);
        QCOMPARE(edit.changes[1].value, QList<double>{120.0});
    }

    void moveTwoNodeCameraKeepsItsAim()
    {
        AeCompSnapshot s = load();
        const AeImportResult before = importAeComp(s);
        const Vec3 offset{100.0, 50.0, -200.0};
        const AeTransformEdit edit =
            aeMoveLayer(before.scene, before.objectForLayer.value(42), layerOf(s, 42), offset, true);
        QVERIFY(edit.ok());
        QCOMPARE(edit.changes.size(), 2); // Position and Point of Interest
        apply(s, edit.changes);
        const AeImportResult after = importAeComp(s);
        const Pose a = poseOf(before, 42);
        const Pose b = poseOf(after, 42);
        QVERIFY(near(b.anchor, a.anchor + offset));
        for (int i = 0; i < 3; ++i)
            QVERIFY(near(b.axes[i], a.axes[i], 1e-9));

        // Without the point of interest the camera turns to keep aiming at it.
        AeCompSnapshot s2 = load();
        const AeTransformEdit only =
            aeMoveLayer(before.scene, before.objectForLayer.value(42), layerOf(s2, 42), offset, false);
        QCOMPARE(only.changes.size(), 1);
        QCOMPARE(only.changes[0].target.property, AeEditProperty::Position);
    }

    void move2DLayerStaysFlat()
    {
        AeCompSnapshot s = load();
        const AeImportResult before = importAeComp(s);
        const AeTransformEdit edit =
            aeMoveLayer(before.scene, before.objectForLayer.value(22), layerOf(s, 22), {10.0, 10.0, 99.0});
        QVERIFY(edit.ok());
        QCOMPARE(edit.changes.size(), 1);
        // AE Y points down: SpatialAe +10 Y is AE -10 Y; Z is not touched.
        QCOMPARE(edit.changes[0].value, (QList<double>{970.0, 130.0, 0.0}));
    }

    void rotateTopLevelLayer() { checkRotate(30, {0.3, 1.0, -0.2}, 37.0); }
    void rotateNestedChild() { checkRotate(38, {1.0, 0.0, 0.0}, -65.0); }
    void rotateTwoNodeCamera() { checkRotate(42, {0.0, 1.0, 0.0}, 25.0); }
    void rotateOneNodeCamera() { checkRotate(41, {1.0, 0.5, 0.0}, 140.0); }

    void rotateUnderSquashedParentIsApproximate()
    {
        AeCompSnapshot s = load();
        const AeImportResult before = importAeComp(s);
        const AeTransformEdit edit =
            aeRotateLayer(before.scene, before.objectForLayer.value(26), layerOf(s, 26), {0, 0, 1}, 30.0);
        QVERIFY(edit.ok());
        QVERIFY(edit.approximate); // Squash Parent is scaled 300 % in X only
        // About the squashed parent's own X axis the rotation is still exact.
        const AeTransformEdit exactEdit =
            aeRotateLayer(before.scene, before.objectForLayer.value(30), layerOf(s, 30), {0, 0, 1}, 30.0);
        QVERIFY(!exactEdit.approximate);
    }

    void rotate2DLayerOnlyAboutZ()
    {
        AeCompSnapshot s = load();
        const AeImportResult before = importAeComp(s);
        const scene::ObjectId title = before.objectForLayer.value(22);
        // AE +Z is SpatialAe -Z: a right-handed turn about it is AE's positive Rotation.
        const AeTransformEdit edit = aeRotateLayer(before.scene, title, layerOf(s, 22), {0, 0, -1}, 30.0);
        QVERIFY(edit.ok());
        QCOMPARE(edit.changes.size(), 1);
        QCOMPARE(edit.changes[0].target.property, AeEditProperty::RotationZ);
        QCOMPARE(edit.changes[0].value[0], layerOf(s, 22).rotationZ.scalar() + 30.0);
        const AeTransformEdit flipped = aeRotateLayer(before.scene, title, layerOf(s, 22), {0, 0, 1}, 30.0);
        QCOMPARE(flipped.changes[0].value[0], layerOf(s, 22).rotationZ.scalar() - 30.0);
        QVERIFY(!aeRotateLayer(before.scene, title, layerOf(s, 22), {1, 0, 0}, 30.0).ok());
    }

    void scaleMultipliesLocalScale()
    {
        AeCompSnapshot s = load();
        const AeTransformEdit edit = aeScaleLayer(layerOf(s, 26), {3.0, 0.5, 1.0});
        QVERIFY(edit.ok());
        QCOMPARE(edit.changes.size(), 1);
        const QList<double> v = edit.changes[0].value;
        QVERIFY(v.size() == 3 && qFuzzyCompare(v[0], 100.0) && qFuzzyCompare(v[1], 50.0) && qFuzzyCompare(v[2], 100.0));
        QVERIFY(aeScaleLayer(layerOf(s, 26), {1.0, 1.0, 1.0}).changes.isEmpty());
    }

    void scaleRefusedOnCamerasAndLights()
    {
        AeCompSnapshot s = load();
        QVERIFY(!aeScaleLayer(layerOf(s, 42), {2.0, 2.0, 2.0}).ok());
        QVERIFY(!aeScaleLayer(layerOf(s, 40), {2.0, 2.0, 2.0}).ok());
    }

    void matchTwoNodeCamera() { checkMatch(42, 0, lookingAt({300, 250, 1800}, {-50, 20, -100}, 12.0, 1800.0)); }
    void matchOneNodeCamera() { checkMatch(41, 0, lookingAt({-900, -200, 600}, {0, 0, 0}, -30.0, 3500.0)); }
    void matchTwoNodeCameraAimedOffAxis()
    {
        // A camera rig whose head turns away from its target: the point of
        // interest stays on the target, X/Y/Z Rotation turns the rest.
        AeCameraPose pose = lookingAt({200, 400, 2200}, {0, 0, 0}, 0.0, 2666.7);
        pose.rotation = (pose.rotation * math::Quat::fromAxisAngleDegrees({0, 1, 0}, 20.0)
                         * math::Quat::fromAxisAngleDegrees({1, 0, 0}, -8.0)).normalized();
        checkMatch(42, 0, pose);
    }
    void matchParentedCamera() { checkMatch(42, 32, lookingAt({500, 100, 1500}, {40, 60, 0}, 5.0, 2200.0)); }
    void matchParentedOneNodeCamera() { checkMatch(41, 32, lookingAt({-400, 300, 1200}, {0, 0, 0}, 0.0, 2666.7)); }
    void matchUnderSquashedParentIsApproximate()
    {
        // Position and the point of interest stay exact; the rotation is the
        // closest AE's Rotation can give (only flagged, not checked).
        AeCompSnapshot s = load();
        layerOf(s, 42).parentId = 24;
        const AeImportResult before = importAeComp(s);
        const AeCameraPose pose = lookingAt({100, 200, 1500}, {0, 0, 0}, 0.0, 2666.7);
        const AeTransformEdit edit = aeMatchCamera(before.scene, before.objectForLayer.value(42), layerOf(s, 42), pose);
        QVERIFY2(edit.ok(), qPrintable(edit.error));
        QVERIFY(edit.approximate);
        apply(s, edit.changes);
        const AeImportResult after = importAeComp(s);
        QVERIFY(near(poseOf(after, 42).anchor, pose.position, 1e-6));
    }
    void matchRefusesOtherLayersAndBadPoses()
    {
        AeCompSnapshot s = load();
        const AeImportResult r = importAeComp(s);
        QVERIFY(!aeMatchCamera(r.scene, r.objectForLayer.value(30), layerOf(s, 30),
                               lookingAt({0, 0, 1000}, {0, 0, 0}, 0, 2666.7)).ok());
        AeCameraPose atEye = lookingAt({0, 0, 1000}, {0, 0, 0}, 0, 2666.7);
        atEye.pointOfInterest = atEye.position;
        QVERIFY(!aeMatchCamera(r.scene, r.objectForLayer.value(42), layerOf(s, 42), atEye).ok());
        AeCameraPose noZoom = lookingAt({0, 0, 1000}, {0, 0, 0}, 0, 0.0);
        QVERIFY(!aeMatchCamera(r.scene, r.objectForLayer.value(42), layerOf(s, 42), noZoom).ok());
    }

    void editGroupIsOneUndoStep()
    {
        AeEditSession edits;
        edits.setBase(load());
        const AeTarget pos{22, AeEditProperty::Position, -1}; // Title, a plain 2D layer
        edits.beginGroup();
        const QString why = edits.setValue(pos, {961, 140, 0});
        QVERIFY2(why.isEmpty(), qPrintable(why));
        QVERIFY(edits.setValue(pos, {962, 140, 0}).isEmpty());
        QVERIFY(edits.setValue({22, AeEditProperty::RotationZ, -1}, {5}).isEmpty());
        QVERIFY(edits.groupChanged());
        edits.endGroup();
        QCOMPARE(edits.editCount(), 2);
        QVERIFY(edits.undo());
        QCOMPARE(edits.editCount(), 0);
        QVERIFY(!edits.canUndo());
    }
};

QTEST_GUILESS_MAIN(TstAeTransformEdits)
#include "tst_aetransformedits.moc"

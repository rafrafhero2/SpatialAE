#include "Scene/SceneData.h"

#include <QtCore/QRandomGenerator>
#include <QtTest/QTest>

using namespace spatialae::scene;
using spatialae::math::Mat4;
using spatialae::math::Quat;
using spatialae::math::Transform;
using spatialae::math::Vec3;

namespace {

#define VERIFY_INTEGRITY(scene)                                                                    \
    do {                                                                                           \
        const QStringList integrityErrors = (scene).validateIntegrity();                           \
        QVERIFY2(integrityErrors.isEmpty(), qPrintable(integrityErrors.join(QStringLiteral("\n")))); \
    } while (false)

ObjectId make(SceneData &scene, const QString &name, ObjectId parent = {},
              ObjectType type = ObjectType::Null)
{
    const CreateResult r = scene.createObject(type, name, parent);
    return r.id;
}

Transform translated(double x, double y, double z)
{
    Transform t;
    t.position = {x, y, z};
    return t;
}

} // namespace

class TestSceneData : public QObject
{
    Q_OBJECT

private slots:
    // --- Creating ------------------------------------------------------------

    void createAssignsStableIncreasingIds()
    {
        SceneData scene;
        const ObjectId a = make(scene, QStringLiteral("A"));
        const ObjectId b = make(scene, QStringLiteral("B"));
        QVERIFY(a.isValid() && b.isValid());
        QVERIFY(b.value > a.value);
        QCOMPARE(scene.objectCount(), 2);
        QCOMPARE(scene.rootObjects(), (QList<ObjectId>{a, b}));
        QCOMPARE(scene.object(a)->name, QStringLiteral("A"));
        VERIFY_INTEGRITY(scene);
    }

    void createEachTypeWithDefaultData()
    {
        SceneData scene;
        const ObjectId null = make(scene, QStringLiteral("Null"), {}, ObjectType::Null);
        const ObjectId layer = make(scene, QStringLiteral("Solid"), {}, ObjectType::Layer);
        const ObjectId model = make(scene, QStringLiteral("Cube"), {}, ObjectType::Model);
        const ObjectId camera = make(scene, QStringLiteral("Camera 1"), {}, ObjectType::Camera);
        const ObjectId light = make(scene, QStringLiteral("Light 1"), {}, ObjectType::Light);

        QVERIFY(std::holds_alternative<std::monostate>(scene.object(null)->data));
        QVERIFY(scene.object(layer)->layer());
        QVERIFY(scene.object(model)->model());
        QVERIFY(scene.object(camera)->camera());
        QVERIFY(scene.object(light)->light());
        QVERIFY(scene.object(camera)->camera()->twoNode);
        QCOMPARE(scene.object(light)->light()->type, LightType::Point);
        for (ObjectId id : {null, layer, model, camera, light}) {
            const SceneObject *o = scene.object(id);
            QVERIFY(o->visible);
            QVERIFY(!o->locked);
            QVERIFY(o->transform == Transform{});
            QCOMPARE(o->sync.status, SyncStatus::Unlinked);
        }
        VERIFY_INTEGRITY(scene);
    }

    void createUnderParentAtIndex()
    {
        SceneData scene;
        const ObjectId parent = make(scene, QStringLiteral("P"));
        const ObjectId c1 = make(scene, QStringLiteral("C1"), parent);
        const ObjectId c2 = make(scene, QStringLiteral("C2"), parent);
        const CreateResult first = scene.createObject(ObjectType::Null, QStringLiteral("C0"), parent, 0);
        QVERIFY(first.ok());
        QCOMPARE(scene.children(parent), (QList<ObjectId>{first.id, c1, c2}));
        QCOMPARE(scene.parentOf(c1), parent);
        QCOMPARE(scene.indexInParent(c2), 2);
        VERIFY_INTEGRITY(scene);
    }

    void createRejectsInvalidInput()
    {
        SceneData scene;
        const ObjectId p = make(scene, QStringLiteral("P"));
        const quint64 revision = scene.revision();

        QCOMPARE(scene.createObject(ObjectType::Null, {}, ObjectId(999)).error, SceneError::InvalidParent);
        QCOMPARE(scene.createObject(ObjectType::Null, {}, p, 5).error, SceneError::InvalidIndex);
        QCOMPARE(scene.createObject(ObjectType::Null, {}, {}, -2).error, SceneError::InvalidIndex);
        QCOMPARE(scene.createObject(static_cast<ObjectType>(42), {}).error, SceneError::InvalidValue);
        QVERIFY(!scene.createObject(ObjectType::Null, {}, ObjectId(999)).id.isValid());

        QCOMPARE(scene.objectCount(), 1);
        QCOMPARE(scene.revision(), revision);
        VERIFY_INTEGRITY(scene);
    }

    void namesAreNotIdentity()
    {
        SceneData scene;
        const ObjectId a = make(scene, QStringLiteral("Same"));
        const ObjectId b = make(scene, QStringLiteral("Same"));
        QVERIFY(a != b);
        QCOMPARE(scene.setName(a, QStringLiteral("Renamed")), SceneError::None);
        QCOMPARE(scene.object(a)->id, a);
        QCOMPARE(scene.object(b)->name, QStringLiteral("Same"));
    }

    // --- Deleting ------------------------------------------------------------

    void deleteWithDescendants()
    {
        SceneData scene;
        const ObjectId root = make(scene, QStringLiteral("Root"));
        const ObjectId keep = make(scene, QStringLiteral("Keep"));
        const ObjectId child = make(scene, QStringLiteral("Child"), root);
        const ObjectId grandchild = make(scene, QStringLiteral("Grandchild"), child);

        QVERIFY(scene.removeObject(root).ok());
        QCOMPARE(scene.objectCount(), 1);
        for (ObjectId gone : {root, child, grandchild}) {
            QVERIFY(!scene.contains(gone));
            QVERIFY(scene.object(gone) == nullptr);
        }
        QCOMPARE(scene.rootObjects(), QList<ObjectId>{keep});
        VERIFY_INTEGRITY(scene);
    }

    void deleteKeepChildrenPreservesWorldTransformAndOrder()
    {
        SceneData scene;
        const ObjectId top = make(scene, QStringLiteral("Top"));
        const ObjectId before = make(scene, QStringLiteral("Before"), top);
        const ObjectId middle = make(scene, QStringLiteral("Middle"), top);
        const ObjectId after = make(scene, QStringLiteral("After"), top);
        const ObjectId c1 = make(scene, QStringLiteral("C1"), middle);
        const ObjectId c2 = make(scene, QStringLiteral("C2"), middle);

        Transform mt = translated(100, 0, 0);
        mt.rotation = Quat::fromAxisAngleDegrees({0, 1, 0}, 30);
        mt.scale = {2, 2, 2};
        QCOMPARE(scene.setLocalTransform(middle, mt), SceneError::None);
        QCOMPARE(scene.setLocalTransform(c1, translated(5, 0, 0)), SceneError::None);
        QCOMPARE(scene.setLocalTransform(c2, translated(0, 7, 0)), SceneError::None);
        const Mat4 w1 = *scene.worldMatrix(c1);
        const Mat4 w2 = *scene.worldMatrix(c2);

        QVERIFY(scene.removeObject(middle, RemoveMode::KeepChildren).ok());
        QVERIFY(!scene.contains(middle));
        QCOMPARE(scene.children(top), (QList<ObjectId>{before, c1, c2, after}));
        QVERIFY(fuzzyEqual(*scene.worldMatrix(c1), w1, 1e-9));
        QVERIFY(fuzzyEqual(*scene.worldMatrix(c2), w2, 1e-9));
        VERIFY_INTEGRITY(scene);
    }

    void deleteKeepChildrenRefusesShear()
    {
        SceneData scene;
        const ObjectId parent = make(scene, QStringLiteral("Stretched"));
        const ObjectId child = make(scene, QStringLiteral("Rotated"), parent);
        Transform pt;
        pt.scale = {3, 1, 1};
        Transform ct;
        ct.rotation = Quat::fromAxisAngleDegrees({0, 0, 1}, 30);
        scene.setLocalTransform(parent, pt);
        scene.setLocalTransform(child, ct);
        const quint64 revision = scene.revision();

        QCOMPARE(scene.removeObject(parent, RemoveMode::KeepChildren).error, SceneError::NotRepresentable);
        QVERIFY(scene.contains(parent));
        QCOMPARE(scene.parentOf(child), parent);
        QCOMPARE(scene.revision(), revision);
        VERIFY_INTEGRITY(scene);
    }

    void deletedIdsAreNeverReused()
    {
        SceneData scene;
        const ObjectId a = make(scene, QStringLiteral("A"));
        QVERIFY(scene.removeObject(a).ok());
        const ObjectId b = make(scene, QStringLiteral("B"));
        QVERIFY(b != a);
        QVERIFY(!scene.contains(a));
        scene.clear();
        const ObjectId c = make(scene, QStringLiteral("C"));
        QVERIFY(c.value > b.value);
    }

    void deleteRemovesFromSelection()
    {
        SceneData scene;
        const ObjectId a = make(scene, QStringLiteral("A"));
        const ObjectId b = make(scene, QStringLiteral("B"), a);
        const ObjectId c = make(scene, QStringLiteral("C"));
        QCOMPARE(scene.select({a, b, c}), SceneError::None);
        QVERIFY(scene.removeObject(a).ok());
        QCOMPARE(scene.selection(), QList<ObjectId>{c});
        VERIFY_INTEGRITY(scene);
    }

    // --- Parenting -----------------------------------------------------------

    void parentKeepsWorldTransform()
    {
        SceneData scene;
        const ObjectId parent = make(scene, QStringLiteral("Parent"));
        const ObjectId child = make(scene, QStringLiteral("Child"));
        Transform pt = translated(100, 50, -20);
        pt.rotation = Quat::fromAxisAngleDegrees({1, 1, 0}, 60);
        pt.scale = {2, 2, 2};
        Transform ct = translated(10, 20, 30);
        ct.rotation = Quat::fromAxisAngleDegrees({0, 0, 1}, 15);
        ct.pivot = {5, 5, 0};
        scene.setLocalTransform(parent, pt);
        scene.setLocalTransform(child, ct);
        const Mat4 worldBefore = *scene.worldMatrix(child);

        const EditResult r = scene.setParent(child, parent);
        QVERIFY(r.ok());
        QVERIFY(r.exact);
        QCOMPARE(scene.parentOf(child), parent);
        QCOMPARE(scene.children(parent), QList<ObjectId>{child});
        QCOMPARE(scene.rootObjects(), QList<ObjectId>{parent});
        QVERIFY(fuzzyEqual(*scene.worldMatrix(child), worldBefore, 1e-9));
        // Pivot is preserved; local transform changed.
        QVERIFY(fuzzyEqual(scene.object(child)->transform.pivot, ct.pivot));
        QVERIFY(!fuzzyEqual(scene.object(child)->transform.position, ct.position));
        VERIFY_INTEGRITY(scene);
    }

    void parentKeepLocalTransformMovesInWorld()
    {
        SceneData scene;
        const ObjectId parent = make(scene, QStringLiteral("Parent"));
        const ObjectId child = make(scene, QStringLiteral("Child"));
        scene.setLocalTransform(parent, translated(100, 0, 0));
        scene.setLocalTransform(child, translated(1, 2, 3));

        QVERIFY(scene.setParent(child, parent, -1, ParentMode::KeepLocalTransform).ok());
        QVERIFY(fuzzyEqual(scene.object(child)->transform.position, Vec3(1, 2, 3)));
        QVERIFY(fuzzyEqual(scene.worldMatrix(child)->translationPart(), Vec3(101, 2, 3)));
    }

    void unparentKeepsWorldTransform()
    {
        SceneData scene;
        const ObjectId parent = make(scene, QStringLiteral("Parent"));
        const ObjectId child = make(scene, QStringLiteral("Child"), parent);
        Transform pt = translated(0, 10, 0);
        pt.rotation = Quat::fromAxisAngleDegrees({0, 1, 0}, 90);
        scene.setLocalTransform(parent, pt);
        scene.setLocalTransform(child, translated(1, 0, 0));
        const Mat4 worldBefore = *scene.worldMatrix(child);

        QVERIFY(scene.setParent(child, ObjectId{}).ok());
        QVERIFY(!scene.parentOf(child).isValid());
        QCOMPARE(scene.rootObjects(), (QList<ObjectId>{parent, child}));
        QVERIFY(scene.children(parent).isEmpty());
        QVERIFY(fuzzyEqual(*scene.worldMatrix(child), worldBefore, 1e-9));
        // +X rotated 90 degrees about +Y points to -Z.
        QVERIFY(fuzzyEqual(scene.object(child)->transform.position, Vec3(0, 10, -1)));
        VERIFY_INTEGRITY(scene);
    }

    void parentUnderShearingParentNeedsApproximationConsent()
    {
        SceneData scene;
        const ObjectId parent = make(scene, QStringLiteral("Stretched"));
        const ObjectId child = make(scene, QStringLiteral("Rotated"));
        Transform pt;
        pt.scale = {3, 1, 1};
        Transform ct;
        ct.rotation = Quat::fromAxisAngleDegrees({0, 0, 1}, 30);
        scene.setLocalTransform(parent, pt);
        scene.setLocalTransform(child, ct);
        const quint64 revision = scene.revision();

        QCOMPARE(scene.setParent(child, parent).error, SceneError::NotRepresentable);
        QVERIFY(!scene.parentOf(child).isValid());
        QCOMPARE(scene.revision(), revision);

        const EditResult r = scene.setParent(child, parent, -1, ParentMode::KeepWorldTransformApproximate);
        QVERIFY(r.ok());
        QVERIFY(!r.exact);
        QCOMPARE(scene.parentOf(child), parent);
        VERIFY_INTEGRITY(scene);
    }

    void parentUnderZeroScaleParentIsRejected()
    {
        SceneData scene;
        const ObjectId parent = make(scene, QStringLiteral("Flat"));
        const ObjectId child = make(scene, QStringLiteral("Child"));
        Transform pt;
        pt.scale = {1, 0, 1};
        scene.setLocalTransform(parent, pt);
        QCOMPARE(scene.setParent(child, parent).error, SceneError::SingularTransform);
        QVERIFY(scene.setParent(child, parent, -1, ParentMode::KeepLocalTransform).ok());
    }

    void worldMatrixFollowsParentChain()
    {
        SceneData scene;
        const ObjectId a = make(scene, QStringLiteral("A"));
        const ObjectId b = make(scene, QStringLiteral("B"), a);
        const ObjectId c = make(scene, QStringLiteral("C"), b);
        Transform at = translated(100, 0, 0);
        at.rotation = Quat::fromAxisAngleDegrees({0, 0, 1}, 90);
        scene.setLocalTransform(a, at);
        scene.setLocalTransform(b, translated(10, 0, 0));
        Transform ctf = translated(0, 5, 0);
        ctf.scale = {2, 2, 2};
        scene.setLocalTransform(c, ctf);
        QVERIFY(fuzzyEqual(scene.worldMatrix(b)->translationPart(), Vec3(100, 10, 0)));
        QVERIFY(fuzzyEqual(scene.worldMatrix(c)->translationPart(), Vec3(95, 10, 0)));
        QVERIFY(fuzzyEqual(*scene.worldMatrix(c),
                           *scene.localMatrix(a) * *scene.localMatrix(b) * *scene.localMatrix(c)));
        QVERIFY(fuzzyEqual(*scene.parentWorldMatrix(c), *scene.worldMatrix(b)));
    }

    void setWorldMatrixRoundTrip()
    {
        SceneData scene;
        const ObjectId parent = make(scene, QStringLiteral("Parent"));
        const ObjectId child = make(scene, QStringLiteral("Child"), parent);
        Transform pt = translated(5, 5, 5);
        pt.rotation = Quat::fromAxisAngleDegrees({1, 0, 0}, 45);
        scene.setLocalTransform(parent, pt);
        Transform target = translated(-3, 4, 12);
        target.rotation = Quat::fromAxisAngleDegrees({0, 1, 0}, -20);
        const Mat4 world = target.toMatrix();

        const EditResult r = scene.setWorldMatrix(child, world);
        QVERIFY(r.ok() && r.exact);
        QVERIFY(fuzzyEqual(*scene.worldMatrix(child), world, 1e-9));
    }

    // --- Reordering ----------------------------------------------------------

    void reorderSiblings()
    {
        SceneData scene;
        const ObjectId p = make(scene, QStringLiteral("P"));
        const ObjectId a = make(scene, QStringLiteral("A"), p);
        const ObjectId b = make(scene, QStringLiteral("B"), p);
        const ObjectId c = make(scene, QStringLiteral("C"), p);

        QCOMPARE(scene.reorder(c, 0), SceneError::None);
        QCOMPARE(scene.children(p), (QList<ObjectId>{c, a, b}));
        QCOMPARE(scene.reorder(c, 2), SceneError::None);
        QCOMPARE(scene.children(p), (QList<ObjectId>{a, b, c}));
        QCOMPARE(scene.reorder(a, 1), SceneError::None);
        QCOMPARE(scene.children(p), (QList<ObjectId>{b, a, c}));
        VERIFY_INTEGRITY(scene);
    }

    void reorderTopLevel()
    {
        SceneData scene;
        const ObjectId a = make(scene, QStringLiteral("A"));
        const ObjectId b = make(scene, QStringLiteral("B"));
        QCOMPARE(scene.reorder(b, 0), SceneError::None);
        QCOMPARE(scene.rootObjects(), (QList<ObjectId>{b, a}));
    }

    void reorderRejectsBadIndex()
    {
        SceneData scene;
        const ObjectId a = make(scene, QStringLiteral("A"));
        make(scene, QStringLiteral("B"));
        QCOMPARE(scene.reorder(a, 2), SceneError::InvalidIndex);
        QCOMPARE(scene.reorder(a, -1), SceneError::InvalidIndex);
        QCOMPARE(scene.indexInParent(a), 0);
    }

    void setParentWithIndexReorders()
    {
        SceneData scene;
        const ObjectId p = make(scene, QStringLiteral("P"));
        const ObjectId a = make(scene, QStringLiteral("A"), p);
        const ObjectId b = make(scene, QStringLiteral("B"), p);
        const ObjectId x = make(scene, QStringLiteral("X"));

        QVERIFY(scene.setParent(x, p, 1).ok());
        QCOMPARE(scene.children(p), (QList<ObjectId>{a, x, b}));
        // Same parent: index counts siblings after taking the object out.
        QVERIFY(scene.setParent(a, p, 2).ok());
        QCOMPARE(scene.children(p), (QList<ObjectId>{x, b, a}));
        QCOMPARE(scene.setParent(a, p, 3).error, SceneError::InvalidIndex);
        VERIFY_INTEGRITY(scene);
    }

    // --- Circular parenting --------------------------------------------------

    void circularParentingIsPrevented()
    {
        SceneData scene;
        const ObjectId a = make(scene, QStringLiteral("A"));
        const ObjectId b = make(scene, QStringLiteral("B"), a);
        const ObjectId c = make(scene, QStringLiteral("C"), b);
        const ObjectId d = make(scene, QStringLiteral("D"), c);
        const quint64 revision = scene.revision();

        QCOMPARE(scene.setParent(a, a).error, SceneError::CircularParenting);
        QCOMPARE(scene.setParent(a, b).error, SceneError::CircularParenting);
        QCOMPARE(scene.setParent(a, d).error, SceneError::CircularParenting);
        QCOMPARE(scene.setParent(b, d).error, SceneError::CircularParenting);
        QCOMPARE(scene.setParent(c, c, -1, ParentMode::KeepLocalTransform).error,
                 SceneError::CircularParenting);

        QCOMPARE(scene.revision(), revision);
        QCOMPARE(scene.parentOf(a), ObjectId{});
        QCOMPARE(scene.parentOf(b), a);
        QCOMPARE(scene.descendants(a), (QList<ObjectId>{b, c, d}));
        QVERIFY(scene.isAncestor(a, d));
        QVERIFY(!scene.isAncestor(d, a));
        // Moving a descendant upwards is fine.
        QVERIFY(scene.setParent(d, a).ok());
        VERIFY_INTEGRITY(scene);
    }

    // --- Invalid references --------------------------------------------------

    void invalidReferencesAreRejectedWithoutChanges()
    {
        SceneData scene;
        const ObjectId live = make(scene, QStringLiteral("Live"));
        const ObjectId deleted = make(scene, QStringLiteral("Deleted"));
        QVERIFY(scene.removeObject(deleted).ok());
        scene.takeChanges();
        const quint64 revision = scene.revision();
        const QByteArray before = QByteArray::number(scene.objectCount());

        for (ObjectId bad : {ObjectId{}, deleted, ObjectId(12345)}) {
            QCOMPARE(scene.removeObject(bad).error, SceneError::InvalidId);
            QCOMPARE(scene.setParent(bad, live).error, SceneError::InvalidId);
            QCOMPARE(scene.reorder(bad, 0), SceneError::InvalidId);
            QCOMPARE(scene.setName(bad, QStringLiteral("x")), SceneError::InvalidId);
            QCOMPARE(scene.setVisible(bad, false), SceneError::InvalidId);
            QCOMPARE(scene.setLocked(bad, true), SceneError::InvalidId);
            QCOMPARE(scene.setLocalTransform(bad, Transform{}), SceneError::InvalidId);
            QCOMPARE(scene.setWorldMatrix(bad, Mat4{}).error, SceneError::InvalidId);
            QCOMPARE(scene.setData(bad, CameraData{}), SceneError::InvalidId);
            QCOMPARE(scene.setAnimation(bad, {}), SceneError::InvalidId);
            QCOMPARE(scene.setSyncInfo(bad, {}), SceneError::InvalidId);
            QCOMPARE(scene.select({live, bad}), SceneError::InvalidId);
            QVERIFY(!scene.localMatrix(bad).has_value());
            QVERIFY(!scene.worldMatrix(bad).has_value());
            QVERIFY(scene.object(bad) == nullptr);
            QCOMPARE(scene.indexInParent(bad), -1);
            QVERIFY(!scene.isAncestor(bad, live));
            QVERIFY(scene.descendants(bad).isEmpty());
            if (bad.isValid()) {
                QVERIFY(scene.children(bad).isEmpty());
                QCOMPARE(scene.setParent(live, bad).error, SceneError::InvalidParent);
                QCOMPARE(scene.createObject(ObjectType::Null, {}, bad).error, SceneError::InvalidParent);
            }
        }
        QCOMPARE(scene.revision(), revision);
        QVERIFY(scene.pendingChanges().isEmpty());
        QVERIFY(scene.selection().isEmpty());
        QCOMPARE(QByteArray::number(scene.objectCount()), before);
        VERIFY_INTEGRITY(scene);
    }

    void invalidValuesAreRejected()
    {
        SceneData scene;
        const ObjectId camera = make(scene, QStringLiteral("Cam"), {}, ObjectType::Camera);
        const quint64 revision = scene.revision();

        Transform nan;
        nan.position.y = std::numeric_limits<double>::quiet_NaN();
        QCOMPARE(scene.setLocalTransform(camera, nan), SceneError::InvalidValue);
        Transform zeroRotation;
        zeroRotation.rotation = {0, 0, 0, 0};
        QCOMPARE(scene.setLocalTransform(camera, zeroRotation), SceneError::InvalidValue);

        CameraData badZoom;
        badZoom.zoom = -1.0;
        QCOMPARE(scene.setData(camera, badZoom), SceneError::InvalidValue);
        QCOMPARE(scene.setData(camera, LightData{}), SceneError::TypeMismatch);

        SyncInfo linkedWithoutHost;
        linkedWithoutHost.status = SyncStatus::Linked;
        QCOMPARE(scene.setSyncInfo(camera, linkedWithoutHost), SceneError::InvalidValue);

        SceneSettings settings;
        settings.frameRate = 0.0;
        QCOMPARE(scene.setSettings(settings), SceneError::InvalidValue);

        QCOMPARE(scene.revision(), revision);
        VERIFY_INTEGRITY(scene);
    }

    // --- State ---------------------------------------------------------------

    void visibilityAndLock()
    {
        SceneData scene;
        const ObjectId a = make(scene, QStringLiteral("A"));
        QCOMPARE(scene.setVisible(a, false), SceneError::None);
        QCOMPARE(scene.setLocked(a, true), SceneError::None);
        QVERIFY(!scene.object(a)->visible);
        QVERIFY(scene.object(a)->locked);
        // Lock is state for editing tools; the model itself still accepts
        // writes (host sync must be able to update locked AE layers).
        QCOMPARE(scene.setLocalTransform(a, translated(1, 0, 0)), SceneError::None);
    }

    void twoDimensionalObjects()
    {
        SceneData scene;
        const ObjectId layer = scene.createObject(ObjectType::Layer, QStringLiteral("2D solid")).id;
        const ObjectId camera = scene.createObject(ObjectType::Camera, QStringLiteral("Camera")).id;
        QVERIFY(scene.object(layer)->is3D); // new objects are 3D
        scene.takeChanges();
        QCOMPARE(scene.setIs3D(layer, false), SceneError::None);
        QVERIFY(!scene.object(layer)->is3D);
        QCOMPARE(scene.pendingChanges().changed.value(layer), ChangeFlags(ChangeFlag::Dimension));
        // Cameras, lights and models exist only in 3D.
        QCOMPARE(scene.setIs3D(camera, false), SceneError::TypeMismatch);
        QVERIFY(scene.object(camera)->is3D);
        QCOMPARE(scene.setIs3D(ObjectId(999), false), SceneError::InvalidId);
        QVERIFY(scene.validateIntegrity().isEmpty());
    }

    void selectionModes()
    {
        SceneData scene;
        const ObjectId a = make(scene, QStringLiteral("A"));
        const ObjectId b = make(scene, QStringLiteral("B"));
        const ObjectId c = make(scene, QStringLiteral("C"));

        QCOMPARE(scene.select({a}), SceneError::None);
        QCOMPARE(scene.primarySelection(), a);
        QCOMPARE(scene.select({b, c}, SelectionMode::Add), SceneError::None);
        QCOMPARE(scene.selection(), (QList<ObjectId>{a, b, c}));
        QCOMPARE(scene.primarySelection(), c);
        QCOMPARE(scene.select({a}, SelectionMode::Add), SceneError::None); // becomes primary
        QCOMPARE(scene.selection(), (QList<ObjectId>{b, c, a}));
        QCOMPARE(scene.select({b, a}, SelectionMode::Toggle), SceneError::None);
        QCOMPARE(scene.selection(), QList<ObjectId>{c});
        QCOMPARE(scene.select({c}, SelectionMode::Remove), SceneError::None);
        QVERIFY(scene.selection().isEmpty());
        QVERIFY(!scene.primarySelection().isValid());
        QCOMPARE(scene.select({a, a, b}), SceneError::None);
        QCOMPARE(scene.selection(), (QList<ObjectId>{a, b}));
        scene.clearSelection();
        QVERIFY(!scene.isSelected(a));
        VERIFY_INTEGRITY(scene);
    }

    void changeSetTracksEdits()
    {
        SceneData scene;
        const ObjectId a = make(scene, QStringLiteral("A"));
        const ObjectId b = make(scene, QStringLiteral("B"));
        ChangeSet first = scene.takeChanges();
        QCOMPARE(first.added, (QSet<ObjectId>{a, b}));
        QVERIFY(first.changed.isEmpty());
        QVERIFY(scene.pendingChanges().isEmpty());

        scene.setName(a, QStringLiteral("A2"));
        scene.setLocalTransform(a, translated(1, 0, 0));
        scene.setParent(b, a);
        const ObjectId temp = make(scene, QStringLiteral("Temp"));
        scene.setName(temp, QStringLiteral("Temp2"));
        scene.removeObject(temp);
        scene.select({a});
        ChangeSet second = scene.takeChanges();
        QVERIFY(second.added.isEmpty());   // created and deleted: not reported
        QVERIFY(second.removed.isEmpty());
        QCOMPARE(second.changed.value(a), ChangeFlags(ChangeFlag::Name | ChangeFlag::Transform));
        QVERIFY(second.changed.value(b).testFlag(ChangeFlag::Hierarchy));
        QVERIFY(!second.changed.contains(temp));
        QVERIFY(second.selectionChanged);

        scene.removeObject(a);
        ChangeSet third = scene.takeChanges();
        QCOMPARE(third.removed, (QSet<ObjectId>{a, b}));
        QVERIFY(third.changed.isEmpty());

        scene.clear();
        QVERIFY(scene.takeChanges().reset);
    }

    void unchangedValuesDoNotCountAsEdits()
    {
        SceneData scene;
        const ObjectId a = make(scene, QStringLiteral("A"));
        scene.takeChanges();
        const quint64 revision = scene.revision();
        scene.setName(a, QStringLiteral("A"));
        scene.setVisible(a, true);
        scene.setLocalTransform(a, Transform{});
        QVERIFY(scene.setParent(a, ObjectId{}).ok());
        QCOMPARE(scene.revision(), revision);
        QVERIFY(scene.pendingChanges().isEmpty());
    }

    void syncRevisionTracksLocalEdits()
    {
        SceneData scene;
        const ObjectId a = make(scene, QStringLiteral("Layer"), {}, ObjectType::Layer);
        SyncInfo sync;
        sync.status = SyncStatus::Linked;
        sync.hostLayerId = 7;
        sync.hostRevision = 0xFFFF'FFFF'FFFF'FFF0ull;
        sync.syncedRevision = scene.object(a)->revision;
        sync.preservedHostData = {{QStringLiteral("blendingMode"), QStringLiteral("screen")}};
        QCOMPARE(scene.setSyncInfo(a, sync), SceneError::None);
        // Recording the sync is not a local edit.
        QVERIFY(!scene.object(a)->hasUnsyncedChanges());
        QCOMPARE(scene.object(a)->sync.preservedHostData.value(QStringLiteral("blendingMode")).toString(),
                 QStringLiteral("screen"));

        scene.setLocalTransform(a, translated(1, 2, 3));
        QVERIFY(scene.object(a)->hasUnsyncedChanges());
    }

    void animationContainerValidation()
    {
        SceneData scene;
        const ObjectId a = make(scene, QStringLiteral("A"));
        spatialae::anim::Channel position;
        position.property = QString(spatialae::anim::property::kPosition);
        position.dimensions = 3;
        position.kind = spatialae::anim::ChannelKind::Spatial;
        spatialae::anim::Keyframe k0;
        k0.time = 0.0;
        k0.value = spatialae::anim::Value::vec3({0, 0, 0});
        spatialae::anim::Keyframe k1 = k0;
        k1.time = 1.0;
        k1.value = spatialae::anim::Value::vec3({100, 0, 0});
        k1.inInterpolation = spatialae::anim::Interpolation::Hold;
        position.keyframes = {k0, k1};

        spatialae::anim::AnimationContainer container;
        QVERIFY(container.setChannel(position));
        QCOMPARE(scene.setAnimation(a, container), SceneError::None);
        QCOMPARE(scene.object(a)->animation.channel(spatialae::anim::property::kPosition)->keyframes.size(), 2);

        spatialae::anim::Channel unordered = position;
        std::swap(unordered.keyframes[0], unordered.keyframes[1]);
        QString error;
        QVERIFY(!container.setChannel(unordered, &error));
        QVERIFY(error.contains(QStringLiteral("strictly increasing")));

        spatialae::anim::Channel wrongDims = position;
        wrongDims.keyframes[0].value = spatialae::anim::Value::scalar(1.0);
        QVERIFY(!spatialae::anim::validateChannel(wrongDims).isEmpty());

        spatialae::anim::Channel separated;
        separated.property = QString(spatialae::anim::property::kPosition);
        separated.dimensions = 3;
        separated.separated = true;
        separated.separatedKeyframes = {{}, {}, {}};
        QVERIFY(spatialae::anim::validateChannel(separated).isEmpty());
        separated.separatedKeyframes.removeLast();
        QVERIFY(!spatialae::anim::validateChannel(separated).isEmpty());
    }

    // Random operations, including many that must fail, never break the
    // hierarchy invariants.
    void randomOperationsKeepIntegrity()
    {
        SceneData scene;
        QRandomGenerator rng(20261219);
        QList<ObjectId> known; // includes deleted ids on purpose
        for (int step = 0; step < 4000; ++step) {
            const ObjectId pick = known.isEmpty() ? ObjectId{} : known.at(rng.bounded(known.size()));
            const ObjectId other = known.isEmpty() || rng.bounded(5) == 0
                                       ? ObjectId{}
                                       : known.at(rng.bounded(known.size()));
            switch (rng.bounded(7)) {
            case 0:
            case 1: {
                const CreateResult r = scene.createObject(
                    static_cast<ObjectType>(rng.bounded(5)), QStringLiteral("o%1").arg(step), other,
                    static_cast<int>(rng.bounded(4)) - 1);
                if (r.ok())
                    known.append(r.id);
                break;
            }
            case 2:
                scene.setParent(pick, other, static_cast<int>(rng.bounded(4)) - 1,
                                static_cast<ParentMode>(rng.bounded(3)));
                break;
            case 3:
                scene.reorder(pick, static_cast<int>(rng.bounded(5)));
                break;
            case 4: {
                Transform t = translated(rng.bounded(200.0) - 100, rng.bounded(200.0) - 100, 0);
                t.rotation = Quat::fromAxisAngleDegrees({0, 0, 1}, rng.bounded(360.0));
                t.scale = {0.5 + rng.bounded(2.0), 0.5 + rng.bounded(2.0), 1};
                scene.setLocalTransform(pick, t);
                break;
            }
            case 5:
                if (rng.bounded(4) == 0)
                    scene.removeObject(pick, static_cast<RemoveMode>(rng.bounded(2)));
                break;
            case 6:
                scene.select({pick}, static_cast<SelectionMode>(rng.bounded(4)));
                break;
            }
            if (step % 100 == 0)
                VERIFY_INTEGRITY(scene);
        }
        VERIFY_INTEGRITY(scene);
        QVERIFY(scene.objectCount() > 10);
    }
};

QTEST_APPLESS_MAIN(TestSceneData)
#include "tst_scenedata.moc"

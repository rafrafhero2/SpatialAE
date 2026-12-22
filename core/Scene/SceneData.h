#pragma once

#include "Math/Mat4.h"
#include "Math/Transform.h"
#include "Scene/ChangeSet.h"
#include "Scene/ObjectId.h"
#include "Scene/SceneObject.h"
#include "Scene/SceneTypes.h"

#include <QtCore/QList>
#include <QtCore/QString>
#include <QtCore/QStringList>

#include <optional>
#include <unordered_map>

namespace spatialae::scene {

enum class SceneError {
    None,
    InvalidId,         // id is 0, unknown, or was deleted
    InvalidParent,     // parent id is unknown or was deleted
    CircularParenting, // the new parent is the object itself or one of its descendants
    InvalidIndex,      // sibling index out of range
    InvalidValue,      // non-finite or out-of-range value
    TypeMismatch,      // data does not belong to the object's type
    NotRepresentable,  // keeping the world transform needs shear (see ParentMode)
    SingularTransform, // a parent's world matrix cannot be inverted (zero scale)
};

QString sceneErrorName(SceneError error);

// How setParent / removeObject treat the moved object's transform.
enum class ParentMode {
    // The local transform values stay as they are; the object moves in world
    // space if the new parent's world transform differs.
    KeepLocalTransform,
    // The object stays where it is in world space; its local transform is
    // recomputed. Fails with NotRepresentable when that would need shear
    // (rotated child under a non-uniformly scaled parent), leaving the scene
    // unchanged, so the UI can explain the limitation before committing.
    KeepWorldTransform,
    // Like KeepWorldTransform, but accepts the closest position/rotation/scale
    // when the exact result needs shear. EditResult::exact reports it.
    KeepWorldTransformApproximate,
};

enum class RemoveMode {
    WithDescendants, // delete the object and its whole subtree
    // Children move to the deleted object's parent, at its position, keeping
    // their world transform exactly. Fails with NotRepresentable (and changes
    // nothing) if a child would need shear to stay in place.
    KeepChildren,
};

enum class SelectionMode {
    Replace,
    Add,
    Remove,
    Toggle,
};

struct EditResult
{
    SceneError error = SceneError::None;
    // False when a world transform was kept only approximately
    // (ParentMode::KeepWorldTransformApproximate with a sheared result).
    bool exact = true;
    [[nodiscard]] bool ok() const { return error == SceneError::None; }
};

struct CreateResult
{
    ObjectId id;
    SceneError error = SceneError::None;
    [[nodiscard]] bool ok() const { return error == SceneError::None; }
};

// The authoritative scene inside SpatialAe.
//
// Pure data and rules, no UI: depends on Qt Core only (strings, JSON) and is
// fully usable without QML, the renderer or After Effects.
//
// Guarantees:
// - Object ids are stable and never reused (see ObjectId).
// - The hierarchy is always a forest: every parent exists, child lists and
//   parent links agree, and there are no cycles. Every mutating call
//   validates first and changes nothing when it fails.
// - Transforms are stored local to the parent; world matrices are derived.
// - Each change bumps the scene revision and the object's revision and is
//   recorded in the pending ChangeSet.
//
// Not thread safe: use from one thread (the owner of the document).
// Pointers returned by object() stay valid until that object is removed or
// the scene is cleared or replaced.
class SceneData
{
public:
    SceneData() = default;

    // --- Scene ---------------------------------------------------------------
    [[nodiscard]] const SceneSettings &settings() const { return m_settings; }
    SceneError setSettings(const SceneSettings &settings);
    // Removes every object. The id counter keeps counting, so old ids stay invalid.
    void clear();
    // Incremented by every successful change.
    [[nodiscard]] quint64 revision() const { return m_revision; }
    // The id the next created object will get.
    [[nodiscard]] quint64 nextIdValue() const { return m_nextId; }

    // --- Queries -------------------------------------------------------------
    [[nodiscard]] qsizetype objectCount() const { return static_cast<qsizetype>(m_objects.size()); }
    [[nodiscard]] bool contains(ObjectId id) const;
    // nullptr when the id is unknown.
    [[nodiscard]] const SceneObject *object(ObjectId id) const;
    // Top-level objects, in order.
    [[nodiscard]] const QList<ObjectId> &rootObjects() const { return m_roots; }
    // Children of `parent`, or the top-level objects for an invalid id.
    // Empty for an unknown id.
    [[nodiscard]] QList<ObjectId> children(ObjectId parent) const;
    [[nodiscard]] ObjectId parentOf(ObjectId id) const;
    // Position among its siblings, -1 for an unknown id.
    [[nodiscard]] int indexInParent(ObjectId id) const;
    // True when `ancestor` is a (transitive) parent of `id`.
    [[nodiscard]] bool isAncestor(ObjectId ancestor, ObjectId id) const;
    // Every object below `id`, depth first, in child order.
    [[nodiscard]] QList<ObjectId> descendants(ObjectId id) const;
    // Every object, depth first from the roots, in child order.
    [[nodiscard]] QList<ObjectId> depthFirstOrder() const;

    // --- Transforms ----------------------------------------------------------
    [[nodiscard]] std::optional<math::Mat4> localMatrix(ObjectId id) const;
    // parentWorld * local, recursively. Identity parent for top-level objects.
    [[nodiscard]] std::optional<math::Mat4> worldMatrix(ObjectId id) const;
    [[nodiscard]] std::optional<math::Mat4> parentWorldMatrix(ObjectId id) const;

    // --- Creating and deleting ----------------------------------------------
    // `index` is the position among the new siblings; -1 appends.
    CreateResult createObject(ObjectType type, const QString &name, ObjectId parent = {},
                              int index = -1);
    EditResult removeObject(ObjectId id, RemoveMode mode = RemoveMode::WithDescendants);

    // --- Hierarchy -----------------------------------------------------------
    // Moves `id` under `newParent` (invalid id = top level). `index` is the
    // position in the new sibling list after `id` is taken out; -1 appends.
    EditResult setParent(ObjectId id, ObjectId newParent, int index = -1,
                         ParentMode mode = ParentMode::KeepWorldTransform);
    // Moves `id` to `newIndex` among its current siblings.
    SceneError reorder(ObjectId id, int newIndex);

    // --- Properties ----------------------------------------------------------
    SceneError setName(ObjectId id, const QString &name);
    SceneError setVisible(ObjectId id, bool visible);
    // Lock is stored state for editing tools; SceneData itself does not block
    // writes to locked objects (host sync must still update them).
    SceneError setLocked(ObjectId id, bool locked);
    // TypeMismatch when making a camera, light or model 2D.
    SceneError setIs3D(ObjectId id, bool is3D);
    SceneError setLocalTransform(ObjectId id, const math::Transform &transform);
    // Sets the local transform so the world matrix becomes `world`, keeping
    // the object's pivot. Same exactness rules as ParentMode::KeepWorldTransform*.
    EditResult setWorldMatrix(ObjectId id, const math::Mat4 &world, bool allowApproximation = false);
    // `data` must be the alternative for the object's type.
    SceneError setData(ObjectId id, const ObjectData &data);
    SceneError setAnimation(ObjectId id, const anim::AnimationContainer &animation);
    SceneError setSyncInfo(ObjectId id, const SyncInfo &sync);

    // --- Selection -----------------------------------------------------------
    // Ordered; the last entry is the primary (most recently selected) object.
    [[nodiscard]] const QList<ObjectId> &selection() const { return m_selection; }
    [[nodiscard]] ObjectId primarySelection() const;
    [[nodiscard]] bool isSelected(ObjectId id) const;
    // Fails with InvalidId (changing nothing) if any id is unknown.
    SceneError select(const QList<ObjectId> &ids, SelectionMode mode = SelectionMode::Replace);
    void clearSelection();

    // --- Change tracking -----------------------------------------------------
    [[nodiscard]] const ChangeSet &pendingChanges() const { return m_changes; }
    // Returns the changes since the last call and starts a new change set.
    ChangeSet takeChanges();

    // --- Integrity -----------------------------------------------------------
    // Full consistency check of the invariants above. Empty when consistent.
    // Used after deserialization and by tests.
    [[nodiscard]] QStringList validateIntegrity() const;

private:
    friend class SceneSerializer;

    SceneObject *mutableObject(ObjectId id);
    QList<ObjectId> &siblingList(ObjectId parent);
    void detachFromParent(SceneObject &obj);
    void attachToParent(SceneObject &obj, ObjectId parent, int index);
    // Local transform that keeps `id`'s current world matrix under `newParent`.
    EditResult computeKeptLocal(ObjectId id, ObjectId newParent, bool allowApproximation,
                                math::Transform *out) const;
    void touch(SceneObject &obj, ChangeFlags flags);
    void recordAdded(ObjectId id);
    void recordRemoved(ObjectId id);
    void bumpRevision() { ++m_revision; }

    SceneSettings m_settings;
    // Node-based map: element addresses stay stable across inserts.
    std::unordered_map<ObjectId, SceneObject, ObjectIdHash> m_objects;
    QList<ObjectId> m_roots;
    QList<ObjectId> m_selection;
    quint64 m_nextId = 1;
    quint64 m_revision = 0;
    ChangeSet m_changes;
};

} // namespace spatialae::scene

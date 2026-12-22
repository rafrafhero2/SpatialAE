#include "Scene/SceneData.h"

#include <QtCore/QSet>

#include <algorithm>

namespace spatialae::scene {

using math::Mat4;
using math::Transform;

QString sceneErrorName(SceneError error)
{
    switch (error) {
    case SceneError::None:
        return QStringLiteral("none");
    case SceneError::InvalidId:
        return QStringLiteral("invalid object id");
    case SceneError::InvalidParent:
        return QStringLiteral("invalid parent id");
    case SceneError::CircularParenting:
        return QStringLiteral("circular parenting");
    case SceneError::InvalidIndex:
        return QStringLiteral("index out of range");
    case SceneError::InvalidValue:
        return QStringLiteral("invalid value");
    case SceneError::TypeMismatch:
        return QStringLiteral("data does not match object type");
    case SceneError::NotRepresentable:
        return QStringLiteral("world transform not representable without shear");
    case SceneError::SingularTransform:
        return QStringLiteral("singular transform");
    }
    return QStringLiteral("unknown");
}

// --- Scene -------------------------------------------------------------------

SceneError SceneData::setSettings(const SceneSettings &settings)
{
    if (!settings.validate().isEmpty())
        return SceneError::InvalidValue;
    if (settings == m_settings)
        return SceneError::None;
    m_settings = settings;
    m_changes.settingsChanged = true;
    bumpRevision();
    return SceneError::None;
}

void SceneData::clear()
{
    m_objects.clear();
    m_roots.clear();
    m_selection.clear();
    m_changes = ChangeSet{};
    m_changes.reset = true;
    bumpRevision();
}

// --- Queries -----------------------------------------------------------------

bool SceneData::contains(ObjectId id) const
{
    return id.isValid() && m_objects.find(id) != m_objects.end();
}

const SceneObject *SceneData::object(ObjectId id) const
{
    const auto it = m_objects.find(id);
    return it == m_objects.end() ? nullptr : &it->second;
}

SceneObject *SceneData::mutableObject(ObjectId id)
{
    const auto it = m_objects.find(id);
    return it == m_objects.end() ? nullptr : &it->second;
}

QList<ObjectId> SceneData::children(ObjectId parent) const
{
    if (!parent.isValid())
        return m_roots;
    const SceneObject *obj = object(parent);
    return obj ? obj->children : QList<ObjectId>{};
}

ObjectId SceneData::parentOf(ObjectId id) const
{
    const SceneObject *obj = object(id);
    return obj ? obj->parent : ObjectId{};
}

int SceneData::indexInParent(ObjectId id) const
{
    const SceneObject *obj = object(id);
    if (!obj)
        return -1;
    const QList<ObjectId> &siblings = obj->parent.isValid() ? object(obj->parent)->children : m_roots;
    return static_cast<int>(siblings.indexOf(id));
}

bool SceneData::isAncestor(ObjectId ancestor, ObjectId id) const
{
    if (!contains(ancestor) || !contains(id))
        return false;
    // The step limit guards against a corrupted hierarchy; normal scenes are acyclic.
    qsizetype steps = objectCount();
    for (ObjectId p = parentOf(id); p.isValid() && steps-- > 0; p = parentOf(p)) {
        if (p == ancestor)
            return true;
    }
    return false;
}

QList<ObjectId> SceneData::descendants(ObjectId id) const
{
    QList<ObjectId> out;
    const SceneObject *root = object(id);
    if (!root)
        return out;
    // Iterative depth-first walk: deep chains must not overflow the stack.
    QList<ObjectId> stack(root->children.crbegin(), root->children.crend());
    while (!stack.isEmpty()) {
        const ObjectId current = stack.takeLast();
        out.append(current);
        const SceneObject *obj = object(current);
        for (auto it = obj->children.crbegin(); it != obj->children.crend(); ++it)
            stack.append(*it);
    }
    return out;
}

QList<ObjectId> SceneData::depthFirstOrder() const
{
    QList<ObjectId> out;
    out.reserve(objectCount());
    for (ObjectId root : m_roots) {
        out.append(root);
        out.append(descendants(root));
    }
    return out;
}

// --- Transforms --------------------------------------------------------------

std::optional<Mat4> SceneData::localMatrix(ObjectId id) const
{
    const SceneObject *obj = object(id);
    if (!obj)
        return std::nullopt;
    return obj->transform.toMatrix();
}

std::optional<Mat4> SceneData::worldMatrix(ObjectId id) const
{
    const SceneObject *obj = object(id);
    if (!obj)
        return std::nullopt;
    Mat4 world = obj->transform.toMatrix();
    qsizetype steps = objectCount();
    for (ObjectId p = obj->parent; p.isValid() && steps-- > 0;) {
        const SceneObject *parent = object(p);
        world = parent->transform.toMatrix() * world;
        p = parent->parent;
    }
    return world;
}

std::optional<Mat4> SceneData::parentWorldMatrix(ObjectId id) const
{
    const SceneObject *obj = object(id);
    if (!obj)
        return std::nullopt;
    return obj->parent.isValid() ? worldMatrix(obj->parent) : Mat4::identity();
}

EditResult SceneData::computeKeptLocal(ObjectId id, ObjectId newParent, bool allowApproximation,
                                       Transform *out) const
{
    const SceneObject *obj = object(id);
    const Mat4 world = *worldMatrix(id);
    const Mat4 newParentWorld = newParent.isValid() ? *worldMatrix(newParent) : Mat4::identity();
    Mat4 inverse;
    if (!newParentWorld.invertAffine(inverse))
        return {SceneError::SingularTransform, false};
    const math::DecomposeResult d = math::decompose(inverse * world, obj->transform.pivot);
    if (!d.ok)
        return {SceneError::SingularTransform, false};
    if (!d.exact && !allowApproximation)
        return {SceneError::NotRepresentable, false};
    *out = d.transform;
    return {SceneError::None, d.exact};
}

// --- Creating and deleting ---------------------------------------------------

CreateResult SceneData::createObject(ObjectType type, const QString &name, ObjectId parent,
                                     int index)
{
    if (objectTypeName(type).isEmpty())
        return {{}, SceneError::InvalidValue};
    if (parent.isValid() && !contains(parent))
        return {{}, SceneError::InvalidParent};
    const qsizetype siblingCount = parent.isValid() ? object(parent)->children.size() : m_roots.size();
    if (index < -1 || index > siblingCount)
        return {{}, SceneError::InvalidIndex};

    const ObjectId id(m_nextId++);
    SceneObject obj;
    obj.id = id;
    obj.type = type;
    obj.name = name;
    obj.data = defaultDataFor(type);
    auto [it, inserted] = m_objects.emplace(id, std::move(obj));
    Q_ASSERT(inserted);
    attachToParent(it->second, parent, index);
    recordAdded(id);
    bumpRevision();
    return {id, SceneError::None};
}

EditResult SceneData::removeObject(ObjectId id, RemoveMode mode)
{
    SceneObject *obj = mutableObject(id);
    if (!obj)
        return {SceneError::InvalidId};

    if (mode == RemoveMode::KeepChildren) {
        // Compute every child's new local transform first, so a failure
        // leaves the scene untouched.
        const QList<ObjectId> children = obj->children;
        QList<Transform> kept;
        kept.reserve(children.size());
        for (ObjectId child : children) {
            Transform t;
            const EditResult r = computeKeptLocal(child, obj->parent, false, &t);
            if (!r.ok())
                return r;
            kept.append(t);
        }
        int insertAt = indexInParent(id);
        const ObjectId newParent = obj->parent;
        detachFromParent(*obj);
        for (qsizetype i = 0; i < children.size(); ++i) {
            SceneObject &child = *mutableObject(children.at(i));
            child.transform = kept.at(i);
            child.parent = {};
            attachToParent(child, newParent, insertAt++);
            touch(child, ChangeFlag::Hierarchy | ChangeFlag::Transform);
        }
        obj->children.clear();
    } else {
        detachFromParent(*obj);
    }

    QList<ObjectId> doomed = descendants(id);
    doomed.prepend(id);
    bool selectionChanged = false;
    for (ObjectId d : std::as_const(doomed)) {
        selectionChanged |= m_selection.removeAll(d) > 0;
        m_objects.erase(d);
        recordRemoved(d);
    }
    if (selectionChanged)
        m_changes.selectionChanged = true;
    bumpRevision();
    return {SceneError::None};
}

// --- Hierarchy ---------------------------------------------------------------

QList<ObjectId> &SceneData::siblingList(ObjectId parent)
{
    return parent.isValid() ? mutableObject(parent)->children : m_roots;
}

void SceneData::detachFromParent(SceneObject &obj)
{
    siblingList(obj.parent).removeOne(obj.id);
    obj.parent = {};
}

void SceneData::attachToParent(SceneObject &obj, ObjectId parent, int index)
{
    QList<ObjectId> &siblings = siblingList(parent);
    obj.parent = parent;
    if (index < 0 || index >= siblings.size())
        siblings.append(obj.id);
    else
        siblings.insert(index, obj.id);
}

EditResult SceneData::setParent(ObjectId id, ObjectId newParent, int index, ParentMode mode)
{
    SceneObject *obj = mutableObject(id);
    if (!obj)
        return {SceneError::InvalidId};
    if (newParent.isValid() && !contains(newParent))
        return {SceneError::InvalidParent};
    if (newParent == id || isAncestor(id, newParent))
        return {SceneError::CircularParenting};

    const bool sameParent = obj->parent == newParent;
    const qsizetype available = siblingList(newParent).size() - (sameParent ? 1 : 0);
    if (index < -1 || index > available)
        return {SceneError::InvalidIndex};

    const int currentIndex = indexInParent(id);
    const int targetIndex = index < 0 ? static_cast<int>(available) : index;
    if (sameParent && targetIndex == currentIndex)
        return {SceneError::None};

    EditResult result;
    Transform newLocal = obj->transform;
    if (!sameParent && mode != ParentMode::KeepLocalTransform) {
        result = computeKeptLocal(id, newParent,
                                  mode == ParentMode::KeepWorldTransformApproximate, &newLocal);
        if (!result.ok())
            return result;
    }

    detachFromParent(*obj);
    attachToParent(*obj, newParent, targetIndex);
    ChangeFlags flags = ChangeFlag::Hierarchy;
    if (!(newLocal == obj->transform)) {
        obj->transform = newLocal;
        flags |= ChangeFlag::Transform;
    }
    touch(*obj, flags);
    return result;
}

SceneError SceneData::reorder(ObjectId id, int newIndex)
{
    SceneObject *obj = mutableObject(id);
    if (!obj)
        return SceneError::InvalidId;
    QList<ObjectId> &siblings = siblingList(obj->parent);
    if (newIndex < 0 || newIndex >= siblings.size())
        return SceneError::InvalidIndex;
    const qsizetype current = siblings.indexOf(id);
    if (current == newIndex)
        return SceneError::None;
    siblings.move(current, newIndex);
    touch(*obj, ChangeFlag::Hierarchy);
    return SceneError::None;
}

// --- Properties --------------------------------------------------------------

SceneError SceneData::setName(ObjectId id, const QString &name)
{
    SceneObject *obj = mutableObject(id);
    if (!obj)
        return SceneError::InvalidId;
    if (obj->name != name) {
        obj->name = name;
        touch(*obj, ChangeFlag::Name);
    }
    return SceneError::None;
}

SceneError SceneData::setVisible(ObjectId id, bool visible)
{
    SceneObject *obj = mutableObject(id);
    if (!obj)
        return SceneError::InvalidId;
    if (obj->visible != visible) {
        obj->visible = visible;
        touch(*obj, ChangeFlag::Visibility);
    }
    return SceneError::None;
}

SceneError SceneData::setLocked(ObjectId id, bool locked)
{
    SceneObject *obj = mutableObject(id);
    if (!obj)
        return SceneError::InvalidId;
    if (obj->locked != locked) {
        obj->locked = locked;
        touch(*obj, ChangeFlag::Lock);
    }
    return SceneError::None;
}

SceneError SceneData::setIs3D(ObjectId id, bool is3D)
{
    SceneObject *obj = mutableObject(id);
    if (!obj)
        return SceneError::InvalidId;
    if (!is3D && (obj->type == ObjectType::Camera || obj->type == ObjectType::Light || obj->type == ObjectType::Model))
        return SceneError::TypeMismatch;
    if (obj->is3D != is3D) {
        obj->is3D = is3D;
        touch(*obj, ChangeFlag::Dimension);
    }
    return SceneError::None;
}

SceneError SceneData::setLocalTransform(ObjectId id, const Transform &transform)
{
    SceneObject *obj = mutableObject(id);
    if (!obj)
        return SceneError::InvalidId;
    if (!transform.isValid())
        return SceneError::InvalidValue;
    Transform t = transform;
    t.rotation = t.rotation.normalized();
    if (!(t == obj->transform)) {
        obj->transform = t;
        touch(*obj, ChangeFlag::Transform);
    }
    return SceneError::None;
}

EditResult SceneData::setWorldMatrix(ObjectId id, const Mat4 &world, bool allowApproximation)
{
    SceneObject *obj = mutableObject(id);
    if (!obj)
        return {SceneError::InvalidId};
    if (!world.isFinite() || !world.isAffine())
        return {SceneError::InvalidValue};
    Mat4 inverse;
    if (!parentWorldMatrix(id)->invertAffine(inverse))
        return {SceneError::SingularTransform, false};
    const math::DecomposeResult d = math::decompose(inverse * world, obj->transform.pivot);
    if (!d.ok)
        return {SceneError::InvalidValue, false};
    if (!d.exact && !allowApproximation)
        return {SceneError::NotRepresentable, false};
    if (!(d.transform == obj->transform)) {
        obj->transform = d.transform;
        touch(*obj, ChangeFlag::Transform);
    }
    return {SceneError::None, d.exact};
}

SceneError SceneData::setData(ObjectId id, const ObjectData &data)
{
    SceneObject *obj = mutableObject(id);
    if (!obj)
        return SceneError::InvalidId;
    if (!dataMatchesType(data, obj->type))
        return SceneError::TypeMismatch;
    if (!validateObjectData(data).isEmpty())
        return SceneError::InvalidValue;
    if (!(data == obj->data)) {
        obj->data = data;
        touch(*obj, ChangeFlag::Data);
    }
    return SceneError::None;
}

SceneError SceneData::setAnimation(ObjectId id, const anim::AnimationContainer &animation)
{
    SceneObject *obj = mutableObject(id);
    if (!obj)
        return SceneError::InvalidId;
    if (!animation.validate().isEmpty())
        return SceneError::InvalidValue;
    if (!(animation == obj->animation)) {
        obj->animation = animation;
        touch(*obj, ChangeFlag::Animation);
    }
    return SceneError::None;
}

SceneError SceneData::setSyncInfo(ObjectId id, const SyncInfo &sync)
{
    SceneObject *obj = mutableObject(id);
    if (!obj)
        return SceneError::InvalidId;
    if (sync.hostLayerId < 0 ||
        (sync.status != SyncStatus::Unlinked && sync.hostLayerId == 0)) {
        return SceneError::InvalidValue;
    }
    if (!(sync == obj->sync)) {
        obj->sync = sync;
        touch(*obj, ChangeFlag::Sync);
    }
    return SceneError::None;
}

// --- Selection ---------------------------------------------------------------

ObjectId SceneData::primarySelection() const
{
    return m_selection.isEmpty() ? ObjectId{} : m_selection.last();
}

bool SceneData::isSelected(ObjectId id) const
{
    return m_selection.contains(id);
}

SceneError SceneData::select(const QList<ObjectId> &ids, SelectionMode mode)
{
    for (ObjectId id : ids) {
        if (!contains(id))
            return SceneError::InvalidId;
    }
    QList<ObjectId> next = mode == SelectionMode::Replace ? QList<ObjectId>{} : m_selection;
    for (ObjectId id : ids) {
        const bool present = next.contains(id);
        switch (mode) {
        case SelectionMode::Replace:
        case SelectionMode::Add:
            // Re-adding moves the object to the end: it becomes the primary.
            next.removeAll(id);
            next.append(id);
            break;
        case SelectionMode::Remove:
            next.removeAll(id);
            break;
        case SelectionMode::Toggle:
            if (present)
                next.removeAll(id);
            else
                next.append(id);
            break;
        }
    }
    if (next != m_selection) {
        m_selection = next;
        m_changes.selectionChanged = true;
        bumpRevision();
    }
    return SceneError::None;
}

void SceneData::clearSelection()
{
    if (m_selection.isEmpty())
        return;
    m_selection.clear();
    m_changes.selectionChanged = true;
    bumpRevision();
}

// --- Change tracking ---------------------------------------------------------

ChangeSet SceneData::takeChanges()
{
    ChangeSet out = std::move(m_changes);
    m_changes = ChangeSet{};
    return out;
}

void SceneData::touch(SceneObject &obj, ChangeFlags flags)
{
    // Sync bookkeeping is not an edit of the object: it must not make the
    // object look modified relative to the host.
    if (flags != ChangeFlags(ChangeFlag::Sync))
        ++obj.revision;
    if (!m_changes.added.contains(obj.id))
        m_changes.changed[obj.id] |= flags;
    bumpRevision();
}

void SceneData::recordAdded(ObjectId id)
{
    m_changes.added.insert(id);
}

void SceneData::recordRemoved(ObjectId id)
{
    m_changes.changed.remove(id);
    if (!m_changes.added.remove(id))
        m_changes.removed.insert(id);
}

// --- Integrity ---------------------------------------------------------------

QStringList SceneData::validateIntegrity() const
{
    QStringList errors;
    auto idText = [](ObjectId id) { return QString::number(id.value); };

    errors << m_settings.validate();

    QSet<ObjectId> rootSet;
    for (ObjectId r : m_roots) {
        if (rootSet.contains(r))
            errors << QStringLiteral("object %1 listed twice at top level").arg(idText(r));
        rootSet.insert(r);
        const SceneObject *obj = object(r);
        if (!obj)
            errors << QStringLiteral("top-level entry %1 does not exist").arg(idText(r));
        else if (obj->parent.isValid())
            errors << QStringLiteral("top-level object %1 has a parent").arg(idText(r));
    }

    for (const auto &[key, obj] : m_objects) {
        const QString id = idText(key);
        if (!key.isValid() || key != obj.id)
            errors << QStringLiteral("object key %1 does not match its id").arg(id);
        if (key.value >= m_nextId)
            errors << QStringLiteral("object %1 is not below the id counter").arg(id);
        if (obj.parent.isValid()) {
            const SceneObject *parent = object(obj.parent);
            if (!parent)
                errors << QStringLiteral("object %1 has missing parent %2").arg(id, idText(obj.parent));
            else if (parent->children.count(key) != 1)
                errors << QStringLiteral("object %1 is not listed once by its parent").arg(id);
        } else if (!rootSet.contains(key)) {
            errors << QStringLiteral("parentless object %1 is not at top level").arg(id);
        }
        QSet<ObjectId> seenChildren;
        for (ObjectId c : obj.children) {
            const SceneObject *child = object(c);
            if (seenChildren.contains(c))
                errors << QStringLiteral("object %1 lists child %2 twice").arg(id, idText(c));
            seenChildren.insert(c);
            if (!child || child->parent != key)
                errors << QStringLiteral("object %1 lists %2, which is not its child").arg(id, idText(c));
        }
        if (!dataMatchesType(obj.data, obj.type))
            errors << QStringLiteral("object %1 data does not match its type").arg(id);
        if (!obj.is3D && (obj.type == ObjectType::Camera || obj.type == ObjectType::Light ||
                          obj.type == ObjectType::Model))
            errors << QStringLiteral("object %1 is a %2 and must be 3D").arg(id, objectTypeName(obj.type));
        for (const QString &e : validateObjectData(obj.data))
            errors << QStringLiteral("object %1: %2").arg(id, e);
        if (!obj.transform.isValid())
            errors << QStringLiteral("object %1 has an invalid transform").arg(id);
        for (const QString &e : obj.animation.validate())
            errors << QStringLiteral("object %1: %2").arg(id, e);
        if (obj.sync.hostLayerId < 0 ||
            (obj.sync.status != SyncStatus::Unlinked && obj.sync.hostLayerId == 0)) {
            errors << QStringLiteral("object %1 has inconsistent sync info").arg(id);
        }
    }

    // Cycles: every object must be reachable from a root exactly once.
    QSet<ObjectId> reached;
    QList<ObjectId> stack = m_roots;
    while (!stack.isEmpty() && reached.size() <= objectCount()) {
        const ObjectId current = stack.takeLast();
        if (reached.contains(current)) {
            errors << QStringLiteral("object %1 is reachable twice").arg(idText(current));
            continue;
        }
        reached.insert(current);
        if (const SceneObject *obj = object(current))
            stack.append(obj->children);
    }
    if (reached.size() != objectCount())
        errors << QStringLiteral("hierarchy contains a cycle or unreachable objects");

    QSet<ObjectId> selected;
    for (ObjectId s : m_selection) {
        if (!contains(s))
            errors << QStringLiteral("selection contains unknown object %1").arg(idText(s));
        if (selected.contains(s))
            errors << QStringLiteral("selection lists object %1 twice").arg(idText(s));
        selected.insert(s);
    }
    return errors;
}

} // namespace spatialae::scene

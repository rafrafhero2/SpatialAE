#include "ProtoSceneModel.h"

#include <QtCore/QSet>

#include <algorithm>
#include <cmath>

namespace spatialae::proto {

namespace {

QQuaternion lookRotation(const QVector3D &from, const QVector3D &to)
{
    // Qt Quick 3D cameras look down their local -Z axis, so +Z must point
    // from the target back to the camera.
    return QQuaternion::fromDirection((from - to).normalized(), QVector3D(0, 1, 0));
}

} // namespace

ProtoSceneModel::ProtoSceneModel(QObject *parent)
    : QObject(parent)
{
}

int ProtoSceneModel::addObject(const QString &kind, const QString &name, int parentId,
                               QVector3D position, QVector3D eulerDegrees, QVector3D scale,
                               QColor color)
{
    Object o;
    o.id = m_nextId++;
    o.kind = kind;
    o.name = name.isEmpty() ? QStringLiteral("%1 %2").arg(kind).arg(o.id) : name;
    o.parentId = contains(parentId) ? parentId : -1;
    o.position = position;
    o.rotation = QQuaternion::fromEulerAngles(eulerDegrees);
    o.scale = scale;
    o.color = color.isValid() ? color : QColor(QStringLiteral("#9aa4b1"));

    m_index.insert(o.id, static_cast<qsizetype>(m_objects.size()));
    m_objects.push_back(o);

    emit objectAdded(o.id);
    if (m_batching) {
        m_batchDirty = true;
    } else {
        emit countChanged();
        bumpStructure();
    }
    return o.id;
}

void ProtoSceneModel::clear()
{
    m_selection.clear();
    m_objects.clear();
    m_index.clear();
    emit cleared();
    emit selectionChanged();
    emit countChanged();
    bumpStructure();
}

void ProtoSceneModel::buildDemoScene()
{
    clear();
    beginBatch();
    const QVector3D one(1, 1, 1);
    const QVector3D zero;

    addObject(QStringLiteral("cube"), QStringLiteral("Red Cube"), -1, {-250, 50, 0}, zero, one,
              QColor(QStringLiteral("#d9534f")));
    addObject(QStringLiteral("sphere"), QStringLiteral("Green Sphere"), -1, {0, 50, 0}, zero, one,
              QColor(QStringLiteral("#5cb85c")));
    addObject(QStringLiteral("cylinder"), QStringLiteral("Blue Cylinder"), -1, {250, 50, 0}, zero,
              one, QColor(QStringLiteral("#4c8dff")));

    // A three-level parent chain to exercise hierarchy transforms.
    const int rig = addObject(QStringLiteral("null"), QStringLiteral("Rig"), -1, {0, 0, -350},
                              {0, 20, 0}, one, {});
    const int arm = addObject(QStringLiteral("cone"), QStringLiteral("Rig Arm"), rig,
                              {0, 50, 0}, zero, one, QColor(QStringLiteral("#e0a63a")));
    addObject(QStringLiteral("sphere"), QStringLiteral("Rig Hand"), arm, {0, 110, 0}, zero,
              {0.5f, 0.5f, 0.5f}, QColor(QStringLiteral("#c678dd")));
    addObject(QStringLiteral("cube"), QStringLiteral("Rig Box"), rig, {170, 40, 0}, {0, 30, 0},
              {0.8f, 0.8f, 0.8f}, QColor(QStringLiteral("#56b6c2")));

    // An "After Effects camera" visualised as an object with a frustum.
    const QVector3D camPos(350, 220, 650);
    const int cam = addObject(QStringLiteral("camera"), QStringLiteral("AE Camera 1"), -1, camPos,
                              zero, one, QColor(QStringLiteral("#e6e8eb")));
    if (Object *c = findMutable(cam))
        c->rotation = lookRotation(camPos, QVector3D(0, 50, 0));

    // Non-uniform scale under a rotated parent: a classic source of bugs.
    const int tilted = addObject(QStringLiteral("null"), QStringLiteral("Tilted Group"), -1,
                                 {-300, 0, 300}, {0, 0, 25}, one, {});
    addObject(QStringLiteral("cube"), QStringLiteral("Stretched Cube"), tilted, {0, 60, 0},
              {0, 45, 0}, {1.6f, 0.4f, 0.8f}, QColor(QStringLiteral("#98c379")));

    emit transformChanged(cam);
    endBatch();
}

void ProtoSceneModel::buildStressScene(int count)
{
    clear();
    if (count <= 0)
        return;

    static const QString kinds[] = {QStringLiteral("cube"), QStringLiteral("sphere"),
                                    QStringLiteral("cylinder"), QStringLiteral("cone")};
    const int groupSize = 10; // 1 null parent + 9 children
    const int groups = (count + groupSize - 1) / groupSize;
    const int side = static_cast<int>(std::ceil(std::sqrt(static_cast<double>(groups))));
    const float spacing = 450.0f;

    beginBatch();
    int created = 0;
    for (int g = 0; g < groups && created < count; ++g) {
        const float gx = (static_cast<float>(g % side) - side * 0.5f) * spacing;
        const float gz = (static_cast<float>(g / side) - side * 0.5f) * spacing;
        const int parent = addObject(QStringLiteral("null"), QStringLiteral("Group %1").arg(g),
                                     -1, {gx, 0, gz}, {0, static_cast<float>(g * 7 % 360), 0},
                                     {1, 1, 1}, {});
        ++created;
        for (int c = 0; c < groupSize - 1 && created < count; ++c, ++created) {
            const float cx = static_cast<float>(c % 3 - 1) * 120.0f;
            const float cz = static_cast<float>(c / 3 - 1) * 120.0f;
            const QColor color = QColor::fromHsvF(float(std::fmod(created * 0.618034, 1.0)), 0.55f, 0.85f);
            addObject(kinds[created % 4], QString(), parent, {cx, 40, cz}, {0, c * 10.0f, 0},
                      {0.6f, 0.6f, 0.6f}, color);
        }
    }
    endBatch();
}

QList<int> ProtoSceneModel::ids() const
{
    QList<int> result;
    result.reserve(count());
    for (const Object &o : m_objects)
        result.append(o.id);
    return result;
}

const ProtoSceneModel::Object *ProtoSceneModel::find(int id) const
{
    const auto it = m_index.constFind(id);
    return it == m_index.cend() ? nullptr : &m_objects[static_cast<size_t>(*it)];
}

ProtoSceneModel::Object *ProtoSceneModel::findMutable(int id)
{
    const auto it = m_index.constFind(id);
    return it == m_index.cend() ? nullptr : &m_objects[static_cast<size_t>(*it)];
}

QString ProtoSceneModel::name(int id) const
{
    const Object *o = find(id);
    return o ? o->name : QString();
}

QString ProtoSceneModel::kind(int id) const
{
    const Object *o = find(id);
    return o ? o->kind : QString();
}

int ProtoSceneModel::parentOf(int id) const
{
    const Object *o = find(id);
    return o ? o->parentId : -1;
}

QList<int> ProtoSceneModel::childrenOf(int id) const
{
    QList<int> result;
    for (const Object &o : m_objects) {
        if (o.parentId == id)
            result.append(o.id);
    }
    return result;
}

QVector3D ProtoSceneModel::position(int id) const
{
    const Object *o = find(id);
    return o ? o->position : QVector3D();
}

QQuaternion ProtoSceneModel::rotation(int id) const
{
    const Object *o = find(id);
    return o ? o->rotation : QQuaternion();
}

QVector3D ProtoSceneModel::eulerRotation(int id) const
{
    const Object *o = find(id);
    return o ? o->rotation.toEulerAngles() : QVector3D();
}

QVector3D ProtoSceneModel::scale(int id) const
{
    const Object *o = find(id);
    return o ? o->scale : QVector3D(1, 1, 1);
}

QColor ProtoSceneModel::color(int id) const
{
    const Object *o = find(id);
    return o ? o->color : QColor();
}

bool ProtoSceneModel::isAncestor(int ancestorId, int id) const
{
    // Walk up with a step limit so corrupt data can never loop forever.
    int current = parentOf(id);
    for (int guard = 0; current != -1 && guard < count() + 1; ++guard) {
        if (current == ancestorId)
            return true;
        current = parentOf(current);
    }
    return false;
}

QVariantList ProtoSceneModel::outline(int maxEntries) const
{
    QHash<int, QList<int>> children;
    QList<int> roots;
    for (const Object &o : m_objects) {
        if (o.parentId == -1)
            roots.append(o.id);
        else
            children[o.parentId].append(o.id);
    }

    QVariantList result;
    std::vector<std::pair<int, int>> stack; // (id, depth)
    for (auto it = roots.crbegin(); it != roots.crend(); ++it)
        stack.emplace_back(*it, 0);

    while (!stack.empty() && result.size() < maxEntries) {
        const auto [id, depth] = stack.back();
        stack.pop_back();
        const Object *o = find(id);
        result.append(QVariantMap{{QStringLiteral("id"), id},
                                  {QStringLiteral("name"), o->name},
                                  {QStringLiteral("kind"), o->kind},
                                  {QStringLiteral("depth"), depth}});
        const QList<int> kids = children.value(id);
        for (auto it = kids.crbegin(); it != kids.crend(); ++it)
            stack.emplace_back(*it, depth + 1);
    }
    return result;
}

void ProtoSceneModel::setPosition(int id, QVector3D position)
{
    if (Object *o = findMutable(id); o && o->position != position) {
        o->position = position;
        emit transformChanged(id);
    }
}

void ProtoSceneModel::setRotation(int id, QQuaternion rotation)
{
    if (Object *o = findMutable(id); o && o->rotation != rotation) {
        o->rotation = rotation.normalized();
        emit transformChanged(id);
    }
}

void ProtoSceneModel::setScale(int id, QVector3D scale)
{
    if (Object *o = findMutable(id); o && o->scale != scale) {
        o->scale = scale;
        emit transformChanged(id);
    }
}

bool ProtoSceneModel::setParent(int id, int parentId, QVector3D localPosition,
                                QQuaternion localRotation, QVector3D localScale)
{
    Object *o = findMutable(id);
    if (!o)
        return false;
    if (parentId != -1 && (!contains(parentId) || parentId == id || isAncestor(id, parentId)))
        return false; // Unknown parent or cycle.

    o->parentId = parentId;
    o->position = localPosition;
    o->rotation = localRotation.normalized();
    o->scale = localScale;
    emit parentChanged(id);
    emit transformChanged(id);
    bumpStructure();
    return true;
}

void ProtoSceneModel::select(int id, int mode)
{
    if (!contains(id))
        return;
    switch (mode) {
    case Toggle:
        if (!m_selection.removeOne(id))
            m_selection.append(id);
        break;
    case Add:
        m_selection.removeOne(id);
        m_selection.append(id); // becomes primary
        break;
    default:
        m_selection = {id};
        break;
    }
    emit selectionChanged();
}

void ProtoSceneModel::setSelection(const QList<int> &ids)
{
    QList<int> filtered;
    for (int id : ids) {
        if (contains(id) && !filtered.contains(id))
            filtered.append(id);
    }
    m_selection = filtered;
    emit selectionChanged();
}

void ProtoSceneModel::clearSelection()
{
    if (m_selection.isEmpty())
        return;
    m_selection.clear();
    emit selectionChanged();
}

QList<int> ProtoSceneModel::topLevelSelection() const
{
    const QSet<int> selected(m_selection.cbegin(), m_selection.cend());
    QList<int> result;
    for (int id : m_selection) {
        bool ancestorSelected = false;
        for (int p = parentOf(id), guard = 0; p != -1 && guard <= count(); p = parentOf(p), ++guard) {
            if (selected.contains(p)) {
                ancestorSelected = true;
                break;
            }
        }
        if (!ancestorSelected)
            result.append(id);
    }
    return result;
}

void ProtoSceneModel::endBatch()
{
    m_batching = false;
    if (m_batchDirty) {
        m_batchDirty = false;
        emit countChanged();
        bumpStructure();
    }
}

void ProtoSceneModel::bumpStructure()
{
    ++m_structureRevision;
    emit structureChanged();
}

} // namespace spatialae::proto

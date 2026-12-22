#include "SceneTreeModel.h"

#include <QtCore/QJsonArray>
#include <QtCore/QJsonObject>

namespace spatialae::ui {

using namespace spatialae::scene;

SceneTreeModel::SceneTreeModel(QObject *parent) : QAbstractItemModel(parent) {}

bool SceneTreeModel::reset(const SceneData *scene, QSet<ObjectId> warnings, QSet<ObjectId> edited,
                           QSet<ObjectId> hidden)
{
    QList<quint64> shape;
    if (scene) {
        const QList<ObjectId> order = scene->depthFirstOrder();
        shape.reserve(order.size() * 2);
        for (const ObjectId id : order) {
            if (hidden.contains(id))
                continue;
            const SceneObject *o = scene->object(id);
            shape << id.value << (o ? o->parent.value : 0);
        }
    }
    const bool sameShape = m_scene && scene && shape == m_shape;
    if (!sameShape)
        beginResetModel();
    m_scene = scene;
    m_warnings = std::move(warnings);
    m_edited = std::move(edited);
    m_hidden = std::move(hidden);
    m_shape = std::move(shape);
    if (!sameShape) {
        endResetModel();
        return false;
    }
    // Same rows: every value may have changed.
    for (int i = 0; i < m_shape.size(); i += 2) {
        const QModelIndex index = indexOf(ObjectId(m_shape[i]));
        if (index.isValid())
            emit dataChanged(index, index);
    }
    return true;
}

void SceneTreeModel::selectionChanged(const QSet<ObjectId> &before, const QSet<ObjectId> &after)
{
    const QList<int> roles{SelectedRole};
    for (const QSet<ObjectId> *set : {&before, &after}) {
        for (const ObjectId id : *set) {
            const QModelIndex i = indexOf(id);
            if (i.isValid())
                emit dataChanged(i, i, roles);
        }
    }
}

ObjectId SceneTreeModel::idOf(const QModelIndex &index)
{
    return index.isValid() ? ObjectId(index.internalId()) : ObjectId();
}

QList<ObjectId> SceneTreeModel::childrenOf(ObjectId parent) const
{
    if (!m_scene)
        return {};
    const QList<ObjectId> raw = !parent.isValid() ? m_scene->rootObjects()
                                                  : (m_scene->object(parent) ? m_scene->object(parent)->children : QList<ObjectId>{});
    if (m_hidden.isEmpty())
        return raw;
    QList<ObjectId> out;
    out.reserve(raw.size());
    for (const ObjectId id : raw) {
        if (!m_hidden.contains(id))
            out.append(id);
    }
    return out;
}

QModelIndex SceneTreeModel::indexOf(ObjectId id) const
{
    const SceneObject *o = m_scene ? m_scene->object(id) : nullptr;
    if (!o)
        return {};
    const int row = static_cast<int>(childrenOf(o->parent).indexOf(id));
    return row < 0 ? QModelIndex() : createIndex(row, 0, static_cast<quintptr>(id.value));
}

QModelIndex SceneTreeModel::index(int row, int column, const QModelIndex &parent) const
{
    if (column != 0 || row < 0)
        return {};
    const QList<ObjectId> children = childrenOf(idOf(parent));
    if (row >= children.size())
        return {};
    return createIndex(row, 0, static_cast<quintptr>(children[row].value));
}

QModelIndex SceneTreeModel::parent(const QModelIndex &child) const
{
    const SceneObject *o = m_scene ? m_scene->object(idOf(child)) : nullptr;
    if (!o || !o->parent.isValid())
        return {};
    return indexOf(o->parent);
}

int SceneTreeModel::rowCount(const QModelIndex &parent) const
{
    if (parent.column() > 0)
        return 0;
    return static_cast<int>(childrenOf(idOf(parent)).size());
}

int SceneTreeModel::columnCount(const QModelIndex &) const
{
    return 1;
}

namespace {

QString kindOf(ObjectType type)
{
    return objectTypeName(type);
}

QString detailOf(const SceneObject &o)
{
    switch (o.type) {
    case ObjectType::Camera: {
        const auto *d = std::get_if<CameraData>(&o.data);
        return d && d->twoNode ? QStringLiteral("Camera, two-node") : QStringLiteral("Camera, one-node");
    }
    case ObjectType::Light: {
        const auto *d = std::get_if<LightData>(&o.data);
        return QStringLiteral("Light, %1").arg(d ? lightTypeName(d->type) : QStringLiteral("?"));
    }
    case ObjectType::Null: return QStringLiteral("Null");
    case ObjectType::Model: return QStringLiteral("3D model");
    case ObjectType::Layer: {
        const QString aeType = o.sync.preservedHostData.value(QStringLiteral("objectType")).toString();
        const QString source =
            o.sync.preservedHostData.value(QStringLiteral("source")).toObject().value(QStringLiteral("kind")).toString();
        if (aeType == QLatin1String("text"))
            return QStringLiteral("Text");
        if (aeType == QLatin1String("shape"))
            return QStringLiteral("Shape");
        if (source == QLatin1String("solid"))
            return QStringLiteral("Solid");
        if (source == QLatin1String("composition"))
            return QStringLiteral("Precomp");
        if (source == QLatin1String("footage"))
            return QStringLiteral("Footage");
        return QStringLiteral("Layer");
    }
    }
    return {};
}

} // namespace

QVariant SceneTreeModel::data(const QModelIndex &index, int role) const
{
    const SceneObject *o = m_scene ? m_scene->object(idOf(index)) : nullptr;
    if (!o)
        return {};
    switch (role) {
    case Qt::DisplayRole:
    case NameRole: return o->name.isEmpty() ? QStringLiteral("(unnamed)") : o->name;
    case ObjectIdRole: return static_cast<qint64>(o->id.value);
    case KindRole: return kindOf(o->type);
    case DetailRole: return detailOf(*o);
    case AeIndexRole: {
        const QJsonValue i = o->sync.preservedHostData.value(QStringLiteral("index"));
        return i.isDouble() ? i.toInt() + 1 : 0;
    }
    case ShownRole: return o->visible;
    case LockedRole: return o->locked;
    case Is3DRole: return o->is3D;
    case WarningRole: return m_warnings.contains(o->id);
    case SelectedRole: return m_scene->isSelected(o->id);
    case EditedRole: return m_edited.contains(o->id);
    case ExtrudedRole: {
        const auto *d = std::get_if<LayerData>(&o->data);
        return d && d->extrusionDepth > 0;
    }
    default: return {};
    }
}

QHash<int, QByteArray> SceneTreeModel::roleNames() const
{
    return {{Qt::DisplayRole, "display"}, {NameRole, "name"},       {ObjectIdRole, "objectId"},
            {KindRole, "kind"},           {DetailRole, "detail"},   {AeIndexRole, "aeIndex"},
            {ShownRole, "shown"},         {LockedRole, "locked"},   {Is3DRole, "is3D"},
            {WarningRole, "warning"},     {SelectedRole, "selected"}, {EditedRole, "edited"},
            {ExtrudedRole, "extruded"}};
}

} // namespace spatialae::ui

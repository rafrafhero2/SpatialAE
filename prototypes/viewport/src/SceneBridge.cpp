#include "SceneBridge.h"

#include "Diagnostics/Logging.h"
#include "ProtoSceneModel.h"

#include <QtCore/QElapsedTimer>
#include <QtCore/QSet>
#include <QtQml/QQmlContext>
#include <QtQml/QQmlEngine>

#include <algorithm>
#include <cmath>

namespace spatialae::proto {

SceneBridge::SceneBridge(QObject *parent)
    : QObject(parent)
{
}

SceneBridge::~SceneBridge()
{
    destroyAll();
}

void SceneBridge::setModel(ProtoSceneModel *model)
{
    if (m_model == model)
        return;
    if (m_model)
        disconnect(m_model, nullptr, this, nullptr);
    m_model = model;
    if (m_model) {
        connect(m_model, &ProtoSceneModel::objectAdded, this, [this](int id) {
            createNode(id);
            emit nodeCountChanged();
        });
        connect(m_model, &ProtoSceneModel::parentChanged, this, [this](int id) {
            applyParent(id);
            touchTransforms();
        });
        connect(m_model, &ProtoSceneModel::transformChanged, this, [this](int id) {
            applyTransform(id);
            touchTransforms();
        });
        connect(m_model, &ProtoSceneModel::cleared, this, [this] {
            destroyAll();
            m_creationNs = 0;
            emit nodeCountChanged();
            touchTransforms();
        });
        connect(m_model, &ProtoSceneModel::selectionChanged, this, &SceneBridge::applySelection);
        connect(m_model, &ProtoSceneModel::structureChanged, this, &SceneBridge::touchTransforms);
    }
    emit modelChanged();
    rebuild();
}

void SceneBridge::setRoot(QQuick3DObject *root)
{
    if (m_root == root)
        return;
    m_root = root;
    emit rootChanged();
    rebuild();
}

void SceneBridge::setDelegate(QQmlComponent *delegate)
{
    if (m_delegate == delegate)
        return;
    m_delegate = delegate;
    emit delegateChanged();
    rebuild();
}

void SceneBridge::rebuild()
{
    destroyAll();
    if (!m_model || !m_root || !m_delegate)
        return;
    m_creationNs = 0;
    const QList<int> ids = m_model->ids();
    for (int id : ids)
        createNode(id);
    // Parents may have been created after their children; fix parenting now.
    for (int id : ids)
        applyParent(id);
    applySelection();
    emit nodeCountChanged();
    touchTransforms();
}

void SceneBridge::destroyAll()
{
    // Diagnostic switch for the prototype report (teardown-cost investigation):
    // SPATIALAE_BRIDGE_DELETE = detach-delete (default) | delete | later | detach-later
    static const QString strategy = qEnvironmentVariable("SPATIALAE_BRIDGE_DELETE", QStringLiteral("detach-delete"));
    const bool detach = strategy.startsWith(QLatin1String("detach"));
    const bool later = strategy.endsWith(QLatin1String("later"));
    if (detach) {
        // Detach first so no node is destroyed while another still references it.
        for (QQuick3DObject *node : std::as_const(m_nodes)) {
            if (node)
                node->setParentItem(nullptr);
        }
    }
    if (strategy == QLatin1String("chunk")) {
        // Hide immediately, delete a bounded number of nodes per tick.
        for (const QPointer<QQuick3DObject> &node : std::as_const(m_nodes)) {
            if (node) {
                node->setProperty("visible", false);
                m_graveyard.append(node);
            }
        }
        if (!m_graveyardTimer) {
            m_graveyardTimer = new QTimer(this);
            m_graveyardTimer->setInterval(16);
            connect(m_graveyardTimer, &QTimer::timeout, this, [this] {
                for (int i = 0; i < 200 && !m_graveyard.isEmpty(); ++i)
                    delete m_graveyard.takeLast().data();
                if (m_graveyard.isEmpty())
                    m_graveyardTimer->stop();
            });
        }
        m_graveyardTimer->start();
        m_nodes.clear();
        m_selectedMirror.clear();
        return;
    }
    // Delete children before parents is not guaranteed by hash order; QPointer
    // makes a node already deleted with its parent simply null here.
    for (const QPointer<QQuick3DObject> &node : std::as_const(m_nodes)) {
        if (!node)
            continue;
        if (later)
            node->deleteLater();
        else
            delete node.data();
    }
    m_nodes.clear();
    m_selectedMirror.clear();
}

void SceneBridge::createNode(int id)
{
    if (!m_model || !m_root || !m_delegate || m_nodes.contains(id))
        return;
    const ProtoSceneModel::Object *o = m_model->find(id);
    if (!o)
        return;

    QElapsedTimer timer;
    timer.start();

    QQmlContext *context = m_delegate->creationContext();
    if (!context)
        context = qmlContext(this);

    QObject *object = m_delegate->beginCreate(context);
    auto *node = qobject_cast<QQuick3DObject *>(object);
    if (!node) {
        qCCritical(lcUi) << "SceneBridge delegate must be a Qt Quick 3D Node:"
                         << m_delegate->errorString();
        delete object;
        return;
    }

    node->setProperty("objectId", id);
    node->setProperty("kind", o->kind);
    node->setProperty("displayName", o->name);
    node->setProperty("baseColor", o->color);
    node->setProperty("position", QVariant::fromValue(o->position));
    node->setProperty("rotation", QVariant::fromValue(o->rotation));
    node->setProperty("scale", QVariant::fromValue(o->scale));

    QQuick3DObject *parentNode = m_nodes.value(o->parentId, m_root.data());
    node->setParentItem(parentNode);
    node->setParent(m_root); // QObject ownership; nodes are deleted explicitly too.
    m_delegate->completeCreate();

    m_nodes.insert(id, node);
    m_creationNs += timer.nsecsElapsed();
    m_lastCreationMs = static_cast<double>(m_creationNs) / 1.0e6;
}

void SceneBridge::applyParent(int id)
{
    QQuick3DObject *node = m_nodes.value(id);
    if (!node || !m_model)
        return;
    QQuick3DObject *parentNode = m_nodes.value(m_model->parentOf(id), m_root.data());
    if (node->parentItem() != parentNode)
        node->setParentItem(parentNode);
}

void SceneBridge::applyTransform(int id)
{
    QQuick3DObject *node = m_nodes.value(id);
    const ProtoSceneModel::Object *o = m_model ? m_model->find(id) : nullptr;
    if (!node || !o)
        return;
    node->setProperty("position", QVariant::fromValue(o->position));
    node->setProperty("rotation", QVariant::fromValue(o->rotation));
    node->setProperty("scale", QVariant::fromValue(o->scale));
}

void SceneBridge::applySelection()
{
    if (!m_model)
        return;
    const QList<int> selection = m_model->selection();
    const int primary = m_model->primarySelection();

    // Only touch nodes whose state changed: selection updates stay O(changed).
    QSet<int> touched(m_selectedMirror.cbegin(), m_selectedMirror.cend());
    touched.unite(QSet<int>(selection.cbegin(), selection.cend()));
    for (int id : std::as_const(touched)) {
        if (QQuick3DObject *node = m_nodes.value(id)) {
            node->setProperty("selected", selection.contains(id));
            node->setProperty("primary", id == primary);
        }
    }
    m_selectedMirror = selection;
}

QMatrix4x4 SceneBridge::sceneTransformOf(int id) const
{
    if (QQuick3DObject *node = m_nodes.value(id))
        return node->property("sceneTransform").value<QMatrix4x4>();
    return {};
}

QVector3D SceneBridge::scenePositionOf(int id) const
{
    if (QQuick3DObject *node = m_nodes.value(id))
        return node->property("scenePosition").value<QVector3D>();
    return {};
}

QQuaternion SceneBridge::sceneRotationOf(int id) const
{
    if (QQuick3DObject *node = m_nodes.value(id))
        return node->property("sceneRotation").value<QQuaternion>();
    return {};
}

QQuaternion SceneBridge::parentSceneRotationOf(int id) const
{
    return m_model ? sceneRotationOf(m_model->parentOf(id)) : QQuaternion();
}

QVector3D SceneBridge::sceneToParentSpace(int id, QVector3D scenePosition) const
{
    if (!m_model)
        return scenePosition;
    const int parentId = m_model->parentOf(id);
    if (parentId == -1)
        return scenePosition;
    return sceneTransformOf(parentId).inverted().map(scenePosition);
}

QVariantMap SceneBridge::sceneBounds(const QList<int> &ids) const
{
    const QList<int> source = ids.isEmpty() ? m_nodes.keys() : ids;
    bool any = false;
    QVector3D minP, maxP;
    for (int id : source) {
        QQuick3DObject *node = m_nodes.value(id);
        if (!node)
            continue;
        const QVector3D p = node->property("scenePosition").value<QVector3D>();
        const QVector3D s = node->property("sceneScale").value<QVector3D>();
        // Primitive meshes are 100 units; approximate each object by a cube.
        const float r = 50.0f * std::max({std::abs(s.x()), std::abs(s.y()), std::abs(s.z())});
        const QVector3D lo = p - QVector3D(r, r, r);
        const QVector3D hi = p + QVector3D(r, r, r);
        if (!any) {
            minP = lo;
            maxP = hi;
            any = true;
        } else {
            minP = QVector3D(std::min(minP.x(), lo.x()), std::min(minP.y(), lo.y()),
                             std::min(minP.z(), lo.z()));
            maxP = QVector3D(std::max(maxP.x(), hi.x()), std::max(maxP.y(), hi.y()),
                             std::max(maxP.z(), hi.z()));
        }
    }
    if (!any)
        return {{QStringLiteral("valid"), false}};
    return {{QStringLiteral("valid"), true},
            {QStringLiteral("center"), QVariant::fromValue((minP + maxP) * 0.5f)},
            {QStringLiteral("radius"), (maxP - minP).length() * 0.5f}};
}

QVariantList SceneBridge::parentLinkSegments(int maxLinks) const
{
    QVariantList result;
    if (!m_model)
        return result;
    for (auto it = m_nodes.cbegin(); it != m_nodes.cend() && result.size() < maxLinks * 2; ++it) {
        const int parentId = m_model->parentOf(it.key());
        if (parentId == -1 || !m_nodes.contains(parentId))
            continue;
        result.append(QVariant::fromValue(scenePositionOf(it.key())));
        result.append(QVariant::fromValue(scenePositionOf(parentId)));
    }
    return result;
}

QVariantMap SceneBridge::reparentKeepWorld(int id, int newParentId)
{
    auto fail = [](const QString &message) {
        return QVariantMap{{QStringLiteral("ok"), false},
                           {QStringLiteral("sheared"), false},
                           {QStringLiteral("message"), message}};
    };
    if (!m_model || !m_nodes.contains(id))
        return fail(QStringLiteral("Unknown object"));
    if (newParentId != -1 && !m_nodes.contains(newParentId))
        return fail(QStringLiteral("Unknown parent"));
    if (newParentId == id || (newParentId != -1 && m_model->isAncestor(id, newParentId)))
        return fail(QStringLiteral("Parenting would create a cycle"));

    const QMatrix4x4 world = sceneTransformOf(id);
    const QMatrix4x4 parentWorld = newParentId == -1 ? QMatrix4x4() : sceneTransformOf(newParentId);
    const QMatrix4x4 local = parentWorld.inverted() * world;

    // Decompose local = T * R * S. Fails exactly when there is shear, which
    // happens when a non-uniformly scaled parent is rotated relative to the child.
    QVector3D axes[3] = {local.column(0).toVector3D(), local.column(1).toVector3D(),
                         local.column(2).toVector3D()};
    QVector3D scale(axes[0].length(), axes[1].length(), axes[2].length());
    if (QVector3D::dotProduct(QVector3D::crossProduct(axes[0], axes[1]), axes[2]) < 0.0f)
        scale.setX(-scale.x()); // mirrored
    for (int i = 0; i < 3; ++i)
        axes[i] /= (scale[i] == 0.0f ? 1.0f : scale[i]);

    const float shear = std::abs(QVector3D::dotProduct(axes[0], axes[1])) +
                        std::abs(QVector3D::dotProduct(axes[0], axes[2])) +
                        std::abs(QVector3D::dotProduct(axes[1], axes[2]));
    const bool sheared = shear > 1e-3f;

    const QQuaternion rotation = QQuaternion::fromAxes(axes[0], axes[1], axes[2]).normalized();
    const QVector3D translation = local.column(3).toVector3D();

    const bool ok = m_model->setParent(id, newParentId, translation, rotation, scale);
    return {{QStringLiteral("ok"), ok},
            {QStringLiteral("sheared"), sheared},
            {QStringLiteral("message"),
             sheared ? QStringLiteral("World transform contains shear; result is approximate")
                     : QString()}};
}

void SceneBridge::touchTransforms()
{
    ++m_transformRevision;
    emit sceneTransformsChanged();
}

} // namespace spatialae::proto

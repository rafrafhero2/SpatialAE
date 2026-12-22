#pragma once

#include <QtCore/QHash>
#include <QtCore/QTimer>
#include <QtCore/QObject>
#include <QtCore/QPointer>
#include <QtCore/QVariant>
#include <QtGui/QMatrix4x4>
#include <QtGui/QQuaternion>
#include <QtGui/QVector3D>
#include <QtQml/QQmlComponent>
#include <QtQml/qqmlregistration.h>
#include <QtQuick3D/QQuick3DObject>

namespace spatialae::proto {

class ProtoSceneModel;

// Mirrors a ProtoSceneModel into the Qt Quick 3D scene graph.
//
// Qt Quick 3D's Node/Model classes are private C++ API, so nodes are created
// from a QML delegate component and driven through the public QQuick3DObject
// API (setParentItem) and the meta-object system (QMetaProperty writes).
// The model stays the single source of truth; nodes are a render cache.
class SceneBridge : public QObject
{
    Q_OBJECT
    QML_ELEMENT

    Q_PROPERTY(spatialae::proto::ProtoSceneModel *model READ model WRITE setModel NOTIFY modelChanged)
    Q_PROPERTY(QQuick3DObject *root READ root WRITE setRoot NOTIFY rootChanged)
    Q_PROPERTY(QQmlComponent *delegate READ delegate WRITE setDelegate NOTIFY delegateChanged)
    Q_PROPERTY(int nodeCount READ nodeCount NOTIFY nodeCountChanged)
    Q_PROPERTY(int transformRevision READ transformRevision NOTIFY sceneTransformsChanged)

public:
    explicit SceneBridge(QObject *parent = nullptr);
    ~SceneBridge() override;

    ProtoSceneModel *model() const { return m_model; }
    void setModel(ProtoSceneModel *model);
    QQuick3DObject *root() const { return m_root; }
    void setRoot(QQuick3DObject *root);
    QQmlComponent *delegate() const { return m_delegate; }
    void setDelegate(QQmlComponent *delegate);
    int nodeCount() const { return static_cast<int>(m_nodes.size()); }
    int transformRevision() const { return m_transformRevision; }

    Q_INVOKABLE QQuick3DObject *nodeFor(int id) const { return m_nodes.value(id); }
    Q_INVOKABLE QVector3D scenePositionOf(int id) const;
    Q_INVOKABLE QQuaternion sceneRotationOf(int id) const;
    // Scene rotation of the object's parent (identity for root objects).
    Q_INVOKABLE QQuaternion parentSceneRotationOf(int id) const;
    // Converts a scene-space position into the object's parent space.
    Q_INVOKABLE QVector3D sceneToParentSpace(int id, QVector3D scenePosition) const;
    // {valid, center, radius} of the given objects (all objects when empty).
    Q_INVOKABLE QVariantMap sceneBounds(const QList<int> &ids = {}) const;
    // Flat [child, parent, child, parent, ...] scene positions for link lines.
    Q_INVOKABLE QVariantList parentLinkSegments(int maxLinks = 4000) const;
    // Reparents while keeping the world transform. Returns
    // {ok, sheared, message}. `sheared` means the world transform could not
    // be expressed exactly as T*R*S under the new parent.
    Q_INVOKABLE QVariantMap reparentKeepWorld(int id, int newParentId);

    // Milliseconds spent creating nodes during the last model rebuild.
    Q_INVOKABLE double lastCreationMs() const { return m_lastCreationMs; }

signals:
    void modelChanged();
    void rootChanged();
    void delegateChanged();
    void nodeCountChanged();
    void sceneTransformsChanged();

private:
    void rebuild();
    void destroyAll();
    void createNode(int id);
    void applyParent(int id);
    void applyTransform(int id);
    void applySelection();
    QMatrix4x4 sceneTransformOf(int id) const;
    void touchTransforms();

    QPointer<ProtoSceneModel> m_model;
    QPointer<QQuick3DObject> m_root;
    QPointer<QQmlComponent> m_delegate;
    // QPointer: nodes are QObject children of root and may be destroyed by the
    // QML engine (e.g. at shutdown) before this bridge.
    QHash<int, QPointer<QQuick3DObject>> m_nodes;
    QList<int> m_selectedMirror;
    // Nodes waiting for incremental deletion (SPATIALAE_BRIDGE_DELETE=chunk).
    QList<QPointer<QQuick3DObject>> m_graveyard;
    QTimer *m_graveyardTimer = nullptr;
    int m_transformRevision = 0;
    double m_lastCreationMs = 0.0;
    qint64 m_creationNs = 0;
};

} // namespace spatialae::proto

#pragma once

#include <QtCore/QHash>
#include <QtCore/QList>
#include <QtCore/QObject>
#include <QtCore/QString>
#include <QtCore/QVariant>
#include <QtGui/QColor>
#include <QtGui/QQuaternion>
#include <QtGui/QVector3D>
#include <QtQml/qqmlregistration.h>

#include <vector>

namespace spatialae::proto {

// Minimal stand-in for the future core SceneData, used to test the
// "C++ owns the scene, Qt Quick 3D only renders it" architecture.
//
// Objects have stable integer ids. Transforms are local to the parent.
// Rotation is stored as a quaternion so the prototype never depends on an
// Euler order (Qt's ZXY vs After Effects' X->Y->Z order).
class ProtoSceneModel : public QObject
{
    Q_OBJECT
    QML_ELEMENT

    Q_PROPERTY(int count READ count NOTIFY countChanged)
    Q_PROPERTY(QList<int> selection READ selection NOTIFY selectionChanged)
    Q_PROPERTY(int primarySelection READ primarySelection NOTIFY selectionChanged)
    Q_PROPERTY(int structureRevision READ structureRevision NOTIFY structureChanged)

public:
    enum SelectMode { Replace, Toggle, Add };
    Q_ENUM(SelectMode)

    struct Object
    {
        int id = 0;
        QString name;
        QString kind; // cube, sphere, cylinder, cone, null, camera
        int parentId = -1;
        QVector3D position;
        QQuaternion rotation;
        QVector3D scale{1.0f, 1.0f, 1.0f};
        QColor color;
    };

    explicit ProtoSceneModel(QObject *parent = nullptr);

    int count() const { return static_cast<int>(m_objects.size()); }
    QList<int> selection() const { return m_selection; }
    int primarySelection() const { return m_selection.isEmpty() ? -1 : m_selection.last(); }
    int structureRevision() const { return m_structureRevision; }

    // --- Building -----------------------------------------------------------
    Q_INVOKABLE int addObject(const QString &kind, const QString &name, int parentId,
                              QVector3D position, QVector3D eulerDegrees, QVector3D scale,
                              QColor color);
    Q_INVOKABLE void clear();
    Q_INVOKABLE void buildDemoScene();
    // `count` objects: groups of up to 10 children under null parents, spread on a grid.
    Q_INVOKABLE void buildStressScene(int count);

    // --- Queries -------------------------------------------------------------
    Q_INVOKABLE bool contains(int id) const { return m_index.contains(id); }
    Q_INVOKABLE QList<int> ids() const;
    Q_INVOKABLE QString name(int id) const;
    Q_INVOKABLE QString kind(int id) const;
    Q_INVOKABLE int parentOf(int id) const;
    Q_INVOKABLE QList<int> childrenOf(int id) const;
    Q_INVOKABLE QVector3D position(int id) const;
    Q_INVOKABLE QQuaternion rotation(int id) const;
    Q_INVOKABLE QVector3D eulerRotation(int id) const;
    Q_INVOKABLE QVector3D scale(int id) const;
    Q_INVOKABLE QColor color(int id) const;
    Q_INVOKABLE bool isAncestor(int ancestorId, int id) const;
    // Depth-first outline for the hierarchy panel: [{id, name, kind, depth}].
    Q_INVOKABLE QVariantList outline(int maxEntries = 2000) const;

    // --- Editing -------------------------------------------------------------
    Q_INVOKABLE void setPosition(int id, QVector3D position);
    Q_INVOKABLE void setRotation(int id, QQuaternion rotation);
    Q_INVOKABLE void setScale(int id, QVector3D scale);
    // Changes the parent. The caller supplies the new local transform so the
    // object keeps its world placement (computed from the rendered scene).
    // Returns false for unknown ids or when it would create a cycle.
    Q_INVOKABLE bool setParent(int id, int parentId, QVector3D localPosition,
                               QQuaternion localRotation, QVector3D localScale);

    // --- Selection -----------------------------------------------------------
    Q_INVOKABLE void select(int id, int mode = Replace);
    Q_INVOKABLE void setSelection(const QList<int> &ids);
    Q_INVOKABLE void clearSelection();
    Q_INVOKABLE bool isSelected(int id) const { return m_selection.contains(id); }
    // Selected objects that have no selected ancestor (move these, not their children).
    Q_INVOKABLE QList<int> topLevelSelection() const;

    const Object *find(int id) const;

signals:
    void countChanged();
    void selectionChanged();
    void structureChanged();
    void objectAdded(int id);
    void parentChanged(int id);
    void transformChanged(int id);
    void cleared();

private:
    Object *findMutable(int id);
    void bumpStructure();
    void beginBatch() { m_batching = true; }
    void endBatch();

    std::vector<Object> m_objects;
    QHash<int, qsizetype> m_index; // id -> position in m_objects
    QList<int> m_selection;
    int m_nextId = 1;
    int m_structureRevision = 0;
    bool m_batching = false;    // defer count/structure signals while building
    bool m_batchDirty = false;
};

} // namespace spatialae::proto

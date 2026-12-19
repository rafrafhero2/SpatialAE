#pragma once

#include "Scene/SceneData.h"

#include <QtCore/QAbstractItemModel>
#include <QtQml/qqmlregistration.h>

namespace raf3d::ui {

// The scene hierarchy as a tree for the hierarchy panel (QML TreeView).
// Reads SceneData; holds no scene state of its own. Rows follow each
// parent's child order, which for an imported comp is AE's layer order.
class SceneTreeModel : public QAbstractItemModel
{
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("SceneTreeModel is provided by SceneViewModel.")

public:
    enum Role {
        NameRole = Qt::UserRole + 1,
        ObjectIdRole, // qint64
        KindRole,     // "layer", "null", "camera", "light", "model"
        DetailRole,   // short type description, e.g. "Camera, two-node"
        AeIndexRole,  // AE layer number (1-based), 0 when not from AE
        ShownRole,    // AE video switch
        LockedRole,
        Is3DRole,
        WarningRole,  // the import reported something about this object
        SelectedRole,
    };
    Q_ENUM(Role)

    explicit SceneTreeModel(QObject *parent = nullptr);

    // Rebuilds from `scene` (kept by pointer; must outlive the next reset).
    void reset(const scene::SceneData *scene, QSet<scene::ObjectId> warnings);
    // Updates SelectedRole after the scene's selection changed.
    void selectionChanged(const QSet<scene::ObjectId> &before, const QSet<scene::ObjectId> &after);

    [[nodiscard]] QModelIndex indexOf(scene::ObjectId id) const;

    QModelIndex index(int row, int column, const QModelIndex &parent = {}) const override;
    QModelIndex parent(const QModelIndex &child) const override;
    int rowCount(const QModelIndex &parent = {}) const override;
    int columnCount(const QModelIndex &parent = {}) const override;
    QVariant data(const QModelIndex &index, int role = Qt::DisplayRole) const override;
    QHash<int, QByteArray> roleNames() const override;

private:
    [[nodiscard]] QList<scene::ObjectId> childrenOf(scene::ObjectId parent) const;
    [[nodiscard]] static scene::ObjectId idOf(const QModelIndex &index);

    const scene::SceneData *m_scene = nullptr;
    QSet<scene::ObjectId> m_warnings;
};

} // namespace raf3d::ui

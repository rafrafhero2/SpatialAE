#pragma once

#include <QtCore/QAbstractListModel>
#include <QtCore/QList>
#include <QtCore/QString>
#include <QtQml/qqmlregistration.h>

namespace spatialae::ui {

// The snapshots or models the textured view shows, for a Repeater3D.
// Updates row by row: an item is the same as long as its layer and file are,
// so adding, removing or editing one layer never reloads the others. The
// object id is only a role, because every scene rebuild may number objects
// differently;
// so are a 2D layer's placement and order.
class AssetItemModel : public QAbstractListModel
{
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("owned by ViewportAssets")

public:
    enum Role { ObjectIdRole = Qt::UserRole + 1, FileRole, PlacementRole, OrderRole };

    struct Item
    {
        qint64 layerId = 0;
        qint64 objectId = 0;
        QString file;
        // 2D layers: where After Effects composites them, "behind" or "front"
        // of the 3D layers, or "plane" (between 3D layers: at their real
        // place). Empty for 3D layers and models.
        QString placement;
        int order = 0; // 2D layers: 1 is the topmost layer of the comp
    };

    using QAbstractListModel::QAbstractListModel;

    [[nodiscard]] int rowCount(const QModelIndex &parent = {}) const override
    {
        return parent.isValid() ? 0 : static_cast<int>(m_items.size());
    }
    [[nodiscard]] QVariant data(const QModelIndex &index, int role) const override;
    [[nodiscard]] QHash<int, QByteArray> roleNames() const override;

    [[nodiscard]] const QList<Item> &items() const { return m_items; }
    // True when rows were added or removed.
    bool sync(const QList<Item> &items);

private:
    QList<Item> m_items;
};

} // namespace spatialae::ui

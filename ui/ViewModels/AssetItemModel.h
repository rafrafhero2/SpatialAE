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
// differently.
class AssetItemModel : public QAbstractListModel
{
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("owned by ViewportAssets")

public:
    enum Role { ObjectIdRole = Qt::UserRole + 1, FileRole };

    struct Item
    {
        qint64 layerId = 0;
        qint64 objectId = 0;
        QString file;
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

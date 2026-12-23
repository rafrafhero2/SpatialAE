#include "AssetItemModel.h"

#include <algorithm>

namespace spatialae::ui {

QVariant AssetItemModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || index.row() >= m_items.size())
        return {};
    const Item &i = m_items[index.row()];
    if (role == ObjectIdRole)
        return i.objectId;
    if (role == PlacementRole)
        return i.placement;
    if (role == OrderRole)
        return i.order;
    return role == FileRole ? QVariant(i.file) : QVariant();
}

QHash<int, QByteArray> AssetItemModel::roleNames() const
{
    return {{ObjectIdRole, "objectId"}, {FileRole, "file"}, {PlacementRole, "placement"}, {OrderRole, "order"}};
}

bool AssetItemModel::sync(const QList<Item> &items)
{
    bool changed = false;
    const auto same = [](const Item &a, const Item &b) { return a.layerId == b.layerId && a.file == b.file; };
    for (int row = static_cast<int>(m_items.size()) - 1; row >= 0; --row) {
        const Item &have = m_items[row];
        if (std::none_of(items.cbegin(), items.cend(), [&](const Item &i) { return same(i, have); })) {
            beginRemoveRows({}, row, row);
            m_items.removeAt(row);
            endRemoveRows();
            changed = true;
        }
    }
    for (const Item &want : items) {
        const auto it = std::find_if(m_items.begin(), m_items.end(), [&](const Item &i) { return same(i, want); });
        const int row = static_cast<int>(it - m_items.begin());
        if (it == m_items.end()) {
            beginInsertRows({}, row, row);
            m_items.append(want);
            endInsertRows();
            changed = true;
        } else if (it->objectId != want.objectId || it->placement != want.placement || it->order != want.order) {
            QList<int> roles;
            if (it->objectId != want.objectId)
                roles << ObjectIdRole;
            if (it->placement != want.placement)
                roles << PlacementRole;
            if (it->order != want.order)
                roles << OrderRole;
            *it = want;
            emit dataChanged(index(row), index(row), roles);
        }
    }
    return changed;
}

} // namespace spatialae::ui

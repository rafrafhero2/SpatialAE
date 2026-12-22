#pragma once

#include "Scene/ObjectId.h"

#include <QtCore/QFlags>
#include <QtCore/QHash>
#include <QtCore/QSet>

namespace spatialae::scene {

enum class ChangeFlag : quint32 {
    Name = 1u << 0,
    Transform = 1u << 1, // local transform; descendants' world matrices change too
    Hierarchy = 1u << 2, // parent or position among siblings
    Visibility = 1u << 3,
    Lock = 1u << 4,
    Data = 1u << 5, // camera / light / layer / model data
    Animation = 1u << 6,
    Sync = 1u << 7,
    Dimension = 1u << 8, // 2D / 3D
};
Q_DECLARE_FLAGS(ChangeFlags, ChangeFlag)
Q_DECLARE_OPERATORS_FOR_FLAGS(ChangeFlags)

// What changed in a SceneData since the last SceneData::takeChanges().
//
// Lets the viewport and the sync layer update incrementally instead of
// rebuilding the whole scene. An object created and then deleted before
// takeChanges() appears in neither set. `changed` never lists objects that
// are in `added` or `removed`.
struct ChangeSet
{
    QSet<ObjectId> added;
    QSet<ObjectId> removed;
    QHash<ObjectId, ChangeFlags> changed;
    bool settingsChanged = false;
    bool selectionChanged = false;
    bool reset = false; // whole scene replaced (clear or load): rebuild everything

    [[nodiscard]] bool isEmpty() const
    {
        return added.isEmpty() && removed.isEmpty() && changed.isEmpty() && !settingsChanged &&
               !selectionChanged && !reset;
    }
};

} // namespace spatialae::scene

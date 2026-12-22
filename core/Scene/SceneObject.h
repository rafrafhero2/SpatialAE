#pragma once

#include "Animation/Animation.h"
#include "Math/Transform.h"
#include "Scene/ObjectId.h"
#include "Scene/SceneTypes.h"

#include <QtCore/QList>
#include <QtCore/QString>

#include <variant>

namespace spatialae::scene {

using ObjectData = std::variant<std::monostate, LayerData, ModelData, CameraData, LightData>;

// One object in a SceneData. Read through SceneData::object(); change only
// through SceneData so hierarchy, validation and change tracking stay correct.
struct SceneObject
{
    ObjectId id;
    ObjectType type = ObjectType::Null;
    QString name; // display only, not identity; may repeat
    ObjectId parent; // invalid = top level
    QList<ObjectId> children; // ordered; order is meaningful (AE layer order)
    math::Transform transform; // local: relative to the parent
    bool visible = true;
    bool locked = false;
    // False for an AE 2D layer: composited in comp space, not placed in the
    // 3D scene (its transform still applies to 3D children; Z values are
    // ignored). Cameras, lights and models are always 3D.
    bool is3D = true;
    // Matches `type`: monostate for Null, LayerData for Layer, and so on.
    ObjectData data;
    anim::AnimationContainer animation;
    SyncInfo sync;
    // Bumped on every change to this object (any field). Compared with
    // sync.syncedRevision to find unsynced edits.
    quint64 revision = 1;

    [[nodiscard]] const LayerData *layer() const { return std::get_if<LayerData>(&data); }
    [[nodiscard]] const ModelData *model() const { return std::get_if<ModelData>(&data); }
    [[nodiscard]] const CameraData *camera() const { return std::get_if<CameraData>(&data); }
    [[nodiscard]] const LightData *light() const { return std::get_if<LightData>(&data); }
    [[nodiscard]] bool hasUnsyncedChanges() const { return revision != sync.syncedRevision; }
};

// Default type-specific data for a type.
ObjectData defaultDataFor(ObjectType type);
// True when `data` holds the alternative that belongs to `type`.
bool dataMatchesType(const ObjectData &data, ObjectType type);
// Empty when the values are usable (finite, in range).
QStringList validateObjectData(const ObjectData &data);

} // namespace spatialae::scene

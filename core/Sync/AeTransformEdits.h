#pragma once

// Turns a viewport manipulation into After Effects property values.
//
// The viewport's transform gizmo works in SpatialAe world space (move by an
// offset, rotate about a world axis, scale along the object's own axes).
// After Effects stores Position, X/Y/Z Rotation and Scale per layer, in the
// parent's space and AE units. These functions compute the new values for
// one layer from the scene SpatialAe built from that layer's current values
// (sync::importAeComp), using the central conversions in Math/AeCoordinates.
// They only compute values; the caller applies them as pending edits
// (AeEditSession::setValue), which decides whether a property may be written
// (expressions, keyframes at the current time, locked layers).
//
// Rules:
// - Move changes Position (each separated dimension on its own). For an
//   object aimed at a point of interest (two-node camera, aimed light),
//   `movePointOfInterest` moves the point of interest by the same offset,
//   so the object keeps its direction; otherwise it turns to keep aiming.
// - Rotate changes X/Y/Z Rotation and keeps Orientation, choosing the angles
//   closest to the current ones. 2D layers turn only about their Z axis.
//   Under a non-uniformly scaled parent a world rotation cannot be matched
//   exactly by a rotation alone; the result is then marked approximate.
// - Scale multiplies Scale along the layer's own X, Y and Z (AE's Scale is
//   always local). Cameras and lights have no Scale.
// - Match camera sets an AE camera so it sees what a given camera sees
//   (a SpatialAe camera rig): Position, the Point of Interest of a two-node
//   camera, X/Y/Z Rotation (Orientation is kept) and Zoom. Under a parent
//   the values are in the parent's space; under a non-uniformly scaled
//   parent the rotation is the closest one (marked approximate).

#include "Math/Quat.h"
#include "Math/Vec3.h"
#include "Scene/SceneData.h"
#include "Sync/AeCompSnapshot.h"
#include "Sync/AeEdits.h"

#include <QtCore/QList>
#include <QtCore/QString>

namespace spatialae::sync {

struct AeValueChange
{
    AeTarget target;
    QList<double> value;
};

struct AeTransformEdit
{
    QList<AeValueChange> changes; // only properties whose value changes
    QString error;                // the layer cannot be changed this way
    bool approximate = false;     // rotation under a non-uniformly scaled parent

    [[nodiscard]] bool ok() const { return error.isEmpty(); }
};

AeTransformEdit aeMoveLayer(const scene::SceneData &scene, scene::ObjectId object, const AeLayer &layer,
                            const math::Vec3 &worldOffset, bool movePointOfInterest = true);
AeTransformEdit aeRotateLayer(const scene::SceneData &scene, scene::ObjectId object, const AeLayer &layer,
                              const math::Vec3 &worldAxis, double degrees);
AeTransformEdit aeScaleLayer(const AeLayer &layer, const math::Vec3 &factors);

// A camera at `worldPosition`, turned by `worldRotation` (SpatialAe world space,
// looking down local -Z, +Y up), with AE zoom `zoom` (pixels).
// `worldPointOfInterest` is what a two-node camera aims at (ignored for
// one-node cameras); it need not be on the view axis (the rotation makes up
// the difference) but must not be at the camera.
struct AeCameraPose
{
    math::Vec3 position;
    math::Quat rotation;
    double zoom = 0.0;
    math::Vec3 pointOfInterest;
};
AeTransformEdit aeMatchCamera(const scene::SceneData &scene, scene::ObjectId object, const AeLayer &layer,
                              const AeCameraPose &pose);

} // namespace spatialae::sync

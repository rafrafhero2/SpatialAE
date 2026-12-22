#pragma once
// A camera rig as After Effects layers (docs/decisions/0002, D2 and D4).
//
// Each rig mode is a fixed chain of 3D nulls ending in a camera, chosen so
// that every rig control is exactly one AE property through an affine map
// (ae = a * control + b). Keys on a control are then exactly keys on that
// property: times, interpolation and influence unchanged, speeds and spatial
// tangents multiplied by `a` (anim::affineKeys).
//
//   Free             Root -> Pan -> Camera (one-node)
//   Free, look-at    Camera (two-node): Position and Point of Interest
//   Orbit            Root (pivot) -> Azimuth -> Elevation -> Camera
//   Advanced         Root -> Azimuth -> Elevation -> Head -> Camera
//
// Two layers are used where AE's per-layer rotation order (Rx * Ry * Rz, X
// outermost; measured) cannot give the rig's Ry * Rx: azimuth before
// elevation, pan before tilt, head pan before head tilt. Signs follow from
// the axis change A = diag(1, -1, -1): A Rx(t) A = Rx(t), A Ry(t) A = Ry(-t),
// A Rz(t) A = Rz(-t). A null's children are positioned in comp pixels, so a
// square-pixel X offset (Truck) is divided by the pixel aspect.
//
// The chain's composed matrix equals the rig's own pose (camera::rigPose) at
// every value: tests/unit/tst_rigaelayers.cpp checks it for every mode and
// pixel aspect.
#include "Camera/CameraRig.h"
#include "Math/AeCoordinates.h"
#include "Math/Mat4.h"
#include "Sync/AeEdits.h"

#include <QtCore/QList>
#include <QtCore/QString>

namespace spatialae::sync {

enum class RigPart { Root, Pan, Azimuth, Elevation, Head, Camera };
QString rigPartName(RigPart part); // "root", "pan", ...

// The rig's own transform: the Root null's Rotation and Scale (its Position
// is the rig's position or pivot). AE values.
struct RigRootTransform
{
    math::Vec3 rotation;                  // X/Y/Z Rotation, degrees
    math::Vec3 scale{100.0, 100.0, 100.0}; // percent
    bool operator==(const RigRootTransform &) const = default;
};

struct RigChainLayer
{
    RigPart part = RigPart::Root;
    bool camera = false;
    bool twoNode = false;
    // X, Y and Z Position are separate (each a control of its own: Orbit's
    // Distance, Advanced's Truck / Pedestal / Distance).
    bool separatePosition = false;
    // AE values: Position in comp space for the first layer, in the previous
    // layer's space for the others. Anchor Point is 0 (nulls) / none (camera).
    math::AeTransformValues values;
    math::Vec3 pointOfInterest; // two-node camera: same space as Position
    double zoom = 0.0;          // camera
};

struct RigChain
{
    QList<RigChainLayer> layers; // parent first
    bool ok = false;
};

// The chain for a rig's current values (camera::rigAtTime for a time).
// `targetWorld` is the rig's resolved target in SpatialAe world (camera::resolveTarget).
// Path rigs are not handled here (ok = false).
RigChain rigLayerChain(const camera::CameraRig &rig, const math::Vec3 &targetWorld, const math::CompFrame &comp,
                       const RigRootTransform &root = {});

// SpatialAe world matrix of the chain's camera (camera local -> world), composed
// from the layers' AE values exactly as imported AE layers are.
math::Mat4 rigChainCameraWorld(const RigChain &chain, const math::CompFrame &comp);

// Creates `chain` as native layers in `session` (static values, parented in
// chain order, the first layer top level), as one undo step. `ids` gives one
// unused native id per layer (AeEditSession::kNativeIdMax or below). Layers
// are named "<rigName>" (the camera) and "<rigName> <Part>". Nothing is left
// behind on failure. Returns why it failed, or an empty string.
QString createRigLayers(AeEditSession &session, const RigChain &chain, const QList<qint64> &ids,
                        const QString &rigName);

// One rig control as one AE property: ae = a * control + b.
struct RigControlMap
{
    QString control; // RigAnimation id: "pan", "azimuth", ...
    RigPart part = RigPart::Root;
    AeEditProperty property = AeEditProperty::Position;
    int dimension = -1; // -1: the whole value
    double a = 1.0;
    double b = 0.0;
};

// The maps of a mode's controls (Free with look-at: `lookAt`).
QList<RigControlMap> rigControlMaps(camera::RigMode mode, bool lookAt, const math::CompFrame &comp);

} // namespace spatialae::sync

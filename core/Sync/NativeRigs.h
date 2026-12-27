#pragma once

// Camera rigs as native layers (docs/decisions/0002, D1-D2).
//
// A rig is the chain of native layers rigLayerChain() describes. Each layer
// carries tags (AeEditSession::kNativeTagPrefix):
//   spatialae:rig=<rig id>   spatialae:part=<root|pan|azimuth|elevation|head|tilt|camera>
// (a commit's nulls for motion layers: part=motion and
//   spatialae:motionLayer=<track id>)
// and the camera layer also the rig's own settings:
//   spatialae:mode=<free|orbit|advanced>   spatialae:lookAt   spatialae:flyStep=<px>
//   spatialae:target=<AE layer id>   spatialae:stash=<JSON keys of controls the mode lacks>
//
// The rig's controls are read back from the layers through the D2 maps
// (ae = a * control + b) and written to them the same way, so a rig needs no
// store of its own: undo, redo, saving and the scene see only layers.
//
// Limits, stated:
//   - A layer target is placed where the layer is when it is chosen; the
//     rig does not follow a moving layer (that needs an expression or a
//     bake at commit, phase F).
//   - Position and target keys are AE spatial keys (one speed per key, a
//     path between keys). The rig's own key lists were per-axis: they
//     convert exactly when every axis has the same ease (Easy Ease, linear,
//     hold); other eases are converted approximately and reported.
//   - Rigs in Path mode are not native (phase C makes the path Root
//     Position keys).

#include "Camera/CameraRig.h"
#include "Camera/RigAnimation.h"
#include "Math/AeCoordinates.h"
#include "Sync/AeEdits.h"
#include "Sync/AeRigLayers.h"

#include <QtCore/QJsonObject>
#include <QtCore/QList>
#include <QtCore/QString>
#include <QtCore/QStringList>

#include <optional>
#include <utility>

namespace spatialae::sync {

struct NativeRig
{
    QString id;
    camera::RigMode mode = camera::RigMode::Orbit;
    bool lookAt = false;
    qint64 targetLayer = 0;
    double flyStep = 100.0;
    QJsonObject stash; // control -> keys (aeKeysToAnim form) kept for another mode
    QList<std::pair<RigPart, qint64>> layers; // parent first
    // The top layer's parent (0: none). Under a parent the Position and
    // target controls are in the parent's space, not the comp's: they are
    // read and written as comp points only for top-level rigs.
    qint64 parentLayer = 0;

    [[nodiscard]] qint64 layer(RigPart part) const;
    [[nodiscard]] qint64 cameraLayer() const { return layer(RigPart::Camera); }
    [[nodiscard]] qint64 topLayer() const { return layers.isEmpty() ? 0 : layers.first().second; }
    [[nodiscard]] QList<qint64> layerIds() const;
};

// Tag placed strictly on AE camera/null layers created when committing a
// unified SpatialAe camera rig (used to hide only generated baked outputs inside
// SpatialAe without touching ordinary AE cameras/nulls or the editable rig).
inline constexpr auto kBakedOutputTag = "spatialae:bakedOutput";

// The rigs among `snapshot`'s native layers whose chain is complete, in the
// order their camera layers were created.
QList<NativeRig> nativeRigs(const AeCompSnapshot &snapshot);
// The rig `layerId` belongs to, if any.
QString nativeRigOf(const AeLayer &layer);
// True only for AE layers explicitly tagged with kBakedOutputTag during commit.
bool isBakedOutputLayer(const AeLayer &layer);

// The rig's controls at `sampled`'s time, with the keys of `keyed` (the
// unsampled preview) as rig keys. Values outside the rig's own (layer
// rotation of a part, Root Scale) are not controls and are not read.
std::optional<camera::CameraRig> readNativeRig(const AeCompSnapshot &sampled, const AeCompSnapshot &keyed,
                                               const NativeRig &rig, const math::CompFrame &comp);

struct NativeRigWrite
{
    // Key times need the comp's exact frame duration (snapped to frames).
    std::optional<AeTime> frameDuration;
    std::optional<AeTime> now; // the playhead, for value edits of keyed controls
    qint64 *nextId = nullptr;  // native ids are taken from here (decreasing)
    QStringList *notes = nullptr; // approximations, in words
};

// The longest shake a commit bakes, in frames (a key per frame, per property).
inline constexpr qint64 kMaxBakedFrames = 7200;

// Makes the rig's layers from `rig` (values as they are, keys from its
// animation), as one undo step. `targetWorld`: the rig's target now.
QString createNativeRig(AeEditSession &session, const camera::CameraRig &rig, const math::Vec3 &targetWorld,
                        const math::CompFrame &comp, const NativeRigWrite &write);

// Compiles/expands a unified camera::CameraRig into After Effects layers inside
// `session` at commit time (Free/Orbit/Advanced -> AE null hierarchy + camera;
// Path/preset -> two-node AE camera with path keys, or baked when progress is
// animated). Returns why it failed, or an empty string.
// When `outPathCameraId` is non-null, a Path rig writes its created temp camera
// layer id there so the caller can track its `spatialae:rig=<id>` tag after commit.
// `targetWorld`: the target without the rig's motion layers
// (camera::withoutMotionLayers). Every enabled motion layer of a value the mode
// uses becomes one null with that layer's keys and eases (rigLayerChain);
// those of the lens values are summed on the camera, one key per frame when
// more than one track is eased (said in `write.notes`).
// The rig's shake (camera::CameraShake): the camera hangs under a Mount null and
// its own Position and X/Y/Z Rotation hold the shake, one key per frame or
// wiggle(); a camera with a Point of Interest (Path, Free looking at its
// target) is baked whole, or gets wiggle() on top of its own keys.
QString expandRigForCommit(AeEditSession &session, const camera::CameraRig &rig, const math::Vec3 &targetWorld,
                           const math::CompFrame &comp, const NativeRigWrite &write,
                           const camera::PathContext &pathContext, QString *outSummary = nullptr,
                           qint64 *outPathCameraId = nullptr);

// Writes what changed from `before` (as readNativeRig gave it) to `after`:
// values, keys, name, target, fly step. A mode or look-at change remakes the
// layers (keys of controls the new mode lacks wait in the stash). One undo
// step unless the caller has a group open.
QString writeNativeRig(AeEditSession &session, const NativeRig &info, const camera::CameraRig &before,
                       const camera::CameraRig &after, const math::Vec3 &targetWorld, const math::CompFrame &comp,
                       const NativeRigWrite &write);

QString removeNativeRig(AeEditSession &session, const NativeRig &info);

// Deletes layers the way the Delete key does (AeEditSession::deleteLayers:
// native layers go, After Effects layers are deleted by the next commit).
// A layer of a camera rig takes the whole rig with it. Layers parented to
// a deleted one are unparented first, keeping their place (as After
// Effects does); a rig aimed at a deleted layer keeps aiming at the point
// where it is. Refused as a whole (nothing changed is left to the caller's
// group) when a layer cannot be deleted or a child cannot keep its place.
// `deleted` receives the layers deleted.
// After a commit made native layers After Effects layers (`created`: the
// commit's temporary id, which is the native id, to AE's id; `after`: the
// read after the commit): the tags of AE layers to keep from now on (the
// committed layers' SpatialAe tags under their AE ids, a rig's target layer
// mapped to AE's id too; tags of layers no longer in `after` dropped), and
// in `stillNative` the native layers AE did not create.
QMap<qint64, QStringList> committedLayerTags(const QList<AeLayer> &native, const QHash<qint64, qint64> &created,
                                             const AeCompSnapshot &after, QMap<qint64, QStringList> tags,
                                             QList<AeLayer> *stillNative);

QString deleteLayersWithRigs(AeEditSession &session, const QList<qint64> &layerIds, QList<qint64> *deleted = nullptr);

// One control of a rig and the layer property it is (D2): ae = a * control + b,
// or a comp-space point.
struct NativeControl
{
    QString control;
    AeTarget target;
    double a = 1.0;
    double b = 0.0;
    bool point = false;
};
QList<NativeControl> nativeRigControls(const NativeRig &info, const math::CompFrame &comp);
std::optional<NativeControl> nativeRigControl(const NativeRig &info, const QString &control,
                                              const math::CompFrame &comp);
// The control's property value in `snapshot` (AE units, as setValue takes it).
QList<double> nativeControlValue(const AeCompSnapshot &snapshot, const NativeControl &control);

} // namespace spatialae::sync

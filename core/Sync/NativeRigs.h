#pragma once

// Camera rigs as native layers (docs/decisions/0002, D1-D2).
//
// A rig is the chain of native layers rigLayerChain() describes. Each layer
// carries tags (AeEditSession::kNativeTagPrefix):
//   raf:rig=<rig id>   raf:part=<root|pan|azimuth|elevation|head|camera>
// and the camera layer also the rig's own settings:
//   raf:mode=<free|orbit|advanced>   raf:lookAt   raf:flyStep=<px>
//   raf:target=<AE layer id>   raf:stash=<JSON keys of controls the mode lacks>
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
#include "Math/AeCoordinates.h"
#include "Sync/AeEdits.h"
#include "Sync/AeRigLayers.h"

#include <QtCore/QJsonObject>
#include <QtCore/QList>
#include <QtCore/QString>
#include <QtCore/QStringList>

#include <optional>
#include <utility>

namespace raf3d::sync {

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

// The rigs among `snapshot`'s native layers whose chain is complete, in the
// order their camera layers were created.
QList<NativeRig> nativeRigs(const AeCompSnapshot &snapshot);
// The rig `layerId` belongs to, if any.
QString nativeRigOf(const AeLayer &layer);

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

// Makes the rig's layers from `rig` (values as they are, keys from its
// animation), as one undo step. `targetWorld`: the rig's target now.
QString createNativeRig(AeEditSession &session, const camera::CameraRig &rig, const math::Vec3 &targetWorld,
                        const math::CompFrame &comp, const NativeRigWrite &write);

// Writes what changed from `before` (as readNativeRig gave it) to `after`:
// values, keys, name, target, fly step. A mode or look-at change remakes the
// layers (keys of controls the new mode lacks wait in the stash). One undo
// step unless the caller has a group open.
QString writeNativeRig(AeEditSession &session, const NativeRig &info, const camera::CameraRig &before,
                       const camera::CameraRig &after, const math::Vec3 &targetWorld, const math::CompFrame &comp,
                       const NativeRigWrite &write);

QString removeNativeRig(AeEditSession &session, const NativeRig &info);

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

} // namespace raf3d::sync

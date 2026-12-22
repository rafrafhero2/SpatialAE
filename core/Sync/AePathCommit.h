#pragma once

// A camera path (camera::CameraPath, as its keys camera::PathKeys) as
// keyframe edits on an After Effects two-node camera: Position and Point of
// Interest keys with spatial tangents and temporal ease, and Zoom and Z
// Rotation keys when the path animates them. After Effects then plays the
// path exactly as SpatialAe previewed it (both sample the same keys).
//
// The edits go through AeEditSession like any other: pending until Commit,
// one undo step, verified after the commit.
//
// After Effects' own animation is kept: keys outside the path's time range
// stay, and keys inside it are only replaced when `replaceInRange` is set
// (otherwise the plan is refused and names them).

#include "Camera/CameraPath.h"
#include "Sync/AeEdits.h"

#include <QtCore/QList>
#include <QtCore/QStringList>

namespace spatialae::sync {

struct AePathKeyEdit
{
    AeTarget target;
    AeTime time;
    QList<double> value;
    AeKeyInterpolation interpolation;
};

struct AePathCommitPlan
{
    QString error; // why the path cannot go to this camera, or empty
    QList<std::pair<AeTarget, AeTime>> deletions; // AE keys in the range (replaceInRange)
    QList<AePathKeyEdit> keys;
    QStringList keysInRange; // "Position: 3 keys" when refused for them
    [[nodiscard]] bool ok() const { return error.isEmpty(); }
};

AePathCommitPlan planPathOnCamera(const AeEditSession &session, qint64 layerId, const camera::PathKeys &keys,
                                  bool replaceInRange);

} // namespace spatialae::sync

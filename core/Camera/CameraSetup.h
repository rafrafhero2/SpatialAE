#pragma once

// The camera rigs and viewport bookmarks of one composition, and their JSON.
//
// All are SpatialAe's own: they are saved by SpatialAe (per comp, outside the AE
// project). A rig remains a single unified layer inside SpatialAe and expands to
// After Effects layers only through Commit (or Apply for a single-frame pose
// match). A camera path is a rig in Path mode (CameraRig::path).
//
// JSON (version 2; version 1 kept paths in a "paths" list of their own,
// which is read as Path rigs):
//   { "version": 1,
//     "rigs": [ { "id", "name", "mode": "free"|"orbit"|"advanced",
//                 "position": [x, y, z], "pan", "tilt", "lookAt",
//                 "target": { "layerId", "point": [x, y, z] },
//                 "azimuth", "elevation", "distance",
//                 "truck", "pedestal", "headPan", "headTilt",
//                 "roll", "zoom", "flyStep", "depthOfField",
//                 "focusDistance", "aperture", "progress",
//                 "path": { see cameraPathToJson() },  (Path rigs)
//                 "animation": [ channels, as scene files ],
//                 "motionLayers": [ { "id", "param", "name", "enabled", "value" } ],
//                 "shake": { "enabled", "frequency", "amplitude", "rotation",
//                            "seed", "commit": "bake"|"wiggle" } } ],
//     "bookmarks": [ { "id", "name", "position": [x, y, z],
//                      "rotation": [w, x, y, z], "pivotDistance", "zoom",
//                      "orthographic" } ] }
// Reading is lenient: a missing value takes its default, out-of-range values
// are clamped, and an entry that cannot be used (no id, unknown mode, a
// rotation that is not a rotation) is skipped and reported.

#include "Camera/CameraPath.h"
#include "Camera/CameraRig.h"

#include <QtCore/QJsonObject>
#include <QtCore/QList>
#include <QtCore/QStringList>

namespace spatialae::camera {

// A saved viewport view: where the camera is, where it looks, and its lens.
struct CameraBookmark
{
    QString id;
    QString name;
    math::Vec3 position;
    math::Quat rotation = math::Quat::identity();
    double pivotDistance = 2666.7; // how far in front the view turns around
    double zoom = 0.0;             // AE zoom of the lens; 0: the comp's default
    bool orthographic = false;

    bool operator==(const CameraBookmark &) const = default;
};

struct CameraSetup
{
    QList<CameraRig> rigs;
    QList<CameraBookmark> bookmarks;

    // The path of rig `id` when it is in Path mode.
    [[nodiscard]] const CameraPath *path(const QString &id) const;
    [[nodiscard]] CameraPath *path(const QString &id);
    [[nodiscard]] const CameraRig *rig(const QString &id) const;
    [[nodiscard]] CameraRig *rig(const QString &id);
    [[nodiscard]] int bookmarkIndex(const QString &id) const;
    bool operator==(const CameraSetup &) const = default;
};

inline constexpr int kCameraSetupVersion = 3; // 3: motion layers

QJsonObject cameraSetupToJson(const CameraSetup &setup);
// One rig, as an entry of "rigs".
QJsonObject cameraRigToJson(const CameraRig &rig);

struct CameraSetupParse
{
    CameraSetup setup;
    QStringList problems; // entries skipped, and why
};
CameraSetupParse cameraSetupFromJson(const QJsonObject &json);

// A new random id (no braces).
QString newCameraId();
// `base` followed by the first number not in use: "Orbit Rig 1", "Orbit Rig 2"...
QString nextFreeName(const QStringList &taken, const QString &base);

} // namespace spatialae::camera

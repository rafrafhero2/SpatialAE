#pragma once

// A camera rig as a file of its own (.spae), to keep and to share: what
// "Save Rig Preset" writes and dropping a file on SpatialAe reads.
//
//   { "format": "spatialae.rig-preset", "version": 1,
//     "name": "...", "author": "...",             (author: optional)
//     "duration": seconds,                        (how long it moves)
//     "referenceComp": { "width", "height", "pixelAspect", "frameRate" },
//     "rig": { as in the camera setup (CameraSetup.h), without an id } }
//
// The rig is stored at time 0 (its bar, or its first key, starts there),
// aimed at a point (a layer of another project means nothing), and in the
// pixels of the comp it was made in. placeRigPreset() moves it to a time and
// scales it to a comp, so the framing is the same in a comp of another size.
//
// Reading checks the format and version and refuses what is not a preset; a
// value that is missing or out of range takes its default, and is reported.

#include "Camera/CameraRig.h"
#include "Math/AeCoordinates.h"

#include <QtCore/QByteArray>
#include <QtCore/QString>
#include <QtCore/QStringList>

#include <optional>

namespace spatialae::camera {

inline constexpr int kRigPresetVersion = 1;
inline constexpr const char *kRigPresetSuffix = "spae";
// Larger than any real rig; a file above it is not read.
inline constexpr qint64 kRigPresetMaxBytes = 16 * 1024 * 1024;
inline constexpr int kRigPresetMaxText = 120; // name and author

struct RigPreset
{
    QString name;
    QString author;
    double duration = 0.0;    // seconds; 0: it does not move
    math::CompFrame comp;     // the comp it was made in
    double frameRate = 0.0;   // 0: unknown
    CameraRig rig;            // from time 0, no id
};

// The preset of a rig: its times moved to start at 0, its id and layer target
// left out. `targetWorld` is where a layer target is.
RigPreset makeRigPreset(const CameraRig &rig, const math::Vec3 &targetWorld, const math::CompFrame &comp,
                        double compDuration, double frameRate);

QByteArray rigPresetToJson(const RigPreset &preset);

struct RigPresetParse
{
    std::optional<RigPreset> preset;
    QString error;        // why there is none
    QStringList problems; // what was left out or replaced
};
RigPresetParse rigPresetFromJson(const QByteArray &data);

// The preset's rig in a comp, starting at `at` seconds. A rig that would end
// after the comp starts earlier; one longer than the comp is sped up to fit.
// Either is said in `notes`. The caller gives it an id and a name.
CameraRig placeRigPreset(const RigPreset &preset, const math::CompFrame &comp, double compDuration, double at,
                         QStringList *notes = nullptr);

// Every time of the rig (keys, path, bar) as `offset + factor * time`, eases
// keeping their shape; and every length times `scale` around the comp centre
// (path points are in comp pixels: from `from` to `to`).
void retimeRig(CameraRig &rig, double factor, double offset);
void rescaleRig(CameraRig &rig, const math::CompFrame &from, const math::CompFrame &to);

} // namespace spatialae::camera

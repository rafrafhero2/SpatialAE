#pragma once

// Camera paths: a camera movement designed in SpatialAe and previewed before it
// is committed to After Effects.
//
// A path is a list of points in After Effects comp space (pixels, origin at
// the comp's top-left, +Y down, +Z away from the viewer), each with spatial
// tangents, a time, a point of interest, a zoom and a roll. pathKeys() turns
// it into the exact keyframes that a commit writes to a two-node AE camera
// (Position, Point of Interest, and optionally Zoom and Z Rotation), with
// spatial tangents and temporal ease. The preview samples those same keys
// with anim::sampleKeyframes, which follows After Effects' interpolation, so
// the previewed movement is the movement After Effects will play.
//
// Paths are SpatialAe's own: they are saved with the comp's rigs and bookmarks
// (CameraSetup) and change nothing in After Effects until committed.

#include "Animation/Animation.h"
#include "Animation/KeyEditing.h"
#include "Math/Vec3.h"

#include <QtCore/QJsonObject>
#include <QtCore/QList>
#include <QtCore/QString>
#include <QtCore/QStringList>

#include <optional>

namespace spatialae::camera {

// How a point's spatial tangents are chosen.
enum class PathTangents {
    Auto,   // smooth: along the line from the previous to the next point
    Manual, // as set (dragging a handle)
    Corner, // none: the path bends sharply here
};

// Where the camera looks.
enum class PathAim {
    Target,     // one fixed point of interest (path.target)
    PerPoint,   // each point's own point of interest (a target path)
    AlongPath,  // ahead along the path, path.lookAhead pixels
};

// How the points' times are chosen.
enum class PathTiming {
    ConstantSpeed, // from the path's length: same speed throughout, eased at the ends
    Manual,        // each point's own time
};

struct PathPoint
{
    math::Vec3 position;   // AE comp space, pixels
    math::Vec3 inTangent;  // relative to position (Manual tangents)
    math::Vec3 outTangent;
    PathTangents tangents = PathTangents::Auto;
    double time = 0.0;     // seconds after the path's start (Manual timing)
    math::Vec3 target;     // point of interest here (PerPoint aim)
    double zoom = 0.0;     // AE zoom here, pixels (animateZoom); 0: the path's zoom
    double roll = 0.0;     // Z Rotation here, degrees (animateRoll)
    // The ease of this point's keys, set in the Timeline or Graph Editor;
    // empty: from the path's own eases and timing.
    std::optional<anim::EaseShape> ease;

    bool operator==(const PathPoint &) const = default;
};

struct CameraPath
{
    QString id;
    QString name;
    QString preset; // the preset that made it ("orbit", ...), empty if none
    QList<PathPoint> points;
    double start = 0.0;    // comp time of the first point, seconds
    double duration = 5.0; // ConstantSpeed: first to last point, seconds
    PathTiming timing = PathTiming::ConstantSpeed;
    double easeOut = 33.333; // % influence leaving the first point; 0: no ease
    double easeIn = 33.333;  // % influence arriving at the last point; 0: no ease
    PathAim aim = PathAim::Target;
    math::Vec3 target;        // Target aim, AE comp space
    double lookAhead = 1000.0; // AlongPath: pixels ahead of the camera
    double zoom = 0.0;         // AE zoom, pixels; 0: the comp's default
    bool animateZoom = false;  // zoom keys from the points' zoom
    bool animateRoll = false;  // Z Rotation keys from the points' roll

    [[nodiscard]] double end() const;
    bool operator==(const CameraPath &) const = default;
};

// The keys a commit writes (and the preview samples). Times are comp
// seconds on frames; Position and Point of Interest are 3D spatial keys,
// Zoom and Z Rotation 1D (empty when not animated).
struct PathKeys
{
    QList<anim::Keyframe> position;
    QList<anim::Keyframe> pointOfInterest;
    QList<anim::Keyframe> zoom;
    QList<anim::Keyframe> roll;
    double zoomValue = 0.0; // the zoom when not animated
    double rollValue = 0.0; // Z Rotation when not animated
    // Depth of field (baked rigs): written only when `depthOfField`; keys
    // or, when empty, the static values.
    bool depthOfField = false;
    QList<anim::Keyframe> focusDistance;
    QList<anim::Keyframe> aperture;
    double focusValue = 0.0;
    double apertureValue = 0.0;
    [[nodiscard]] double start() const { return position.isEmpty() ? 0.0 : position.front().time; }
    [[nodiscard]] double end() const { return position.isEmpty() ? 0.0 : position.back().time; }
};

// `frameDuration` > 0 snaps key times to frames (at least one frame apart);
// `defaultZoom` is the comp's default camera zoom, used when path.zoom is 0.
PathKeys pathKeys(const CameraPath &path, double frameDuration, double defaultZoom);

struct PathPose
{
    math::Vec3 position;        // AE comp space
    math::Vec3 pointOfInterest; // AE comp space
    double zoom = 0.0;
    double roll = 0.0; // Z Rotation, degrees
};
// The camera at comp time `time` (before the path: its first pose; after:
// its last).
PathPose samplePath(const PathKeys &keys, double time);

// The tangents point `index` uses (Auto and Corner resolved), relative.
std::pair<math::Vec3, math::Vec3> resolvedTangents(const CameraPath &path, int index);

// Points along the position path for drawing, AE comp space.
QList<math::Vec3> pathPolyline(const PathKeys &keys, int samplesPerSegment = 32);

// Times of the points (comp seconds, on frames), as pathKeys() places them.
QList<double> pathPointTimes(const CameraPath &path, double frameDuration);

// --- Presets -----------------------------------------------------------------

enum class PathPreset {
    Orbit,     // around the target, level; amount: degrees (+: to the right)
    DollyIn,   // toward the target; amount: pixels
    DollyOut,  // away from the target; amount: pixels
    Truck,     // sideways with the target; amount: pixels (+: right)
    Pedestal,  // up with the target; amount: pixels (+: up)
    Crane,     // up and forward on an arc, looking at the target; amount: rise, pixels
    DollyZoom, // toward the target while zooming out: the target keeps its size; amount: pixels
    Flyover,   // over the target to its far side, looking ahead; amount: height above it, pixels
    Spiral,    // one turn around the target while rising; amount: rise, pixels
};
inline constexpr PathPreset kPathPresets[] = {
    PathPreset::Orbit,    PathPreset::DollyIn,   PathPreset::DollyOut, PathPreset::Truck,  PathPreset::Pedestal,
    PathPreset::Crane,    PathPreset::DollyZoom, PathPreset::Flyover,  PathPreset::Spiral,
};

QString pathPresetId(PathPreset preset);   // "orbit", "dollyIn", ...
QString pathPresetName(PathPreset preset); // "Orbit", "Dolly In", ...
std::optional<PathPreset> pathPresetFromId(const QString &id);

struct PresetStart
{
    math::Vec3 camera; // AE comp space
    math::Vec3 target; // AE comp space
    double zoom = 0.0; // AE zoom, pixels (> 0)
    double start = 0.0;
    double duration = 5.0;
};
// The preset's default amount for this start (e.g. 90 degrees, or a share
// of the camera's distance to the target).
double pathPresetDefaultAmount(PathPreset preset, const PresetStart &from);
CameraPath makePresetPath(PathPreset preset, const PresetStart &from, double amount);
// Keeps a new path's span (start, duration, seconds) inside a comp of
// `compDuration` seconds: no longer than the comp; one that would run past
// the end ends there, or, with less than a second left, starts earlier
// instead. Nothing changes without a comp duration (<= 0).
void fitPathSpan(double compDuration, double &start, double &duration);

// --- JSON (in CameraSetup's "paths") -----------------------------------------

QJsonObject cameraPathToJson(const CameraPath &path);
// Lenient like the rest of CameraSetup: missing values take defaults; a path
// without an id or with an unusable point is refused with `*problem` set.
std::optional<CameraPath> cameraPathFromJson(const QJsonObject &json, QString *problem);

QString pathAimName(PathAim aim);
QString pathTimingName(PathTiming timing);
QString pathTangentsName(PathTangents tangents);

} // namespace spatialae::camera

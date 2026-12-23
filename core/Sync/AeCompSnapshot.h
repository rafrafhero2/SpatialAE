#pragma once

#include "Math/Mat4.h"
#include "Math/Vec3.h"

#include <QtCore/QJsonObject>
#include <QtCore/QList>
#include <QtCore/QString>
#include <QtCore/QStringList>

#include <array>
#include <optional>

namespace spatialae::sync {

// One After Effects composition as read by the Bridge's ae.readComp
// (docs/ipc-protocol.md), with all pages joined. Values are AE's, in AE
// units and axes, sampled at the comp's current time. No SpatialAe conversion
// happens here: that is AeSceneImport's job.
//
// The parser validates everything it reads: types, ranges, unique layer ids,
// indices in order and parents inside the comp. A record that fails is
// rejected whole; nothing half-read reaches the scene.

// An exact After Effects time (A_Time): value / scale seconds.
struct AeTime
{
    qint64 value = 0;
    qint64 scale = 1; // > 0
    [[nodiscard]] double seconds() const { return static_cast<double>(value) / static_cast<double>(scale); }
    // Exact comparison across scales.
    friend bool operator==(const AeTime &a, const AeTime &b) { return a.value * b.scale == b.value * a.scale; }
    friend bool operator<(const AeTime &a, const AeTime &b) { return a.value * b.scale < b.value * a.scale; }
};

// Temporal ease of one keyframe in one temporal dimension. Influence is in
// percent (0.1-100), as AE's UI shows it.
struct AeEase
{
    double speed = 0.0;
    double influence = 16.666667;
    bool operator==(const AeEase &) const = default;
};

struct AeKeyframe
{
    AeTime t;            // comp time
    bool exactTime = true; // false: derived from seconds (CEP reads)
    QList<double> value; // 1-4 numbers
    QString in, out;     // "linear", "bezier", "hold" (or "other")
    QList<AeEase> inEase, outEase; // one per temporal dimension
    QStringList flags;   // "temporalContinuous", "temporalAutoBezier", "spatialContinuous", ...
    // Spatial properties: the motion path's tangents, relative to `value`.
    // Empty when the read did not report them (older Bridges, CEP reads).
    QList<double> inTangent, outTangent;
};

// One separated dimension of a property (X, Y or Z Position).
struct AeDimension
{
    QList<double> value;
    int keys = 0;
    bool hasExpression = false;
    bool expressionEnabled = false;
    QList<AeKeyframe> keyframes;
};

// One layer property (a stream).
struct AeProperty
{
    bool present = false;          // false: the layer has no such property
    QString streamType;            // "1d", "3d-spatial", "color", ...
    QList<double> value;           // 1-4 numbers; empty when AE gave none
    QList<double> preExpressionValue; // when an enabled expression exists
    int keys = 0;                  // keyframes, summed over separated dimensions
    bool varying = false;          // AE: changes over time (keys or expression)
    bool separated = false;        // Position with separated dimensions
    bool hasExpression = false;
    bool expressionEnabled = false;
    bool expressionTruncated = false; // the text was cut; never write it back
    QString expression;
    // Listed for transform properties: the property's keyframes (empty when
    // separated: see `dimensions`). Older captures list none.
    QList<AeKeyframe> keyframes;
    bool keyframesListed = false;   // the record had a "keyframes" list
    bool keyframesTruncated = false; // more keys exist than were listed
    QList<AeDimension> dimensions;  // separated: one per dimension

    // First 3 values (missing ones from `fallback`).
    [[nodiscard]] math::Vec3 vec3(const math::Vec3 &fallback = {}) const;
    [[nodiscard]] double scalar(double fallback = 0.0) const;
    // Keyframes or an enabled expression: the value is only this moment's.
    [[nodiscard]] bool animated() const { return keys > 0 || (hasExpression && expressionEnabled); }
};

enum class AeLayerKind {
    Av,             // footage, solid, precomp, adjustment, null
    Camera,
    Light,
    Text,
    Shape,
    Model3D,        // AE 3D model layer
    ParametricMesh, // AE parametric mesh layer
    Unknown,        // a layer type this build does not know; preserved as is
};

struct AeLayerSource
{
    qint64 id = 0;
    QString name;
    QString kind; // "composition", "footage", "solid", "placeholder", "other"
    int width = 0;
    int height = 0;
    bool missing = false;
    std::optional<math::Vec3> solidColor; // RGB 0-1
    QString path; // footage: its main file (empty when unknown or not a file)
};

struct AeLayer
{
    int index = 0; // 0-based position in the comp's layer stack (0 = top)
    qint64 id = 0; // AEGP_LayerIDVal: stable for the layer's life, unique in its comp
    QString name;       // empty when the layer shows its source name
    QString sourceName;
    QString objectType; // as sent: "av", "camera", ...
    AeLayerKind kind = AeLayerKind::Unknown;
    QStringList flags;
    qint64 parentId = 0; // 0 = no parent

    bool videoActive = true;
    bool locked = false;
    bool is3D = false;
    bool isNull = false;
    bool adjustment = false;
    bool guide = false;
    bool lookAtPointOfInterest = false; // two-node camera / light with a target
    bool autoOrientAlongPath = false;
    bool lookAtCamera = false;

    double inPoint = 0.0;  // comp seconds
    double duration = 0.0; // comp seconds (negative when time-reversed)
    // A layer to create: its in point and duration when it does not span the
    // whole comp (exact, on frames). Not set on layers read from AE.
    std::optional<std::pair<AeTime, AeTime>> newSpan;
    double startTime = 0.0;
    double stretch = 1.0;

    std::optional<AeLayerSource> source;
    // AE masked bounds at the read time: left, top, right, bottom in layer pixels.
    std::optional<std::array<double, 4>> bounds;
    // Extrusion depth (Advanced 3D / Cinema 4D renderers), 3D layers with pixels.
    AeProperty extrusionDepth;

    AeProperty anchorPoint; // cameras and lights: the Point of Interest
    AeProperty position;
    AeProperty scale;
    AeProperty orientation;
    AeProperty rotationX;
    AeProperty rotationY;
    AeProperty rotationZ;
    AeProperty opacity;

    // Cameras.
    QString cameraType; // "perspective", "orthographic"
    AeProperty zoom;
    AeProperty depthOfField;
    AeProperty focusDistance;
    AeProperty aperture;
    AeProperty blurLevel;

    // Lights.
    QString lightType; // "parallel", "spot", "point", "ambient", "environment"
    AeProperty intensity;
    AeProperty color;
    AeProperty coneAngle;
    AeProperty coneFeather;
    AeProperty castsShadows;
    AeProperty shadowDarkness;
    AeProperty shadowDiffusion;
    // Read only (no edit writes them).
    AeProperty falloffType; // 1 none, 2 smooth, 3 inverse square clamped
    AeProperty falloffStart;
    AeProperty falloffDistance;
    qint64 lightSourceId = 0; // environment lights: the layer their image comes from

    // AE's layer-to-comp matrix at the read time, converted to SpatialAe's matrix
    // conventions (column vectors) but still in AE space.
    std::optional<math::Mat4> toWorld;
    QStringList readErrors; // non-fatal problems the Bridge reported
    QJsonObject record;     // the whole layer record as received

    // The name AE shows: the layer name, or the source name when it has none.
    [[nodiscard]] QString displayName() const;
    [[nodiscard]] bool isCamera() const { return kind == AeLayerKind::Camera; }
    // A SpatialAe native layer (docs/decisions/0002): exists only in SpatialAe until a rig commit.
    [[nodiscard]] bool isNative() const { return flags.contains(QLatin1String("native")); }
    [[nodiscard]] bool isLight() const { return kind == AeLayerKind::Light; }
    // Active at comp time `t` (between in and out point).
    [[nodiscard]] bool spans(double t) const;
};

struct AeComp
{
    qint64 id = 0; // project item id
    QString name;
    int width = 0;
    int height = 0;
    double pixelAspect = 1.0;
    double frameRate = 0.0;
    double frameDuration = 0.0;
    double duration = 0.0;
    double currentTime = 0.0; // the time every value was read at
    double displayStartTime = 0.0;
    std::optional<double> defaultCameraDistance; // AE's default camera zoom for this comp
    // Exact times, needed to place keyframes on frames (absent in older captures).
    std::optional<AeTime> frameDurationExact;
    std::optional<AeTime> currentTimeExact;
    int layerCount = 0;
    QJsonObject record;
};

struct AeCompSnapshot
{
    AeComp comp;
    QList<AeLayer> layers; // in AE order, index 0 first
};

struct AeParseResult
{
    std::optional<AeCompSnapshot> snapshot;
    QString error; // empty on success; names the JSON path
};

// Parses {"comp": {...}, "layers": [...]}: the comp record of an ae.readComp
// response with the layers of all its pages in order.
// `previous` is an earlier read of the comp: a layer whose record did not
// change keeps its parsed form, so a sync that brings one new layer does not
// parse the whole comp again. The result is the same with or without it.
AeParseResult parseAeComp(const QJsonObject &json, const AeCompSnapshot *previous = nullptr);

// SpatialAe native layers (docs/decisions/0002): ids at most kAeNativeIdMax.
inline constexpr qint64 kAeNativeIdMax = -1'000'000'000;
// A layer as a record parseAeComp / parseNativeLayer read back (lights are
// not written: native layers are nulls and cameras).
QJsonObject aeLayerToJson(const AeLayer &layer);
// One native layer record, validated like a read layer; its id is a native
// id and its parent may be native.
std::optional<AeLayer> parseNativeLayer(const QJsonObject &json, QString *error = nullptr);

} // namespace spatialae::sync

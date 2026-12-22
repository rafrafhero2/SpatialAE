#pragma once

// Editing keyframe timing: Easy Ease, interpolation, ease presets, copying
// an ease, and the Graph Editor's curves and handles.
//
// Everything works on anim::Keyframe lists, the representation After
// Effects keys (sync::aeKeysToAnim) and SpatialAe rig keys share, so both are
// edited by the same rules. The temporal ease model is After Effects': each
// side of a key has a speed (units per second; along the path for spatial
// channels) and an influence (percent of the segment's duration), and a
// segment is the cubic Bezier through
//     (t0, v0), (t0 + out.influence T, v0 + out.speed out.influence T),
//     (t1 - in.influence T, v1 - in.speed in.influence T), (t1, v1)
// (Animation/Sampling.cpp). A Linear side has no ease of its own: AE uses
// the segment's average speed.

#include "Animation/Animation.h"

#include <QtCore/QList>
#include <QtCore/QString>

namespace spatialae::anim {

enum class KeySide { Both, In, Out };

// After Effects' default and Easy Ease influence.
inline constexpr double kEasyEaseInfluence = 100.0 / 3.0;

// Ease entries a key side carries: one per dimension for Generic channels,
// one for Spatial and Orientation.
int easeCount(ChannelKind kind, int dimensions);

// One-dimensional keys (Generic) under value' = a * value + b: times,
// interpolation types, influences and flags unchanged; speeds multiplied by
// `a`. Sampling the result equals a * (sampling the input) + b at every time
// (After Effects' temporal Bezier is affine in the value), so a control
// shown in its own units keys exactly the property behind it.
QList<Keyframe> affineKeys(const QList<Keyframe> &keys, double a, double b);

// The segment's average speed from key `index` to the next: per dimension
// for Generic channels, along the path (arc length) for Spatial ones, the
// turn in degrees for Orientation. 0 for the last key or a zero-length
// segment.
double averageSpeed(const QList<Keyframe> &keys, int index, ChannelKind kind, int dimension);

// F9 Easy Ease (Shift+F9 In, Ctrl+Shift+F9 Out): Bezier, speed 0, 33.33 %
// on the chosen sides; the other side is unchanged. Spatial paths are not
// changed.
void easyEase(Keyframe &key, ChannelKind kind, int dimensions, KeySide side);
// Linear on the chosen sides (their eases dropped).
void makeLinear(Keyframe &key, KeySide side);
// Hold out of the key (the value stays until the next key), as AE's Toggle
// Hold Keyframe. With KeySide::In or Both the incoming side holds too.
void makeHold(Keyframe &key, KeySide side);

// An ease shape for both sides of a key: influence in percent and speed as a
// multiple of the neighbouring segment's average speed (so the shape fits
// any key). Linear and Hold sides keep their type.
struct EaseShape
{
    Interpolation in = Interpolation::Bezier;
    Interpolation out = Interpolation::Bezier;
    double inInfluence = kEasyEaseInfluence;
    double inSpeed = 0.0;
    double outInfluence = kEasyEaseInfluence;
    double outSpeed = 0.0;
    bool operator==(const EaseShape &) const = default;
};

struct EasePreset
{
    QString id;   // "linear", "easyEase", "easeIn", "easeOut", "hold", "snappyPop", ...
    QString name; // as the buttons show it
    KeySide side = KeySide::Both; // the sides it changes
    EaseShape shape;
};
// The one-click eases, then the curated presets.
const QList<EasePreset> &easePresets();
const EasePreset *easePreset(QStringView id);

// The shape of key `index` (first dimension), for copying.
EaseShape easeShapeOf(const QList<Keyframe> &keys, int index, ChannelKind kind);
// Gives key `index` the shape on `side`, speeds scaled by its segments'
// average speeds. A negative speed (overshoot) is refused on Spatial and
// Orientation channels, whose speeds are along the path: returns why, or
// empty.
QString applyEaseShape(QList<Keyframe> &keys, int index, ChannelKind kind, int dimensions, const EaseShape &shape,
                       KeySide side);

// --- Graph Editor -----------------------------------------------------------------

enum class GraphMode { Value, Speed };

struct GraphPoint
{
    double t = 0.0;
    double v = 0.0;
};

// The curve of one dimension (Value: the value; Speed: its rate of change)
// or, for Spatial and Orientation channels in Speed mode, the speed along
// the path (dimension ignored), from t0 to t1 in `samples` steps.
QList<GraphPoint> graphCurve(const QList<Keyframe> &keys, ChannelKind kind, int dimensions, int dimension,
                             GraphMode mode, double t0, double t1, int samples);
// The key's point on the curve.
GraphPoint graphKeyPoint(const QList<Keyframe> &keys, int index, ChannelKind kind, int dimensions, int dimension,
                         GraphMode mode);

// A key side's ease handle in graph coordinates, or nothing when the side
// has none to drag (no segment there, Hold, or a Value graph of a Spatial
// or Orientation channel, whose ease is a speed along the path: edit it in
// the Speed graph, as in After Effects).
struct GraphHandle
{
    bool valid = false;
    GraphPoint point;
    double influence = 0.0; // percent
    double speed = 0.0;     // units per second
    bool snapped = false;   // dragGraphHandle: held at zero speed by snapping
};
GraphHandle graphHandle(const QList<Keyframe> &keys, int index, KeySide side, ChannelKind kind, int dimensions,
                        int dimension, GraphMode mode);

enum class HandleLock { None, Influence, Speed }; // Influence: only the influence changes

// Moves a handle to graph point `to`: the influence follows the time, the
// speed the value (Value graph: the slope from the key). The side becomes
// Bezier; with `smooth` the other side of the key gets the same speed (a
// continuous curve). Influence is kept within 0.1-100 %. Returns the handle
// as it is after the move (invalid when there is none).
// `snap` (graph value units, 0: off): a handle that ends within it of zero
// speed is set to exactly zero speed: in the Speed graph, `to` near the zero
// line; in the Value graph, `to` near the key's value (a flat handle).
GraphHandle dragGraphHandle(QList<Keyframe> &keys, int index, KeySide side, ChannelKind kind, int dimensions,
                            int dimension, GraphMode mode, GraphPoint to, HandleLock lock, bool smooth,
                            double snap = 0.0);

} // namespace spatialae::anim

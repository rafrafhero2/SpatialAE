#pragma once

#include "Math/Vec3.h"

#include <QtCore/QAnyStringView>
#include <QtCore/QLatin1StringView>
#include <QtCore/QList>
#include <QtCore/QString>
#include <QtCore/QStringList>

#include <array>
#include <optional>

namespace spatialae::anim {

// Animation containers.
//
// These types store keyframes with enough detail to round-trip After Effects
// animation without flattening it (interpolation per side, temporal ease per
// dimension, spatial tangents, hold keys, separated dimensions, expressions).
// Sampling is in Animation/Sampling.h, time conversion in Animation/Time.h.
// Expressions are stored, never evaluated: SpatialAe has no expression engine.
// See docs/animation.md.

// Property paths of channels SceneData knows about. Other paths are allowed
// and preserved (for example AE properties SpatialAe does not edit).
namespace property {
inline constexpr QLatin1StringView kPosition{"transform.position"};
inline constexpr QLatin1StringView kRotation{"transform.rotation"};
// After Effects' separate rotation properties (degrees), kept as AE stores them.
inline constexpr QLatin1StringView kOrientation{"transform.orientation"};
inline constexpr QLatin1StringView kRotationX{"transform.rotationX"};
inline constexpr QLatin1StringView kRotationY{"transform.rotationY"};
inline constexpr QLatin1StringView kRotationZ{"transform.rotationZ"};
inline constexpr QLatin1StringView kScale{"transform.scale"};
inline constexpr QLatin1StringView kPivot{"transform.pivot"};
inline constexpr QLatin1StringView kOpacity{"transform.opacity"};
inline constexpr QLatin1StringView kCameraZoom{"camera.zoom"};
inline constexpr QLatin1StringView kCameraPointOfInterest{"camera.pointOfInterest"};
inline constexpr QLatin1StringView kLightIntensity{"light.intensity"};
} // namespace property

inline constexpr int kMaxDimensions = 4;

enum class Interpolation {
    Linear,
    Bezier,
    Hold,
};

// One keyframe value with 1-4 components (scalar, 2D/3D position, color).
struct Value
{
    std::array<double, kMaxDimensions> v{};
    int dimensions = 1;

    static Value scalar(double s) { return {{s, 0, 0, 0}, 1}; }
    static Value vec3(const math::Vec3 &p) { return {{p.x, p.y, p.z, 0}, 3}; }
    bool operator==(const Value &) const = default;
};

// After Effects temporal ease for one dimension: speed in units/second and
// influence in percent (0 - 100). AE reports influence 0 on the unused sides
// of the first and last key. For spatial channels the speed is along the path
// (units/second of arc length).
struct TemporalEase
{
    double speed = 0.0;
    double influence = 16.666667;
    bool operator==(const TemporalEase &) const = default;
};

struct Keyframe
{
    double time = 0.0; // composition time in seconds (see Animation/Time.h)
    Value value;
    Interpolation inInterpolation = Interpolation::Linear;
    Interpolation outInterpolation = Interpolation::Linear;
    // One entry per value dimension for generic channels, one entry for
    // spatial and orientation channels. Empty means "AE default": speed 0,
    // influence 16.666667 on Bezier sides, the segment's average speed on
    // linear sides.
    QList<TemporalEase> inEase;
    QList<TemporalEase> outEase;
    bool temporalContinuous = false;
    bool temporalAutoBezier = false;
    // Spatial channels: path tangents relative to the key value (AE
    // keyInSpatialTangent/keyOutSpatialTangent). AE also reports values here
    // for Orientation; they are preserved and ignored by sampling.
    math::Vec3 inTangent;
    math::Vec3 outTangent;
    bool spatialContinuous = false;
    bool spatialAutoBezier = false;
    bool roving = false;

    bool operator==(const Keyframe &) const = default;
};

// A value After Effects computed for an expression at one time, read from
// the host (AE valueAtTime with the expression applied).
struct ExpressionSample
{
    double time = 0.0;
    Value value;
    bool operator==(const ExpressionSample &) const = default;
};

// An expression attached to a property: stored and preserved, never evaluated.
//
// AE keeps `enabled` true for an expression that fails and reports the
// failure in `error`; it then uses the pre-expression value (measured).
// `hostSamples` caches values AE evaluated, so SpatialAe can show the real result
// at those times without evaluating anything itself.
struct Expression
{
    QString text;
    bool enabled = false;
    QString error; // AE expressionError at the last sync; empty = none
    QList<ExpressionSample> hostSamples; // strictly increasing times

    // True when AE applies the expression: enabled, non-empty, no error.
    [[nodiscard]] bool isActive() const { return enabled && !text.isEmpty() && error.isEmpty(); }
    bool operator==(const Expression &) const = default;
};

// How a channel's keyframes interpolate between values (measured in AE 26.3).
enum class ChannelKind {
    // Each dimension separately, with its own temporal ease (scale, rotation,
    // opacity, separated dimensions, ...).
    Generic,
    // Along a Bezier path through the key values with spatial tangents; one
    // temporal ease applied to the distance travelled (position, anchor
    // point, point of interest).
    Spatial,
    // Shortest-path rotation between the keys' Euler XYZ orientations
    // (AE Orientation); one temporal ease.
    Orientation,
};

struct Channel
{
    QString property; // e.g. property::kPosition
    int dimensions = 1;
    ChannelKind kind = ChannelKind::Generic;
    // Value when the property has no keyframes (per dimension for separated
    // channels whose track is empty). Empty when unknown.
    std::optional<Value> staticValue;
    // Separated dimensions (AE "Separate Dimensions"): `keyframes` is empty and
    // `separatedKeyframes` has one scalar keyframe list per dimension.
    bool separated = false;
    QList<Keyframe> keyframes;
    QList<QList<Keyframe>> separatedKeyframes;
    Expression expression;

    [[nodiscard]] bool isAnimated() const;
    [[nodiscard]] bool isSpatial() const { return kind == ChannelKind::Spatial; }
    bool operator==(const Channel &) const = default;
};

// All animation of one scene object, keyed by property path.
class AnimationContainer
{
public:
    [[nodiscard]] const QList<Channel> &channels() const { return m_channels; }
    [[nodiscard]] bool isEmpty() const { return m_channels.isEmpty(); }
    [[nodiscard]] const Channel *channel(QAnyStringView property) const;

    // Adds or replaces the channel for `channel.property`. Returns false and
    // changes nothing when the channel is invalid (see validateChannel).
    bool setChannel(const Channel &channel, QString *error = nullptr);
    bool removeChannel(QAnyStringView property);
    void clear() { m_channels.clear(); }

    // Empty list when every channel is valid and property paths are unique.
    [[nodiscard]] QStringList validate() const;

    bool operator==(const AnimationContainer &) const = default;

private:
    QList<Channel> m_channels;
};

// Empty list when the channel is consistent: known dimensions, keyframe times
// finite and strictly increasing, value dimensions matching, ease lists sized
// for the kind, influences in [0, 100], separated layout consistent, static
// value and expression samples matching the dimensions.
QStringList validateChannel(const Channel &channel);

QString interpolationName(Interpolation interpolation);
bool interpolationFromName(QStringView name, Interpolation *out);
QString channelKindName(ChannelKind kind);
bool channelKindFromName(QStringView name, ChannelKind *out);

} // namespace spatialae::anim

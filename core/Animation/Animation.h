#pragma once

#include "Math/Vec3.h"

#include <QtCore/QAnyStringView>
#include <QtCore/QLatin1StringView>
#include <QtCore/QList>
#include <QtCore/QString>
#include <QtCore/QStringList>

#include <array>

namespace raf3d::anim {

// Animation containers: the data model only.
//
// These types store keyframes with enough detail to round-trip After Effects
// animation without flattening it (interpolation per side, temporal ease per
// dimension, spatial tangents, hold keys, separated dimensions, expressions).
// Sampling/evaluation is NOT implemented here yet, and expressions are stored
// as text only: RAF 3D does not evaluate them. See docs/scene-data.md.

// Property paths of channels SceneData knows about. Other paths are allowed
// and preserved (for example AE properties RAF 3D does not edit).
namespace property {
inline constexpr QLatin1StringView kPosition{"transform.position"};
inline constexpr QLatin1StringView kRotation{"transform.rotation"};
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
// influence in percent (0.1 - 100).
struct TemporalEase
{
    double speed = 0.0;
    double influence = 16.666667;
    bool operator==(const TemporalEase &) const = default;
};

struct Keyframe
{
    double time = 0.0; // seconds from composition start
    Value value;
    Interpolation inInterpolation = Interpolation::Linear;
    Interpolation outInterpolation = Interpolation::Linear;
    // One entry per value dimension (AE stores ease per dimension for
    // non-spatial multi-dimensional properties, one for spatial ones).
    QList<TemporalEase> inEase;
    QList<TemporalEase> outEase;
    bool temporalContinuous = false;
    bool temporalAutoBezier = false;
    // Spatial properties only (position, point of interest).
    math::Vec3 inTangent;
    math::Vec3 outTangent;
    bool spatialContinuous = false;
    bool spatialAutoBezier = false;
    bool roving = false;

    bool operator==(const Keyframe &) const = default;
};

// An expression attached to a property. Stored and preserved, never evaluated.
struct Expression
{
    QString text;
    bool enabled = false;
    bool operator==(const Expression &) const = default;
};

struct Channel
{
    QString property; // e.g. property::kPosition
    int dimensions = 1;
    bool spatial = false;
    // Separated dimensions (AE "Separate Dimensions"): `keyframes` is empty and
    // `separatedKeyframes` has one scalar keyframe list per dimension.
    bool separated = false;
    QList<Keyframe> keyframes;
    QList<QList<Keyframe>> separatedKeyframes;
    Expression expression;

    [[nodiscard]] bool isAnimated() const;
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
// per dimension, influences in (0, 100], separated layout consistent.
QStringList validateChannel(const Channel &channel);

QString interpolationName(Interpolation interpolation);
bool interpolationFromName(QStringView name, Interpolation *out);

} // namespace raf3d::anim

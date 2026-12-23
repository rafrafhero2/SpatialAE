#pragma once

// After Effects lights as the renderer's lights.
//
// The one place where an AE light's values become the values of a real-time
// light. Positions and directions come from SceneData::worldMatrix, which
// Math/AeCoordinates already converted: SpatialAe's world has Qt Quick 3D's
// axes, handedness and units (square pixels), and both an AE light and a Qt
// light shine along their local -Z. Only the light's own values are converted
// here. No Qt Quick 3D types: the renderer copies the numbers.
//
// Measured in Qt 6.10.3: brightness 1 shows a white matte surface facing the
// light at exactly its base colour, SpotLight.coneAngle is the whole angle,
// and attenuation is 1 / (constant + linear * 0.01 d + quadratic * 0.0001 d^2)
// with factors of at least 0. How After Effects' renderers weigh the same
// numbers was not measured: 100 % Intensity is taken as brightness 1.
// What cannot be mapped: docs/textured-view.md, "Limits".

#include "Scene/SceneData.h"

#include <QtCore/QList>
#include <QtCore/QSet>

#include <optional>

namespace spatialae::scene {

struct RenderLight
{
    enum class Kind { Directional, Point, Spot };
    Kind kind = Kind::Point;
    ObjectId object;
    math::Vec3 position;
    math::Quat rotation;             // shines along its -Z
    math::Vec3 color{1.0, 1.0, 1.0}; // 0-1, display (sRGB) values
    double brightness = 1.0;
    double coneAngle = 90.0;      // the whole angle, degrees
    double innerConeAngle = 45.0; // full brightness inside
    double constantFade = 1.0;
    double linearFade = 0.0;
    double quadraticFade = 0.0;
    bool castsShadow = false;
    double shadowFactor = 100.0;  // percent, AE's Shadow Darkness
    bool operator==(const RenderLight &) const = default;
};

struct RenderEnvironment
{
    ObjectId object;
    QString imagePath;               // empty: AE named no file the renderer can load
    math::Vec3 color{1.0, 1.0, 1.0}; // display (sRGB) values
    double exposure = 1.0;
    math::Quat rotation;
    bool operator==(const RenderEnvironment &) const = default;
};

struct SceneLighting
{
    QList<RenderLight> lights; // in scene order
    math::Vec3 ambient;        // the sum of the ambient lights, display (sRGB) values 0-1
    std::optional<RenderEnvironment> environment; // the first one
    int aeLights = 0;          // lights that are on, of every kind
    int leftOut = 0;           // more than kMaxRenderLights
    bool operator==(const SceneLighting &) const = default;
};

// Qt Quick 3D shades with at most 15 lights; shadow maps are the expensive
// part, so only the first few casters get one.
inline constexpr int kMaxRenderLights = 14; // and one that carries the ambient light
inline constexpr int kMaxShadowLights = 4;

// One parallel, point or spot light at a world matrix; nothing for the other
// kinds or an unusable matrix.
std::optional<RenderLight> renderLight(const LightData &light, const math::Mat4 &world);

// Every light that is on (visible and not in `off`: outside its in and out
// points at the shown time).
SceneLighting sceneLighting(const SceneData &scene, const QSet<ObjectId> &off = {});

// Image files Qt Quick 3D loads as an environment map.
bool isEnvironmentImage(const QString &path);

} // namespace spatialae::scene

#include "Scene/SceneLighting.h"

#include <QtCore/QFileInfo>

#include <algorithm>
#include <cmath>

namespace spatialae::scene {

using math::Vec3;

namespace {

double toLinear(double c)
{
    return c <= 0.04045 ? c / 12.92 : std::pow((c + 0.055) / 1.055, 2.4);
}

double toDisplay(double c)
{
    return c <= 0.0031308 ? c * 12.92 : 1.055 * std::pow(c, 1.0 / 2.4) - 0.055;
}

// Colours over 1 (32-bit projects) become a brighter light of the same hue.
Vec3 normalizedColor(const Vec3 &color, double *brightness)
{
    const double peak = std::max({color.x, color.y, color.z, 1.0});
    if (peak > 1.0)
        *brightness *= toLinear(peak);
    return {std::max(0.0, color.x) / peak, std::max(0.0, color.y) / peak, std::max(0.0, color.z) / peak};
}

// AE's falloff curves as 1 / (1 + q d^2), the closest the renderer has.
double quadraticFade(const LightData &l)
{
    double q = 0.0; // per square pixel
    switch (l.falloff) {
    case LightFalloff::None: return 0.0;
    case LightFalloff::Smooth: {
        // Full until Radius, gone at Radius + Falloff Distance: the same half
        // brightness, halfway through the falloff.
        const double half = std::max(1.0, l.falloffStart + 0.5 * l.falloffDistance);
        q = 1.0 / (half * half);
        break;
    }
    case LightFalloff::InverseSquareClamped: {
        // (Radius / d)^2 from Radius on: the same far away.
        const double r = std::max(1.0, l.falloffStart);
        q = 1.0 / (r * r);
        break;
    }
    }
    return std::clamp(q * 10000.0, 0.0, 1000.0);
}

} // namespace

std::optional<RenderLight> renderLight(const LightData &l, const math::Mat4 &world)
{
    RenderLight r;
    switch (l.type) {
    case LightType::Parallel: r.kind = RenderLight::Kind::Directional; break;
    case LightType::Point: r.kind = RenderLight::Kind::Point; break;
    case LightType::Spot: r.kind = RenderLight::Kind::Spot; break;
    case LightType::Ambient:
    case LightType::Environment: return std::nullopt;
    }
    if (!world.isFinite())
        return std::nullopt;
    const math::DecomposeResult d = math::decompose(world);
    r.position = world.translationPart();
    if (d.ok)
        r.rotation = d.transform.rotation;
    else if (l.type != LightType::Point)
        return std::nullopt; // no direction
    // A light that darkens (negative Intensity) has no counterpart.
    r.brightness = std::max(0.0, l.intensity / 100.0);
    r.color = normalizedColor(l.color, &r.brightness);
    if (l.type == LightType::Spot) {
        r.coneAngle = std::clamp(l.coneAngle, 0.0, 180.0);
        // Always a little inside: equal angles have no defined edge.
        r.innerConeAngle = r.coneAngle * std::min(0.999, 1.0 - std::clamp(l.coneFeather, 0.0, 100.0) / 100.0);
    }
    if (l.type != LightType::Parallel)
        r.quadraticFade = quadraticFade(l);
    r.castsShadow = l.castsShadows;
    r.shadowFactor = std::clamp(l.shadowDarkness, 0.0, 100.0);
    return r;
}

SceneLighting sceneLighting(const SceneData &scene, const QSet<ObjectId> &off)
{
    SceneLighting out;
    Vec3 ambient; // linear
    int shadows = 0;
    for (const ObjectId id : scene.depthFirstOrder()) {
        const SceneObject *o = scene.object(id);
        const LightData *l = o ? o->light() : nullptr;
        if (!l || !o->visible || off.contains(id))
            continue;
        ++out.aeLights;
        if (l->type == LightType::Ambient) {
            double amount = std::max(0.0, l->intensity / 100.0);
            const Vec3 c = normalizedColor(l->color, &amount);
            ambient = {ambient.x + toLinear(c.x) * amount, ambient.y + toLinear(c.y) * amount,
                       ambient.z + toLinear(c.z) * amount};
            continue;
        }
        const auto world = scene.worldMatrix(id);
        if (l->type == LightType::Environment) {
            if (out.environment)
                continue;
            RenderEnvironment e;
            e.object = id;
            e.exposure = std::max(0.0, l->intensity / 100.0);
            e.color = normalizedColor(l->color, &e.exposure);
            if (isEnvironmentImage(l->environmentImage))
                e.imagePath = l->environmentImage;
            if (world && world->isFinite()) {
                if (const math::DecomposeResult d = math::decompose(*world); d.ok)
                    e.rotation = d.transform.rotation;
            }
            out.environment = e;
            continue;
        }
        auto r = world ? renderLight(*l, *world) : std::nullopt;
        if (!r)
            continue;
        if (out.lights.size() >= kMaxRenderLights) {
            ++out.leftOut;
            continue;
        }
        r->object = id;
        r->castsShadow = r->castsShadow && r->brightness > 0.0 && ++shadows <= kMaxShadowLights;
        out.lights.append(*r);
    }
    // The renderer adds at most white.
    out.ambient = {toDisplay(std::min(1.0, ambient.x)), toDisplay(std::min(1.0, ambient.y)),
                   toDisplay(std::min(1.0, ambient.z))};
    return out;
}

bool isEnvironmentImage(const QString &path)
{
    static const QStringList known{QStringLiteral("hdr"), QStringLiteral("png"), QStringLiteral("jpg"),
                                   QStringLiteral("jpeg")};
    return !path.isEmpty() && known.contains(QFileInfo(path).suffix().toLower());
}

} // namespace spatialae::scene

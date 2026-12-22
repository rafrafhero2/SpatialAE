#include "Sync/AeTransformEdits.h"

#include "Math/AeCoordinates.h"
#include "Math/Mat4.h"
#include "Math/Transform.h"
#include "Sync/AeSceneImport.h"

#include <algorithm>
#include <cmath>

namespace spatialae::sync {

using math::Vec3;

namespace {

constexpr double kTiny = 1e-9;

double component(const Vec3 &v, int i)
{
    return i == 0 ? v.x : i == 1 ? v.y : v.z;
}

bool flatLayer(const AeLayer &l)
{
    return !l.is3D && !l.isCamera() && !l.isLight();
}

// Adds `offset` (AE units) to a spatial property, per dimension when separated.
QString addOffset(QList<AeValueChange> &out, const AeLayer &layer, AeEditProperty property, const Vec3 &offset,
                  int dimensions)
{
    const AeProperty &p = aeLayerProperty(layer, property);
    if (!p.present)
        return QStringLiteral("\"%1\" has no %2").arg(layer.displayName(), aeEditPropertyLabel(property, layer));
    if (p.separated) {
        for (int d = 0; d < dimensions && d < p.dimensions.size(); ++d) {
            const double delta = component(offset, d);
            if (std::abs(delta) <= kTiny)
                continue;
            if (p.dimensions[d].value.isEmpty())
                return QStringLiteral("%1 has no value").arg(aeEditPropertyLabel(property, layer, d));
            out.append(AeValueChange{{layer.id, property, d}, {p.dimensions[d].value[0] + delta}});
        }
        return {};
    }
    if (p.value.isEmpty())
        return QStringLiteral("%1 has no value").arg(aeEditPropertyLabel(property, layer));
    QList<double> v = p.value;
    bool changed = false;
    for (int i = 0; i < dimensions && i < v.size(); ++i) {
        const double delta = component(offset, i);
        if (std::abs(delta) > kTiny) {
            v[i] += delta;
            changed = true;
        }
    }
    if (changed)
        out.append(AeValueChange{{layer.id, property, -1}, v});
    return {};
}

// Sets a spatial property to `value` (AE units), per dimension when
// separated; only what changes.
QString setSpatial(QList<AeValueChange> &out, const AeLayer &layer, AeEditProperty property, const Vec3 &value)
{
    const AeProperty &p = aeLayerProperty(layer, property);
    if (!p.present)
        return QStringLiteral("\"%1\" has no %2").arg(layer.displayName(), aeEditPropertyLabel(property, layer));
    if (p.separated) {
        for (int d = 0; d < 3 && d < p.dimensions.size(); ++d) {
            const double v = component(value, d);
            if (!p.dimensions[d].value.isEmpty() && std::abs(p.dimensions[d].value[0] - v) <= kTiny)
                continue;
            out.append(AeValueChange{{layer.id, property, d}, {v}});
        }
        return {};
    }
    QList<double> v = p.value;
    while (v.size() < 3)
        v.append(0.0);
    bool changed = false;
    for (int i = 0; i < 3; ++i) {
        if (std::abs(v[i] - component(value, i)) > kTiny) {
            v[i] = component(value, i);
            changed = true;
        }
    }
    if (changed)
        out.append(AeValueChange{{layer.id, property, -1}, v});
    return {};
}

} // namespace

AeTransformEdit aeMoveLayer(const scene::SceneData &scene, scene::ObjectId object, const AeLayer &layer,
                            const Vec3 &worldOffset, bool movePointOfInterest)
{
    AeTransformEdit r;
    const scene::SceneObject *o = scene.object(object);
    if (!o || !worldOffset.isFinite()) {
        r.error = QStringLiteral("nothing to move");
        return r;
    }
    Vec3 local = worldOffset;
    if (o->parent.isValid()) {
        const auto parentWorld = scene.worldMatrix(o->parent);
        math::Mat4 inverse;
        if (!parentWorld || !parentWorld->invertAffine(inverse)) {
            r.error = QStringLiteral("the parent of \"%1\" has a transform that cannot be inverted (zero scale)")
                          .arg(layer.displayName());
            return r;
        }
        local = inverse.mapDirection(worldOffset);
    }
    const Vec3 ae = math::spatialOffsetToAe(scene.settings().compFrame(), local);
    const int dimensions = flatLayer(layer) ? 2 : 3;
    r.error = addOffset(r.changes, layer, AeEditProperty::Position, ae, dimensions);
    if (r.ok() && movePointOfInterest && aeAimsAtPointOfInterest(layer))
        r.error = addOffset(r.changes, layer, AeEditProperty::AnchorPoint, ae, 3);
    return r;
}

AeTransformEdit aeRotateLayer(const scene::SceneData &scene, scene::ObjectId object, const AeLayer &layer,
                              const Vec3 &worldAxis, double degrees)
{
    AeTransformEdit r;
    const scene::SceneObject *o = scene.object(object);
    const auto world = scene.worldMatrix(object);
    if (!o || !world || !world->isFinite() || !(worldAxis.length() > 0.0) || !std::isfinite(degrees)) {
        r.error = QStringLiteral("nothing to rotate");
        return r;
    }
    if (std::abs(degrees) <= kTiny)
        return r;
    const Vec3 axis = worldAxis.normalized();

    if (flatLayer(layer)) {
        // AE's +Z of the layer in world space is SpatialAe local -Z.
        const Vec3 aeZ = (-world->column3(2)).normalized();
        const double c = axis.dot(aeZ);
        if (std::abs(c) < 0.999) {
            r.error = QStringLiteral("\"%1\" is a 2D layer: it turns only about its Z axis").arg(layer.displayName());
            return r;
        }
        const double z = layer.rotationZ.scalar() + (c > 0.0 ? degrees : -degrees);
        r.changes.append(AeValueChange{{layer.id, AeEditProperty::RotationZ, -1}, {z}});
        return r;
    }

    const bool parented = o->parent.isValid();
    math::Quat parentRotation = math::Quat::identity();
    if (parented) {
        const auto parentWorld = scene.worldMatrix(o->parent);
        const math::DecomposeResult d = parentWorld ? math::decompose(*parentWorld) : math::DecomposeResult{};
        if (!d.ok) {
            r.error = QStringLiteral("the parent of \"%1\" has a transform that cannot be decomposed")
                          .arg(layer.displayName());
            return r;
        }
        parentRotation = d.transform.rotation.normalized();
        const Vec3 s = d.transform.scale;
        const double lo = std::min({std::abs(s.x), std::abs(s.y), std::abs(s.z)});
        const double hi = std::max({std::abs(s.x), std::abs(s.y), std::abs(s.z)});
        r.approximate = !d.exact || hi - lo > 1e-9 * hi;
    }
    // world' = Q * parent * local  =>  local' = parent^-1 * Q * parent * local
    const math::Quat q = math::Quat::fromAxisAngleDegrees(axis, degrees);
    math::Transform t = o->transform;
    t.rotation = (parentRotation.conjugated() * q * parentRotation * t.rotation).normalized();

    const math::AeTransformValues reference = aeLayerTransformValues(layer);
    const Vec3 poi = layer.anchorPoint.vec3();
    const bool aimed = aeAimsAtPointOfInterest(layer);
    const math::AeTransformResult solved =
        math::spatialTransformToAe(scene.settings().compFrame(), t,
                               parented ? math::AeParenting::Parented : math::AeParenting::TopLevel, reference,
                               aimed ? &poi : nullptr);
    if (!solved.ok) {
        r.error = QStringLiteral("the rotation of \"%1\" cannot be expressed in After Effects values")
                      .arg(layer.displayName());
        return r;
    }
    const AeEditProperty props[3] = {AeEditProperty::RotationX, AeEditProperty::RotationY, AeEditProperty::RotationZ};
    for (int i = 0; i < 3; ++i) {
        const double v = component(solved.values.rotation, i);
        if (std::abs(v - component(reference.rotation, i)) > kTiny)
            r.changes.append(AeValueChange{{layer.id, props[i], -1}, {v}});
    }
    return r;
}

AeTransformEdit aeMatchCamera(const scene::SceneData &scene, scene::ObjectId object, const AeLayer &layer,
                              const AeCameraPose &pose)
{
    AeTransformEdit r;
    const scene::SceneObject *o = scene.object(object);
    if (!o || !layer.isCamera()) {
        r.error = QStringLiteral("\"%1\" is not a camera").arg(layer.displayName());
        return r;
    }
    if (!pose.position.isFinite() || !pose.pointOfInterest.isFinite() || !std::isfinite(pose.zoom)
        || !(pose.zoom > 0.0) || !(pose.rotation.length() > 0.0)) {
        r.error = QStringLiteral("the camera to match is not valid");
        return r;
    }

    // Into the parent's space: points through the parent's inverse matrix,
    // the rotation through the parent's rotation (exact unless the parent
    // is scaled unevenly).
    const bool parented = o->parent.isValid();
    Vec3 eye = pose.position;
    Vec3 poi = pose.pointOfInterest;
    math::Quat rotation = pose.rotation.normalized();
    if (parented) {
        const auto parentWorld = scene.worldMatrix(o->parent);
        math::Mat4 inverse;
        const math::DecomposeResult d = parentWorld ? math::decompose(*parentWorld) : math::DecomposeResult{};
        if (!parentWorld || !parentWorld->invertAffine(inverse) || !d.ok) {
            r.error = QStringLiteral("the parent of \"%1\" has a transform that cannot be inverted (zero scale)")
                          .arg(layer.displayName());
            return r;
        }
        eye = inverse.mapPoint(eye);
        poi = inverse.mapPoint(poi);
        rotation = (d.transform.rotation.normalized().conjugated() * rotation).normalized();
        const Vec3 s = d.transform.scale;
        const double lo = std::min({std::abs(s.x), std::abs(s.y), std::abs(s.z)});
        const double hi = std::max({std::abs(s.x), std::abs(s.y), std::abs(s.z)});
        r.approximate = !d.exact || hi - lo > 1e-9 * hi;
    }

    const math::CompFrame comp = scene.settings().compFrame();
    const auto toAe = [&](const Vec3 &p) {
        return parented ? math::spatialOffsetToAe(comp, p) : math::spatialPointToAeComp(comp, p);
    };
    const bool aimed = aeAimsAtPointOfInterest(layer);
    const Vec3 poiAe = toAe(poi);
    if (aimed && (poi - eye).length() < 1e-6) {
        r.error = QStringLiteral("the point of interest of \"%1\" would be at the camera").arg(layer.displayName());
        return r;
    }

    math::Transform t;
    t.position = eye;
    t.rotation = rotation;
    const math::AeTransformValues reference = aeLayerTransformValues(layer);
    const math::AeTransformResult solved =
        math::spatialTransformToAe(comp, t, parented ? math::AeParenting::Parented : math::AeParenting::TopLevel,
                               reference, aimed ? &poiAe : nullptr);
    if (!solved.ok) {
        r.error = QStringLiteral("the view cannot be expressed in the values of \"%1\"").arg(layer.displayName());
        return r;
    }

    if (QString why = setSpatial(r.changes, layer, AeEditProperty::Position, solved.values.position); !why.isEmpty()) {
        r.error = why;
        return r;
    }
    if (aimed) {
        if (QString why = setSpatial(r.changes, layer, AeEditProperty::AnchorPoint, poiAe); !why.isEmpty()) {
            r.error = why;
            return r;
        }
    }
    const AeEditProperty props[3] = {AeEditProperty::RotationX, AeEditProperty::RotationY, AeEditProperty::RotationZ};
    for (int i = 0; i < 3; ++i) {
        const double v = component(solved.values.rotation, i);
        if (std::abs(v - component(reference.rotation, i)) > kTiny)
            r.changes.append(AeValueChange{{layer.id, props[i], -1}, {v}});
    }
    if (!layer.zoom.present || layer.zoom.value.isEmpty()) {
        r.error = QStringLiteral("\"%1\" has no Zoom").arg(layer.displayName());
        return r;
    }
    if (std::abs(layer.zoom.value[0] - pose.zoom) > kTiny)
        r.changes.append(AeValueChange{{layer.id, AeEditProperty::Zoom, -1}, {pose.zoom}});
    return r;
}

AeTransformEdit aeScaleLayer(const AeLayer &layer, const Vec3 &factors)
{
    AeTransformEdit r;
    if (layer.isCamera() || layer.isLight()) {
        r.error = QStringLiteral("cameras and lights have no Scale");
        return r;
    }
    const AeProperty &p = layer.scale;
    if (!p.present || p.value.size() < 2 || !factors.isFinite()) {
        r.error = QStringLiteral("\"%1\" has no Scale").arg(layer.displayName());
        return r;
    }
    QList<double> v = p.value;
    const int dimensions = flatLayer(layer) ? 2 : 3;
    bool changed = false;
    for (int i = 0; i < dimensions && i < v.size(); ++i) {
        const double f = component(factors, i);
        if (std::abs(f - 1.0) > kTiny) {
            v[i] *= f;
            changed = true;
        }
    }
    if (changed)
        r.changes.append(AeValueChange{{layer.id, AeEditProperty::Scale, -1}, v});
    return r;
}

} // namespace spatialae::sync

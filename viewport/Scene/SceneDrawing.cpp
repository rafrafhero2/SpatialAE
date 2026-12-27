#include "Scene/SceneDrawing.h"

#include "Math/AeCoordinates.h"
#include "Math/Transform.h"

#include <QtCore/QJsonArray>
#include <QtCore/QJsonObject>

#include <algorithm>
#include <cmath>
#include <numbers>

namespace spatialae::viewport {

using math::Mat4;
using math::Vec3;
using namespace spatialae::scene;

void VertexList::add(const Vec3 &p, const Rgba &c)
{
    data.insert(data.end(), {static_cast<float>(p.x), static_cast<float>(p.y), static_cast<float>(p.z), c.r, c.g,
                             c.b, c.a});
}

bool VertexList::bounds(Vec3 *min, Vec3 *max) const
{
    if (data.empty())
        return false;
    Vec3 lo{data[0], data[1], data[2]};
    Vec3 hi = lo;
    for (size_t i = 0; i + 2 < data.size(); i += kFloatsPerVertex) {
        lo = {std::min<double>(lo.x, data[i]), std::min<double>(lo.y, data[i + 1]), std::min<double>(lo.z, data[i + 2])};
        hi = {std::max<double>(hi.x, data[i]), std::max<double>(hi.y, data[i + 1]), std::max<double>(hi.z, data[i + 2])};
    }
    *min = lo;
    *max = hi;
    return true;
}

namespace {

// Colors are written in sRGB (as picked by eye) and stored linear: Qt Quick 3D
// treats vertex colors as linear and converts the frame to sRGB.
float toLinear(float c)
{
    return c <= 0.04045f ? c / 12.92f : std::pow((c + 0.055f) / 1.055f, 2.4f);
}

Rgba srgb(float r, float g, float b)
{
    return {toLinear(r), toLinear(g), toLinear(b), 1.0f};
}

const Rgba kLayerLine = srgb(0.55f, 0.62f, 0.72f);
const Rgba kFlatLayerLine = srgb(0.62f, 0.52f, 0.78f);
const Rgba kLayerFill = srgb(0.45f, 0.50f, 0.58f);
const Rgba kSelected = srgb(1.0f, 0.65f, 0.19f);
const Rgba kSelectedOther = srgb(0.98f, 0.82f, 0.55f);
const Rgba kLink = {0.30f, 0.32f, 0.36f, 1.0f};
const Rgba kLinkSelected = srgb(0.85f, 0.62f, 0.30f);
const Rgba kCameraView = srgb(0.55f, 0.58f, 0.62f);
const Rgba kCamera = srgb(0.80f, 0.82f, 0.86f);
const Rgba kActiveCamera = srgb(0.40f, 0.85f, 0.55f);
const Rgba kLight = srgb(0.98f, 0.85f, 0.35f);
const Rgba kPoi = srgb(0.60f, 0.60f, 0.65f);
const Rgba kAxisX = srgb(0.90f, 0.33f, 0.30f);
const Rgba kAxisY = srgb(0.45f, 0.80f, 0.35f);
const Rgba kAxisZ = srgb(0.25f, 0.59f, 0.95f);
const Rgba kModel = srgb(0.70f, 0.60f, 0.90f);
const Rgba kFrame = srgb(0.75f, 0.77f, 0.80f);
const Rgba kGrid = srgb(0.20f, 0.20f, 0.20f);
const Rgba kGridAxisX = srgb(0.52f, 0.26f, 0.25f);
const Rgba kGridAxisY = srgb(0.30f, 0.48f, 0.26f);
const Rgba kGridAxisZ = srgb(0.20f, 0.36f, 0.58f);

constexpr double kNullAxis = 50.0;
constexpr double kLightMarker = 30.0;
constexpr double kLightReach = 200.0;

void addSegment(std::vector<Vec3> &s, const Vec3 &a, const Vec3 &b)
{
    s.push_back(a);
    s.push_back(b);
}

void addBox(std::vector<Vec3> &s, const Vec3 &a, const Vec3 &b)
{
    const Vec3 c[8] = {{a.x, a.y, a.z}, {b.x, a.y, a.z}, {b.x, b.y, a.z}, {a.x, b.y, a.z},
                       {a.x, a.y, b.z}, {b.x, a.y, b.z}, {b.x, b.y, b.z}, {a.x, b.y, b.z}};
    for (int i = 0; i < 4; ++i) {
        addSegment(s, c[i], c[(i + 1) % 4]);
        addSegment(s, c[i + 4], c[(i + 1) % 4 + 4]);
        addSegment(s, c[i], c[i + 4]);
    }
}

void addBox(std::vector<Vec3> &s, double h)
{
    addBox(s, {-h, -h, -h}, {h, h, h});
}

// Point of interest of a camera or light, in world space.
std::optional<Vec3> worldPointOfInterest(const SceneData &scene, const SceneObject &o, const Vec3 &poiInParent)
{
    if (!o.parent.isValid())
        return poiInParent;
    const auto parentWorld = scene.worldMatrix(o.parent);
    if (!parentWorld)
        return std::nullopt;
    return parentWorld->mapPoint(poiInParent);
}

Rgba colorFor(const SceneObject &o, const DrawOptions &options, const Rgba &normal)
{
    if (options.selected.contains(o.id))
        return o.id == options.active || !options.active.isValid() ? kSelected : kSelectedOther;
    if (o.type == ObjectType::Camera && o.id == options.activeCamera)
        return kActiveCamera;
    return normal;
}

} // namespace

bool isDrawn(const SceneData &, const SceneObject &object)
{
    return object.visible;
}

ObjectShape objectShape(const SceneData &scene, const SceneObject &o, const DrawOptions &options)
{
    ObjectShape shape;
    if (!isDrawn(scene, o) || options.hidden.contains(o.id))
        return shape;
    const math::CompFrame frame = scene.settings().compFrame();

    switch (o.type) {
    case ObjectType::Layer: {
        const auto *d = std::get_if<LayerData>(&o.data);
        if (!d)
            break;
        // AE layer pixels (+Y down) -> SpatialAe local (A * S, the same mapping
        // aeWorldMatrixToSpatial uses for layer space).
        const Vec3 corners[4] = {
            math::aeOffsetToSpatial(frame, {d->left, d->top + d->height, 0}),
            math::aeOffsetToSpatial(frame, {d->left + d->width, d->top + d->height, 0}),
            math::aeOffsetToSpatial(frame, {d->left + d->width, d->top, 0}),
            math::aeOffsetToSpatial(frame, {d->left, d->top, 0}),
        };
        shape.hasQuad = true;
        for (int i = 0; i < 4; ++i) {
            shape.quad[i] = corners[i];
            addSegment(shape.segments, corners[i], corners[(i + 1) % 4]);
        }
        break;
    }
    case ObjectType::Null:
        addSegment(shape.segments, {}, {kNullAxis, 0, 0});
        addSegment(shape.segments, {}, {0, kNullAxis, 0});
        addSegment(shape.segments, {}, {0, 0, kNullAxis});
        break;
    case ObjectType::Camera: {
        const auto *d = std::get_if<CameraData>(&o.data);
        if (!d)
            break;
        // The frustum the camera sees: the comp rectangle at the zoom
        // distance, drawn at a fraction of it. Cameras look down local -Z.
        const double depth = d->zoom * options.frustumFraction;
        const double hw = frame.squareWidth() * 0.5 * options.frustumFraction;
        const double hh = frame.height * 0.5 * options.frustumFraction;
        const Vec3 c[4] = {{-hw, -hh, -depth}, {hw, -hh, -depth}, {hw, hh, -depth}, {-hw, hh, -depth}};
        for (int i = 0; i < 4; ++i) {
            addSegment(shape.segments, {}, c[i]);
            addSegment(shape.segments, c[i], c[(i + 1) % 4]);
        }
        // Up marker: a triangle above the top edge.
        addSegment(shape.segments, {-hw * 0.4, hh * 1.1, -depth}, {0, hh * 1.5, -depth});
        addSegment(shape.segments, {0, hh * 1.5, -depth}, {hw * 0.4, hh * 1.1, -depth});
        addSegment(shape.segments, {hw * 0.4, hh * 1.1, -depth}, {-hw * 0.4, hh * 1.1, -depth});
        addBox(shape.segments, std::max(4.0, hh * 0.25));
        if (d->twoNode) {
            if (const auto poi = worldPointOfInterest(scene, o, d->pointOfInterest)) {
                if (const auto w = scene.worldMatrix(o.id)) {
                    shape.worldSegments.push_back(w->translationPart());
                    shape.worldSegments.push_back(*poi);
                }
            }
        }
        break;
    }
    case ObjectType::Light: {
        const auto *d = std::get_if<LightData>(&o.data);
        if (!d)
            break;
        const double m = kLightMarker;
        addSegment(shape.segments, {-m, 0, 0}, {m, 0, 0});
        addSegment(shape.segments, {0, -m, 0}, {0, m, 0});
        addSegment(shape.segments, {0, 0, -m}, {0, 0, m});
        if (d->type == LightType::Spot) {
            const double half = d->coneAngle * 0.5 * std::numbers::pi / 180.0;
            const double r = kLightReach * std::tan(std::min(half, 1.45));
            constexpr int kSides = 16;
            for (int i = 0; i < kSides; ++i) {
                const double a0 = 2 * std::numbers::pi * i / kSides;
                const double a1 = 2 * std::numbers::pi * (i + 1) / kSides;
                const Vec3 p0{r * std::cos(a0), r * std::sin(a0), -kLightReach};
                const Vec3 p1{r * std::cos(a1), r * std::sin(a1), -kLightReach};
                addSegment(shape.segments, p0, p1);
                if (i % 4 == 0)
                    addSegment(shape.segments, {}, p0);
            }
        } else if (d->type == LightType::Parallel) {
            for (const double x : {-m, m})
                addSegment(shape.segments, {x, 0, 0}, {x, 0, -kLightReach});
            addSegment(shape.segments, {0, 0, 0}, {0, 0, -kLightReach});
            addSegment(shape.segments, {0, 0, -kLightReach}, {m * 0.5, 0, -kLightReach + m});
            addSegment(shape.segments, {0, 0, -kLightReach}, {-m * 0.5, 0, -kLightReach + m});
        }
        // A light aims at its point of interest only with auto-orient on
        // (AE flag, kept in the preserved host record).
        const bool aimed = o.sync.preservedHostData.value(QStringLiteral("flags"))
                               .toArray()
                               .contains(QStringLiteral("lookAtPointOfInterest"));
        if (aimed && (d->type == LightType::Spot || d->type == LightType::Parallel)) {
            if (const auto poi = worldPointOfInterest(scene, o, d->pointOfInterest)) {
                if (const auto w = scene.worldMatrix(o.id)) {
                    shape.worldSegments.push_back(w->translationPart());
                    shape.worldSegments.push_back(*poi);
                }
            }
        }
        break;
    }
    case ObjectType::Model:
        if (const auto *d = std::get_if<scene::ModelData>(&o.data))
            addBox(shape.segments, d->box.min, d->box.max);
        break;
    }
    return shape;
}

SceneDrawing drawScene(const SceneData &scene, const DrawOptions &options)
{
    SceneDrawing out;
    for (const ObjectId id : scene.depthFirstOrder()) {
        const SceneObject *o = scene.object(id);
        if (!o)
            continue;
        const ObjectShape shape = objectShape(scene, *o, options);
        if (shape.segments.empty() && !shape.hasQuad)
            continue;
        const auto world = scene.worldMatrix(id);
        if (!world || !world->isFinite())
            continue;

        Rgba line = o->is3D ? kLayerLine : kFlatLayerLine;
        switch (o->type) {
        case ObjectType::Camera: line = kCamera; break;
        case ObjectType::Light: line = kLight; break;
        case ObjectType::Model: line = kModel; break;
        default: break;
        }
        const bool selected = options.selected.contains(id);
        // A model whose file is shown needs no box unless it is selected.
        const bool hideBox = o->type == ObjectType::Model && !selected && options.shownModels.contains(id);
        if (hideBox) {
            // drawn by the textured view
        } else if (o->type == ObjectType::Null && !selected) {
            const Rgba axes[3] = {kAxisX, kAxisY, kAxisZ};
            for (size_t i = 0; i + 1 < shape.segments.size(); i += 2) {
                out.lines.add(world->mapPoint(shape.segments[i]), axes[(i / 2) % 3]);
                out.lines.add(world->mapPoint(shape.segments[i + 1]), axes[(i / 2) % 3]);
            }
        } else {
            const Rgba c = colorFor(*o, options, line);
            for (const Vec3 &p : shape.segments)
                out.lines.add(world->mapPoint(p), c);
        }
        for (const Vec3 &p : shape.worldSegments)
            out.lines.add(p, selected ? colorFor(*o, options, kPoi) : kPoi);

        // A selected camera also shows its whole view: the comp frame at the
        // zoom distance (where the comp is seen at 100 %).
        if (selected && o->type == ObjectType::Camera) {
            if (const auto *cam = std::get_if<CameraData>(&o->data)) {
                const math::CompFrame frame = scene.settings().compFrame();
                const double hw = frame.squareWidth() * 0.5;
                const double hh = frame.height * 0.5;
                const Vec3 c[4] = {{-hw, -hh, -cam->zoom}, {hw, -hh, -cam->zoom}, {hw, hh, -cam->zoom},
                                   {-hw, hh, -cam->zoom}};
                for (int i = 0; i < 4; ++i) {
                    out.links.add(world->translationPart(), kCameraView);
                    out.links.add(world->mapPoint(c[i]), kCameraView);
                    out.links.add(world->mapPoint(c[i]), kCameraView);
                    out.links.add(world->mapPoint(c[(i + 1) % 4]), kCameraView);
                }
            }
        }

        if (options.parentLinks && o->parent.isValid()) {
            const SceneObject *parent = scene.object(o->parent);
            const auto parentWorld = scene.worldMatrix(o->parent);
            if (parent && isDrawn(scene, *parent) && !options.hidden.contains(o->parent) && parentWorld && parentWorld->isFinite()) {
                const bool lit = selected || options.selected.contains(o->parent);
                out.links.add(world->mapPoint(o->transform.pivot), lit ? kLinkSelected : kLink);
                out.links.add(parentWorld->mapPoint(parent->transform.pivot), lit ? kLinkSelected : kLink);
            }
        }

        if (shape.hasQuad && !options.textured.contains(id)) {
            Rgba fill = selected ? kSelected : kLayerFill;
            if (!selected) {
                // Solids show their color (preserved AE record).
                const QJsonArray color = o->sync.preservedHostData.value(QStringLiteral("source"))
                                             .toObject()
                                             .value(QStringLiteral("color"))
                                             .toArray();
                if (color.size() >= 3)
                    fill = srgb(static_cast<float>(color[0].toDouble()), static_cast<float>(color[1].toDouble()),
                                static_cast<float>(color[2].toDouble()));
            }
            Vec3 q[4];
            for (int i = 0; i < 4; ++i)
                q[i] = world->mapPoint(shape.quad[i]);
            for (const int i : {0, 1, 2, 0, 2, 3})
                out.fills.add(q[i], fill);
        }
    }
    return out;
}

std::optional<std::array<Vec3, 4>> textureQuad(const SceneData &scene, const SceneObject &o)
{
    const auto *d = std::get_if<LayerData>(&o.data);
    if (!d || d->texture.isEmpty() || !isDrawn(scene, o))
        return std::nullopt;
    const auto world = scene.worldMatrix(o.id);
    if (!world || !world->isFinite())
        return std::nullopt;
    const math::CompFrame frame = scene.settings().compFrame();
    const LayerTexture &t = d->texture;
    const Vec3 ae[4] = {{t.left, t.top, 0}, {t.right, t.top, 0}, {t.right, t.bottom, 0}, {t.left, t.bottom, 0}};
    std::array<Vec3, 4> out;
    for (int i = 0; i < 4; ++i)
        out[static_cast<size_t>(i)] = world->mapPoint(math::aeOffsetToSpatial(frame, ae[i]));
    return out;
}

ModelPlacement modelPlacement(const SceneData &scene, const SceneObject &o)
{
    if (o.type != ObjectType::Model || !isDrawn(scene, o))
        return {};
    const auto world = scene.worldMatrix(o.id);
    return world ? placementOf(*world) : ModelPlacement{};
}

ModelPlacement placementOf(const math::Mat4 &world)
{
    ModelPlacement p;
    if (!world.isFinite())
        return p;
    const math::DecomposeResult r = math::decompose(world);
    if (!r.ok)
        return p;
    p.ok = true;
    p.exact = r.exact;
    p.position = r.transform.position;
    p.rotation = r.transform.rotation;
    p.scale = r.transform.scale;
    return p;
}

VertexList drawCompFrame(const SceneSettings &settings)
{
    VertexList v;
    const double hw = settings.width * settings.pixelAspect * 0.5;
    const double hh = settings.height * 0.5;
    const Vec3 c[4] = {{-hw, -hh, 0}, {hw, -hh, 0}, {hw, hh, 0}, {-hw, hh, 0}};
    for (int i = 0; i < 4; ++i) {
        v.add(c[i], kFrame);
        v.add(c[(i + 1) % 4], kFrame);
    }
    return v;
}

VertexList drawGrid(const SceneSettings &, double spacing, int halfCount)
{
    VertexList v;
    const double extent = spacing * halfCount;
    for (int i = -halfCount; i <= halfCount; ++i) {
        const double d = i * spacing;
        v.add({d, 0, -extent}, i == 0 ? kGridAxisZ : kGrid); // runs along Z
        v.add({d, 0, extent}, i == 0 ? kGridAxisZ : kGrid);
        v.add({-extent, 0, d}, i == 0 ? kGridAxisX : kGrid); // runs along X
        v.add({extent, 0, d}, i == 0 ? kGridAxisX : kGrid);
    }
    v.add({0, -spacing * 2, 0}, kGridAxisY);
    v.add({0, spacing * 2, 0}, kGridAxisY);
    return v;
}

} // namespace spatialae::viewport

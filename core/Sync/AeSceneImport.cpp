#include "Sync/AeSceneImport.h"

#include "Assets/ImageTraces.h"
#include "Assets/ModelAssets.h"
#include "Math/AeCoordinates.h"

#include <QtCore/QStringList>

#include <algorithm>
#include <cmath>

namespace spatialae::sync {

using namespace spatialae::scene;
using math::AeTransformValues;
using math::CompFrame;
using math::Vec3;

namespace {

ObjectType objectTypeFor(const AeLayer &l)
{
    // An image made 3D: SpatialAe's own layer, or the shape layer it became.
    if (!l.isCamera() && !l.isLight() && assets::extrusionFromTags(l.flags))
        return ObjectType::Model;
    switch (l.kind) {
    case AeLayerKind::Camera: return ObjectType::Camera;
    case AeLayerKind::Light: return ObjectType::Light;
    case AeLayerKind::Model3D:
    case AeLayerKind::ParametricMesh: return ObjectType::Model;
    case AeLayerKind::Av:
        // A SpatialAe layer that shows a model file (File > Import 3D Model).
        if (l.isNull && !assets::modelPathFromTags(l.flags).isEmpty())
            return ObjectType::Model;
        return l.isNull ? ObjectType::Null : ObjectType::Layer;
    default: return ObjectType::Layer;
    }
}

QString layerLabel(const AeLayer &l)
{
    return QStringLiteral("Layer %1 \"%2\"").arg(l.index + 1).arg(l.displayName());
}

// Whether AE turns the object towards its point of interest. Cameras and
// spot lights do when the flag is set (measured). Point lights do not: AE
// 26.3 sets the flag on new point lights but their matrix has no rotation
// (measured live). Ambient and environment lights have no direction either.
// Parallel lights are assumed to aim like spot lights (not measured; the
// matrix check reports it if not).
bool aimsAtPointOfInterest(const AeLayer &l)
{
    if (!l.lookAtPointOfInterest)
        return false;
    if (l.isCamera())
        return true;
    return l.isLight() && (l.lightType == QLatin1String("spot") || l.lightType == QLatin1String("parallel"));
}

// The AE transform values SpatialAe builds the transform from.

LayerData layerData(const AeLayer &l, const AeComp &comp, QList<AeImportIssue> &issues)
{
    LayerData d;
    const bool hasSourceSize = l.source && l.source->width > 0 && l.source->height > 0;
    if (hasSourceSize && (l.kind == AeLayerKind::Av || l.kind == AeLayerKind::Unknown)) {
        d.width = l.source->width;
        d.height = l.source->height;
    } else if (l.bounds && (*l.bounds)[2] > (*l.bounds)[0] && (*l.bounds)[3] > (*l.bounds)[1]) {
        // Text and shape layers: their content bounds at the read time.
        d.left = (*l.bounds)[0];
        d.top = (*l.bounds)[1];
        d.width = (*l.bounds)[2] - (*l.bounds)[0];
        d.height = (*l.bounds)[3] - (*l.bounds)[1];
    } else {
        d.width = comp.width;
        d.height = comp.height;
        issues.push_back({AeImportIssue::Severity::Info, l.id,
                          QStringLiteral("%1: no content size reported; shown at the comp size").arg(layerLabel(l))});
    }
    if (l.extrusionDepth.present && !l.extrusionDepth.value.isEmpty() && l.extrusionDepth.value[0] > 0.0)
        d.extrusionDepth = l.extrusionDepth.value[0];
    return d;
}

CameraData cameraData(const AeLayer &l, const AeComp &comp, const CompFrame &frame, bool parented,
                      QList<AeImportIssue> &issues)
{
    CameraData d;
    d.twoNode = l.lookAtPointOfInterest;
    const Vec3 poi = l.anchorPoint.vec3();
    d.pointOfInterest = parented ? math::aeOffsetToSpatial(frame, poi) : math::aeCompPointToSpatial(frame, poi);
    const double fallbackZoom = comp.defaultCameraDistance.value_or(d.zoom);
    d.zoom = l.zoom.scalar(fallbackZoom);
    if (!(d.zoom > 0)) {
        issues.push_back({AeImportIssue::Severity::Warning, l.id,
                          QStringLiteral("%1: camera zoom %2 is not usable; shown with AE's default %3")
                              .arg(layerLabel(l))
                              .arg(d.zoom)
                              .arg(fallbackZoom)});
        d.zoom = fallbackZoom;
    }
    d.depthOfField.enabled = l.depthOfField.scalar(0) > 0.5;
    if (l.focusDistance.scalar(0) > 0)
        d.depthOfField.focusDistance = l.focusDistance.scalar();
    d.depthOfField.aperture = std::max(0.0, l.aperture.scalar(d.depthOfField.aperture));
    d.depthOfField.blurLevel = std::max(0.0, l.blurLevel.scalar(d.depthOfField.blurLevel));
    if (l.cameraType == QLatin1String("orthographic"))
        issues.push_back({AeImportIssue::Severity::Warning, l.id,
                          QStringLiteral("%1 is an orthographic camera; SpatialAe draws it as a perspective camera")
                              .arg(layerLabel(l))});
    return d;
}

LightData lightData(const AeLayer &l, const CompFrame &frame, bool parented, QList<AeImportIssue> &issues)
{
    LightData d;
    if (!lightTypeFromName(l.lightType, &d.type))
        issues.push_back({AeImportIssue::Severity::Warning, l.id,
                          QStringLiteral("%1: unknown light type \"%2\"; shown as a point light")
                              .arg(layerLabel(l), l.lightType)});
    if (l.color.present && l.color.value.size() >= 3) {
        const Vec3 c = l.color.vec3();
        d.color = {std::max(0.0, c.x), std::max(0.0, c.y), std::max(0.0, c.z)};
    }
    d.intensity = l.intensity.scalar(d.intensity);
    d.coneAngle = std::clamp(l.coneAngle.scalar(d.coneAngle), 0.0, 180.0);
    d.coneFeather = std::clamp(l.coneFeather.scalar(d.coneFeather), 0.0, 100.0);
    d.castsShadows = l.castsShadows.scalar(0) > 0.5;
    d.shadowDarkness = std::clamp(l.shadowDarkness.scalar(d.shadowDarkness), 0.0, 100.0);
    d.shadowDiffusion = std::max(0.0, l.shadowDiffusion.scalar(d.shadowDiffusion));
    // Measured (AE 26.3): 1 is None, what a new light has.
    const double falloff = l.falloffType.scalar(1);
    d.falloff = falloff > 2.5 ? LightFalloff::InverseSquareClamped
              : falloff > 1.5 ? LightFalloff::Smooth : LightFalloff::None;
    d.falloffStart = std::max(0.0, l.falloffStart.scalar(d.falloffStart));
    d.falloffDistance = std::max(0.0, l.falloffDistance.scalar(d.falloffDistance));
    const Vec3 poi = l.anchorPoint.vec3();
    d.pointOfInterest = parented ? math::aeOffsetToSpatial(frame, poi) : math::aeCompPointToSpatial(frame, poi);
    return d;
}

AeMatrixCheck checkMatrix(const SceneData &scene, ObjectId id, const AeLayer &l, const CompFrame &frame)
{
    AeMatrixCheck c;
    const auto actual = scene.worldMatrix(id);
    if (!l.toWorld || !actual)
        return c;
    c.checked = true;
    const math::AeObjectSpace space = (l.isCamera() || l.isLight()) ? math::AeObjectSpace::CameraOrLight
                                                                    : math::AeObjectSpace::Layer;
    const math::Mat4 expected = math::aeWorldMatrixToSpatial(frame, *l.toWorld, space);
    double axisLength = 1.0;
    for (int col = 0; col < 3; ++col)
        axisLength = std::max(axisLength, expected.column3(col).length());
    for (int row = 0; row < 3; ++row) {
        for (int col = 0; col < 3; ++col)
            c.axisError = std::max(c.axisError, std::abs((*actual)(row, col) - expected(row, col)) / axisLength);
        c.positionError = std::max(c.positionError, std::abs((*actual)(row, 3) - expected(row, 3)));
    }
    c.matches = c.positionError <= kMatrixPositionTolerance && c.axisError <= kMatrixAxisTolerance;
    return c;
}

// Features SpatialAe does not reproduce that change where AE draws a layer.
QString knownCause(const AeCompSnapshot &snap, const AeLayer &layer)
{
    QStringList causes;
    const AeLayer *l = &layer;
    for (int depth = 0; l && depth < 1000; ++depth) {
        const QString who = l == &layer ? QString() : QStringLiteral(" (parent \"%1\")").arg(l->displayName());
        if (l->autoOrientAlongPath)
            causes << QStringLiteral("auto-orient along path") + who;
        if (l->lookAtCamera)
            causes << QStringLiteral("orient towards camera") + who;
        const AeLayer *parent = nullptr;
        for (const AeLayer &p : snap.layers) {
            if (p.id == l->parentId) {
                parent = &p;
                break;
            }
        }
        l = parent;
    }
    return causes.join(QStringLiteral(", "));
}

} // namespace

AeImportResult importAeComp(const AeCompSnapshot &snap)
{
    AeImportResult result;
    const AeComp &comp = snap.comp;
    result.sampleTime = comp.currentTime;
    SceneData &scene = result.scene;

    SceneSettings settings;
    settings.name = comp.name;
    settings.width = comp.width;
    settings.height = comp.height;
    settings.pixelAspect = comp.pixelAspect;
    settings.frameRate = comp.frameRate;
    settings.duration = comp.duration;
    settings.hostCompId = comp.id;
    if (scene.setSettings(settings) != SceneError::None) {
        result.error = QStringLiteral("the comp settings are not usable: %1")
                           .arg(settings.validate().join(QStringLiteral("; ")));
        return result;
    }
    const CompFrame frame = settings.compFrame();

    QHash<qint64, const AeLayer *> byId;
    for (const AeLayer &l : snap.layers)
        byId.insert(l.id, &l);

    int animatedLayers = 0;
    for (const AeLayer &l : snap.layers) {
        const ObjectType type = objectTypeFor(l);
        const CreateResult created = scene.createObject(type, l.displayName());
        if (!created.ok()) {
            result.error = QStringLiteral("%1: %2").arg(layerLabel(l), sceneErrorName(created.error));
            break;
        }
        const ObjectId id = created.id;
        result.objectForLayer.insert(l.id, id);
        const bool parented = l.parentId != 0;
        const math::AeParenting parenting = parented ? math::AeParenting::Parented : math::AeParenting::TopLevel;

        // Data first: it does not depend on the hierarchy.
        ObjectData data = defaultDataFor(type);
        switch (type) {
        case ObjectType::Layer: data = layerData(l, comp, result.issues); break;
        case ObjectType::Camera: data = cameraData(l, comp, frame, parented, result.issues); break;
        case ObjectType::Light: {
            LightData light = lightData(l, frame, parented, result.issues);
            if (const AeLayer *image = byId.value(l.lightSourceId); image && image->source)
                light.environmentImage = image->source->path;
            data = light;
            break;
        }
        case ObjectType::Model: {
            ModelData m;
            if (std::optional<assets::ExtrusionSettings> solid = assets::extrusionFromTags(l.flags)) {
                // After Effects' own depth, once the layer is there.
                if (!l.isNative() && l.extrusionDepth.present && l.extrusionDepth.scalar() > 0.0)
                    solid->depth = l.extrusionDepth.scalar();
                m.mesh = assets::extrusionTag(*solid);
                m.box = assets::extrusionBox(*solid, l.isNative());
                data = m;
                break;
            }
            const QString tagged = assets::modelPathFromTags(l.flags);
            if (!tagged.isEmpty()) { // SpatialAe's own model layer
                m.mesh = QStringLiteral("file");
                m.assetPath = tagged;
            } else {
                m.mesh = l.source ? QStringLiteral("ae-item:%1").arg(l.source->id)
                                  : QStringLiteral("ae-layer:%1").arg(l.id);
                // AE's own 3D model layer: its footage file, when SpatialAe can load it.
                if (l.source && assets::isSupportedModelFile(l.source->path))
                    m.assetPath = l.source->path;
                result.issues.push_back(
                    {AeImportIssue::Severity::Info, l.id,
                     m.assetPath.isEmpty()
                         ? QStringLiteral("%1 is an AE 3D model layer; its geometry is not imported").arg(layerLabel(l))
                         : QStringLiteral("%1 is an AE 3D model layer; the textured view shows its file %2, "
                                          "with SpatialAe's materials")
                               .arg(layerLabel(l),
                                    assets::isGltfFile(m.assetPath)
                                        ? QStringLiteral("at 512 px per glTF unit (AE's size when Object Scale in its "
                                                         "Model Settings is 1)")
                                        : QStringLiteral("at a fitted size, not AE's"))});
            }
            if (!m.assetPath.isEmpty())
                m.box = assets::modelLocalBox(m.assetPath);
            data = m;
            break;
        }
        case ObjectType::Null: break;
        }
        SceneError err = scene.setData(id, data);

        const AeTransformValues values = aeLayerTransformValues(l);
        const bool aimed = aimsAtPointOfInterest(l);
        const Vec3 poi = l.anchorPoint.vec3();
        const math::Transform t = math::aeTransformToSpatial(frame, values, parenting, aimed ? &poi : nullptr);
        if (err == SceneError::None)
            err = scene.setLocalTransform(id, t);
        if (err == SceneError::None)
            err = scene.setVisible(id, l.videoActive);
        if (err == SceneError::None)
            err = scene.setLocked(id, l.locked);
        if (err == SceneError::None && type != ObjectType::Camera && type != ObjectType::Light &&
            type != ObjectType::Model)
            err = scene.setIs3D(id, l.is3D);
        if (err != SceneError::None) {
            result.error = QStringLiteral("%1: %2").arg(layerLabel(l), sceneErrorName(err));
            break;
        }

        for (const QString &e : l.readErrors)
            result.issues.push_back({AeImportIssue::Severity::Warning, l.id,
                                     QStringLiteral("%1: After Effects reported: %2").arg(layerLabel(l), e)});
        const AeProperty *props[] = {&l.anchorPoint, &l.position, &l.scale, &l.orientation, &l.rotationX,
                                     &l.rotationY, &l.rotationZ, &l.zoom, &l.intensity, &l.coneAngle};
        bool animated = false;
        for (const AeProperty *p : props) {
            animated = animated || p->animated();
            if (p->expressionTruncated)
                result.issues.push_back({AeImportIssue::Severity::Warning, l.id,
                                         QStringLiteral("%1: an expression is longer than the Bridge sends; its "
                                                        "text was cut and must not be written back")
                                             .arg(layerLabel(l))});
        }
        if (animated)
            ++animatedLayers;
        if (l.autoOrientAlongPath || l.lookAtCamera)
            result.issues.push_back(
                {AeImportIssue::Severity::Warning, l.id,
                 QStringLiteral("%1 uses %2, which SpatialAe does not reproduce yet")
                     .arg(layerLabel(l), l.autoOrientAlongPath ? QStringLiteral("auto-orient along path")
                                                               : QStringLiteral("orient towards camera"))});
        if (l.source && l.source->missing)
            result.issues.push_back({AeImportIssue::Severity::Info, l.id,
                                     QStringLiteral("%1: its source \"%2\" is missing in After Effects")
                                         .arg(layerLabel(l), l.source->name)});
    }
    if (!result.error.isEmpty()) {
        result.scene = SceneData();
        result.objectForLayer.clear();
        return result;
    }

    // Parenting, in AE order so siblings keep AE's order. The local
    // transforms are already relative to the parent, as AE's values are.
    for (const AeLayer &l : snap.layers) {
        if (l.parentId == 0)
            continue;
        const EditResult r = scene.setParent(result.objectForLayer.value(l.id), result.objectForLayer.value(l.parentId),
                                             -1, ParentMode::KeepLocalTransform);
        if (!r.ok()) {
            result.error = QStringLiteral("%1: cannot be parented to layer %2: %3")
                               .arg(layerLabel(l))
                               .arg(l.parentId)
                               .arg(sceneErrorName(r.error));
            result.scene = SceneData();
            result.objectForLayer.clear();
            return result;
        }
    }

    // Link every object to its layer. Done last, after the edits above, so
    // nothing counts as an unsynced local change.
    for (const AeLayer &l : snap.layers) {
        const ObjectId id = result.objectForLayer.value(l.id);
        SyncInfo sync;
        sync.status = SyncStatus::Linked;
        sync.hostLayerId = l.id;
        sync.syncedRevision = scene.object(id)->revision;
        sync.preservedHostData = l.record;
        scene.setSyncInfo(id, sync);
    }

    for (const AeLayer &l : snap.layers) {
        const ObjectId id = result.objectForLayer.value(l.id);
        AeMatrixCheck check = checkMatrix(scene, id, l, frame);
        if (check.checked) {
            ++result.matricesChecked;
            if (!check.matches) {
                ++result.matricesMismatched;
                check.likelyCause = knownCause(snap, l);
                result.issues.push_back(
                    {AeImportIssue::Severity::Warning, l.id,
                     QStringLiteral("%1 is not where After Effects draws it (position off by %2 px, "
                                    "axes off by %3%4)")
                         .arg(layerLabel(l))
                         .arg(check.positionError, 0, 'g', 4)
                         .arg(check.axisError, 0, 'g', 3)
                         .arg(check.likelyCause.isEmpty() ? QString() : QStringLiteral("; ") + check.likelyCause)});
            }
        }
        result.matrixChecks.insert(id, check);
    }

    for (const AeLayer &l : snap.layers) {
        // SpatialAe's own (native) cameras are not in After Effects: never AE's active camera.
        if (l.isCamera() && l.videoActive && l.spans(comp.currentTime) && !l.isNative()) {
            result.activeCamera = result.objectForLayer.value(l.id);
            break;
        }
    }
    if (animatedLayers > 0)
        result.issues.push_back({AeImportIssue::Severity::Info, 0,
                                 QStringLiteral("%1 layer(s) have keyframes or expressions on their transform: shown "
                                                "at %2 s; keyframes are not imported yet")
                                     .arg(animatedLayers)
                                     .arg(comp.currentTime, 0, 'f', 3)});
    scene.takeChanges();
    return result;
}

bool aeAimsAtPointOfInterest(const AeLayer &layer)
{
    return aimsAtPointOfInterest(layer);
}

AeTransformValues aeLayerTransformValues(const AeLayer &l)
{
    AeTransformValues v;
    const bool cameraOrLight = l.isCamera() || l.isLight();
    // Cameras and lights: the Anchor Point stream is the Point of Interest,
    // not a pivot; they have no scale.
    v.anchorPoint = cameraOrLight ? Vec3() : l.anchorPoint.vec3();
    v.position = l.position.vec3();
    v.scale = cameraOrLight ? Vec3(100, 100, 100) : l.scale.vec3({100, 100, 100});
    v.orientation = l.orientation.vec3();
    v.rotation = {l.rotationX.scalar(), l.rotationY.scalar(), l.rotationZ.scalar()};
    if (!l.is3D && !cameraOrLight) {
        // A 2D layer: AE ignores Z and has only Z rotation.
        v.anchorPoint.z = 0;
        v.position.z = 0;
        v.scale.z = 100;
        v.orientation = {};
        v.rotation.x = 0;
        v.rotation.y = 0;
    }
    return v;
}

} // namespace spatialae::sync

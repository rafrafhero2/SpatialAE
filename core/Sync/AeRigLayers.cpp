#include "Sync/AeRigLayers.h"

namespace spatialae::sync {

using camera::RigMode;
using math::AeParenting;
using math::AeTransformValues;
using math::Vec3;

QString rigPartName(RigPart part)
{
    switch (part) {
    case RigPart::Root: return QStringLiteral("root");
    case RigPart::Pan: return QStringLiteral("pan");
    case RigPart::Azimuth: return QStringLiteral("azimuth");
    case RigPart::Elevation: return QStringLiteral("elevation");
    case RigPart::Head: return QStringLiteral("head");
    case RigPart::Camera: return QStringLiteral("camera");
    }
    return {};
}

namespace {

RigChainLayer null(RigPart part)
{
    RigChainLayer l;
    l.part = part;
    return l; // Anchor Point 0, Scale 100 %, no rotation
}

RigChainLayer cameraLayer(double zoom)
{
    RigChainLayer l;
    l.part = RigPart::Camera;
    l.camera = true;
    l.zoom = zoom;
    return l;
}

} // namespace

RigChain rigLayerChain(const camera::CameraRig &rig, const Vec3 &targetWorld, const math::CompFrame &comp,
                       const RigRootTransform &root)
{
    RigChain chain;
    if (!comp.isValid() || rig.mode == RigMode::Path)
        return chain;
    const double par = comp.pixelAspect;
    RigChainLayer rootLayer = null(RigPart::Root);
    rootLayer.values.rotation = root.rotation;
    rootLayer.values.scale = root.scale;

    switch (rig.mode) {
    case RigMode::Free: {
        if (rig.lookAt) {
            RigChainLayer cam = cameraLayer(rig.zoom);
            cam.twoNode = true;
            cam.values.position = math::spatialPointToAeComp(comp, rig.position);
            cam.pointOfInterest = math::spatialPointToAeComp(comp, targetWorld);
            cam.values.rotation = {0.0, 0.0, -rig.roll};
            chain.layers = {cam};
            break;
        }
        rootLayer.values.position = math::spatialPointToAeComp(comp, rig.position);
        RigChainLayer pan = null(RigPart::Pan);
        pan.values.rotation = {0.0, -rig.pan, 0.0};
        RigChainLayer cam = cameraLayer(rig.zoom);
        cam.values.rotation = {rig.tilt, 0.0, -rig.roll};
        chain.layers = {rootLayer, pan, cam};
        break;
    }
    case RigMode::Orbit:
    case RigMode::Advanced: {
        rootLayer.values.position = math::spatialPointToAeComp(comp, targetWorld);
        RigChainLayer azimuth = null(RigPart::Azimuth);
        azimuth.values.rotation = {0.0, -rig.azimuth, 0.0};
        RigChainLayer elevation = null(RigPart::Elevation);
        elevation.values.rotation = {-rig.elevation, 0.0, 0.0};
        RigChainLayer cam = cameraLayer(rig.zoom);
        if (rig.mode == RigMode::Orbit) {
            cam.values.position = {0.0, 0.0, -rig.distance};
            cam.separatePosition = true;
            cam.values.rotation = {0.0, 0.0, -rig.roll};
            chain.layers = {rootLayer, azimuth, elevation, cam};
        } else {
            RigChainLayer head = null(RigPart::Head);
            head.values.position = {rig.truck / par, -rig.pedestal, -rig.distance};
            head.separatePosition = true;
            head.values.rotation = {0.0, -rig.headPan, 0.0};
            cam.values.rotation = {rig.headTilt, 0.0, -rig.roll};
            chain.layers = {rootLayer, azimuth, elevation, head, cam};
        }
        break;
    }
    case RigMode::Path:
        return chain;
    }
    chain.ok = true;
    return chain;
}

math::Mat4 rigChainCameraWorld(const RigChain &chain, const math::CompFrame &comp)
{
    math::Mat4 world = math::Mat4::identity();
    for (qsizetype i = 0; i < chain.layers.size(); ++i) {
        const RigChainLayer &l = chain.layers[i];
        const AeParenting parenting = i == 0 ? AeParenting::TopLevel : AeParenting::Parented;
        const math::Transform t =
            math::aeTransformToSpatial(comp, l.values, parenting, l.twoNode ? &l.pointOfInterest : nullptr);
        world = world * t.toMatrix();
    }
    return world;
}

QString createRigLayers(AeEditSession &session, const RigChain &chain, const QList<qint64> &ids,
                        const QString &rigName)
{
    if (!chain.ok || chain.layers.isEmpty())
        return QStringLiteral("the rig has no layers to make");
    if (ids.size() != chain.layers.size())
        return QStringLiteral("one id per rig layer is needed");
    const quint64 before = session.lastUndoSerial();
    const bool ownGroup = !session.inGroup(); // inside a caller's group: one step with it
    if (ownGroup)
        session.beginGroup();
    QString why;
    const auto set = [&](qint64 id, AeEditProperty property, const QList<double> &value) {
        if (why.isEmpty())
            why = session.setValue(AeTarget{id, property, -1}, value);
    };
    for (qsizetype i = 0; i < chain.layers.size() && why.isEmpty(); ++i) {
        const RigChainLayer &l = chain.layers[i];
        const qint64 id = ids[i];
        QString name = rigName;
        if (!l.camera) {
            QString part = rigPartName(l.part);
            part[0] = part[0].toUpper();
            name = rigName + QLatin1Char(' ') + part;
        }
        why = session.createNativeLayer(l.camera ? AeNewLayerKind::Camera : AeNewLayerKind::Null, name, id,
                                        l.twoNode, {}, l.separatePosition);
        if (why.isEmpty() && i > 0)
            why = session.setParent(id, ids[i - 1], AeParentMode::KeepValues);
        const AeTransformValues &v = l.values;
        if (l.separatePosition) {
            const double p[3] = {v.position.x, v.position.y, v.position.z};
            for (int d = 0; d < 3 && why.isEmpty(); ++d)
                why = session.setValue(AeTarget{id, AeEditProperty::Position, d}, {p[d]});
        } else {
            set(id, AeEditProperty::Position, {v.position.x, v.position.y, v.position.z});
        }
        set(id, AeEditProperty::RotationX, {v.rotation.x});
        set(id, AeEditProperty::RotationY, {v.rotation.y});
        set(id, AeEditProperty::RotationZ, {v.rotation.z});
        if (l.camera) {
            set(id, AeEditProperty::Zoom, {l.zoom});
            if (l.twoNode)
                set(id, AeEditProperty::AnchorPoint,
                    {l.pointOfInterest.x, l.pointOfInterest.y, l.pointOfInterest.z});
        } else if (v.scale != Vec3{100.0, 100.0, 100.0}) {
            set(id, AeEditProperty::Scale, {v.scale.x, v.scale.y, v.scale.z});
        }
    }
    if (ownGroup) {
        session.endGroup();
        if (!why.isEmpty() && session.lastUndoSerial() != before)
            session.undo();
    }
    return why;
}

QList<RigControlMap> rigControlMaps(RigMode mode, bool lookAt, const math::CompFrame &comp)
{
    using P = AeEditProperty;
    const double par = comp.isValid() ? comp.pixelAspect : 1.0;
    QList<RigControlMap> maps;
    const auto add = [&](const char *control, RigPart part, P property, int dimension, double a) {
        maps.append({QLatin1String(control), part, property, dimension, a, 0.0});
    };
    add("zoom", RigPart::Camera, P::Zoom, -1, 1.0);
    add("focusDistance", RigPart::Camera, P::FocusDistance, -1, 1.0);
    add("aperture", RigPart::Camera, P::Aperture, -1, 1.0);
    switch (mode) {
    case RigMode::Free:
        add("roll", RigPart::Camera, P::RotationZ, -1, -1.0);
        if (!lookAt) {
            add("pan", RigPart::Pan, P::RotationY, -1, -1.0);
            add("tilt", RigPart::Camera, P::RotationX, -1, 1.0);
        }
        break;
    case RigMode::Advanced:
        add("truck", RigPart::Head, P::Position, 0, 1.0 / par);
        add("pedestal", RigPart::Head, P::Position, 1, -1.0);
        add("distance", RigPart::Head, P::Position, 2, -1.0);
        add("headPan", RigPart::Head, P::RotationY, -1, -1.0);
        add("headTilt", RigPart::Camera, P::RotationX, -1, 1.0);
        Q_FALLTHROUGH();
    case RigMode::Orbit:
        add("azimuth", RigPart::Azimuth, P::RotationY, -1, -1.0);
        add("elevation", RigPart::Elevation, P::RotationX, -1, -1.0);
        add("roll", RigPart::Camera, P::RotationZ, -1, -1.0);
        if (mode == RigMode::Orbit)
            add("distance", RigPart::Camera, P::Position, 2, -1.0);
        break;
    case RigMode::Path:
        break;
    }
    return maps;
}

} // namespace spatialae::sync

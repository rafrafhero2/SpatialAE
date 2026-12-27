#include "Sync/AeRigLayers.h"

#include "Camera/RigAnimation.h"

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
    case RigPart::Tilt: return QStringLiteral("tilt");
    case RigPart::Motion: return QStringLiteral("motion");
    case RigPart::Mount: return QStringLiteral("mount");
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

double &component(Vec3 &v, int d)
{
    return d == 0 ? v.x : d == 1 ? v.y : v.z;
}

// The enabled motion layers of `params`, as nulls (parent first).
void stack(QList<RigChainLayer> &out, const camera::CameraRig &rig, const math::CompFrame &comp,
           std::initializer_list<const char *> params)
{
    for (const char *param : params) {
        for (const camera::RigMotionLayer &m : camera::rigMotionLayers(rig, QString::fromLatin1(param))) {
            if (!m.enabled)
                continue;
            RigChainLayer l = null(RigPart::Motion);
            l.motionTrack = camera::rigTrackId(m.param, m.id);
            l.name = m.name;
            const QList<RigControlMap> maps = rigMotionMaps(m.param, comp);
            for (int d = 0; d < maps.size(); ++d) {
                const RigControlMap &map = maps[d];
                const double v = map.a * m.value.v[d];
                switch (map.property) {
                case AeEditProperty::Position:
                    component(l.values.position, map.dimension) = v;
                    l.separatePosition = true; // each axis keeps its own ease
                    break;
                case AeEditProperty::RotationX: l.values.rotation.x = v; break;
                case AeEditProperty::RotationY: l.values.rotation.y = v; break;
                case AeEditProperty::RotationZ: l.values.rotation.z = v; break;
                default: break;
                }
            }
            out.append(l);
        }
    }
}

// What the static values of a value's enabled layers add up to.
anim::Value staticLayers(const camera::CameraRig &rig, const char *param)
{
    anim::Value sum;
    for (const camera::RigMotionLayer &m : rig.motionLayers)
        if (m.enabled && m.param == QLatin1String(param))
            for (int d = 0; d < m.value.dimensions; ++d)
                sum.v[d] += m.value.v[d];
    return sum;
}

} // namespace

QList<RigControlMap> rigMotionMaps(const QString &param, const math::CompFrame &comp)
{
    using P = AeEditProperty;
    const auto one = [&](P property, int dimension, double a) {
        return QList<RigControlMap>{{param, RigPart::Motion, property, dimension, a, 0.0}};
    };
    const Vec3 axis = comp.isValid() ? math::spatialOffsetToAe(comp, {1.0, 1.0, 1.0}) : Vec3{1.0, -1.0, -1.0};
    if (param == QLatin1String("position") || param == QLatin1String("targetPoint"))
        return one(P::Position, 0, axis.x) + one(P::Position, 1, axis.y) + one(P::Position, 2, axis.z);
    if (param == QLatin1String("truck"))
        return one(P::Position, 0, axis.x);
    if (param == QLatin1String("pedestal"))
        return one(P::Position, 1, axis.y);
    if (param == QLatin1String("distance"))
        return one(P::Position, 2, axis.z);
    if (param == QLatin1String("pan") || param == QLatin1String("azimuth") || param == QLatin1String("headPan"))
        return one(P::RotationY, -1, -1.0);
    if (param == QLatin1String("tilt") || param == QLatin1String("headTilt"))
        return one(P::RotationX, -1, 1.0);
    if (param == QLatin1String("elevation"))
        return one(P::RotationX, -1, -1.0);
    if (param == QLatin1String("roll"))
        return one(P::RotationZ, -1, -1.0);
    return {};
}

bool isRigMotionOnCamera(RigMode mode, bool lookAt, QStringView param)
{
    if (param == u"zoom" || param == u"focusDistance" || param == u"aperture")
        return true;
    return mode == RigMode::Free && lookAt && (param == u"targetPoint" || param == u"roll");
}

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
    const double zoom = rig.zoom + staticLayers(rig, "zoom").v[0];
    QList<RigChainLayer> &layers = chain.layers;
    const bool rolls = std::any_of(rig.motionLayers.cbegin(), rig.motionLayers.cend(),
                                   [](const camera::RigMotionLayer &m) { return m.enabled && m.param == u"roll"; });
    // The camera's tilt, on a null of its own when roll layers go below it.
    const auto tiltedCamera = [&](double tilt) {
        RigChainLayer cam = cameraLayer(zoom);
        cam.values.rotation = {tilt, 0.0, -rig.roll};
        if (rolls) {
            RigChainLayer t = null(RigPart::Tilt);
            t.values.rotation = {tilt, 0.0, 0.0};
            cam.values.rotation.x = 0.0;
            layers.append(t);
            stack(layers, rig, comp, {"roll"});
        }
        layers.append(cam);
    };

    switch (rig.mode) {
    case RigMode::Free: {
        if (rig.lookAt) {
            RigChainLayer cam = cameraLayer(zoom);
            cam.twoNode = true;
            cam.values.position = math::spatialPointToAeComp(comp, rig.position);
            // The position layers' nulls move the point of interest too: it
            // takes that back, so the camera keeps looking at the target.
            const anim::Value moved = staticLayers(rig, "position"), aimed = staticLayers(rig, "targetPoint");
            cam.pointOfInterest = math::spatialPointToAeComp(
                comp, targetWorld + Vec3{aimed.v[0] - moved.v[0], aimed.v[1] - moved.v[1], aimed.v[2] - moved.v[2]});
            cam.values.rotation = {0.0, 0.0, -(rig.roll + staticLayers(rig, "roll").v[0])};
            stack(layers, rig, comp, {"position"});
            layers.append(cam);
            break;
        }
        rootLayer.values.position = math::spatialPointToAeComp(comp, rig.position);
        RigChainLayer pan = null(RigPart::Pan);
        pan.values.rotation = {0.0, -rig.pan, 0.0};
        stack(layers, rig, comp, {"position"});
        layers.append(rootLayer);
        stack(layers, rig, comp, {"pan"});
        layers.append(pan);
        stack(layers, rig, comp, {"tilt"});
        tiltedCamera(rig.tilt);
        break;
    }
    case RigMode::Orbit:
    case RigMode::Advanced: {
        rootLayer.values.position = math::spatialPointToAeComp(comp, targetWorld);
        RigChainLayer azimuth = null(RigPart::Azimuth);
        azimuth.values.rotation = {0.0, -rig.azimuth, 0.0};
        RigChainLayer elevation = null(RigPart::Elevation);
        elevation.values.rotation = {-rig.elevation, 0.0, 0.0};
        stack(layers, rig, comp, {"targetPoint"});
        layers.append(rootLayer);
        stack(layers, rig, comp, {"azimuth"});
        layers.append(azimuth);
        stack(layers, rig, comp, {"elevation"});
        layers.append(elevation);
        if (rig.mode == RigMode::Orbit) {
            RigChainLayer cam = cameraLayer(zoom);
            cam.values.position = {0.0, 0.0, -rig.distance};
            cam.separatePosition = true;
            cam.values.rotation = {0.0, 0.0, -rig.roll};
            // The camera is on its view axis: roll and distance commute.
            stack(layers, rig, comp, {"distance", "roll"});
            layers.append(cam);
        } else {
            RigChainLayer head = null(RigPart::Head);
            head.values.position = {rig.truck / par, -rig.pedestal, -rig.distance};
            head.separatePosition = true;
            head.values.rotation = {0.0, -rig.headPan, 0.0};
            stack(layers, rig, comp, {"distance", "truck", "pedestal"});
            layers.append(head);
            stack(layers, rig, comp, {"headPan", "headTilt"});
            tiltedCamera(rig.headTilt);
        }
        break;
    }
    case RigMode::Path:
        return chain;
    }
    if (rig.shake.enabled && !layers.last().twoNode) {
        RigChainLayer &cam = layers.last();
        RigChainLayer mount = null(RigPart::Mount);
        mount.values = cam.values;
        mount.separatePosition = cam.separatePosition;
        cam.values = {};
        cam.separatePosition = false;
        layers.insert(layers.size() - 1, mount);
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
        if (l.part == RigPart::Motion) {
            name = rigName + QLatin1Char(' ') + l.name;
        } else if (!l.camera) {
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

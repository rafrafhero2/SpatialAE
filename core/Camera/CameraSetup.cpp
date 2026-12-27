#include "Camera/CameraSetup.h"

#include "Camera/RigAnimation.h"
#include "Serialization/SceneSerializer.h"

#include <QtCore/QJsonArray>
#include <QtCore/QUuid>

#include <cmath>

namespace spatialae::camera {

using math::Quat;
using math::Vec3;

namespace {

QJsonArray vec(const Vec3 &v)
{
    return {v.x, v.y, v.z};
}

std::optional<Vec3> readVec(const QJsonValue &value)
{
    const QJsonArray a = value.toArray();
    if (a.size() != 3)
        return std::nullopt;
    const Vec3 v{a[0].toDouble(qQNaN()), a[1].toDouble(qQNaN()), a[2].toDouble(qQNaN())};
    return v.isFinite() ? std::optional<Vec3>(v) : std::nullopt;
}

double readNumber(const QJsonObject &o, const char *key, double fallback)
{
    const double v = o.value(QLatin1String(key)).toDouble(fallback);
    return std::isfinite(v) ? v : fallback;
}

QString label(const QJsonObject &o, int index)
{
    const QString name = o.value(QStringLiteral("name")).toString();
    return name.isEmpty() ? QStringLiteral("#%1").arg(index + 1) : QStringLiteral("\"%1\"").arg(name);
}

} // namespace

const CameraPath *CameraSetup::path(const QString &id) const
{
    const CameraRig *r = rig(id);
    return r && r->mode == RigMode::Path ? &r->path : nullptr;
}

CameraPath *CameraSetup::path(const QString &id)
{
    CameraRig *r = rig(id);
    return r && r->mode == RigMode::Path ? &r->path : nullptr;
}

const CameraRig *CameraSetup::rig(const QString &id) const
{
    for (const CameraRig &r : rigs)
        if (r.id == id)
            return &r;
    return nullptr;
}

CameraRig *CameraSetup::rig(const QString &id)
{
    for (CameraRig &r : rigs)
        if (r.id == id)
            return &r;
    return nullptr;
}

int CameraSetup::bookmarkIndex(const QString &id) const
{
    for (int i = 0; i < bookmarks.size(); ++i)
        if (bookmarks[i].id == id)
            return i;
    return -1;
}

QJsonObject cameraRigToJson(const CameraRig &r)
{
    QJsonObject o{
        {QStringLiteral("id"), r.id},
        {QStringLiteral("name"), r.name},
        {QStringLiteral("mode"), rigModeName(r.mode)},
        {QStringLiteral("position"), vec(r.position)},
        {QStringLiteral("pan"), r.pan},
        {QStringLiteral("tilt"), r.tilt},
        {QStringLiteral("lookAt"), r.lookAt},
        {QStringLiteral("target"),
         QJsonObject{{QStringLiteral("layerId"), r.target.layerId},
                     {QStringLiteral("point"), vec(r.target.point)},
                     {QStringLiteral("placed"), r.target.placed}}},
        {QStringLiteral("azimuth"), r.azimuth},
        {QStringLiteral("elevation"), r.elevation},
        {QStringLiteral("distance"), r.distance},
        {QStringLiteral("truck"), r.truck},
        {QStringLiteral("pedestal"), r.pedestal},
        {QStringLiteral("headPan"), r.headPan},
        {QStringLiteral("headTilt"), r.headTilt},
        {QStringLiteral("roll"), r.roll},
        {QStringLiteral("zoom"), r.zoom},
        {QStringLiteral("flyStep"), r.flyStep},
        {QStringLiteral("depthOfField"), r.depthOfField},
        {QStringLiteral("focusDistance"), r.focusDistance},
        {QStringLiteral("aperture"), r.aperture},
        {QStringLiteral("progress"), r.progress},
        {QStringLiteral("inPoint"), r.inPoint},
        {QStringLiteral("outPoint"), r.outPoint},
    };
    if (!r.path.points.isEmpty()) {
        CameraPath p = r.path;
        p.id = r.id;
        p.name = r.name;
        o.insert(QStringLiteral("path"), cameraPathToJson(p));
    }
    if (!r.animation.isEmpty())
        o.insert(QStringLiteral("animation"), scene::SceneSerializer::animationToJson(r.animation));
    if (!r.motionLayers.isEmpty()) {
        QJsonArray layers;
        for (const RigMotionLayer &l : r.motionLayers) {
            QJsonArray value;
            for (int d = 0; d < l.value.dimensions; ++d)
                value.append(l.value.v[d]);
            layers.append(QJsonObject{{QStringLiteral("id"), l.id},
                                      {QStringLiteral("param"), l.param},
                                      {QStringLiteral("name"), l.name},
                                      {QStringLiteral("enabled"), l.enabled},
                                      {QStringLiteral("value"), value}});
        }
        o.insert(QStringLiteral("motionLayers"), layers);
    }
    if (r.shake != CameraShake{})
        o.insert(QStringLiteral("shake"), QJsonObject{{QStringLiteral("enabled"), r.shake.enabled},
                                                      {QStringLiteral("frequency"), r.shake.frequency},
                                                      {QStringLiteral("amplitude"), r.shake.amplitude},
                                                      {QStringLiteral("rotation"), r.shake.rotation},
                                                      {QStringLiteral("seed"), r.shake.seed},
                                                      {QStringLiteral("commit"), shakeCommitName(r.shake.commit)}});
    return o;
}

QJsonObject cameraSetupToJson(const CameraSetup &setup)
{
    QJsonArray rigs;
    for (const CameraRig &r : setup.rigs)
        rigs.append(cameraRigToJson(r));
    QJsonArray bookmarks;
    for (const CameraBookmark &b : setup.bookmarks) {
        bookmarks.append(QJsonObject{
            {QStringLiteral("id"), b.id},
            {QStringLiteral("name"), b.name},
            {QStringLiteral("position"), vec(b.position)},
            {QStringLiteral("rotation"), QJsonArray{b.rotation.w, b.rotation.x, b.rotation.y, b.rotation.z}},
            {QStringLiteral("pivotDistance"), b.pivotDistance},
            {QStringLiteral("zoom"), b.zoom},
            {QStringLiteral("orthographic"), b.orthographic},
        });
    }
    return {{QStringLiteral("version"), kCameraSetupVersion},
            {QStringLiteral("rigs"), rigs},
            {QStringLiteral("bookmarks"), bookmarks}};
}

CameraSetupParse cameraSetupFromJson(const QJsonObject &json)
{
    CameraSetupParse out;
    const int version = json.value(QStringLiteral("version")).toInt(kCameraSetupVersion);
    if (version > kCameraSetupVersion)
        out.problems << QStringLiteral("saved by a newer SpatialAe (camera setup version %1); read as version %2")
                            .arg(version)
                            .arg(kCameraSetupVersion);
    QStringList ids;

    const QJsonArray rigs = json.value(QStringLiteral("rigs")).toArray();
    for (int i = 0; i < rigs.size(); ++i) {
        const QJsonObject o = rigs[i].toObject();
        CameraRig r;
        r.id = o.value(QStringLiteral("id")).toString();
        if (r.id.isEmpty() || ids.contains(r.id)) {
            out.problems << QStringLiteral("rig %1 skipped: no id, or the id is used twice").arg(label(o, i));
            continue;
        }
        if (!rigModeFromName(o.value(QStringLiteral("mode")).toString(), &r.mode)) {
            out.problems << QStringLiteral("rig %1 skipped: unknown mode \"%2\"")
                                .arg(label(o, i), o.value(QStringLiteral("mode")).toString());
            continue;
        }
        const CameraRig d;
        r.name = o.value(QStringLiteral("name")).toString();
        if (r.name.trimmed().isEmpty())
            r.name = QStringLiteral("Rig");
        r.position = readVec(o.value(QStringLiteral("position"))).value_or(d.position);
        r.pan = readNumber(o, "pan", 0.0);
        r.tilt = readNumber(o, "tilt", 0.0);
        r.lookAt = o.value(QStringLiteral("lookAt")).toBool(false);
        const QJsonObject t = o.value(QStringLiteral("target")).toObject();
        r.target.layerId = static_cast<qint64>(t.value(QStringLiteral("layerId")).toDouble(0.0));
        r.target.point = readVec(t.value(QStringLiteral("point"))).value_or(Vec3{});
        r.target.placed = t.value(QStringLiteral("placed")).toBool(false);
        r.azimuth = readNumber(o, "azimuth", 0.0);
        r.elevation = readNumber(o, "elevation", 0.0);
        r.distance = readNumber(o, "distance", d.distance);
        r.truck = readNumber(o, "truck", 0.0);
        r.pedestal = readNumber(o, "pedestal", 0.0);
        r.headPan = readNumber(o, "headPan", 0.0);
        r.headTilt = readNumber(o, "headTilt", 0.0);
        r.roll = readNumber(o, "roll", 0.0);
        r.zoom = readNumber(o, "zoom", d.zoom);
        r.flyStep = readNumber(o, "flyStep", d.flyStep);
        r.depthOfField = o.value(QStringLiteral("depthOfField")).toBool(false);
        r.focusDistance = readNumber(o, "focusDistance", d.focusDistance);
        r.aperture = readNumber(o, "aperture", d.aperture);
        r.progress = readNumber(o, "progress", 0.0);
        r.inPoint = readNumber(o, "inPoint", 0.0);
        r.outPoint = readNumber(o, "outPoint", -1.0);
        if (o.contains(QStringLiteral("path"))) {
            QString problem;
            if (std::optional<CameraPath> p = cameraPathFromJson(o.value(QStringLiteral("path")).toObject(), &problem);
                p && problem.isEmpty())
                r.path = *p;
            else
                out.problems << QStringLiteral("rig %1: its path could not be read (%2)").arg(label(o, i), problem);
        }
        if (!r.path.points.isEmpty()) { // a path follows its rig's id and name
            r.path.id = r.id;
            r.path.name = r.name;
        }
        if (r.mode == RigMode::Path && r.path.points.size() < 2) {
            out.problems << QStringLiteral("rig %1: a path rig without a path is read as a Free rig").arg(label(o, i));
            r.mode = RigMode::Free;
        }
        if (o.contains(QStringLiteral("animation"))) {
            QString problem;
            if (auto a = scene::SceneSerializer::animationFromJson(o.value(QStringLiteral("animation")).toArray(),
                                                                   &problem))
                r.animation = *a;
            else
                out.problems << QStringLiteral("rig %1: its keyframes could not be read (%2)").arg(label(o, i), problem);
        }
        const QJsonObject sh = o.value(QStringLiteral("shake")).toObject();
        if (!sh.isEmpty()) {
            r.shake.enabled = sh.value(QStringLiteral("enabled")).toBool(false);
            r.shake.frequency = readNumber(sh, "frequency", d.shake.frequency);
            r.shake.amplitude = readNumber(sh, "amplitude", d.shake.amplitude);
            r.shake.rotation = readNumber(sh, "rotation", d.shake.rotation);
            r.shake.seed = static_cast<int>(std::clamp(readNumber(sh, "seed", 0.0), 0.0, double(kShakeMaxSeed)));
            shakeCommitFromName(sh.value(QStringLiteral("commit")).toString(), &r.shake.commit);
        }
        for (const QJsonValue &x : o.value(QStringLiteral("motionLayers")).toArray()) {
            const QJsonObject lo = x.toObject();
            RigMotionLayer l;
            l.id = lo.value(QStringLiteral("id")).toString();
            l.param = lo.value(QStringLiteral("param")).toString();
            l.name = lo.value(QStringLiteral("name")).toString().trimmed().left(kRigMaxLayerName);
            l.enabled = lo.value(QStringLiteral("enabled")).toBool(true);
            const RigParam *p = isMotionTrack(l.param) ? nullptr : rigParam(l.param);
            const bool taken = std::any_of(r.motionLayers.cbegin(), r.motionLayers.cend(),
                                           [&](const RigMotionLayer &y) { return y.id == l.id; });
            if (!p || l.id.isEmpty() || isMotionTrack(l.id) || taken) {
                out.problems << QStringLiteral("rig %1: a motion layer of \"%2\" could not be read")
                                    .arg(label(o, i), l.param);
                continue;
            }
            if (l.name.isEmpty())
                l.name = QStringLiteral("%1 Layer").arg(p->label);
            const QJsonArray value = lo.value(QStringLiteral("value")).toArray();
            anim::Value v;
            v.dimensions = p->dimensions;
            for (int axis = 0; axis < v.dimensions; ++axis)
                v.v[axis] = value.at(axis).toDouble(0.0);
            r.motionLayers << l;
            setRigParamValue(r, rigTrackId(l.param, l.id), v);
        }
        // Keys of a layer that is not there would never show.
        QStringList orphans;
        for (const anim::Channel &c : r.animation.channels())
            if (isMotionTrack(c.property) && !hasRigTrack(r, c.property))
                orphans << c.property;
        for (const QString &track : std::as_const(orphans))
            r.animation.removeChannel(track);
        clampRig(r);
        ids << r.id;
        out.setup.rigs << r;
    }

    const QJsonArray bookmarks = json.value(QStringLiteral("bookmarks")).toArray();
    for (int i = 0; i < bookmarks.size(); ++i) {
        const QJsonObject o = bookmarks[i].toObject();
        CameraBookmark b;
        b.id = o.value(QStringLiteral("id")).toString();
        if (b.id.isEmpty() || ids.contains(b.id)) {
            out.problems << QStringLiteral("bookmark %1 skipped: no id, or the id is used twice").arg(label(o, i));
            continue;
        }
        const auto position = readVec(o.value(QStringLiteral("position")));
        const QJsonArray q = o.value(QStringLiteral("rotation")).toArray();
        const Quat rotation = q.size() == 4 ? Quat{q[0].toDouble(qQNaN()), q[1].toDouble(qQNaN()),
                                                   q[2].toDouble(qQNaN()), q[3].toDouble(qQNaN())}
                                            : Quat{qQNaN(), 0, 0, 0};
        if (!position || !rotation.isFinite() || !(rotation.length() > 1e-6)) {
            out.problems << QStringLiteral("bookmark %1 skipped: its position or rotation is not usable").arg(label(o, i));
            continue;
        }
        b.name = o.value(QStringLiteral("name")).toString();
        if (b.name.trimmed().isEmpty())
            b.name = QStringLiteral("View");
        b.position = *position;
        b.rotation = rotation.normalized();
        b.pivotDistance = std::clamp(readNumber(o, "pivotDistance", 2666.7), kRigMinDistance, kRigMaxDistance);
        const double zoom = readNumber(o, "zoom", 0.0);
        b.zoom = zoom > 0.0 ? std::clamp(zoom, kRigMinZoom, kRigMaxZoom) : 0.0;
        b.orthographic = o.value(QStringLiteral("orthographic")).toBool(false);
        ids << b.id;
        out.setup.bookmarks << b;
    }

    const QJsonArray paths = json.value(QStringLiteral("paths")).toArray();
    for (int i = 0; i < paths.size(); ++i) {
        const QJsonObject o = paths[i].toObject();
        QString problem;
        std::optional<CameraPath> p = cameraPathFromJson(o, &problem);
        if (p && ids.contains(p->id))
            problem = QStringLiteral("its id is used twice");
        if (!p || !problem.isEmpty()) {
            out.problems << QStringLiteral("path %1 skipped: %2").arg(label(o, i), problem);
            continue;
        }
        // Version 1: a path of its own becomes a Path rig.
        CameraRig r;
        r.id = p->id;
        r.name = p->name.trimmed().isEmpty() ? QStringLiteral("Path") : p->name;
        r.mode = RigMode::Path;
        r.path = *p;
        r.path.name = r.name;
        if (r.path.points.size() < 2) {
            out.problems << QStringLiteral("path %1 skipped: fewer than two points").arg(label(o, i));
            continue;
        }
        ids << r.id;
        out.setup.rigs << r;
    }
    return out;
}

QString newCameraId()
{
    return QUuid::createUuid().toString(QUuid::WithoutBraces);
}

QString nextFreeName(const QStringList &taken, const QString &base)
{
    for (int n = 1;; ++n) {
        const QString name = QStringLiteral("%1 %2").arg(base).arg(n);
        if (!taken.contains(name))
            return name;
    }
}

} // namespace spatialae::camera

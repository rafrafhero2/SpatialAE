#include "Camera/CameraSetup.h"

#include <QtCore/QJsonArray>
#include <QtCore/QUuid>

#include <cmath>

namespace raf3d::camera {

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

QJsonObject cameraSetupToJson(const CameraSetup &setup)
{
    QJsonArray rigs;
    for (const CameraRig &r : setup.rigs) {
        rigs.append(QJsonObject{
            {QStringLiteral("id"), r.id},
            {QStringLiteral("name"), r.name},
            {QStringLiteral("mode"), rigModeName(r.mode)},
            {QStringLiteral("position"), vec(r.position)},
            {QStringLiteral("pan"), r.pan},
            {QStringLiteral("tilt"), r.tilt},
            {QStringLiteral("lookAt"), r.lookAt},
            {QStringLiteral("target"),
             QJsonObject{{QStringLiteral("layerId"), r.target.layerId}, {QStringLiteral("point"), vec(r.target.point)}}},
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
        });
    }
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
        out.problems << QStringLiteral("saved by a newer RAF 3D (camera setup version %1); read as version %2")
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

} // namespace raf3d::camera

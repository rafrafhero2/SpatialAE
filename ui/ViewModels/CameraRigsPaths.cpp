// CameraRigs: the paths of Path rigs (camera::CameraPath) and the animation
// presets that make them. A path is kept, undone and drawn with its rig;
// this file holds the path's part.

#include "ViewModels/CameraRigs.h"

#include "Animation/Sampling.h"
#include "CameraControls/RigDrawing.h"
#include "Math/AeCoordinates.h"
#include "ViewModels/SceneViewModel.h"

#include <QtCore/QLoggingCategory>

#include <cmath>

Q_DECLARE_LOGGING_CATEGORY(lcRigs)

namespace spatialae::ui {

using camera::CameraPath;
using camera::CameraRig;
using camera::PathAim;
using camera::PathPoint;
using camera::PathTangents;
using camera::PathTiming;
using math::Vec3;

namespace {

QVariantList list(const Vec3 &v)
{
    return {v.x, v.y, v.z};
}

bool numberOf(const QVariant &value, double *out)
{
    bool ok = false;
    const double v = value.toDouble(&ok);
    if (!ok || !std::isfinite(v))
        return false;
    *out = v;
    return true;
}

// Sets component `axis` ('X', 'Y' or 'Z' at the end of `field`) of `v`.
bool setAxis(Vec3 &v, const QString &field, double value)
{
    switch (field.back().unicode()) {
    case 'X': v.x = value; return true;
    case 'Y': v.y = value; return true;
    case 'Z': v.z = value; return true;
    default: return false;
    }
}

QString presetAmountLabel(camera::PathPreset p)
{
    switch (p) {
    case camera::PathPreset::Orbit: return QStringLiteral("Angle");
    case camera::PathPreset::Crane:
    case camera::PathPreset::Spiral: return QStringLiteral("Rise");
    case camera::PathPreset::Flyover: return QStringLiteral("Height");
    default: return QStringLiteral("Distance");
    }
}

} // namespace

math::CompFrame CameraRigs::compFrame() const
{
    return m_scene.scene().settings().compFrame();
}

QVariantList CameraRigs::pathPresets()
{
    QVariantList out;
    for (const camera::PathPreset p : camera::kPathPresets)
        out.append(QVariantMap{{QStringLiteral("id"), camera::pathPresetId(p)},
                               {QStringLiteral("name"), camera::pathPresetName(p)},
                               {QStringLiteral("amountLabel"), presetAmountLabel(p)},
                               {QStringLiteral("unit"), p == camera::PathPreset::Orbit ? QStringLiteral("\u00b0")
                                                                                     : QStringLiteral("px")}});
    return out;
}

void CameraRigs::setEditedPath(const QString &id)
{
    const QString next = m_setup.path(id) ? id : QString();
    if (next == m_editedPath)
        return;
    m_editedPath = next;
    m_editedPoint = -1;
    emit editedPathChanged();
    rebuildDrawing();
}

void CameraRigs::setSelectedRig(const QString &id)
{
    const QString next = m_setup.rig(id) ? id : QString();
    setSelectedRigs(next.isEmpty() ? QStringList{} : QStringList{next});
    if (!next.isEmpty())
        m_scene.rigSelected();
}

void CameraRigs::setSelectedRigs(const QStringList &ids)
{
    QStringList next;
    for (const QString &id : ids)
        if (m_setup.rig(id) && !next.contains(id))
            next << id;
    if (next != m_selectedRigs) {
        m_selectedRigs = next;
        m_selectedRig = next.isEmpty() ? QString() : next.last();
        emit selectedRigChanged();
    }
    followSelectedRig();
}

void CameraRigs::pruneSelectedRigs()
{
    QStringList next = m_selectedRigs;
    next.removeIf([this](const QString &id) { return !m_setup.rig(id); });
    if (next == m_selectedRigs)
        return;
    m_selectedRigs = next;
    m_selectedRig = next.isEmpty() ? QString() : next.last();
    emit selectedRigChanged();
}

void CameraRigs::followSelectedRig()
{
    pruneSelectedRigs();
    setEditedPath(m_setup.path(m_selectedRig) ? m_selectedRig : QString());
}

void CameraRigs::setEditedPoint(int index)
{
    const CameraPath *p = m_setup.path(m_editedPath);
    const int next = p && index >= 0 && index < p->points.size() ? index : -1;
    if (next == m_editedPoint)
        return;
    m_editedPoint = next;
    emit editedPathChanged();
    rebuildDrawing();
}

camera::PathKeys CameraRigs::keysOf(const CameraPath &path) const
{
    return camera::pathKeys(path, m_scene.frameDuration(), m_scene.defaultCameraDistance());
}

camera::RigPose CameraRigs::pathPose(const CameraPath &path, double seconds) const
{
    return camera::pathPoseToSpatial(camera::samplePath(keysOf(path), seconds), compFrame());
}

QVariantMap CameraRigs::path(const QString &id) const
{
    const CameraPath *p = m_setup.path(id);
    if (!p)
        return {};
    const camera::PathKeys keys = keysOf(*p);
    double length = 0.0;
    for (qsizetype i = 0; i + 1 < keys.position.size(); ++i)
        length += anim::spatialPathLength(keys.position[i], keys.position[i + 1]);
    QVariantList points;
    for (int i = 0; i < p->points.size(); ++i) {
        const PathPoint &pt = p->points[i];
        const auto [in, out] = camera::resolvedTangents(*p, i);
        points.append(QVariantMap{
            {QStringLiteral("position"), list(pt.position)},
            {QStringLiteral("inTangent"), list(in)},
            {QStringLiteral("outTangent"), list(out)},
            {QStringLiteral("tangents"), camera::pathTangentsName(pt.tangents)},
            {QStringLiteral("time"), keys.position.value(i).time - keys.start()},
            {QStringLiteral("absoluteTime"), keys.position.value(i).time},
            {QStringLiteral("target"), list(p->aim == PathAim::PerPoint ? pt.target : p->target)},
            {QStringLiteral("zoom"), pt.zoom > 0.0 ? pt.zoom : keys.zoomValue},
            {QStringLiteral("roll"), pt.roll},
        });
    }
    return {
        {QStringLiteral("id"), p->id},
        {QStringLiteral("name"), p->name},
        {QStringLiteral("preset"), p->preset},
        {QStringLiteral("start"), keys.start()},
        {QStringLiteral("duration"), keys.end() - keys.start()},
        {QStringLiteral("end"), keys.end()},
        {QStringLiteral("timing"), camera::pathTimingName(p->timing)},
        {QStringLiteral("easeIn"), p->easeIn},
        {QStringLiteral("easeOut"), p->easeOut},
        {QStringLiteral("aim"), camera::pathAimName(p->aim)},
        {QStringLiteral("target"), list(p->target)},
        {QStringLiteral("lookAhead"), p->lookAhead},
        {QStringLiteral("zoom"), keys.zoomValue},
        {QStringLiteral("animateZoom"), p->animateZoom},
        {QStringLiteral("animateRoll"), p->animateRoll},
        {QStringLiteral("length"), length},
        {QStringLiteral("keyCount"), keys.position.size()},
        {QStringLiteral("points"), points},
    };
}

CameraPath *CameraRigs::editablePath(const QString &id, QString *why)
{
    CameraPath *p = m_setup.path(id);
    if (!p && why)
        *why = tr("That camera path no longer exists.");
    return p;
}

void CameraRigs::pathEdited(const QString &id, bool listChanged)
{
    // The rig list shows start and end, which most values move.
    Q_UNUSED(listChanged);
    changed(true, false);
    emit pathChanged(id);
    emit rigChanged(id);
}

// Fixes the points' times to the ones the path uses now (before switching
// to manual timing, so nothing moves).
static void freezeTimes(CameraPath &p, double frameDuration)
{
    const QList<double> times = camera::pathPointTimes(p, frameDuration);
    for (qsizetype i = 0; i < p.points.size(); ++i)
        p.points[i].time = times[i] - times.front();
}

QString CameraRigs::setPathValue(const QString &id, const QString &field, const QVariant &value)
{
    QString why;
    CameraPath *found = editablePath(id, &why);
    if (!found)
        return why;
    CameraPath p = *found;
    double v = 0.0;
    const bool number = numberOf(value, &v);
    if (field == QLatin1String("name")) {
        return renameRig(id, value.toString());
    } else if (field == QLatin1String("start") && number) {
        p.start = std::max(0.0, v);
    } else if (field == QLatin1String("duration") && number) {
        const double fd = std::max(m_scene.frameDuration(), 1e-3);
        const double d = std::max(v, fd * static_cast<double>(std::max<qsizetype>(1, p.points.size() - 1)));
        if (p.timing == PathTiming::Manual) {
            // Scale the points' times.
            const double old = p.points.isEmpty() ? 0.0 : p.points.back().time;
            for (PathPoint &pt : p.points)
                pt.time = old > 0.0 ? pt.time * d / old : 0.0;
        }
        p.duration = d;
    } else if (field == QLatin1String("timing")) {
        const QString t = value.toString();
        if (t == QLatin1String("manual") && p.timing != PathTiming::Manual) {
            freezeTimes(p, m_scene.frameDuration());
            p.timing = PathTiming::Manual;
        } else if (t == QLatin1String("constantSpeed") && p.timing != PathTiming::ConstantSpeed) {
            p.duration = p.end() - p.start;
            p.timing = PathTiming::ConstantSpeed;
        } else if (t != QLatin1String("manual") && t != QLatin1String("constantSpeed")) {
            return tr("Unknown timing \"%1\".").arg(t);
        }
    } else if ((field == QLatin1String("easeIn") || field == QLatin1String("easeOut")) && number) {
        (field == QLatin1String("easeIn") ? p.easeIn : p.easeOut) = std::clamp(v, 0.0, 90.0);
    } else if (field == QLatin1String("aim")) {
        const QString a = value.toString();
        const PathAim next = a == QLatin1String("perPoint")    ? PathAim::PerPoint
                             : a == QLatin1String("alongPath") ? PathAim::AlongPath
                             : a == QLatin1String("target")    ? PathAim::Target
                                                               : static_cast<PathAim>(-1);
        if (next == static_cast<PathAim>(-1))
            return tr("Unknown aim \"%1\".").arg(a);
        if (next == PathAim::PerPoint && p.aim != PathAim::PerPoint) {
            // Each point keeps looking where it looks now.
            const camera::PathKeys keys = keysOf(p);
            for (qsizetype i = 0; i < p.points.size(); ++i) {
                const anim::Value &poi = keys.pointOfInterest[i].value;
                p.points[i].target = {poi.v[0], poi.v[1], poi.v[2]};
            }
        }
        p.aim = next;
    } else if (field.startsWith(QLatin1String("target")) && field.size() == 7 && number) {
        if (!setAxis(p.target, field, v))
            return tr("Unknown value \"%1\".").arg(field);
    } else if (field == QLatin1String("lookAhead") && number) {
        p.lookAhead = std::clamp(v, 1.0, 1e6);
    } else if (field == QLatin1String("zoom") && number) {
        p.zoom = std::clamp(v, camera::kRigMinZoom, camera::kRigMaxZoom);
    } else if (field == QLatin1String("animateZoom")) {
        p.animateZoom = value.toBool();
        if (p.animateZoom) {
            const double zoom = keysOf(*found).zoomValue;
            for (PathPoint &pt : p.points)
                if (!(pt.zoom > 0.0))
                    pt.zoom = zoom;
        }
    } else if (field == QLatin1String("animateRoll")) {
        p.animateRoll = value.toBool();
    } else {
        return number || !value.isValid() ? tr("Unknown value \"%1\".").arg(field)
                                           : tr("\"%1\" needs a number.").arg(field);
    }
    if (p == *found)
        return {};
    remember(QStringLiteral("path:%1:%2").arg(id, field));
    *m_setup.path(id) = p;
    pathEdited(id, field == QLatin1String("start") || field == QLatin1String("duration"));
    return {};
}

QString CameraRigs::setPointValue(const QString &id, int index, const QString &field, const QVariant &value)
{
    QString why;
    CameraPath *found = editablePath(id, &why);
    if (!found)
        return why;
    if (index < 0 || index >= found->points.size())
        return tr("That point no longer exists.");
    CameraPath p = *found;
    PathPoint &pt = p.points[index];
    double v = 0.0;
    const bool number = numberOf(value, &v);
    const auto makeManual = [&] {
        if (pt.tangents != PathTangents::Manual) {
            const auto [in, out] = camera::resolvedTangents(p, index);
            pt.inTangent = in;
            pt.outTangent = out;
            pt.tangents = PathTangents::Manual;
        }
    };
    if (field.startsWith(QLatin1String("position")) && number) {
        if (!setAxis(pt.position, field, v))
            return tr("Unknown value \"%1\".").arg(field);
    } else if (field.startsWith(QLatin1String("target")) && number) {
        if (p.aim != PathAim::PerPoint)
            return tr("Points have their own target only when the path aims at each point's target.");
        if (!setAxis(pt.target, field, v))
            return tr("Unknown value \"%1\".").arg(field);
    } else if ((field.startsWith(QLatin1String("in")) || field.startsWith(QLatin1String("out"))) && field.size() <= 4
               && number) {
        makeManual();
        if (!setAxis(field.startsWith(QLatin1String("in")) ? pt.inTangent : pt.outTangent, field, v))
            return tr("Unknown value \"%1\".").arg(field);
    } else if (field == QLatin1String("tangents")) {
        const QString t = value.toString();
        if (t == QLatin1String("manual"))
            makeManual();
        else if (t == QLatin1String("auto"))
            pt.tangents = PathTangents::Auto;
        else if (t == QLatin1String("corner"))
            pt.tangents = PathTangents::Corner;
        else
            return tr("Unknown tangents \"%1\".").arg(t);
    } else if (field == QLatin1String("time") && number) {
        if (index == 0)
            return tr("The first point is at the path's start: change Start instead.");
        if (p.timing != PathTiming::Manual) {
            freezeTimes(p, m_scene.frameDuration());
            p.timing = PathTiming::Manual;
        }
        const double fd = std::max(m_scene.frameDuration(), 1e-3);
        const double before = p.points[index - 1].time + fd;
        const double after = index + 1 < p.points.size() ? p.points[index + 1].time - fd : 1e6;
        if (before > after)
            return tr("There is no frame free between the neighbouring points.");
        p.points[index].time = std::clamp(v, before, after);
    } else if (field == QLatin1String("zoom") && number) {
        pt.zoom = std::clamp(v, camera::kRigMinZoom, camera::kRigMaxZoom);
        p.animateZoom = true;
    } else if (field == QLatin1String("roll") && number) {
        pt.roll = v;
        p.animateRoll = true;
    } else {
        return tr("Unknown value \"%1\".").arg(field);
    }
    if (p == *found)
        return {};
    remember(QStringLiteral("point:%1:%2:%3").arg(id).arg(index).arg(field));
    *m_setup.path(id) = p;
    pathEdited(id, field == QLatin1String("time"));
    return {};
}

QString CameraRigs::movePathPoint(const QString &id, int index, double absoluteTime, const QString &mergeKey)
{
    QString why;
    CameraPath *found = editablePath(id, &why);
    if (!found)
        return why;
    if (index < 0 || index >= found->points.size())
        return tr("That point no longer exists.");
    if (!std::isfinite(absoluteTime))
        return tr("Invalid keyframe time.");
    CameraPath p = *found;
    if (p.timing != PathTiming::Manual) {
        freezeTimes(p, m_scene.frameDuration());
        p.timing = PathTiming::Manual;
    }
    const double compDur = m_scene.hasScene() ? m_scene.scene().settings().duration : 0.0;
    const double fd = std::max(m_scene.frameDuration(), 1e-3);
    const double targetT = compDur > 0.0 ? std::clamp(absoluteTime, 0.0, compDur) : std::max(0.0, absoluteTime);
    if (index == 0) {
        // First point moves freely; other points keep their absolute times.
        const double maxFirst = p.points.size() > 1 ? p.start + p.points[1].time - fd : targetT;
        const double clamped = std::min(targetT, maxFirst);
        const double delta = clamped - p.start;
        p.start = clamped;
        for (int i = 1; i < p.points.size(); ++i)
            p.points[i].time = std::max(fd, p.points[i].time - delta);
    } else {
        const double before = p.points[index - 1].time + fd;
        const double after = index + 1 < p.points.size() ? p.points[index + 1].time - fd : (compDur > 0.0 ? compDur - p.start : 1e6);
        if (before > after)
            return tr("There is no frame free between the neighbouring points.");
        p.points[index].time = std::clamp(targetT - p.start, before, after);
    }
    if (p == *found)
        return {};
    remember(mergeKey.isEmpty() ? QStringLiteral("pathPoint:%1:%2").arg(id).arg(index) : mergeKey);
    *m_setup.path(id) = p;
    pathEdited(id, true);
    return {};
}

QString CameraRigs::setPathKeys(const QString &id, const QList<anim::Keyframe> &before,
                                const QList<anim::Keyframe> &keys, const QList<int> &origin, const QString &mergeKey)
{
    QString why;
    CameraPath *found = editablePath(id, &why);
    if (!found)
        return why;
    if (keys.size() != origin.size() || before.size() != found->points.size())
        return tr("The path changed: try again.");
    if (keys.size() < 2)
        return tr("A path needs at least two points: delete the rig instead.");
    CameraPath p = *found;
    if (p.timing != PathTiming::Manual) {
        freezeTimes(p, m_scene.frameDuration());
        p.timing = PathTiming::Manual;
    }
    QList<PathPoint> points;
    for (qsizetype i = 0; i < keys.size(); ++i) {
        const int o = origin[i];
        if (o < 0 || o >= p.points.size())
            return tr("Points are added to a path in the viewport or the rig panel, not by pasting keyframes.");
        PathPoint pt = p.points[o];
        pt.time = keys[i].time - keys.front().time;
        const anim::Keyframe &was = before[o];
        const anim::Keyframe &now = keys[i];
        if (was.inInterpolation != now.inInterpolation || was.outInterpolation != now.outInterpolation
            || !(was.inEase == now.inEase) || !(was.outEase == now.outEase))
            pt.ease = anim::easeShapeOf(keys, static_cast<int>(i), anim::ChannelKind::Spatial);
        points << pt;
    }
    p.start = keys.front().time;
    const bool counted = points.size() != p.points.size();
    p.points = points;
    p.duration = p.points.back().time;
    if (p == *found)
        return {};
    remember(mergeKey);
    *m_setup.path(id) = p;
    if (counted && id == m_editedPath) {
        m_editedPoint = -1;
        emit editedPathChanged();
    }
    pathEdited(id, true);
    return {};
}

QString CameraRigs::insertPoint(const QString &id, int index)
{
    QString why;
    CameraPath *found = editablePath(id, &why);
    if (!found)
        return why;
    CameraPath p = *found;
    const qsizetype n = p.points.size();
    if (n < 1 || index < 1 || index > n)
        return tr("A point goes between two points, or after the last.");
    PathPoint pt;
    if (index < n) {
        // Half way along the segment, by its curve.
        const auto [inA, outA] = camera::resolvedTangents(p, index - 1);
        const auto [inB, outB] = camera::resolvedTangents(p, index);
        const PathPoint &a = p.points[index - 1], &b = p.points[index];
        const Vec3 c1 = a.position + outA, c2 = b.position + inB;
        pt = a;
        pt.position = (a.position + c1 * 3.0 + c2 * 3.0 + b.position) / 8.0;
        pt.target = (a.target + b.target) / 2.0;
        pt.zoom = (a.zoom + b.zoom) / 2.0;
        pt.roll = (a.roll + b.roll) / 2.0;
        pt.time = (a.time + b.time) / 2.0;
        if (p.timing == PathTiming::Manual && b.time - a.time < 2.0 * std::max(m_scene.frameDuration(), 1e-3))
            return tr("There is no frame free between these points.");
    } else {
        // After the last: as far again in the direction it ends with.
        const PathPoint &last = p.points.back();
        Vec3 step = n >= 2 ? last.position - p.points[n - 2].position : Vec3{0.0, 0.0, 500.0};
        if (step.length() < 1.0)
            step = {0.0, 0.0, 500.0};
        pt = last;
        pt.position = last.position + step;
        pt.target = last.target + (n >= 2 ? last.target - p.points[n - 2].target : Vec3{});
        pt.tangents = PathTangents::Auto;
        const double each = n >= 2 ? (p.timing == PathTiming::Manual ? last.time - p.points[n - 2].time
                                                                      : p.duration / static_cast<double>(n - 1))
                                   : 1.0;
        pt.time = last.time + each;
        if (p.timing == PathTiming::ConstantSpeed)
            p.duration += each;
    }
    if (pt.tangents == PathTangents::Manual)
        pt.tangents = PathTangents::Auto;
    pt.ease.reset();
    p.points.insert(index, pt);
    remember();
    *m_setup.path(id) = p;
    if (id == m_editedPath)
        m_editedPoint = index;
    emit editedPathChanged();
    pathEdited(id, true);
    return {};
}

QString CameraRigs::deletePoint(const QString &id, int index)
{
    QString why;
    CameraPath *found = editablePath(id, &why);
    if (!found)
        return why;
    if (found->points.size() <= 2)
        return tr("A path needs at least two points.");
    if (index < 0 || index >= found->points.size())
        return tr("That point no longer exists.");
    CameraPath p = *found;
    p.points.removeAt(index);
    if (index == 0) {
        // The next point becomes the start.
        const double shift = p.points.front().time;
        for (PathPoint &pt : p.points)
            pt.time -= shift;
        if (p.timing == PathTiming::Manual)
            p.start += shift;
    }
    remember();
    *m_setup.path(id) = p;
    if (id == m_editedPath)
        m_editedPoint = -1;
    emit editedPathChanged();
    pathEdited(id, true);
    return {};
}

static camera::PresetStart presetStartOf(const CameraPath &p, const camera::PathKeys &keys)
{
    camera::PresetStart from;
    const camera::PathPose first = camera::samplePath(keys, keys.start());
    from.camera = p.points.isEmpty() ? Vec3{} : p.points.front().position;
    from.target = first.pointOfInterest;
    from.zoom = keys.zoomValue;
    from.start = keys.start();
    from.duration = std::max(keys.end() - keys.start(), 0.1);
    return from;
}

double CameraRigs::presetAmountFor(const QString &id, const QString &preset) const
{
    const CameraPath *p = m_setup.path(id);
    const auto kind = camera::pathPresetFromId(preset);
    if (!p || !kind)
        return 0.0;
    return camera::pathPresetDefaultAmount(*kind, presetStartOf(*p, keysOf(*p)));
}

QString CameraRigs::applyPreset(const QString &id, const QString &preset, double amount)
{
    QString why;
    CameraPath *found = editablePath(id, &why);
    if (!found)
        return why;
    const auto kind = camera::pathPresetFromId(preset);
    if (!kind)
        return tr("Unknown preset \"%1\".").arg(preset);
    CameraPath p = camera::makePresetPath(*kind, presetStartOf(*found, keysOf(*found)), amount);
    p.id = found->id;
    p.name = found->name;
    if (p == *found)
        return {};
    remember();
    *m_setup.path(id) = p;
    m_editedPoint = -1;
    emit editedPathChanged();
    pathEdited(id, true);
    return {};
}

QString CameraRigs::addPath(CameraPath path)
{
    CameraRig r;
    r.id = path.id.isEmpty() || m_setup.rig(path.id) ? camera::newCameraId() : path.id;
    const QStringList names = rigNames();
    r.name = path.name.trimmed().isEmpty() || names.contains(path.name)
                 ? camera::nextFreeName(names, path.name.trimmed().isEmpty() ? QStringLiteral("Path") : path.name)
                 : path.name;
    r.mode = camera::RigMode::Path;
    if (path.timing != camera::PathTiming::Manual && path.points.size() >= 2) {
        freezeTimes(path, m_scene.frameDuration());
        path.timing = camera::PathTiming::Manual;
    }
    path.id = r.id;
    path.name = r.name;
    r.path = path;
    if (!path.points.isEmpty()) { // so it leaves the path as it is: Free, looking where the path starts
        r.position = math::aeCompPointToSpatial(compFrame(), path.points.front().position);
        r.lookAt = true;
        r.target.point = math::aeCompPointToSpatial(compFrame(), path.target);
    }
    camera::clampRig(r);
    remember();
    m_setup.rigs.append(r);
    qCInfo(lcRigs, "path rig \"%s\" added (%d points)", qUtf8Printable(r.name), static_cast<int>(path.points.size()));
    pathEdited(r.id, true);
    return r.id;
}

std::optional<CameraPath> CameraRigs::presetPathFrom(const camera::RigPose &pose, const QString &preset,
                                                     double amount, double duration, double start) const
{
    const auto kind = camera::pathPresetFromId(preset);
    const math::CompFrame frame = compFrame();
    if (!kind || !frame.isValid() || !pose.position.isFinite() || !pose.rotation.isFinite())
        return std::nullopt;
    camera::PresetStart from;
    from.camera = math::spatialPointToAeComp(frame, pose.position);
    Vec3 target = pose.target;
    if (!pose.aimed || !((target - pose.position).length() >= camera::kRigMinDistance))
        target = pose.position + pose.rotation.rotate({0.0, 0.0, -1.0}) * std::max(pose.zoom, 100.0);
    from.target = math::spatialPointToAeComp(frame, target);
    from.zoom = pose.zoom > 0.0 ? pose.zoom : m_scene.defaultCameraDistance();
    from.start = std::isfinite(start) ? start : m_scene.time();
    from.duration = std::isfinite(duration) && duration > 0.0 ? duration : 5.0;
    if (m_scene.hasScene())
        camera::fitPathSpan(m_scene.scene().settings().duration, from.start, from.duration);
    return camera::makePresetPath(*kind, from, amount);
}

QString CameraRigs::applyRigPreset(const QString &id, const QString &preset, double amount, double duration)
{
    const CameraRig *r = m_setup.rig(id);
    if (!r)
        return tr("That camera rig no longer exists.");
    // From where the rig is now; a Path rig starts where its path starts.
    camera::RigPose from = pose(*r);
    double start = m_scene.time();
    if (r->mode == camera::RigMode::Path && r->path.points.size() >= 2) {
        const camera::PathKeys keys = keysOf(r->path);
        from = pathPose(r->path, keys.start());
        start = keys.start();
        if (!(std::isfinite(duration) && duration > 0.0))
            duration = keys.end() - keys.start();
    }
    std::optional<CameraPath> made = presetPathFrom(from, preset, amount, duration, start);
    if (!made)
        return camera::pathPresetFromId(preset) ? tr("A preset needs a comp: open one first.")
                                                : tr("Unknown preset \"%1\".").arg(preset);
    CameraRig next = *r;
    next.mode = camera::RigMode::Path;
    if (made->timing != camera::PathTiming::Manual && made->points.size() >= 2) {
        freezeTimes(*made, m_scene.frameDuration());
        made->timing = camera::PathTiming::Manual;
    }
    made->id = next.id;
    made->name = next.name;
    next.path = *made;
    if (next == *r)
        return {};
    remember();
    *m_setup.rig(id) = next;
    if (m_editedPath == id) {
        m_editedPoint = -1;
        emit editedPathChanged();
    }
    qCInfo(lcRigs, "preset \"%s\" applied to rig \"%s\"", qUtf8Printable(preset), qUtf8Printable(next.name));
    emit rigChanged(id);
    pathEdited(id, true);
    followSelectedRig();
    return {};
}

double CameraRigs::rigPresetAmount(const QString &id, const QString &preset) const
{
    const CameraRig *r = m_setup.rig(id);
    const auto kind = camera::pathPresetFromId(preset);
    const math::CompFrame frame = compFrame();
    if (!r || !kind || !frame.isValid())
        return 0.0;
    const camera::RigPose p = pose(*r);
    camera::PresetStart from;
    from.camera = math::spatialPointToAeComp(frame, p.position);
    from.target = math::spatialPointToAeComp(frame, p.target);
    from.zoom = p.zoom;
    return camera::pathPresetDefaultAmount(*kind, from);
}

void CameraRigs::updatePath(const CameraPath &path, const QString &mergeKey)
{
    CameraPath *p = m_setup.path(path.id);
    if (!p || *p == path)
        return;
    remember(mergeKey);
    *m_setup.path(path.id) = path;
    pathEdited(path.id, false);
}

// The path as an orange line; the one being edited also shows its points,
// handles and target, and every path shows the camera where it is at the
// playhead.
void CameraRigs::drawPaths()
{
    const math::CompFrame frame = compFrame();
    if (!frame.isValid())
        return;
    const auto seg = [&](const Vec3 &a, const Vec3 &b, const viewport::Rgba &c) {
        m_drawing.add(a, c);
        m_drawing.add(b, c);
    };
    const auto cross = [&](const Vec3 &p, double s, const viewport::Rgba &c) {
        seg(p - Vec3{s, 0, 0}, p + Vec3{s, 0, 0}, c);
        seg(p - Vec3{0, s, 0}, p + Vec3{0, s, 0}, c);
        seg(p - Vec3{0, 0, s}, p + Vec3{0, 0, s}, c);
    };
    const auto box = [&](const Vec3 &p, double s, const viewport::Rgba &c) {
        const Vec3 v[8] = {{-s, -s, -s}, {s, -s, -s}, {s, s, -s}, {-s, s, -s},
                           {-s, -s, s},  {s, -s, s},  {s, s, s},  {-s, s, s}};
        for (int i = 0; i < 4; ++i) {
            seg(p + v[i], p + v[(i + 1) % 4], c);
            seg(p + v[i + 4], p + v[(i + 1) % 4 + 4], c);
            seg(p + v[i], p + v[i + 4], c);
        }
    };
    const auto spatial = [&](const Vec3 &ae) { return math::aeCompPointToSpatial(frame, ae); };
    for (const camera::CameraRig &rig : m_setup.rigs) {
        if (rig.mode != camera::RigMode::Path || rig.path.points.size() < 2)
            continue;
        const CameraPath &p = rig.path;
        const bool edited = p.id == m_editedPath;
        const camera::PathKeys keys = keysOf(p);
        const QList<Vec3> line = camera::pathPolyline(keys, 32);
        const viewport::Rgba &color = edited ? viewport::kPathColor : viewport::kPathDimColor;
        for (qsizetype i = 0; i + 1 < line.size(); ++i)
            seg(spatial(line[i]), spatial(line[i + 1]), color);
        const double size = std::max(6.0, frame.height * 0.008);
        for (int i = 0; i < p.points.size(); ++i)
            cross(spatial(p.points[i].position), (edited && i == m_editedPoint) ? size * 2.0 : size, color);
        if (edited) {
            for (int i = 0; i < p.points.size(); ++i) {
                const Vec3 at = p.points[i].position;
                const auto [in, out] = camera::resolvedTangents(p, i);
                if (in.length() > 1e-6) {
                    seg(spatial(at), spatial(at + in), viewport::kPathHandleColor);
                    box(spatial(at + in), size * 0.5, viewport::kPathHandleColor);
                }
                if (out.length() > 1e-6) {
                    seg(spatial(at), spatial(at + out), viewport::kPathHandleColor);
                    box(spatial(at + out), size * 0.5, viewport::kPathHandleColor);
                }
            }
            // Where it looks: the target, or the target path.
            if (p.aim == PathAim::Target) {
                cross(spatial(p.target), size * 1.5, viewport::kPathTargetColor);
            } else {
                QList<Vec3> poi;
                for (double t = keys.start(); t <= keys.end() + 1e-9; t += std::max(1e-3, (keys.end() - keys.start()) / 96.0))
                    poi.append(camera::samplePath(keys, t).pointOfInterest);
                for (qsizetype i = 0; i + 1 < poi.size(); ++i)
                    seg(spatial(poi[i]), spatial(poi[i + 1]), viewport::kPathTargetColor);
                if (p.aim == PathAim::PerPoint)
                    for (const PathPoint &pt : p.points)
                        box(spatial(pt.target), size * 0.6, viewport::kPathTargetColor);
            }
        }
        // The camera at the playhead (not for the path looked through).
        if (rig.id != m_hiddenRig && !keys.position.isEmpty())
            viewport::drawCameraRig(m_drawing, shownPose(rig), frame, true, 0.12, viewport::kPathColor,
                                    viewport::kPathTargetColor);
    }
}

} // namespace spatialae::ui

#include "ViewModels/CameraRigs.h"

#include "Camera/CameraMath.h"
#include "CameraControls/RigDrawing.h"
#include "Navigation/OrbitView.h"
#include "Sync/AeTimeSampling.h"
#include "Undo/UndoSerial.h"
#include "ViewModels/SceneViewModel.h"

#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QFileInfo>
#include <QtCore/QJsonDocument>
#include <QtCore/QLoggingCategory>
#include <QtCore/QSaveFile>

#include <cmath>
#include <optional>

Q_LOGGING_CATEGORY(lcRigs, "raf3d.camera")

namespace raf3d::ui {

using camera::CameraBookmark;
using camera::CameraRig;
using camera::RigMode;
using math::Vec3;

namespace {

constexpr int kSaveDelayMs = 400;
constexpr int kUndoMergeMs = 1000; // changes of one value closer than this are one undo step
constexpr int kUndoLimit = 200;
constexpr double kFilmMm = 36.0; // AE's default film size, measured horizontally

QVariantList list(const Vec3 &v)
{
    return {v.x, v.y, v.z};
}

QString modeLabel(RigMode m)
{
    switch (m) {
    case RigMode::Free: return QStringLiteral("Free Rig");
    case RigMode::Orbit: return QStringLiteral("Orbit Rig");
    case RigMode::Advanced: return QStringLiteral("Advanced Rig");
    case RigMode::Path: return QStringLiteral("Path");
    }
    return QStringLiteral("Rig");
}

} // namespace

CameraRigs::CameraRigs(SceneViewModel &scene, QObject *parent) : QObject(parent), m_scene(scene)
{
    m_saveTimer.setSingleShot(true);
    m_saveTimer.setInterval(kSaveDelayMs);
    connect(&m_saveTimer, &QTimer::timeout, this, &CameraRigs::flush);
    connect(&m_scene, &SceneViewModel::timeChanged, this, &CameraRigs::timeChanged);
}

CameraRigs::~CameraRigs()
{
    flush();
}

QStringList CameraRigs::rigNames() const
{
    QStringList names;
    for (const CameraRig &r : m_setup.rigs)
        names << r.name;
    return names;
}

QVariantList CameraRigs::rigs() const
{
    QVariantList out;
    for (const CameraRig &r : m_setup.rigs) {
        QVariantMap m{{QStringLiteral("id"), r.id},
                      {QStringLiteral("name"), r.name},
                      {QStringLiteral("mode"), camera::rigModeName(r.mode)},
                      {QStringLiteral("animated"), !r.animation.isEmpty()},
                      {QStringLiteral("path"), r.mode == RigMode::Path}};
        if (r.mode == RigMode::Path) {
            const camera::PathKeys keys = keysOf(r.path);
            m.insert(QStringLiteral("start"), keys.start());
            m.insert(QStringLiteral("end"), keys.end());
        }
        out << m;
    }
    return out;
}

QVariantList CameraRigs::bookmarks() const
{
    QVariantList out;
    for (int i = 0; i < m_setup.bookmarks.size(); ++i)
        out << QVariantMap{{QStringLiteral("id"), m_setup.bookmarks[i].id},
                           {QStringLiteral("name"), m_setup.bookmarks[i].name},
                           {QStringLiteral("number"), i + 1}};
    return out;
}

QVariantList CameraRigs::targetChoices() const
{
    QVariantList out{QVariantMap{{QStringLiteral("layerId"), qint64(0)}, {QStringLiteral("name"), tr("Fixed point")}}};
    const scene::SceneData &s = m_scene.scene();
    for (const scene::ObjectId id : s.depthFirstOrder()) {
        const scene::SceneObject *o = s.object(id);
        if (o && o->sync.hostLayerId != 0)
            out << QVariantMap{{QStringLiteral("layerId"), o->sync.hostLayerId}, {QStringLiteral("name"), o->name}};
    }
    return out;
}

Vec3 CameraRigs::targetPoint(const CameraRig &rig) const
{
    if (isNative(rig.id))
        return now(rig).target.point; // a layer target was placed where the layer was (NativeRigs.h)
    return camera::resolveTarget(camera::rigAtTime(rig, m_scene.time()).target, &m_scene.scene()).point;
}

camera::RigPose CameraRigs::pose(const CameraRig &rig) const
{
    if (const sync::NativeRig *n = nativeRig(rig.id)) {
        // The camera layer as the scene shows it: exact also with a rotated,
        // scaled or parented Root.
        camera::RigPose p = camera::rigPose(now(rig), targetPoint(rig));
        const scene::ObjectId cam = m_scene.objectForLayer(n->cameraLayer());
        if (const auto view = viewport::cameraViewPose(m_scene.scene(), cam, 1.0)) {
            p.position = view->position;
            p.rotation = view->rotation;
            if (const scene::SceneObject *o = m_scene.scene().object(cam); o && o->camera())
                p.zoom = o->camera()->zoom;
        }
        return p;
    }
    return camera::rigPoseAt(rig, targetPoint(rig), m_scene.time(), pathContext());
}

CameraRig CameraRigs::now(const CameraRig &stored) const
{
    // Native rigs are read at the playhead (refreshNative).
    return isNative(stored.id) ? stored : camera::rigAtTime(stored, m_scene.time());
}

Vec3 CameraRigs::targetWorldOf(const CameraRig &rig) const
{
    if (rig.target.layerId != 0) {
        const camera::ResolvedTarget t = camera::resolveTarget(rig.target, &m_scene.scene());
        if (t.found)
            return t.point;
    }
    return rig.target.point;
}

const sync::NativeRig *CameraRigs::nativeRig(const QString &id) const
{
    const auto it = m_native.constFind(id);
    return it == m_native.constEnd() ? nullptr : &*it;
}

QString CameraRigs::rigOfLayer(qint64 layerId) const
{
    for (auto it = m_native.cbegin(); it != m_native.cend(); ++it)
        if (it->layerIds().contains(layerId))
            return it.key();
    return {};
}

bool CameraRigs::isLegacy(const CameraRig &rig) const
{
    return rig.mode == RigMode::Path || m_stuck.contains(rig.id);
}

camera::CameraSetup CameraRigs::legacyOf(const camera::CameraSetup &setup) const
{
    camera::CameraSetup out = setup;
    out.rigs.removeIf([this](const CameraRig &r) { return !isLegacy(r); });
    return out;
}

camera::PathContext CameraRigs::pathContext() const
{
    camera::PathContext c;
    c.frame = compFrame();
    c.frameDuration = m_scene.frameDuration();
    c.defaultZoom = m_scene.defaultCameraDistance();
    return c;
}

std::optional<CameraRig> CameraRigs::rigNow(const QString &id) const
{
    const CameraRig *r = m_setup.rig(id);
    if (!r)
        return std::nullopt;
    return now(*r);
}

QVariantMap CameraRigs::rig(const QString &id) const
{
    const CameraRig *stored = m_setup.rig(id);
    if (!stored)
        return {};
    const double now = m_scene.time();
    const CameraRig atTime = this->now(*stored);
    const CameraRig *r = &atTime;
    QVariantList params;
    for (const camera::RigParam &p : camera::rigParams()) {
        const QList<anim::Keyframe> keys = camera::rigKeys(*stored, p.id);
        bool keyHere = false;
        for (const anim::Keyframe &k : keys)
            keyHere = keyHere || std::abs(k.time - now) < 0.5 * std::max(1e-6, m_scene.frameDuration());
        params << QVariantMap{{QStringLiteral("id"), p.id},
                              {QStringLiteral("label"), p.label},
                              {QStringLiteral("dimensions"), p.dimensions},
                              {QStringLiteral("unit"), p.unit},
                              {QStringLiteral("used"), camera::rigParamUsed(*stored, p.id)},
                              {QStringLiteral("animated"), !keys.isEmpty()},
                              {QStringLiteral("keyAtTime"), keyHere},
                              {QStringLiteral("keyCount"), keys.size()}};
    }
    const camera::ResolvedTarget target = camera::resolveTarget(r->target, &m_scene.scene());
    QString targetName = tr("Fixed point");
    if (r->target.layerId != 0) {
        targetName = tr("Layer (not in this comp)");
        for (const QVariant &c : targetChoices())
            if (c.toMap().value(QStringLiteral("layerId")).toLongLong() == r->target.layerId)
                targetName = c.toMap().value(QStringLiteral("name")).toString();
    }
    const math::CompFrame frame = m_scene.scene().settings().compFrame();
    const double aov = frame.isValid() ? camera::zoomToHorizontalFovDegrees(r->zoom, frame) : qQNaN();
    const double focal = frame.isValid() ? r->zoom * kFilmMm / frame.squareWidth() : qQNaN();
    return {
        {QStringLiteral("id"), r->id},
        {QStringLiteral("name"), r->name},
        {QStringLiteral("mode"), camera::rigModeName(r->mode)},
        {QStringLiteral("position"), list(r->position)},
        {QStringLiteral("pan"), r->pan},
        {QStringLiteral("tilt"), r->tilt},
        {QStringLiteral("roll"), r->roll},
        {QStringLiteral("lookAt"), r->lookAt},
        {QStringLiteral("targetLayerId"), r->target.layerId},
        {QStringLiteral("targetPoint"), list(r->target.point)},
        {QStringLiteral("targetWorld"), list(target.point)},
        {QStringLiteral("targetName"), targetName},
        {QStringLiteral("targetMissing"), !target.found},
        {QStringLiteral("azimuth"), r->azimuth},
        {QStringLiteral("elevation"), r->elevation},
        {QStringLiteral("distance"), r->distance},
        {QStringLiteral("truck"), r->truck},
        {QStringLiteral("pedestal"), r->pedestal},
        {QStringLiteral("headPan"), r->headPan},
        {QStringLiteral("headTilt"), r->headTilt},
        {QStringLiteral("zoom"), r->zoom},
        {QStringLiteral("flyStep"), r->flyStep},
        {QStringLiteral("angleOfView"), aov},
        {QStringLiteral("focalLength"), focal},
        {QStringLiteral("depthOfField"), r->depthOfField},
        {QStringLiteral("focusDistance"), r->focusDistance},
        {QStringLiteral("aperture"), r->aperture},
        {QStringLiteral("progress"), r->progress},
        {QStringLiteral("params"), params},
        {QStringLiteral("hasPath"), r->mode == RigMode::Path},
        {QStringLiteral("animated"), !stored->animation.isEmpty()},
        {QStringLiteral("native"), isNative(r->id)},
        {QStringLiteral("parented"), isNative(r->id) && nativeRig(r->id)->parentLayer != 0},
    };
}

QString CameraRigs::setRigValue(const QString &id, const QString &field, const QVariant &value)
{
    const CameraRig *stored = m_setup.rig(id);
    if (!stored)
        return tr("no such rig");
    const CameraRig current = now(*stored);
    const CameraRig *r = &current;
    CameraRig next = current;
    if (field == QLatin1String("depthOfField")) {
        next.depthOfField = value.toBool();
    } else if (field == QLatin1String("lookAt")) {
        // Turning lookAt on aims at the target; off keeps the current view.
        const bool on = value.toBool();
        if (on != next.lookAt) {
            const camera::RigPose before = pose(next);
            next.lookAt = on;
            if (!on) {
                const camera::Angles a = camera::anglesFromRotation(before.rotation);
                next.pan = a.pan;
                next.tilt = a.tilt;
            }
        }
    } else {
        bool ok = false;
        const double v = value.toDouble(&ok);
        if (!ok || !std::isfinite(v))
            return tr("type a number");
        const math::CompFrame frame = m_scene.scene().settings().compFrame();
        if (field == QLatin1String("positionX")) next.position.x = v;
        else if (field == QLatin1String("positionY")) next.position.y = v;
        else if (field == QLatin1String("positionZ")) next.position.z = v;
        else if (field == QLatin1String("targetPointX")) next.target.point.x = v;
        else if (field == QLatin1String("targetPointY")) next.target.point.y = v;
        else if (field == QLatin1String("targetPointZ")) next.target.point.z = v;
        else if (field == QLatin1String("pan")) next.pan = v;
        else if (field == QLatin1String("tilt")) next.tilt = v;
        else if (field == QLatin1String("roll")) next.roll = v;
        else if (field == QLatin1String("azimuth")) next.azimuth = v;
        else if (field == QLatin1String("elevation")) next.elevation = v;
        else if (field == QLatin1String("distance")) next.distance = v;
        else if (field == QLatin1String("truck")) next.truck = v;
        else if (field == QLatin1String("pedestal")) next.pedestal = v;
        else if (field == QLatin1String("headPan")) next.headPan = v;
        else if (field == QLatin1String("headTilt")) next.headTilt = v;
        else if (field == QLatin1String("zoom")) next.zoom = v;
        else if (field == QLatin1String("flyStep")) next.flyStep = v;
        else if (field == QLatin1String("focusDistance")) next.focusDistance = v;
        else if (field == QLatin1String("aperture")) next.aperture = v;
        else if (field == QLatin1String("progress")) next.progress = v;
        else if (field == QLatin1String("angleOfView")) {
            if (!frame.isValid() || !(v > 0.0) || !(v < 180.0))
                return tr("an angle between 0 and 180 degrees");
            next.zoom = camera::horizontalFovDegreesToZoom(v, frame);
        } else if (field == QLatin1String("focalLength")) {
            if (!frame.isValid() || !(v > 0.0))
                return tr("a focal length above 0 mm");
            next.zoom = v * frame.squareWidth() / kFilmMm;
        } else {
            return tr("unknown rig value \"%1\"").arg(field);
        }
    }
    camera::clampRig(next);
    if (next != *r)
        updateRig(next, id + QLatin1Char(':') + field);
    return {};
}

QString CameraRigs::setRigAnimated(const QString &id, const QString &param, bool on)
{
    const CameraRig *stored = m_setup.rig(id);
    if (!stored)
        return tr("no such rig");
    if (!camera::rigParam(param))
        return tr("unknown rig value \"%1\"").arg(param);
    if (camera::isRigParamAnimated(*stored, param) == on)
        return {};
    if (isNative(id))
        return nativeKey(id, param, on ? 1 : -1);
    const double now = m_scene.time();
    CameraRig next = *stored;
    const CameraRig current = camera::rigAtTime(*stored, now);
    if (on) {
        camera::setRigKey(next, param, now, camera::rigParamValue(current, param));
    } else {
        camera::setRigKeys(next, param, {});
        camera::setRigParamValue(next, param, camera::rigParamValue(current, param));
    }
    camera::clampRig(next);
    remember();
    *m_setup.rig(id) = next;
    emit rigChanged(id);
    changed(true, false);
    return {};
}

QString CameraRigs::toggleRigKey(const QString &id, const QString &param)
{
    const CameraRig *stored = m_setup.rig(id);
    if (!stored)
        return tr("no such rig");
    if (!camera::rigParam(param))
        return tr("unknown rig value \"%1\"").arg(param);
    if (isNative(id))
        return nativeKey(id, param, 0);
    const double now = m_scene.time();
    const double near = 0.5 * std::max(1e-6, m_scene.frameDuration());
    CameraRig next = *stored;
    QList<anim::Keyframe> keys = camera::rigKeys(next, param);
    const qsizetype before = keys.size();
    keys.removeIf([&](const anim::Keyframe &k) { return std::abs(k.time - now) < near; });
    if (keys.size() != before) {
        if (keys.isEmpty()) // the last key: the value stays as it is here
            camera::setRigParamValue(next, param, camera::rigParamValue(camera::rigAtTime(*stored, now), param));
        if (const QString why = camera::setRigKeys(next, param, keys); !why.isEmpty())
            return why;
    } else {
        camera::setRigKey(next, param, now, camera::rigParamValue(camera::rigAtTime(*stored, now), param));
    }
    remember();
    *m_setup.rig(id) = next;
    emit rigChanged(id);
    changed(true, false);
    return {};
}

bool CameraRigs::goToRigKey(const QString &id, const QString &param, int direction)
{
    const CameraRig *stored = m_setup.rig(id);
    if (!stored || direction == 0)
        return false;
    const double now = m_scene.time();
    const double near = 0.5 * std::max(1e-6, m_scene.frameDuration());
    std::optional<double> best;
    for (const anim::Keyframe &k : camera::rigKeys(*stored, param)) {
        if (direction > 0 ? k.time > now + near : k.time < now - near) {
            if (!best || (direction > 0 ? k.time < *best : k.time > *best))
                best = k.time;
        }
    }
    if (!best)
        return false;
    m_scene.setTime(*best);
    return true;
}

QList<anim::Keyframe> CameraRigs::rigKeys(const QString &id, const QString &param) const
{
    const CameraRig *r = m_setup.rig(id);
    return r ? camera::rigKeys(*r, param) : QList<anim::Keyframe>{};
}

QString CameraRigs::setRigKeys(const QString &id, const QString &param, const QList<anim::Keyframe> &keys,
                               const QString &mergeKey)
{
    const CameraRig *stored = m_setup.rig(id);
    if (!stored)
        return tr("That camera rig no longer exists.");
    CameraRig next = *stored;
    if (keys.isEmpty())
        camera::setRigParamValue(next, param, camera::rigParamValue(now(*stored), param));
    if (const QString why = camera::setRigKeys(next, param, keys); !why.isEmpty())
        return why;
    if (next == *stored)
        return {};
    remember(mergeKey);
    *m_setup.rig(id) = next;
    emit rigChanged(id);
    changed(true, false);
    return {};
}

QString CameraRigs::setRigMode(const QString &id, const QString &mode)
{
    CameraRig *r = m_setup.rig(id);
    RigMode m;
    if (!r)
        return tr("no such rig");
    if (!camera::rigModeFromName(mode, &m))
        return tr("unknown mode \"%1\"").arg(mode);
    if (m == r->mode)
        return {};
    CameraRig next = *r;
    const camera::RigPose now = pose(*r);
    if (m == RigMode::Path) {
        next.mode = RigMode::Path;
        if (next.path.points.size() < 2) {
            const std::optional<camera::CameraPath> made =
                presetPathFrom(now, QStringLiteral("dollyIn"), qQNaN(), 5.0);
            if (!made)
                return tr("A path needs a comp: open one first.");
            next.path = *made;
        }
        next.path.id = next.id;
        next.path.name = next.name;
    } else if (r->mode == RigMode::Path) {
        // Leave the path where the camera is on it now.
        next.mode = m;
        double pivot = (now.target - now.position).length();
        if (!(pivot >= camera::kRigMinDistance))
            pivot = next.distance;
        if (m == RigMode::Free)
            next.lookAt = true;
        next.target = {0, now.target};
        camera::placeRig(next, now.position, now.rotation, pivot, now.zoom, now.target);
    } else {
        next = camera::withMode(this->now(*r), m, targetPoint(*r));
        next.animation = r->animation; // the keys stay; unused ones wait for their mode
    }
    remember();
    *r = next;
    emit rigChanged(id);
    if (next.mode == RigMode::Path)
        emit pathChanged(id);
    changed(true, false);
    followSelectedRig();
    return {};
}

QString CameraRigs::setRigTarget(const QString &id, qint64 layerId)
{
    CameraRig *r = m_setup.rig(id);
    if (!r)
        return tr("no such rig");
    if (layerId < 0)
        return tr("no such layer");
    // A rig made of layers is placed where the layer is, not kept on it:
    // aiming at the same layer again places it again.
    if (layerId == r->target.layerId && !isNative(id))
        return {};
    const camera::RigPose before = pose(*r);
    CameraRig next = *r;
    if (layerId == 0) {
        // A fixed point where the target is now: nothing moves.
        next.target = {0, targetPoint(*r)};
    } else {
        camera::RigTarget t{layerId, {}};
        const camera::ResolvedTarget layer = camera::resolveTarget(t, &m_scene.scene());
        if (!layer.found)
            return tr("that layer is not in this comp");
        next.target = t;
        if (isNative(id))
            next.target.point = layer.point;
        if (next.mode == RigMode::Free) {
            next.lookAt = true; // choosing a layer to aim at means aiming at it
        } else {
            // The camera stays; it turns to the layer.
            const double pivot = (layer.point - before.position).length();
            camera::placeRig(next, before.position, before.rotation, pivot, 0.0, layer.point);
        }
    }
    camera::clampRig(next);
    remember();
    *r = next;
    emit rigChanged(id);
    changed(false, false);
    return {};
}

QString CameraRigs::renameRig(const QString &id, const QString &name)
{
    CameraRig *r = m_setup.rig(id);
    if (!r)
        return tr("no such rig");
    const QString n = name.trimmed();
    if (n.isEmpty())
        return tr("type a name");
    if (n == r->name)
        return {};
    remember();
    r->name = n;
    r->path.name = n;
    emit rigChanged(id);
    changed(true, false);
    return {};
}

QString CameraRigs::duplicateRig(const QString &id)
{
    const CameraRig *r = m_setup.rig(id);
    if (!r)
        return {};
    CameraRig copy = *r;
    copy.id = camera::newCameraId();
    copy.name = camera::nextFreeName(rigNames(), r->name + tr(" copy"));
    copy.path.id = copy.id;
    copy.path.name = copy.name;
    remember();
    m_setup.rigs << copy;
    changed(true, false);
    return copy.id;
}

bool CameraRigs::deleteRig(const QString &id)
{
    for (int i = 0; i < m_setup.rigs.size(); ++i) {
        if (m_setup.rigs[i].id == id) {
            remember();
            m_setup.rigs.removeAt(i);
            if (m_editedPath == id) {
                m_editedPath.clear();
                m_editedPoint = -1;
                emit editedPathChanged();
            }
            changed(true, false);
            followSelectedRig();
            return true;
        }
    }
    return false;
}

QString CameraRigs::renameBookmark(const QString &id, const QString &name)
{
    const int i = m_setup.bookmarkIndex(id);
    if (i < 0)
        return tr("no such bookmark");
    const QString n = name.trimmed();
    if (n.isEmpty())
        return tr("type a name");
    if (n == m_setup.bookmarks[i].name)
        return {};
    remember();
    m_setup.bookmarks[i].name = n;
    changed(false, true);
    return {};
}

bool CameraRigs::deleteBookmark(const QString &id)
{
    const int i = m_setup.bookmarkIndex(id);
    if (i < 0)
        return false;
    remember();
    m_setup.bookmarks.removeAt(i);
    changed(false, true);
    return true;
}

void CameraRigs::updateRig(const CameraRig &rig, const QString &mergeKey)
{
    CameraRig *r = m_setup.rig(rig.id);
    if (!r)
        return;
    CameraRig edited = rig;
    camera::clampRig(edited);
    // A native rig is its values at the playhead: writing them keys keyed
    // controls there (sync::writeNativeRig).
    CameraRig next = isNative(rig.id) ? edited : camera::rigWithEdit(*r, edited, m_scene.time());
    camera::clampRig(next);
    if (next == *r)
        return;
    const bool keysChanged = next.animation != r->animation;
    remember(mergeKey.isEmpty() ? QStringLiteral("steer:") + rig.id : mergeKey);
    *r = next;
    emit rigChanged(rig.id);
    changed(keysChanged, false);
}

QString CameraRigs::addRig(RigMode mode, const Vec3 &position, const math::Quat &rotation, double pivotDistance,
                           double zoom)
{
    CameraRig r;
    r.id = camera::newCameraId();
    r.mode = mode;
    r.name = camera::nextFreeName(rigNames(), modeLabel(mode));
    camera::placeRig(r, position, rotation, pivotDistance, zoom, {});
    remember();
    m_setup.rigs << r;
    changed(true, false);
    return r.id;
}

QString CameraRigs::addBookmark(const CameraBookmark &bookmark)
{
    CameraBookmark b = bookmark;
    if (b.id.isEmpty())
        b.id = camera::newCameraId();
    if (b.name.trimmed().isEmpty()) {
        QStringList taken;
        for (const CameraBookmark &x : m_setup.bookmarks)
            taken << x.name;
        b.name = camera::nextFreeName(taken, tr("View"));
    }
    remember();
    m_setup.bookmarks << b;
    changed(false, true);
    return b.id;
}

bool CameraRigs::replaceBookmark(const CameraBookmark &bookmark)
{
    const int i = m_setup.bookmarkIndex(bookmark.id);
    if (i < 0)
        return false;
    remember();
    m_setup.bookmarks[i] = bookmark;
    changed(false, true);
    return true;
}

const CameraBookmark *CameraRigs::bookmark(const QString &id) const
{
    const int i = m_setup.bookmarkIndex(id);
    return i < 0 ? nullptr : &m_setup.bookmarks[i];
}

void CameraRigs::remember(const QString &mergeKey)
{
    m_changeKey = mergeKey;
    if (!mergeKey.isEmpty() && mergeKey == m_lastMergeKey && m_sinceLastChange.isValid()
        && m_sinceLastChange.elapsed() < kUndoMergeMs && !m_undo.isEmpty()) {
        m_undo.last().serial = undo::nextUndoSerial(); // still the latest change
        m_sinceLastChange.restart();
        return;
    }
    m_changeKey = mergeKey;
    m_redo.clear();
    UndoStep step{m_setup, undo::nextUndoSerial()};
    // The callers write through pointers into m_setup's lists: the step
    // must not share their memory.
    step.setup.rigs.detach();
    step.setup.bookmarks.detach();
    m_undo.append(std::move(step));
    if (m_undo.size() > kUndoLimit)
        m_undo.removeFirst();
    m_lastMergeKey = mergeKey;
    m_sinceLastChange.restart();
    emit undoChanged();
}

bool CameraRigs::undo()
{
    if (m_undo.isEmpty())
        return false;
    UndoStep step = m_undo.takeLast();
    m_redo.append({m_setup, step.serial});
    // Only what this list keeps (Path rigs, bookmarks) comes back from it:
    // native rigs are their layers, with their own undo history.
    camera::CameraSetup restored = legacyOf(step.setup);
    for (const CameraRig &r : std::as_const(m_setup.rigs))
        if (!isLegacy(r))
            restored.rigs.append(r);
    m_setup = restored;
    m_lastMergeKey.clear();
    qCInfo(lcRigs, "rig change undone (%d left)", static_cast<int>(m_undo.size()));
    m_restoring = true;
    changed(true, true);
    m_restoring = false;
    for (const CameraRig &r : std::as_const(m_setup.rigs)) {
        emit rigChanged(r.id);
        if (r.mode == RigMode::Path)
            emit pathChanged(r.id);
    }
    followSelectedRig();
    emit undoChanged();
    return true;
}

bool CameraRigs::redo()
{
    if (m_redo.isEmpty())
        return false;
    UndoStep step = m_redo.takeLast();
    m_undo.append({m_setup, step.serial});
    camera::CameraSetup restored = legacyOf(step.setup);
    for (const CameraRig &r : std::as_const(m_setup.rigs))
        if (!isLegacy(r))
            restored.rigs.append(r);
    m_setup = restored;
    m_lastMergeKey.clear();
    m_restoring = true;
    changed(true, true);
    m_restoring = false;
    for (const CameraRig &r : std::as_const(m_setup.rigs)) {
        emit rigChanged(r.id);
        if (r.mode == RigMode::Path)
            emit pathChanged(r.id);
    }
    followSelectedRig();
    emit undoChanged();
    return true;
}

void CameraRigs::changed(bool rigList, bool bookmarkList)
{
    if (!m_restoring)
        writeThrough();
    if (rigList)
        emit rigsChanged();
    if (bookmarkList)
        emit bookmarksChanged();
    // A step that ends where it started (a drag back to its start, a
    // cancelled drag) is no step.
    if (!m_restoring && !m_undo.isEmpty() &&
        (m_undo.last().setup == m_setup || legacyOf(m_undo.last().setup) == legacyOf(m_setup))) {
        // Nothing this list keeps changed: native rigs' changes are undone
        // with the layers.
        m_undo.removeLast();
        m_lastMergeKey.clear();
        emit undoChanged();
    }
    rebuildDrawing();
    m_dirty = true;
    if (!m_storagePath.isEmpty())
        m_saveTimer.start();
}

void CameraRigs::rebuildDrawing()
{
    m_drawing = {};
    const math::CompFrame frame = m_scene.scene().settings().compFrame();
    for (const CameraRig &r : m_setup.rigs) {
        // drawPaths() draws Path rigs; the scene draws native rigs' layers.
        if (r.id == m_hiddenRig || r.mode == RigMode::Path || isNative(r.id))
            continue;
        const CameraRig now = camera::rigAtTime(r, m_scene.time());
        const camera::ResolvedTarget t = camera::resolveTarget(now.target, &m_scene.scene());
        viewport::drawCameraRig(m_drawing, camera::rigPose(now, t.point), frame, t.found);
    }
    drawPaths();
    emit drawingChanged();
}

void CameraRigs::setHiddenRig(const QString &id)
{
    if (id == m_hiddenRig)
        return;
    m_hiddenRig = id;
    rebuildDrawing();
}

void CameraRigs::sceneChanged()
{
    refreshNative(); // also draws
    emit targetChoicesChanged();
}

void CameraRigs::timeChanged()
{
    for (const CameraRig &r : std::as_const(m_setup.rigs))
        if (!isNative(r.id) && (!r.animation.isEmpty() || r.mode == RigMode::Path))
            emit rigChanged(r.id); // seen at the new time (native rigs: refreshNative)
    rebuildDrawing();
}

// --- Keeping them ------------------------------------------------------------------------
// One JSON file for every comp: {"version": 1, "comps": {"<key>": <CameraSetup>}}.

void CameraRigs::setStoragePath(const QString &path)
{
    flush();
    m_storagePath = path;
    load();
}

void CameraRigs::setComp(const QString &key)
{
    if (key == m_comp)
        return;
    flush();
    m_comp = key;
    m_editedPath.clear();
    m_editedPoint = -1;
    emit editedPathChanged();
    if (!m_selectedRig.isEmpty()) {
        m_selectedRig.clear();
        emit selectedRigChanged();
    }
    m_undo.clear();
    m_lastMergeKey.clear();
    load();
    emit undoChanged();
}

void CameraRigs::load()
{
    m_setup = {};
    m_loadProblem.clear();
    m_dirty = false;
    if (!m_storagePath.isEmpty() && !m_comp.isEmpty()) {
        QFile f(m_storagePath);
        if (f.exists() && f.open(QIODevice::ReadOnly)) {
            QJsonParseError error;
            const QJsonDocument doc = QJsonDocument::fromJson(f.readAll(), &error);
            if (error.error != QJsonParseError::NoError) {
                m_loadProblem = tr("The saved camera rigs could not be read (%1); new ones replace them.")
                                    .arg(error.errorString());
                qCWarning(lcRigs, "%s: %s", qUtf8Printable(m_storagePath), qUtf8Printable(error.errorString()));
            } else {
                const QJsonObject comp =
                    doc.object().value(QStringLiteral("comps")).toObject().value(m_comp).toObject();
                camera::CameraSetupParse parsed = camera::cameraSetupFromJson(comp);
                m_setup = std::move(parsed.setup);
                if (!parsed.problems.isEmpty()) {
                    m_loadProblem = tr("Some saved camera rigs or bookmarks could not be used: %1")
                                        .arg(parsed.problems.join(QStringLiteral("; ")));
                    qCWarning(lcRigs, "%s", qUtf8Printable(m_loadProblem));
                }
            }
        }
    }
    m_stuck.clear();
    m_redo.clear();
    // Rigs of an older RAF 3D become layers (docs/decisions/0002): after
    // this read is shown, not inside it.
    refreshNative();
    bool older = false;
    for (const CameraRig &r : std::as_const(m_setup.rigs))
        older = older || (r.mode != RigMode::Path && !isNative(r.id));
    if (older)
        QMetaObject::invokeMethod(
            this, [this, comp = m_comp] {
                if (comp == m_comp)
                    migrateLegacy();
            },
            Qt::QueuedConnection);
    emit rigsChanged();
    emit bookmarksChanged();
    emit targetChoicesChanged();
    rebuildDrawing();
}

void CameraRigs::flush()
{
    m_saveTimer.stop();
    if (!m_dirty || m_storagePath.isEmpty() || m_comp.isEmpty())
        return;
    m_dirty = false;
    QJsonObject root;
    {
        QFile f(m_storagePath);
        if (f.exists() && f.open(QIODevice::ReadOnly))
            root = QJsonDocument::fromJson(f.readAll()).object();
    }
    QJsonObject comps = root.value(QStringLiteral("comps")).toObject();
    // Native rigs are kept as layers with their comp, not here.
    const camera::CameraSetup kept = legacyOf(m_setup);
    if (kept.rigs.isEmpty() && kept.bookmarks.isEmpty())
        comps.remove(m_comp);
    else
        comps.insert(m_comp, camera::cameraSetupToJson(kept));
    root.insert(QStringLiteral("version"), 1);
    root.insert(QStringLiteral("comps"), comps);
    QSaveFile out(m_storagePath);
    if (!out.open(QIODevice::WriteOnly) || out.write(QJsonDocument(root).toJson()) < 0 || !out.commit())
        qCWarning(lcRigs, "camera rigs not saved to %s: %s", qUtf8Printable(m_storagePath),
                  qUtf8Printable(out.errorString()));
}

// --- Native rigs (docs/decisions/0002) ---------------------------------------------------

void CameraRigs::refreshNative()
{
    const sync::AeCompSnapshot &keyed = m_scene.unsampledSnapshot();
    const sync::AeCompSnapshot &sampled = m_scene.sampledSnapshot();
    const math::CompFrame comp = compFrame();
    QHash<QString, sync::NativeRig> native;
    QHash<QString, CameraRig> read;
    QStringList order;
    if (m_scene.hasScene() && comp.isValid()) {
        for (const sync::NativeRig &info : sync::nativeRigs(keyed)) {
            const std::optional<CameraRig> r = sync::readNativeRig(sampled, keyed, info, comp);
            if (!r)
                continue;
            native.insert(info.id, info);
            read.insert(info.id, *r);
            order << info.id;
        }
    }
    QList<CameraRig> rigs;
    QStringList changedIds;
    for (const CameraRig &r : std::as_const(m_setup.rigs)) {
        if (read.contains(r.id)) {
            const CameraRig &n = read.value(r.id);
            if (!(n == r))
                changedIds << r.id;
            rigs << n;
            order.removeAll(r.id);
        } else if (!m_native.contains(r.id) || isLegacy(r)) {
            rigs << r; // kept in cameras.json (a Path rig, or not made into layers yet)
        }
    }
    for (const QString &id : std::as_const(order)) {
        rigs << read.value(id);
        changedIds << id;
    }
    const auto listOf = [](const QList<CameraRig> &l) {
        QStringList out;
        for (const CameraRig &r : l)
            out << r.id + QLatin1Char('|') + r.name + QLatin1Char('|') + camera::rigModeName(r.mode);
        return out;
    };
    const bool listChanged = listOf(rigs) != listOf(m_setup.rigs);
    m_setup.rigs = rigs;
    m_native = native;
    for (const QString &id : std::as_const(changedIds))
        emit rigChanged(id);
    if (listChanged)
        emit rigsChanged();
    if (!m_selectedRig.isEmpty() && !m_setup.rig(m_selectedRig)) {
        m_selectedRig.clear();
        emit selectedRigChanged();
    }
    rebuildDrawing();
}

void CameraRigs::writeThrough()
{
    if (!m_scene.hasScene())
        return;
    const math::CompFrame comp = compFrame();
    struct Write
    {
        sync::NativeRig info;
        CameraRig before, after;
    };
    QList<CameraRig> creates;
    QList<sync::NativeRig> removes;
    QList<Write> writes;
    QSet<QString> present;
    QStringList refused;
    for (const CameraRig &r : std::as_const(m_setup.rigs))
        present.insert(r.id);
    // What the layers hold (read again) against the rigs now.
    const QList<CameraRig> current = m_setup.rigs;
    QHash<QString, CameraRig> wasRead;
    {
        const sync::AeCompSnapshot &keyed = m_scene.unsampledSnapshot();
        const sync::AeCompSnapshot &sampled = m_scene.sampledSnapshot();
        for (auto it = m_native.cbegin(); it != m_native.cend(); ++it)
            if (const std::optional<CameraRig> r = sync::readNativeRig(sampled, keyed, *it, comp))
                wasRead.insert(it.key(), *r);
    }
    for (const CameraRig &r : current) {
        if (const sync::NativeRig *n = nativeRig(r.id)) {
            if (!wasRead.contains(r.id))
                continue;
            if (r.mode == RigMode::Path) {
                removes << *n; // a Path rig is kept in cameras.json
                continue;
            }
            const CameraRig &before = wasRead.value(r.id);
            if (r == before)
                continue;
            // Under a parent, Position and the target are in the parent's space.
            if (n->parentLayer != 0 && (!(r.position == before.position) || !(r.target.point == before.target.point))) {
                refused << tr("\"%1\" is parented to another layer: move it with the gizmo, or unparent it to "
                              "steer it").arg(before.name);
                continue;
            }
            writes << Write{*n, before, r};
        } else if (!isLegacy(r)) {
            creates << r;
        }
    }
    for (auto it = m_native.cbegin(); it != m_native.cend(); ++it)
        if (!present.contains(it.key()))
            removes << *it;
    if (creates.isEmpty() && removes.isEmpty() && writes.isEmpty()) {
        if (!refused.isEmpty()) {
            m_scene.showStatus(refused.join(QLatin1Char(' ')));
            refreshNative();
        }
        return;
    }
    QStringList failed;
    const QString why = m_scene.editNative(
        [&](sync::AeEditSession &s, sync::NativeRigWrite &w) -> QString {
            // A deleted rig: its children keep their place, unparented;
            // its After Effects layers are deleted by the next commit.
            for (const sync::NativeRig &n : std::as_const(removes))
                if (const QString e = sync::deleteLayersWithRigs(s, n.layerIds()); !e.isEmpty())
                    return e;
            for (const Write &x : std::as_const(writes))
                if (const QString e = sync::writeNativeRig(s, x.info, x.before, x.after, targetWorldOf(x.after), comp, w);
                    !e.isEmpty())
                    return e;
            for (const CameraRig &r : std::as_const(creates)) {
                if (const QString e = sync::createNativeRig(s, r, targetWorldOf(r), comp, w); !e.isEmpty()) {
                    failed << QStringLiteral("\"%1\": %2").arg(r.name, e);
                    m_stuck.insert(r.id); // it stays as it was, in cameras.json
                }
            }
            return {};
        },
        m_changeKey);
    if (!why.isEmpty())
        refused << tr("The rig was not changed: %1").arg(why);
    if (!failed.isEmpty())
        refused << tr("Kept as before (not made into layers): %1").arg(failed.join(QStringLiteral("; ")));
    if (!refused.isEmpty())
        m_scene.showStatus(refused.join(QLatin1Char(' ')));
    refreshNative(); // what the layers hold now (also after a refusal)
}

QString CameraRigs::nativeKey(const QString &id, const QString &param, int how)
{
    const sync::NativeRig *n = nativeRig(id);
    if (!n)
        return tr("no such rig");
    const std::optional<sync::NativeControl> c = sync::nativeRigControl(*n, param, compFrame());
    if (!c)
        return tr("\"%1\" is not a value this rig can key in its mode").arg(param);
    const sync::NativeControl control = *c;
    const QList<double> value = sync::nativeControlValue(m_scene.sampledSnapshot(), control);
    const QString why = m_scene.editNative([&](sync::AeEditSession &s, sync::NativeRigWrite &w) -> QString {
        if (!w.now)
            return tr("keyframes need the comp's exact time: read it with the current Bridge");
        const QList<sync::AeKeyframe> keys = s.keyframes(control.target);
        bool here = false;
        for (const sync::AeKeyframe &k : keys)
            here = here || k.t == *w.now;
        if (how > 0 || (how == 0 && !here))
            return here ? QString() : s.setKey(control.target, *w.now, value);
        if (how == 0)
            return s.deleteKey(control.target, *w.now); // the last key: the value stays as it is here
        for (const sync::AeKeyframe &k : keys)
            if (const QString e = s.deleteKey(control.target, k.t); !e.isEmpty())
                return e;
        return s.setValue(control.target, value); // the stopwatch off: the value at the playhead stays
    });
    refreshNative();
    return why;
}

void CameraRigs::migrateLegacy()
{
    if (m_scene.editSession().hasEdits()) {
        // Pending After Effects edits keep their undo steps, so the move
        // would be one of them, and undoing it would lose the rigs: wait
        // for a comp without pending edits.
        for (const CameraRig &r : std::as_const(m_setup.rigs))
            if (!isNative(r.id))
                m_stuck.insert(r.id);
        qCInfo(lcRigs, "older rigs stay in cameras.json until no After Effects edits are pending");
        return;
    }
    // Older rigs (cameras.json) become layers once; cameras.json is copied
    // first, so nothing of them is lost if anything goes wrong.
    if (!m_storagePath.isEmpty()) {
        const QString backup = QFileInfo(m_storagePath).dir().filePath(QStringLiteral("cameras.v2-backup.json"));
        if (QFile::exists(m_storagePath) && !QFile::exists(backup) && !QFile::copy(m_storagePath, backup))
            qCWarning(lcRigs, "could not keep a copy of %s before moving its rigs", qUtf8Printable(m_storagePath));
    }
    m_changeKey.clear();
    const int before = static_cast<int>(m_native.size());
    writeThrough(); // makes every rig that is not native and not a Path rig
    const int made = static_cast<int>(m_native.size()) - before;
    if (made > 0) {
        m_scene.settleNative(); // a one-time move, not an undo step
        qCInfo(lcRigs, "%d rig(s) moved to RAF 3D layers", made);
        m_scene.showStatus(tr("%n camera rig(s) of this comp are now RAF 3D layers (Scene panel).", "", made));
        m_dirty = true;
        flush();
    }
}

camera::PathKeys CameraRigs::bakeKeys(const CameraRig &rig, double first, double last) const
{
    const sync::NativeRig *n = nativeRig(rig.id);
    if (!n)
        return camera::bakeRigKeys(rig, targetPoint(rig), pathContext(), first, last);
    // Sampled through the layers the scene shows, frame by frame.
    const camera::PathContext context = pathContext();
    const sync::AeCompSnapshot &keyed = m_scene.unsampledSnapshot();
    return camera::bakePoseKeys(
        [&](double t) -> std::optional<camera::BakeSample> {
            const sync::AeCompSnapshot at = sync::aeSnapshotAtTime(keyed, t).snapshot;
            const sync::AeImportResult imported = sync::importAeComp(at);
            if (!imported.ok())
                return std::nullopt;
            const scene::ObjectId cam = imported.objectForLayer.value(n->cameraLayer());
            const auto view = viewport::cameraViewPose(imported.scene, cam, 1.0);
            const std::optional<CameraRig> r = sync::readNativeRig(at, keyed, *n, context.frame);
            if (!view || !r)
                return std::nullopt;
            camera::BakeSample b;
            b.pose = camera::rigPose(*r, r->target.point);
            b.pose.position = view->position;
            b.pose.rotation = view->rotation;
            b.focusDistance = r->focusDistance;
            b.aperture = r->aperture;
            return b;
        },
        rig.depthOfField, context, first, last);
}

} // namespace raf3d::ui

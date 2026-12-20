#include "ViewModels/CameraRigs.h"

#include "Camera/CameraMath.h"
#include "CameraControls/RigDrawing.h"
#include "Undo/UndoSerial.h"
#include "ViewModels/SceneViewModel.h"

#include <QtCore/QFile>
#include <QtCore/QJsonDocument>
#include <QtCore/QLoggingCategory>
#include <QtCore/QSaveFile>

#include <cmath>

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
    }
    return QStringLiteral("Rig");
}

} // namespace

CameraRigs::CameraRigs(SceneViewModel &scene, QObject *parent) : QObject(parent), m_scene(scene)
{
    m_saveTimer.setSingleShot(true);
    m_saveTimer.setInterval(kSaveDelayMs);
    connect(&m_saveTimer, &QTimer::timeout, this, &CameraRigs::flush);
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
    for (const CameraRig &r : m_setup.rigs)
        out << QVariantMap{{QStringLiteral("id"), r.id},
                           {QStringLiteral("name"), r.name},
                           {QStringLiteral("mode"), camera::rigModeName(r.mode)}};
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
    return camera::resolveTarget(rig.target, &m_scene.scene()).point;
}

camera::RigPose CameraRigs::pose(const CameraRig &rig) const
{
    return camera::rigPose(rig, targetPoint(rig));
}

QVariantMap CameraRigs::rig(const QString &id) const
{
    const CameraRig *r = m_setup.rig(id);
    if (!r)
        return {};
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
    };
}

QString CameraRigs::setRigValue(const QString &id, const QString &field, const QVariant &value)
{
    CameraRig *r = m_setup.rig(id);
    if (!r)
        return tr("no such rig");
    CameraRig next = *r;
    if (field == QLatin1String("lookAt")) {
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
    if (next != *r) {
        remember(id + QLatin1Char(':') + field);
        *r = next;
        emit rigChanged(id);
        changed(false, false);
    }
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
    remember();
    *r = camera::withMode(*r, m, targetPoint(*r));
    emit rigChanged(id);
    changed(true, false);
    return {};
}

QString CameraRigs::setRigTarget(const QString &id, qint64 layerId)
{
    CameraRig *r = m_setup.rig(id);
    if (!r)
        return tr("no such rig");
    if (layerId < 0)
        return tr("no such layer");
    if (layerId == r->target.layerId)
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
            changed(true, false);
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

void CameraRigs::updateRig(const CameraRig &rig)
{
    CameraRig *r = m_setup.rig(rig.id);
    if (!r)
        return;
    CameraRig next = rig;
    camera::clampRig(next);
    if (next == *r)
        return;
    remember(QStringLiteral("steer:") + rig.id);
    *r = next;
    emit rigChanged(rig.id);
    changed(false, false);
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
    if (!mergeKey.isEmpty() && mergeKey == m_lastMergeKey && m_sinceLastChange.isValid()
        && m_sinceLastChange.elapsed() < kUndoMergeMs && !m_undo.isEmpty()) {
        m_undo.last().serial = undo::nextUndoSerial(); // still the latest change
        m_sinceLastChange.restart();
        return;
    }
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
    m_setup = m_undo.takeLast().setup;
    m_lastMergeKey.clear();
    qCInfo(lcRigs, "rig change undone (%d left)", static_cast<int>(m_undo.size()));
    changed(true, true);
    for (const CameraRig &r : std::as_const(m_setup.rigs))
        emit rigChanged(r.id);
    emit undoChanged();
    return true;
}

void CameraRigs::changed(bool rigList, bool bookmarkList)
{
    if (rigList)
        emit rigsChanged();
    if (bookmarkList)
        emit bookmarksChanged();
    // A step that ends where it started (a drag back to its start, a
    // cancelled drag) is no step.
    if (!m_undo.isEmpty() && m_undo.last().setup == m_setup) {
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
        if (r.id == m_hiddenRig)
            continue;
        const camera::ResolvedTarget t = camera::resolveTarget(r.target, &m_scene.scene());
        viewport::drawCameraRig(m_drawing, camera::rigPose(r, t.point), frame, t.found);
    }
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
    rebuildDrawing();
    emit targetChoicesChanged();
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
    if (m_setup.rigs.isEmpty() && m_setup.bookmarks.isEmpty())
        comps.remove(m_comp);
    else
        comps.insert(m_comp, camera::cameraSetupToJson(m_setup));
    root.insert(QStringLiteral("version"), 1);
    root.insert(QStringLiteral("comps"), comps);
    QSaveFile out(m_storagePath);
    if (!out.open(QIODevice::WriteOnly) || out.write(QJsonDocument(root).toJson()) < 0 || !out.commit())
        qCWarning(lcRigs, "camera rigs not saved to %s: %s", qUtf8Printable(m_storagePath),
                  qUtf8Printable(out.errorString()));
}

} // namespace raf3d::ui

#include "ViewportController.h"

#include "Camera/CameraRig.h"
#include "Math/AeCoordinates.h"
#include "SceneViewModel.h"
#include "Selection/ScenePicking.h"

#include <QtCore/QHash>
#include <QtCore/QPointF>

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>

namespace raf3d::ui {

using camera::CameraRig;
using math::Vec3;
using viewport::GizmoPart;
using viewport::GizmoTool;

namespace {

QString partName(GizmoPart p)
{
    switch (p) {
    case GizmoPart::AxisX: return QStringLiteral("x");
    case GizmoPart::AxisY: return QStringLiteral("y");
    case GizmoPart::AxisZ: return QStringLiteral("z");
    case GizmoPart::PlaneXY: return QStringLiteral("xy");
    case GizmoPart::PlaneYZ: return QStringLiteral("yz");
    case GizmoPart::PlaneZX: return QStringLiteral("zx");
    case GizmoPart::Center: return QStringLiteral("center");
    case GizmoPart::None: break;
    }
    return {};
}

QString signedNumber(double v, int decimals = 1)
{
    if (std::abs(v) < 0.5 * std::pow(10.0, -decimals))
        v = 0.0;
    return (v > 0.0 ? QStringLiteral("+") : QString()) + QString::number(v, 'f', decimals).replace(QLatin1Char('-'), QChar(0x2212));
}

} // namespace

ViewportController::ViewportController(SceneViewModel &scene, QObject *parent) : QObject(parent), m_scene(scene)
{
    m_view.resetToComp(scene.scene().settings(), scene.defaultCameraDistance(), aspect());
    m_fitZoom = scene.defaultCameraDistance();
    connect(this, &ViewportController::viewChanged, this, &ViewportController::gizmoChanged);
    connect(this, &ViewportController::toolChanged, this, &ViewportController::gizmoChanged);
    connect(&scene, &SceneViewModel::sceneChanged, this, &ViewportController::gizmoChanged);
    connect(&scene, &SceneViewModel::selectionChanged, this, &ViewportController::gizmoChanged);
    connect(&scene, &SceneViewModel::sceneChanged, this, &ViewportController::onSceneChanged);

    m_rigs = new CameraRigs(scene, this);
    connect(m_rigs, &CameraRigs::rigChanged, this, [this](const QString &id) {
        if (id == m_activeRig)
            applyRig();
        else
            emit gizmoChanged(); // its label
    });
    connect(m_rigs, &CameraRigs::rigsChanged, this, [this] {
        if (!m_activeRig.isEmpty() && !m_rigs->find(m_activeRig)) {
            setActiveRig({}); // deleted: the view stays where it was
            emit viewChanged();
        }
        emit cameraChoicesChanged();
        emit gizmoChanged();
    });
}

QVector3D ViewportController::position() const
{
    const Vec3 p = m_view.pose().position;
    return {static_cast<float>(p.x), static_cast<float>(p.y), static_cast<float>(p.z)};
}

QQuaternion ViewportController::rotation() const
{
    const math::Quat q = m_view.rotation();
    return {static_cast<float>(q.w), static_cast<float>(q.x), static_cast<float>(q.y), static_cast<float>(q.z)};
}

double ViewportController::clipNear() const
{
    if (m_view.orthographic())
        return 1.0;
    // Keeps depth precision usable from close-ups to whole scenes.
    return std::clamp(m_view.distance() * 0.002, 0.5, 50.0);
}

double ViewportController::clipFar() const
{
    if (m_view.orthographic())
        return viewport::OrbitView::kOrthoBackoff * 2.0;
    return std::max(100000.0, m_view.distance() * 50.0);
}

void ViewportController::setOrthographic(bool on)
{
    m_orthoFromPreset = false;
    if (on == m_view.orthographic())
        return;
    if (on)
        leaveLookThrough(); // a scene camera is a perspective camera
    m_view.setOrthographic(on);
    emit viewChanged();
}

double ViewportController::orthoMagnification() const
{
    const double h = m_view.orthoHeight();
    return h > 0.0 ? m_height / h : 1.0;
}

viewport::ViewProjection ViewportController::projection() const
{
    return {m_view.pose(), m_view.orthographic(), m_view.orthoHeight(), m_width, m_height};
}

void ViewportController::setViewportSize(double width, double height)
{
    if (!(width > 0.0) || !(height > 0.0) || !std::isfinite(width) || !std::isfinite(height))
        return;
    if (std::abs(width - m_width) < 1e-6 && std::abs(height - m_height) < 1e-6)
        return;
    m_width = width;
    m_height = height;
    // Keep the fitted lens filling the new shape.
    if (m_fitZoom > 0.0)
        m_view.setVerticalFov(viewport::fitVerticalFovDegrees(m_scene.scene().settings(), m_fitZoom, aspect()));
    emit aspectChanged();
    emit viewChanged();
}

void ViewportController::leaveLookThrough()
{
    m_lookingThrough.clear();
    m_lookingThroughLayer = 0;
    m_lookingThroughObject = {};
    setActiveRig({});
}

void ViewportController::setActiveRig(const QString &id)
{
    m_activeRig = id;
    m_rigs->setHiddenRig(id);
}

void ViewportController::leavePresetProjection()
{
    if (m_orthoFromPreset) {
        m_orthoFromPreset = false;
        m_view.setOrthographic(false);
    }
}

QVariantList ViewportController::axes() const
{
    QVariantList list;
    for (const viewport::ScreenAxis &a : viewport::aeAxesOnScreen(m_view.rotation())) {
        list.append(QVariantMap{{QStringLiteral("label"), QString(QLatin1Char(a.label))},
                                {QStringLiteral("x"), a.x},
                                {QStringLiteral("y"), a.y},
                                {QStringLiteral("depth"), a.depth}});
    }
    return list;
}

QVariantList ViewportController::labels() const
{
    QVariantList list;
    if (!m_scene.hasScene())
        return list;
    const scene::SceneData &s = m_scene.scene();
    const viewport::ViewProjection view = projection();
    const QList<scene::ObjectId> &sel = s.selection();
    const scene::ObjectId active = sel.isEmpty() ? scene::ObjectId{} : sel.last();
    for (const scene::ObjectId id : s.depthFirstOrder()) {
        const scene::SceneObject *o = s.object(id);
        if (!o || !viewport::isDrawn(s, *o))
            continue;
        // The active object carries the gizmo (and the Inspector names it).
        const bool cameraOrLight = o->type == scene::ObjectType::Camera || o->type == scene::ObjectType::Light;
        if (!cameraOrLight || id == active)
            continue;
        if (o->type == scene::ObjectType::Camera && QString::compare(o->name, m_lookingThrough) == 0)
            continue; // the view is this camera
        const auto world = s.worldMatrix(id);
        if (!world)
            continue;
        const auto p = view.project(world->mapPoint(o->transform.pivot));
        if (!p || p->x < -50 || p->y < -50 || p->x > m_width + 50 || p->y > m_height + 50)
            continue;
        list.append(QVariantMap{{QStringLiteral("text"), o->name},
                                {QStringLiteral("x"), p->x},
                                {QStringLiteral("y"), p->y},
                                {QStringLiteral("kind"), scene::objectTypeName(o->type)},
                                {QStringLiteral("selected"), sel.contains(id)}});
    }
    for (const CameraRig &r : m_rigs->setup().rigs) {
        if (r.id == m_activeRig)
            continue;
        const auto p = view.project(m_rigs->pose(r).position);
        if (!p || p->x < -50 || p->y < -50 || p->x > m_width + 50 || p->y > m_height + 50)
            continue;
        list.append(QVariantMap{{QStringLiteral("text"), r.name},
                                {QStringLiteral("x"), p->x},
                                {QStringLiteral("y"), p->y},
                                {QStringLiteral("kind"), QStringLiteral("rig")},
                                {QStringLiteral("selected"), false}});
    }
    return list;
}

bool ViewportController::showPreset(const QString &name)
{
    using viewport::ViewPreset;
    static const QHash<QString, ViewPreset> presets{
        {QStringLiteral("front"), ViewPreset::Front}, {QStringLiteral("back"), ViewPreset::Back},
        {QStringLiteral("left"), ViewPreset::Left},   {QStringLiteral("right"), ViewPreset::Right},
        {QStringLiteral("top"), ViewPreset::Top},     {QStringLiteral("bottom"), ViewPreset::Bottom},
    };
    const auto it = presets.constFind(name);
    if (it == presets.constEnd())
        return false;
    leaveLookThrough();
    m_view.setRotation(viewport::presetRotation(*it));
    if (!m_view.orthographic()) {
        m_view.setOrthographic(true);
        m_orthoFromPreset = true;
    }
    emit viewChanged();
    return true;
}

void ViewportController::orbit(double dx, double dy)
{
    constexpr double k = viewport::OrbitView::kOrbitDegreesPerPixel;
    if (const std::optional<CameraRig> rig = steeredRig()) {
        CameraRig r = *rig;
        camera::orbitRig(r, -dx * k, -dy * k, m_rigs->targetPoint(r));
        m_rigs->updateRig(r);
        return;
    }
    leaveLookThrough();
    leavePresetProjection();
    m_view.orbit(dx, dy);
    emit viewChanged();
}

void ViewportController::look(double dx, double dy)
{
    constexpr double k = viewport::OrbitView::kOrbitDegreesPerPixel;
    if (const std::optional<CameraRig> rig = steeredRig()) {
        CameraRig r = *rig;
        camera::turnHead(r, -dx * k, -dy * k, m_rigs->targetPoint(r));
        m_rigs->updateRig(r);
        return;
    }
    // The free view turns where it stands.
    leaveLookThrough();
    leavePresetProjection();
    const Vec3 eye = perspectiveEye();
    const math::Quat yaw = math::Quat::fromAxisAngleDegrees({0, 1, 0}, -dx * k);
    const math::Quat pitch = math::Quat::fromAxisAngleDegrees({1, 0, 0}, -dy * k);
    viewport::ViewPose pose = m_view.pose();
    pose.position = eye;
    pose.rotation = (yaw * m_view.rotation() * pitch).normalized();
    const bool ortho = m_view.orthographic();
    m_view.setPose(pose, m_view.distance());
    m_view.setOrthographic(ortho);
    emit viewChanged();
}

void ViewportController::pan(double dx, double dy)
{
    if (const std::optional<CameraRig> rig = steeredRig()) {
        CameraRig r = *rig;
        const camera::RigPose p = m_rigs->pose(r);
        // Move the point at the target's depth with the cursor.
        double depth = (p.target - p.position).length();
        if (!(depth >= camera::kRigMinDistance))
            depth = r.distance;
        const double fov = m_view.pose().verticalFovDegrees * std::numbers::pi / 180.0;
        const double unitsPerPixel = 2.0 * depth * std::tan(fov * 0.5) / m_height;
        camera::panRig(r, -dx * unitsPerPixel, dy * unitsPerPixel, p.target);
        m_rigs->updateRig(r);
        return;
    }
    leaveLookThrough();
    m_view.pan(dx, dy, m_height);
    emit viewChanged();
}

void ViewportController::dolly(double steps)
{
    if (const std::optional<CameraRig> rig = steeredRig()) {
        CameraRig r = *rig;
        camera::dollyRig(r, steps, m_rigs->targetPoint(r));
        m_rigs->updateRig(r);
        return;
    }
    leaveLookThrough();
    m_view.dolly(steps);
    emit viewChanged();
}

bool ViewportController::fly(double forward, double right, double up)
{
    const std::optional<CameraRig> rig = steeredRig();
    if (!rig)
        return false;
    CameraRig r = *rig;
    camera::flyRig(r, forward, right, up, m_rigs->targetPoint(r));
    m_rigs->updateRig(r);
    return true;
}

std::optional<CameraRig> ViewportController::steeredRig() const
{
    // A Path rig follows its path: the mouse moves the view off it instead.
    std::optional<CameraRig> r = m_rigs->rigNow(m_activeRig);
    if (r && r->mode == camera::RigMode::Path)
        return std::nullopt;
    return r;
}

QString ViewportController::activePath() const
{
    const CameraRig *r = m_rigs->find(m_activeRig);
    return r && r->mode == camera::RigMode::Path ? m_activeRig : QString();
}

Vec3 ViewportController::perspectiveEye() const
{
    return m_view.pivot() + m_view.rotation().rotate({0.0, 0.0, m_view.distance()});
}

// --- Cameras ---------------------------------------------------------------------------

QString ViewportController::camera() const
{
    if (!m_activeRig.isEmpty())
        return QStringLiteral("rig:") + m_activeRig;
    if (m_lookingThroughLayer != 0)
        return QStringLiteral("ae:%1").arg(m_lookingThroughLayer);
    if (m_lookingThroughObject.isValid())
        return QStringLiteral("obj:%1").arg(m_lookingThroughObject.value);
    return QStringLiteral("free");
}

QString ViewportController::cameraName() const
{
    if (const CameraRig *r = m_rigs->find(m_activeRig))
        return r->name;
    return m_lookingThrough;
}

QVariantList ViewportController::cameraChoices() const
{
    QVariantList list{QVariantMap{{QStringLiteral("key"), QStringLiteral("free")},
                                  {QStringLiteral("name"), tr("Free View")},
                                  {QStringLiteral("kind"), QStringLiteral("free")}}};
    if (m_scene.hasScene()) {
        const scene::SceneData &s = m_scene.scene();
        for (const scene::ObjectId id : s.depthFirstOrder()) {
            const scene::SceneObject *o = s.object(id);
            if (!o || o->type != scene::ObjectType::Camera)
                continue;
            const QString key = o->sync.hostLayerId != 0 ? QStringLiteral("ae:%1").arg(o->sync.hostLayerId)
                                                         : QStringLiteral("obj:%1").arg(id.value);
            list.append(QVariantMap{{QStringLiteral("key"), key},
                                    {QStringLiteral("name"), o->name},
                                    {QStringLiteral("kind"), QStringLiteral("ae")},
                                    {QStringLiteral("layerId"), o->sync.hostLayerId}});
        }
    }
    for (const CameraRig &r : m_rigs->setup().rigs)
        list.append(QVariantMap{{QStringLiteral("key"), QStringLiteral("rig:") + r.id},
                                {QStringLiteral("name"), r.name},
                                {QStringLiteral("kind"), QStringLiteral("rig")},
                                {QStringLiteral("mode"), camera::rigModeName(r.mode)}});
    return list;
}

scene::ObjectId ViewportController::aeCameraForLayer(qint64 layerId) const
{
    if (layerId == 0 || !m_scene.hasScene())
        return {};
    const scene::SceneData &s = m_scene.scene();
    for (const scene::ObjectId id : s.depthFirstOrder()) {
        const scene::SceneObject *o = s.object(id);
        if (o && o->type == scene::ObjectType::Camera && o->sync.hostLayerId == layerId)
            return id;
    }
    return {};
}

bool ViewportController::switchTo(const QString &key)
{
    if (key == QLatin1String("free")) {
        freeView();
        return true;
    }
    // "path:<id>" from before paths were rigs.
    if (key.startsWith(QLatin1String("rig:")) || key.startsWith(QLatin1String("path:"))) {
        const QString id = key.mid(key.indexOf(QLatin1Char(':')) + 1);
        const CameraRig *r = m_rigs->find(id);
        if (!r)
            return false;
        leaveLookThrough();
        setActiveRig(id);
        m_rigs->setSelectedRig(id); // the Inspector shows it (and edits its path)
        applyRig();
        return true;
    }
    bool ok = false;
    if (key.startsWith(QLatin1String("ae:"))) {
        const qint64 layer = key.mid(3).toLongLong(&ok);
        return ok && lookThroughObject(aeCameraForLayer(layer));
    }
    if (key.startsWith(QLatin1String("obj:"))) {
        const quint64 id = key.mid(4).toULongLong(&ok);
        return ok && lookThroughObject(scene::ObjectId(id));
    }
    return false;
}

void ViewportController::nextCamera(int step)
{
    const QVariantList choices = cameraChoices();
    if (choices.size() < 2 || step == 0)
        return;
    const QString current = camera();
    qsizetype index = 0;
    for (qsizetype i = 0; i < choices.size(); ++i)
        if (choices[i].toMap().value(QStringLiteral("key")).toString() == current)
            index = i;
    const qsizetype n = choices.size();
    const qsizetype next = ((index + step) % n + n) % n;
    switchTo(choices[next].toMap().value(QStringLiteral("key")).toString());
}

void ViewportController::freeView()
{
    if (camera() == QLatin1String("free"))
        return;
    leaveLookThrough();
    emit viewChanged();
}

void ViewportController::applyRig()
{
    const CameraRig *r = m_rigs->find(m_activeRig);
    if (!r) {
        setActiveRig({});
        emit viewChanged();
        return;
    }
    const camera::RigPose p = m_rigs->pose(*r); // at the playhead
    if (!p.position.isFinite() || !p.rotation.isFinite() || !(p.zoom > 0.0))
        return;
    double pivot = (p.target - p.position).length();
    if (!(pivot >= camera::kRigMinDistance) || !std::isfinite(pivot))
        pivot = r->distance;
    m_orthoFromPreset = false;
    m_view.setOrthographic(false); // a rig is a perspective camera
    m_fitZoom = p.zoom;
    m_view.setPose({p.position, p.rotation,
                    viewport::fitVerticalFovDegrees(m_scene.scene().settings(), p.zoom, aspect())},
                   std::clamp(pivot, viewport::OrbitView::kMinDistance, viewport::OrbitView::kMaxDistance));
    emit viewChanged();
}

QString ViewportController::newRig(const QString &mode)
{
    camera::RigMode m;
    if (!camera::rigModeFromName(mode, &m))
        return {};
    const double zoom = m_fitZoom > 0.0 ? m_fitZoom : m_scene.defaultCameraDistance();
    const QString id = m_rigs->addRig(m, perspectiveEye(), m_view.rotation(), m_view.distance(), zoom);
    switchTo(QStringLiteral("rig:") + id);
    return id;
}

// --- Camera paths -------------------------------------------------------------------

namespace {

std::optional<camera::PathPreset> presetOf(const QString &id)
{
    return camera::pathPresetFromId(id);
}

} // namespace

double ViewportController::presetDefaultAmount(const QString &preset) const
{
    const auto p = presetOf(preset);
    if (!p)
        return 0.0;
    const math::CompFrame frame = m_rigs->compFrame();
    camera::PresetStart from;
    from.camera = math::rafPointToAeComp(frame, perspectiveEye());
    from.target = math::rafPointToAeComp(frame, m_view.pivot());
    return camera::pathPresetDefaultAmount(*p, from);
}

QString ViewportController::newPath(const QString &preset, double amount, double duration)
{
    const auto p = presetOf(preset);
    if (!p || !m_scene.hasScene())
        return {};
    const math::CompFrame frame = m_rigs->compFrame();
    camera::PresetStart from;
    from.camera = math::rafPointToAeComp(frame, perspectiveEye());
    from.target = math::rafPointToAeComp(frame, m_view.pivot());
    from.zoom = m_fitZoom > 0.0 ? m_fitZoom : m_scene.defaultCameraDistance();
    from.start = m_scene.time();
    from.duration = std::isfinite(duration) && duration > 0.0 ? duration : 5.0;
    camera::fitPathSpan(m_scene.scene().settings().duration, from.start, from.duration);
    camera::CameraPath path = camera::makePresetPath(*p, from, amount);
    const QString id = m_rigs->addPath(path);
    switchTo(QStringLiteral("rig:") + id);
    return id;
}

QVariantMap ViewportController::pathHandleAt(double x, double y) const
{
    const camera::CameraPath *p = m_rigs->findPath(m_rigs->editedPath());
    if (!p || p->id == m_activeRig) // looking through it: its handles are behind the lens
        return {};
    const viewport::ViewProjection view = projection();
    const math::CompFrame frame = m_rigs->compFrame();
    constexpr double kReach = 9.0; // pixels
    double best = kReach;
    double bestDepth = std::numeric_limits<double>::infinity();
    QVariantMap hit;
    // The nearest on screen; of handles drawn on top of each other (within
    // a pixel), the one nearest the camera.
    const auto consider = [&](const Vec3 &ae, int index, const char *part) {
        const auto s = view.project(math::aeCompPointToRaf(frame, ae));
        if (!s)
            return;
        const double d = std::hypot(s->x - x, s->y - y);
        const bool overlapping = std::abs(d - best) <= 1.0;
        if (d <= kReach && (overlapping ? s->depth < bestDepth : d < best)) {
            best = std::min(best, d);
            bestDepth = s->depth;
            hit = {{QStringLiteral("index"), index}, {QStringLiteral("part"), QString::fromLatin1(part)}};
        }
    };
    for (int i = 0; i < p->points.size(); ++i) {
        const camera::PathPoint &pt = p->points[i];
        consider(pt.position, i, "point");
        const auto [in, out] = camera::resolvedTangents(*p, i);
        if (in.length() > 1e-6)
            consider(pt.position + in, i, "in");
        if (out.length() > 1e-6)
            consider(pt.position + out, i, "out");
        if (p->aim == camera::PathAim::PerPoint)
            consider(pt.target, i, "target");
    }
    if (p->aim == camera::PathAim::Target)
        consider(p->target, -1, "aim");
    return hit;
}

bool ViewportController::beginPathDrag(double x, double y)
{
    const QVariantMap hit = pathHandleAt(x, y);
    const camera::CameraPath *p = m_rigs->findPath(m_rigs->editedPath());
    if (hit.isEmpty() || !p)
        return false;
    PathDrag d;
    d.id = p->id;
    d.index = hit.value(QStringLiteral("index")).toInt();
    d.part = hit.value(QStringLiteral("part")).toString();
    d.startPath = *p;
    const camera::PathPoint *pt = d.index >= 0 ? &p->points[d.index] : nullptr;
    const auto [in, out] = d.index >= 0 ? camera::resolvedTangents(*p, d.index) : std::pair<Vec3, Vec3>{};
    Vec3 ae;
    if (d.part == QLatin1String("point"))
        ae = pt->position;
    else if (d.part == QLatin1String("in"))
        ae = pt->position + in;
    else if (d.part == QLatin1String("out"))
        ae = pt->position + out;
    else if (d.part == QLatin1String("target"))
        ae = pt->target;
    else
        ae = p->target;
    d.startWorld = math::aeCompPointToRaf(m_rigs->compFrame(), ae);
    d.mergeKey = QStringLiteral("pathDrag:%1").arg(++m_pathDragCount);
    m_pathDrag = d;
    if (d.index >= 0)
        m_rigs->setEditedPoint(d.index);
    emit pathDraggingChanged();
    return true;
}

void ViewportController::dragPath(double x, double y, bool breakHandles)
{
    if (!m_pathDrag || !m_rigs->findPath(m_pathDrag->id))
        return;
    const PathDrag &d = *m_pathDrag;
    const viewport::ViewProjection view = projection();
    const viewport::Ray ray = view.ray(x, y);
    const Vec3 n = view.forward();
    const double denom = ray.direction.dot(n);
    if (std::abs(denom) < 1e-9)
        return;
    const double t = (d.startWorld - ray.origin).dot(n) / denom;
    const Vec3 hit = ray.origin + ray.direction * t;
    if (!hit.isFinite())
        return;
    const Vec3 delta = math::rafOffsetToAe(m_rigs->compFrame(), hit - d.startWorld);
    camera::CameraPath p = d.startPath;
    if (d.part == QLatin1String("aim")) {
        p.target = d.startPath.target + delta;
    } else {
        camera::PathPoint &pt = p.points[d.index];
        if (d.part == QLatin1String("point")) {
            pt.position += delta;
        } else if (d.part == QLatin1String("target")) {
            pt.target += delta;
        } else {
            const auto [in, out] = camera::resolvedTangents(d.startPath, d.index);
            pt.tangents = camera::PathTangents::Manual;
            pt.inTangent = in;
            pt.outTangent = out;
            const bool isIn = d.part == QLatin1String("in");
            Vec3 &moved = isIn ? pt.inTangent : pt.outTangent;
            Vec3 &other = isIn ? pt.outTangent : pt.inTangent;
            moved = (isIn ? in : out) + delta;
            const bool hasOther = isIn ? d.index + 1 < p.points.size() : d.index > 0;
            if (!breakHandles && hasOther && moved.length() > 1e-6) {
                const double length = other.length() > 1e-6 ? other.length() : moved.length();
                other = moved.normalized() * -length; // smooth: opposite, same length as before
            }
        }
    }
    m_rigs->updatePath(p, d.mergeKey);
}

void ViewportController::endPathDrag()
{
    if (!m_pathDrag)
        return;
    m_pathDrag.reset();
    emit pathDraggingChanged();
}

void ViewportController::cancelPathDrag()
{
    if (!m_pathDrag)
        return;
    const PathDrag d = *m_pathDrag;
    m_pathDrag.reset();
    if (m_rigs->findPath(d.id))
        m_rigs->updatePath(d.startPath, d.mergeKey);
    emit pathDraggingChanged();
}

QString ViewportController::aimRigAtSelection()
{
    if (m_activeRig.isEmpty())
        return tr("Look through a camera rig first.");
    const scene::SceneObject *o = m_scene.scene().object(m_scene.scene().primarySelection());
    if (!o)
        return tr("Select the layer to aim at.");
    if (o->sync.hostLayerId == 0)
        return tr("Only After Effects layers can be aimed at.");
    return m_rigs->setRigTarget(m_activeRig, o->sync.hostLayerId);
}

QVariantMap ViewportController::applyRigToAeCamera(const QString &rigId, qint64 layerId)
{
    const auto result = [](bool ok, const QString &message) {
        return QVariantMap{{QStringLiteral("ok"), ok}, {QStringLiteral("message"), message}};
    };
    const CameraRig *rig = m_rigs->find(rigId);
    if (!rig)
        return result(false, tr("There is no such camera rig."));
    const scene::SceneObject *cam = m_scene.hasScene() ? m_scene.scene().object(aeCameraForLayer(layerId)) : nullptr;
    if (!cam)
        return result(false, tr("Choose an After Effects camera of this comp."));
    // Copies: applying rebuilds the scene, which frees `cam`.
    const QString camName = cam->name;
    const QString rigName = rig->name;
    const camera::RigPose pose = m_rigs->pose(*rig);
    sync::AeCameraPose match;
    match.position = pose.position;
    match.rotation = pose.rotation;
    match.zoom = pose.zoom;
    match.pointOfInterest = pose.aimed && (pose.target - pose.position).length() > 1e-6
                                ? pose.target
                                : pose.position + pose.rotation.rotate({0.0, 0.0, -1.0}) * pose.zoom;
    bool changed = false;
    bool approximate = false;
    const QString why = m_scene.matchAeCamera(layerId, match, &changed, &approximate);
    if (!why.isEmpty())
        return result(false, tr("\"%1\" was not changed: %2").arg(camName, why));
    if (!changed)
        return result(true, tr("\"%1\" already sees what \"%2\" sees.").arg(camName, rigName));
    return result(true, approximate
                            ? tr("\"%1\" now matches \"%2\" as closely as its unevenly scaled parent allows. "
                                 "Pending: Commit writes it to After Effects.")
                                  .arg(camName, rigName)
                            : tr("\"%1\" now matches \"%2\". Pending: Commit writes it to After Effects, "
                                 "Ctrl+Z undoes it.")
                                  .arg(camName, rigName));
}

QVariantMap ViewportController::applyPathToAeCamera(const QString &pathId, qint64 layerId,
                                                    const QString &newCameraName, bool replaceInRange)
{
    return writeRigToAeCamera(pathId, layerId, newCameraName, replaceInRange, false);
}

QVariantMap ViewportController::rigWriteInfo(const QString &rigId) const
{
    const CameraRig *rig = m_rigs->find(rigId);
    if (!rig)
        return {};
    const bool pathOnly = rig->mode == camera::RigMode::Path && !camera::isRigParamAnimated(*rig, u"progress");
    double first = 0.0, last = 0.0;
    if (pathOnly) {
        const camera::PathKeys keys = m_rigs->keysOf(rig->path);
        return {{QStringLiteral("kind"), QStringLiteral("path")},
                {QStringLiteral("first"), keys.start()},
                {QStringLiteral("last"), keys.end()},
                {QStringLiteral("frames"), keys.position.size()}};
    }
    if (rig->mode == camera::RigMode::Path) {
        const camera::PathKeys keys = m_rigs->keysOf(rig->path);
        double a = 0.0, b = 0.0;
        camera::rigKeyRange(*rig, &a, &b);
        first = std::min(a, keys.start());
        last = std::max(b, keys.end());
    } else if (!camera::rigKeyRange(*rig, &first, &last) || !(last > first)) {
        return {{QStringLiteral("kind"), QStringLiteral("static")}};
    }
    const double fd = m_scene.frameDuration();
    const int frames = fd > 0.0 ? static_cast<int>(std::floor(last / fd + 1e-6) - std::ceil(first / fd - 1e-6)) + 1 : 0;
    return {{QStringLiteral("kind"), QStringLiteral("bake")},
            {QStringLiteral("first"), first},
            {QStringLiteral("last"), last},
            {QStringLiteral("frames"), frames}};
}

QVariantMap ViewportController::writeRigToAeCamera(const QString &rigId, qint64 layerId,
                                                   const QString &newCameraName, bool replaceInRange, bool bake)
{
    const auto result = [](bool ok, const QString &message, qint64 id = 0, bool needsBake = false) {
        return QVariantMap{{QStringLiteral("ok"), ok},
                           {QStringLiteral("message"), message},
                           {QStringLiteral("cameraId"), id},
                           {QStringLiteral("needsBake"), needsBake}};
    };
    const CameraRig *rig = m_rigs->find(rigId);
    if (!rig)
        return result(false, tr("There is no such camera rig."));
    const QVariantMap info = rigWriteInfo(rigId);
    const QString kind = info.value(QStringLiteral("kind")).toString();
    if (kind == QLatin1String("static"))
        return result(false, tr("\"%1\" has no keyframes: use Apply to set a camera to where it is.").arg(rig->name));
    if (kind == QLatin1String("path") && rig->path.points.size() < 2)
        return result(false, tr("A camera path needs at least two points."));
    if (kind == QLatin1String("bake") && !bake)
        return result(false,
                      tr("\"%1\" is written as one linear key per frame (%2 frames): its eases become those "
                         "keys. Confirm to write it.").arg(rig->name).arg(info.value(QStringLiteral("frames")).toInt()),
                      0, true);
    QString camName = newCameraName.trimmed();
    if (layerId != 0) {
        const scene::SceneObject *cam =
            m_scene.hasScene() ? m_scene.scene().object(aeCameraForLayer(layerId)) : nullptr;
        if (!cam)
            return result(false, tr("Choose an After Effects camera of this comp."));
        camName = cam->name;
    } else if (camName.isEmpty()) {
        camName = rig->name;
    }
    const QString rigName = rig->name;
    camera::PathKeys keys;
    if (kind == QLatin1String("path"))
        keys = m_rigs->keysOf(rig->path);
    else
        keys = m_rigs->bakeKeys(*rig, info.value(QStringLiteral("first")).toDouble(),
                                info.value(QStringLiteral("last")).toDouble());
    if (keys.position.size() < 2)
        return result(false, tr("\"%1\" has nothing to write: its keys are less than a frame apart.").arg(rigName));
    qint64 cameraId = 0;
    QStringList notes;
    const QString why = m_scene.applyCameraPath(layerId, camName, keys, replaceInRange, &cameraId, &notes);
    if (!why.isEmpty())
        return result(false, tr("\"%1\" was not written: %2").arg(rigName, why));
    const QString what = kind == QLatin1String("path") ? tr("%n point(s)", "", static_cast<int>(keys.position.size()))
                                                      : tr("%n frame(s)", "", static_cast<int>(keys.position.size()));
    QString message = layerId == 0
                          ? tr("New camera \"%1\" follows \"%2\" (%3). Pending: Commit creates it in After "
                               "Effects; Ctrl+Z undoes it.")
                                .arg(camName, rigName, what)
                          : tr("\"%1\" follows \"%2\" (%3). Pending: Commit writes the keys to After Effects; "
                               "Ctrl+Z undoes it.")
                                .arg(camName, rigName, what);
    if (kind != QLatin1String("path") && rig->target.layerId != 0)
        message += QLatin1Char(' ') + tr("It aims at its target layer where that is at the playhead.");
    if (!notes.isEmpty())
        message += QLatin1Char(' ') + notes.join(QLatin1Char(' '));
    return result(true, message, cameraId);
}

QString ViewportController::addBookmark()
{
    camera::CameraBookmark b;
    b.position = perspectiveEye();
    b.rotation = m_view.rotation();
    b.pivotDistance = m_view.distance();
    b.zoom = m_fitZoom;
    b.orthographic = m_view.orthographic();
    return m_rigs->addBookmark(b);
}

bool ViewportController::goToBookmark(const QString &id)
{
    const camera::CameraBookmark *b = m_rigs->bookmark(id);
    if (!b)
        return false;
    leaveLookThrough();
    m_orthoFromPreset = false;
    m_fitZoom = b->zoom > 0.0 ? b->zoom : m_scene.defaultCameraDistance();
    m_view.setOrthographic(false);
    m_view.setPose({b->position, b->rotation,
                    viewport::fitVerticalFovDegrees(m_scene.scene().settings(), m_fitZoom, aspect())},
                   b->pivotDistance);
    m_view.setOrthographic(b->orthographic);
    emit viewChanged();
    return true;
}

bool ViewportController::goToBookmarkNumber(int number)
{
    const QList<camera::CameraBookmark> &list = m_rigs->setup().bookmarks;
    return number >= 1 && number <= list.size() && goToBookmark(list[number - 1].id);
}

bool ViewportController::updateBookmark(const QString &id)
{
    const camera::CameraBookmark *old = m_rigs->bookmark(id);
    if (!old)
        return false;
    camera::CameraBookmark b = *old;
    b.position = perspectiveEye();
    b.rotation = m_view.rotation();
    b.pivotDistance = m_view.distance();
    b.zoom = m_fitZoom;
    b.orthographic = m_view.orthographic();
    return m_rigs->replaceBookmark(b);
}

void ViewportController::onSceneChanged()
{
    m_rigs->sceneChanged();
    if (!m_activeRig.isEmpty())
        applyRig(); // a target on a layer, or the playhead, may have moved
    else
        followAeCamera();
    emit cameraChoicesChanged();
}

void ViewportController::followAeCamera()
{
    if (m_lookingThroughLayer == 0)
        return; // ObjectIds do not survive a rebuild: only AE cameras are followed
    const scene::ObjectId camera = aeCameraForLayer(m_lookingThroughLayer);
    if (!camera.isValid() || !lookThroughObject(camera)) {
        leaveLookThrough(); // the camera is gone: stay where it was
        emit viewChanged();
    }
}

void ViewportController::resetToComp()
{
    m_lookingThrough.clear();
    m_orthoFromPreset = false;
    m_view.setOrthographic(false); // AE's comp view is its default camera
    m_fitZoom = m_scene.defaultCameraDistance();
    m_view.resetToComp(m_scene.scene().settings(), m_fitZoom, aspect());
    emit viewChanged();
}

void ViewportController::frameSelection()
{
    Vec3 min, max;
    if (!m_scene.selectionBounds(&min, &max))
        return;
    frameBox(min, max);
}

void ViewportController::frameBox(const Vec3 &min, const Vec3 &max)
{
    if (const CameraRig *rig = m_rigs->find(m_activeRig)) {
        // The rig moves to frame it (a rig aiming at a layer keeps aiming at it).
        m_view.frame(min, max, aspect());
        CameraRig r = *rig;
        camera::placeRig(r, perspectiveEye(), m_view.rotation(), m_view.distance(), 0.0, m_rigs->targetPoint(r));
        m_rigs->updateRig(r);
        applyRig();
        return;
    }
    leaveLookThrough();
    m_view.frame(min, max, aspect());
    emit viewChanged();
}

void ViewportController::frameAll()
{
    Vec3 min, max;
    const viewport::VertexList &lines = m_scene.drawing().lines;
    const viewport::VertexList &fills = m_scene.drawing().fills;
    Vec3 a, b;
    bool any = false;
    for (const viewport::VertexList *list : {&lines, &fills, &m_scene.compFrame()}) {
        if (!list->bounds(&a, &b))
            continue;
        if (!any) {
            min = a;
            max = b;
            any = true;
        } else {
            min = {std::min(min.x, a.x), std::min(min.y, a.y), std::min(min.z, a.z)};
            max = {std::max(max.x, b.x), std::max(max.y, b.y), std::max(max.z, b.z)};
        }
    }
    if (!any)
        return;
    frameBox(min, max);
}

bool ViewportController::lookThroughCamera()
{
    return lookThroughObject(m_scene.cameraToLookThrough());
}

bool ViewportController::lookThroughObject(scene::ObjectId camera)
{
    if (!camera.isValid())
        return false;
    const auto pose = viewport::cameraViewPose(m_scene.scene(), camera, aspect());
    if (!pose)
        return false;
    const auto *data = std::get_if<scene::CameraData>(&m_scene.scene().object(camera)->data);
    m_orthoFromPreset = false;
    m_view.setOrthographic(false);
    m_fitZoom = data->zoom;
    m_view.setPose(*pose, data->zoom);
    setActiveRig({});
    m_lookingThrough = m_scene.scene().object(camera)->name;
    m_lookingThroughLayer = m_scene.scene().object(camera)->sync.hostLayerId;
    m_lookingThroughObject = camera;
    emit viewChanged();
    return true;
}

void ViewportController::setCameraStorage(const QString &path)
{
    m_rigs->setStoragePath(path);
}

void ViewportController::sceneReplaced(bool keepView)
{
    // Rigs and bookmarks belong to a comp: the project's file and the comp's id.
    const QString project = m_scene.projectPath();
    const qint64 comp = m_scene.scene().settings().hostCompId;
    const QString key = comp != 0 ? (project.isEmpty() ? QStringLiteral("(unsaved project)") : project) +
                                        QStringLiteral("#%1").arg(comp)
                                  : QString();
    if (key != m_rigs->comp()) {
        setActiveRig({});
        m_rigs->setComp(key);
        keepView = false;
    }
    if (keepView && m_initialized)
        return;
    m_initialized = true;
    resetToComp();
}

// --- Selection ----------------------------------------------------------------------

void ViewportController::pickAt(double x, double y, int mode)
{
    const auto m = static_cast<SceneViewModel::SelectMode>(mode);
    const viewport::PickHit hit =
        viewport::pickObjectAt(m_scene.scene(), projection(), x, y, m_scene.drawOptions());
    if (hit.id.isValid())
        m_scene.selectObjects({hit.id}, m);
    else if (m == SceneViewModel::Replace)
        m_scene.selectObjects({}, SceneViewModel::Replace);
}

void ViewportController::selectInRect(double x0, double y0, double x1, double y1, int mode)
{
    const QList<scene::ObjectId> ids =
        viewport::objectsInRect(m_scene.scene(), projection(), x0, y0, x1, y1, m_scene.drawOptions());
    const auto m = static_cast<SceneViewModel::SelectMode>(mode);
    m_scene.selectObjects(ids, m == SceneViewModel::Toggle ? SceneViewModel::Add : m);
}

// --- Gizmo --------------------------------------------------------------------------

QString ViewportController::tool() const
{
    switch (m_tool) {
    case GizmoTool::Move: return QStringLiteral("move");
    case GizmoTool::Rotate: return QStringLiteral("rotate");
    case GizmoTool::Scale: return QStringLiteral("scale");
    }
    return {};
}

void ViewportController::setTool(const QString &tool)
{
    const GizmoTool t = tool == QLatin1String("rotate") ? GizmoTool::Rotate
                        : tool == QLatin1String("scale") ? GizmoTool::Scale
                                                          : GizmoTool::Move;
    if (t == m_tool || m_drag)
        return;
    m_tool = t;
    emit toolChanged();
}

void ViewportController::setSnapSteps(double move, double degrees, double scalePercent)
{
    if (move > 0.0 && std::isfinite(move))
        m_snapSteps.distance = move;
    if (degrees > 0.0 && std::isfinite(degrees))
        m_snapSteps.degrees = degrees;
    if (scalePercent > 0.0 && std::isfinite(scalePercent))
        m_snapSteps.scale = scalePercent / 100.0;
}

void ViewportController::setLocalSpace(bool local)
{
    if (local == m_local || m_drag)
        return;
    m_local = local;
    emit toolChanged();
}

std::optional<viewport::GizmoFrame> ViewportController::currentFrame() const
{
    if (!m_scene.hasScene())
        return std::nullopt;
    // Scale is always along the object's own axes.
    return m_scene.gizmoFrame(m_local || m_tool == GizmoTool::Scale);
}

QVariantList ViewportController::gizmo() const
{
    QVariantList list;
    // While dragging, the gizmo follows the object but keeps the start axes.
    std::optional<viewport::GizmoFrame> frame = currentFrame();
    if (!frame)
        return list;
    if (m_drag) {
        const Vec3 origin = frame->origin;
        frame = m_drag->frame;
        if (m_tool != GizmoTool::Rotate)
            frame->origin = origin;
    }
    for (const viewport::GizmoStroke &s : viewport::gizmoStrokes(m_tool, *frame, projection())) {
        QVariantList points;
        points.reserve(static_cast<qsizetype>(s.points.size() / 2));
        for (size_t i = 0; i + 1 < s.points.size(); i += 2)
            points.append(QPointF(s.points[i], s.points[i + 1]));
        list.append(QVariantMap{{QStringLiteral("part"), partName(s.part)},
                                {QStringLiteral("axis"), s.axis},
                                {QStringLiteral("filled"), s.filled},
                                {QStringLiteral("behind"), s.behind},
                                {QStringLiteral("points"), points}});
    }
    return list;
}

QString ViewportController::gizmoUnavailable() const
{
    QString why;
    if (m_scene.hasScene() && m_scene.selectionCount() > 0)
        static_cast<void>(m_scene.gizmoFrame(m_local, &why));
    return why;
}

QString ViewportController::gizmoDragPart() const
{
    return m_drag ? partName(m_drag->part) : QString();
}

QString ViewportController::gizmoPartAt(double x, double y) const
{
    const auto frame = currentFrame();
    if (!frame)
        return {};
    return partName(viewport::gizmoHit(viewport::gizmoStrokes(m_tool, *frame, projection()), x, y));
}

bool ViewportController::beginGizmoDrag(double x, double y)
{
    if (m_drag)
        return true;
    const auto frame = currentFrame();
    if (!frame)
        return false;
    const viewport::ViewProjection view = projection();
    const GizmoPart part = viewport::gizmoHit(viewport::gizmoStrokes(m_tool, *frame, view), x, y);
    if (part == GizmoPart::None)
        return false;
    auto drag = viewport::beginGizmoDrag(m_tool, part, *frame, view, x, y);
    if (!drag)
        return false;
    const QString started = m_scene.beginTransform();
    if (!m_scene.transforming()) {
        setReadout({}, started);
        return false;
    }
    m_drag = std::move(drag);
    setReadout({}, started);
    emit gizmoDraggingChanged();
    emit gizmoChanged();
    return true;
}

void ViewportController::dragGizmo(double x, double y, bool snap)
{
    if (!m_drag)
        return;
    viewport::GizmoSnap s = m_snapSteps;
    s.enabled = snap;
    const viewport::GizmoDelta d = viewport::gizmoDragDelta(*m_drag, projection(), x, y, s);
    const QString problem = m_scene.updateTransform(m_tool, d);

    QString readout;
    const QString space = m_local ? tr(" (local)") : QString();
    switch (m_tool) {
    case GizmoTool::Move: {
        // In AE's comp axes and pixels.
        const Vec3 ae = math::rafOffsetToAe(m_scene.scene().settings().compFrame(), d.translation);
        readout = tr("X %1  Y %2  Z %3 px").arg(signedNumber(ae.x), signedNumber(ae.y), signedNumber(ae.z));
        break;
    }
    case GizmoTool::Rotate: {
        const QString axis = gizmoDragPart().toUpper();
        readout = tr("%1\u00b0 about %2%3").arg(signedNumber(d.degrees), axis, space);
        break;
    }
    case GizmoTool::Scale: {
        const double f = m_drag->part == GizmoPart::Center ? d.scale.x
                         : m_drag->part == GizmoPart::AxisX ? d.scale.x
                         : m_drag->part == GizmoPart::AxisY ? d.scale.y
                                                            : d.scale.z;
        const QString which = m_drag->part == GizmoPart::Center ? tr("Scale") : tr("Scale %1").arg(gizmoDragPart().toUpper());
        readout = tr("%1 \u00d7%2").arg(which, QString::number(f, 'f', 2));
        break;
    }
    }
    setReadout(readout, problem);
    emit gizmoChanged();
}

void ViewportController::endGizmoDrag()
{
    if (!m_drag)
        return;
    m_drag.reset();
    m_scene.endTransform();
    setReadout({}, {});
    emit gizmoDraggingChanged();
    emit gizmoChanged();
}

void ViewportController::cancelGizmoDrag()
{
    if (!m_drag)
        return;
    m_drag.reset();
    m_scene.cancelTransform();
    setReadout({}, {});
    emit gizmoDraggingChanged();
    emit gizmoChanged();
}

void ViewportController::setReadout(const QString &readout, const QString &problem)
{
    if (readout == m_readout && problem == m_problem)
        return;
    m_readout = readout;
    m_problem = problem;
    emit gizmoReadoutChanged();
}

} // namespace raf3d::ui

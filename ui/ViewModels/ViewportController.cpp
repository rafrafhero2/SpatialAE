#include "ViewportController.h"

#include "Math/AeCoordinates.h"
#include "SceneViewModel.h"
#include "Selection/ScenePicking.h"

#include <QtCore/QHash>
#include <QtCore/QPointF>

#include <algorithm>
#include <cmath>

namespace raf3d::ui {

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
    if (!m_lookingThrough.isEmpty())
        m_lookingThrough.clear();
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
    leaveLookThrough();
    leavePresetProjection();
    m_view.orbit(dx, dy);
    emit viewChanged();
}

void ViewportController::pan(double dx, double dy)
{
    leaveLookThrough();
    m_view.pan(dx, dy, m_height);
    emit viewChanged();
}

void ViewportController::dolly(double steps)
{
    leaveLookThrough();
    m_view.dolly(steps);
    emit viewChanged();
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
    leaveLookThrough();
    m_view.frame(min, max, aspect());
    emit viewChanged();
}

bool ViewportController::lookThroughCamera()
{
    const scene::ObjectId camera = m_scene.cameraToLookThrough();
    const auto pose = viewport::cameraViewPose(m_scene.scene(), camera, aspect());
    if (!pose)
        return false;
    const auto *data = std::get_if<scene::CameraData>(&m_scene.scene().object(camera)->data);
    m_orthoFromPreset = false;
    m_view.setOrthographic(false);
    m_fitZoom = data->zoom;
    m_view.setPose(*pose, data->zoom);
    m_lookingThrough = m_scene.scene().object(camera)->name;
    emit viewChanged();
    return true;
}

void ViewportController::sceneReplaced(bool keepView)
{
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

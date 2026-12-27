#include "FocusTools.h"

#include "CameraControls/FocusDrawing.h"
#include "SceneViewModel.h"
#include "Selection/ScenePicking.h"
#include "Sync/AeSceneImport.h"
#include "Sync/AeTimeSampling.h"

#include <QtCore/QLoggingCategory>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <utility>

namespace spatialae::ui {

Q_LOGGING_CATEGORY(lcFocus, "spatialae.focus")

using anim::Keyframe;
using math::Vec3;
using scene::ObjectId;
using scene::SceneObject;

namespace {

QString px(double v)
{
    return QStringLiteral("%1 px").arg(v, 0, 'f', 1);
}

camera::RigPose poseOf(const viewport::ViewPose &view, double zoom)
{
    camera::RigPose p;
    p.position = view.position;
    p.rotation = view.rotation;
    p.zoom = zoom;
    return p;
}

} // namespace

FocusTools::FocusTools(SceneViewModel &scene, QObject *parent) : QObject(parent), m_scene(scene)
{
    connect(&scene, &SceneViewModel::sceneChanged, this, &FocusTools::refresh);
    connect(&scene, &SceneViewModel::timeChanged, this, &FocusTools::refresh);
    connect(&scene, &SceneViewModel::selectedItemsChanged, this, &FocusTools::refresh);
    connect(scene.view()->rigs(), &CameraRigs::rigsChanged, this, &FocusTools::refresh);
    connect(scene.view()->rigs(), &CameraRigs::rigChanged, this, &FocusTools::refresh);
    connect(scene.view(), &ViewportController::viewChanged, this, [this] {
        // Which camera is looked through decides the target; the rest of a
        // view change only moves the shader and the label.
        const QString key = m_scene.view()->camera();
        if (std::exchange(m_viewCamera, key) != key || !m_scene.view()->activeRig().isEmpty())
            refresh();
        else
            refreshView();
    });
    connect(scene.view(), &ViewportController::aspectChanged, this, &FocusTools::refreshView);
    connect(scene.view()->rigs(), &CameraRigs::depthOfFieldSwitchedOn, this, [this](const QString &id) {
        m_aids[aidsKey(QStringLiteral("rig:") + id)].plane = true;
        refresh();
    });
    connect(&scene, &SceneViewModel::depthOfFieldSwitchedOn, this, [this](qint64 layer) {
        m_aids[aidsKey(QStringLiteral("ae:%1").arg(layer))].plane = true;
        refresh();
    });
    refresh();
}

// --- Viewport aids -------------------------------------------------------------------

QString FocusTools::aidsKey(const QString &camera) const
{
    return QStringLiteral("%1#%2/%3").arg(m_scene.projectPath()).arg(m_scene.scene().settings().hostCompId).arg(camera);
}

QString FocusTools::targetKey() const
{
    if (!m_target)
        return {};
    return aidsKey(m_target->rigId.isEmpty() ? QStringLiteral("ae:%1").arg(m_target->layerId)
                                             : QStringLiteral("rig:") + m_target->rigId);
}

void FocusTools::setAid(bool Aids::*aid, bool on)
{
    if (!m_target || m_shown.*aid == on)
        return; // without a camera there is nothing to show
    m_aids[targetKey()].*aid = on;
    refresh();
}

QString FocusTools::tell(const QString &text, bool problem)
{
    if (m_message != text || m_problem != problem) {
        m_message = text;
        m_problem = problem;
        emit messageChanged();
    }
    if (!text.isEmpty())
        qCInfo(lcFocus).noquote() << text;
    return problem ? text : QString();
}

QString FocusTools::noDepthOfFieldNote() const
{
    return m_target && !m_target->depthOfField
               ? tr(" Depth of Field is off: After Effects renders every depth sharp until it is on.")
               : QString();
}

// --- The camera ---------------------------------------------------------------------

std::optional<FocusTools::Target> FocusTools::findTarget() const
{
    if (!m_scene.hasScene())
        return std::nullopt;
    const CameraRigs &rigs = *m_scene.view()->rigs();
    const auto rigTarget = [&](const QString &id) -> std::optional<Target> {
        const camera::CameraRig *stored = rigs.find(id);
        const std::optional<camera::CameraRig> rig = rigs.rigNow(id);
        if (!stored || !rig)
            return std::nullopt;
        Target t;
        t.rigId = id;
        t.name = rig->name;
        t.lookedThrough = m_scene.view()->activeRig() == id;
        t.depthOfField = rig->depthOfField;
        t.pose = rigs.shownPose(*stored);
        // Rigs have no Blur Level: a commit leaves After Effects' own, 100 %
        // for a new camera.
        t.lens = {t.pose.zoom, rig->focusDistance, rig->aperture, 100.0};
        return t;
    };
    const auto cameraTarget = [&](ObjectId id) -> std::optional<Target> {
        const SceneObject *o = m_scene.scene().object(id);
        const scene::CameraData *c = o ? o->camera() : nullptr;
        const auto view = c ? viewport::cameraViewPose(m_scene.scene(), id, 1.0) : std::nullopt;
        if (!view)
            return std::nullopt;
        // A camera a rig's commit made is shown and edited as the rig.
        if (m_scene.hiddenObjects().contains(id)) {
            const QString rig = m_scene.rigOfObject(static_cast<qint64>(id.value));
            return rig.isEmpty() ? std::nullopt : rigTarget(rig);
        }
        Target t;
        t.object = id;
        t.layerId = o->sync.hostLayerId;
        t.name = o->name;
        t.lookedThrough = m_scene.view()->camera() == QStringLiteral("ae:%1").arg(t.layerId);
        t.depthOfField = c->depthOfField.enabled;
        t.pose = poseOf(*view, c->zoom);
        t.lens = {c->zoom, c->depthOfField.focusDistance, c->depthOfField.aperture, c->depthOfField.blurLevel};
        return t;
    };

    const QString looking = m_scene.view()->camera();
    if (looking.startsWith(QLatin1String("rig:")))
        if (auto t = rigTarget(looking.mid(4)))
            return t;
    if (looking.startsWith(QLatin1String("ae:")))
        if (auto t = cameraTarget(m_scene.objectForLayer(looking.mid(3).toLongLong())))
            return t;
    if (!rigs.selectedRig().isEmpty())
        if (auto t = rigTarget(rigs.selectedRig()))
            return t;
    if (auto t = cameraTarget(m_scene.cameraToLookThrough())) // selected, else active
        return t;
    const QSet<QString> ids = rigs.rigIds();
    return ids.size() == 1 ? rigTarget(*ids.begin()) : std::nullopt;
}

void FocusTools::refresh()
{
    m_target = findTarget();
    const Aids aids = m_aids.value(targetKey());
    const bool aidsDiffer = std::exchange(m_shown, aids) != aids;
    QVariantMap s;
    const auto put = [&](const char *key, const QVariant &v) { s.insert(QLatin1String(key), v); };
    put("available", m_target.has_value());
    if (!m_target) {
        put("why", !m_scene.hasScene() ? tr("No composition")
                                       : tr("No camera to focus: select or look through a camera or a rig."));
    } else {
        const Target &t = *m_target;
        const bool rig = !t.rigId.isEmpty();
        const camera::SharpRange range = camera::sharpRange(t.lens);
        bool keyed = false;
        if (rig) {
            keyed = !m_scene.view()->rigs()->rigKeys(t.rigId, QStringLiteral("focusDistance")).isEmpty();
        } else {
            keyed = !m_scene.editSession().keyframes({t.layerId, sync::AeEditProperty::FocusDistance, -1}).isEmpty();
        }
        put("kind", rig ? QStringLiteral("rig") : QStringLiteral("ae"));
        put("name", t.name);
        put("lookedThrough", t.lookedThrough);
        put("depthOfField", t.depthOfField);
        put("focusDistance", t.lens.focusDistance);
        put("aperture", t.lens.aperture);
        put("blurLevel", t.lens.blurLevel);
        put("blurLevelEditable", !rig);
        put("keyed", keyed);
        put("sharpNear", range.nearDepth);
        put("sharpFar", range.farDepth);
        put("sharpToInfinity", range.farInfinite);
        put("farBlur", camera::farBlur(t.lens));
    }

    const auto end = [&](const std::optional<Subject> &subject) {
        QVariantMap m;
        m.insert(QStringLiteral("set"), subject.has_value());
        m.insert(QStringLiteral("label"), subject ? subject->name : tr("Current focus"));
        const std::optional<double> d = subject ? depthNow(*subject)
                                        : m_target ? std::optional(m_target->lens.focusDistance)
                                                   : std::nullopt;
        m.insert(QStringLiteral("distance"), d.value_or(0.0));
        return m;
    };
    const QVariantMap from = end(m_from), to = end(m_to);
    if (s != m_state || from != m_rackFrom || to != m_rackTo) {
        m_state = s;
        m_rackFrom = from;
        m_rackTo = to;
        emit changed();
    }

    viewport::VertexList lines, fills;
    if (planeVisible() && m_target)
        viewport::drawFocus(lines, fills, m_target->pose, m_scene.scene().settings().compFrame(), m_target->lens,
                            m_target->depthOfField);
    if (lines.data != m_lines.data || fills.data != m_fills.data) {
        m_lines = std::move(lines);
        m_fills = std::move(fills);
        emit drawingChanged();
    }
    refreshView();
    if (aidsDiffer)
        emit aidsChanged();
}

void FocusTools::refreshView()
{
    QVariantMap e, l;
    l.insert(QStringLiteral("visible"), false);
    e.insert(QStringLiteral("valid"), m_target.has_value());
    if (m_target) {
        const ViewportController &view = *m_scene.view();
        const viewport::ViewProjection projection = view.projection();
        const viewport::ViewPose &pose = projection.pose();
        const Vec3 forward = m_target->pose.rotation.rotate(Vec3{0, 0, -1});
        const Vec3 axis = pose.rotation.conjugated().rotate(forward);
        const double half = view.orthographic() ? view.orthoMagnification() : 0.0;
        e.insert(QStringLiteral("axis"),
                 QVector3D(static_cast<float>(axis.x), static_cast<float>(axis.y), static_cast<float>(axis.z)));
        e.insert(QStringLiteral("offset"), (pose.position - m_target->pose.position).dot(forward));
        e.insert(QStringLiteral("focusDistance"), m_target->lens.focusDistance);
        e.insert(QStringLiteral("farBlur"), camera::farBlur(m_target->lens));
        e.insert(QStringLiteral("sharpBlur"), camera::kSharpBlurPixels);
        e.insert(QStringLiteral("orthographic"), view.orthographic() ? 1.0 : 0.0);
        e.insert(QStringLiteral("halfHeight"), view.orthographic()
                                                   ? (half > 0.0 ? projection.height() * 0.5 / half : 1.0)
                                                   : std::tan(pose.verticalFovDegrees * std::numbers::pi / 360.0));
        e.insert(QStringLiteral("aspect"), view.aspect());
        e.insert(QStringLiteral("clipNear"), view.clipNear());
        e.insert(QStringLiteral("clipFar"), view.clipFar());

        if (planeVisible()) {
            const auto plane = camera::frameAtDepth(m_target->pose, m_scene.scene().settings().compFrame(),
                                                    m_target->lens.focusDistance);
            if (const auto at = projection.project((plane[2] + plane[3]) * 0.5)) {
                QString text = tr("Focus %1").arg(px(m_target->lens.focusDistance));
                if (!m_target->depthOfField) {
                    text += tr("  \u00b7  Depth of Field off");
                } else {
                    const camera::SharpRange r = camera::sharpRange(m_target->lens);
                    text += r.farInfinite ? tr("  \u00b7  sharp from ~%1 (estimate)").arg(r.nearDepth, 0, 'f', 0)
                                          : tr("  \u00b7  sharp ~%1 to %2 (estimate)")
                                                .arg(r.nearDepth, 0, 'f', 0)
                                                .arg(r.farDepth, 0, 'f', 0);
                }
                l = {{QStringLiteral("visible"), true},
                     {QStringLiteral("text"), text},
                     {QStringLiteral("x"), at->x},
                     {QStringLiteral("y"), at->y}};
            }
        }
    }
    if (e != m_effect || l != m_label) {
        m_effect = e;
        m_label = l;
        emit effectChanged();
    }
}

void FocusTools::setPickMode(const QString &mode)
{
    const bool known = mode == QLatin1String("focus") || mode == QLatin1String("from") || mode == QLatin1String("to");
    const QString next = known && m_target ? mode : QString();
    if (known && !m_target)
        tell(m_state.value(QStringLiteral("why")).toString(), true);
    if (next == m_pickMode)
        return;
    m_pickMode = next;
    refresh(); // click to focus shows the plane
    emit pickModeChanged();
}

// --- Subjects -----------------------------------------------------------------------

std::optional<double> FocusTools::depthNow(const Subject &subject) const
{
    const auto world = m_scene.scene().worldMatrix(m_scene.objectForLayer(subject.layerId));
    if (!m_target || !world || !world->isFinite())
        return std::nullopt;
    return camera::depthOf(m_target->pose, world->mapPoint(subject.local));
}

std::optional<double> FocusTools::depthAt(const Target &target, const Subject &subject, double seconds,
                                          bool *asRead) const
{
    const CameraRigs &rigs = *m_scene.view()->rigs();
    const camera::CameraRig *rig = target.rigId.isEmpty() ? nullptr : rigs.find(target.rigId);
    const sync::NativeRig *native = target.rigId.isEmpty() ? nullptr : rigs.nativeRig(target.rigId);
    const qint64 cameraLayer = native ? native->cameraLayer() : target.layerId;

    // Only the layers that decide the answer, with their parents: this runs
    // for every frame of a followed range.
    sync::AeCompSnapshot part;
    {
        const sync::AeCompSnapshot &all = m_scene.unsampledSnapshot();
        QSet<qint64> wanted{subject.layerId};
        if (cameraLayer != 0)
            wanted.insert(cameraLayer);
        if (rig && rig->target.layerId != 0)
            wanted.insert(rig->target.layerId);
        for (bool grew = true; grew;) {
            grew = false;
            for (const sync::AeLayer &l : all.layers)
                if (wanted.contains(l.id) && l.parentId != 0 && !wanted.contains(l.parentId)) {
                    wanted.insert(l.parentId);
                    grew = true;
                }
        }
        part.comp = all.comp;
        for (const sync::AeLayer &l : all.layers)
            if (wanted.contains(l.id))
                part.layers << l;
    }
    const sync::AeTimeSample sample = sync::aeSnapshotAtTime(part, seconds);
    if (asRead && sample.expressionsNotEvaluated + sample.keysNotListed > 0)
        *asRead = true;
    const sync::AeImportResult at = sync::importAeComp(sample.snapshot);
    if (!at.ok())
        return std::nullopt;
    camera::RigPose pose;
    if (cameraLayer != 0) {
        const auto view = viewport::cameraViewPose(at.scene, at.objectForLayer.value(cameraLayer), 1.0);
        if (!view)
            return std::nullopt;
        pose = poseOf(*view, target.lens.zoom);
    } else if (rig) {
        const Vec3 aim = camera::resolveTarget(camera::rigAtTime(*rig, seconds).target, &at.scene).point;
        pose = camera::rigPoseAt(*rig, aim, seconds, rigs.pathContext());
    } else {
        return std::nullopt;
    }
    const auto world = at.scene.worldMatrix(at.objectForLayer.value(subject.layerId));
    if (!world || !world->isFinite())
        return std::nullopt;
    return camera::depthOf(pose, world->mapPoint(subject.local));
}

std::optional<FocusTools::Subject> FocusTools::selectedSubject(QString *why) const
{
    const ObjectId id(static_cast<quint64>(m_scene.selectedId()));
    const SceneObject *o = m_scene.scene().object(id);
    if (!o) {
        *why = tr("Select the layer that should be in focus first.");
        return std::nullopt;
    }
    if (m_target && id == m_target->object) {
        *why = tr("Select the layer that should be in focus: the camera itself is selected.");
        return std::nullopt;
    }
    return Subject{o->sync.hostLayerId, o->transform.pivot, o->name};
}

bool FocusTools::pickAt(double x, double y, bool meshHit, const QVector3D &meshPoint, double meshObject)
{
    const QString mode = m_pickMode;
    if (mode.isEmpty())
        return false;
    const viewport::ViewProjection view = m_scene.view()->projection();
    viewport::DrawOptions options = m_scene.drawOptions();
    // The models on show are hit on their surface, not on their box.
    options.hidden += options.shownModels;
    // The focused camera's own lines are never the subject.
    if (m_target && m_target->object.isValid())
        options.hidden.insert(m_target->object);
    viewport::PickHit hit = viewport::pickObjectAt(m_scene.scene(), view, x, y, options);
    const viewport::Ray ray = view.ray(x, y);
    const Vec3 direction = ray.direction.normalized();
    Vec3 point = ray.origin + direction * hit.distance;
    if (meshHit) {
        const Vec3 p{meshPoint.x(), meshPoint.y(), meshPoint.z()};
        const double distance = (p - ray.origin).dot(direction);
        if (distance > 0.0 && (!hit.id.isValid() || distance < hit.distance)) {
            hit.id = ObjectId(static_cast<quint64>(meshObject));
            point = p;
        }
    }
    const SceneObject *o = m_scene.scene().object(hit.id);
    const auto world = o ? m_scene.scene().worldMatrix(hit.id) : std::nullopt;
    math::Mat4 inverse;
    if (!o || !world || !world->invertAffine(inverse)) {
        tell(tr("Nothing to focus on there: click a layer or a model."), true);
        return false;
    }
    const Subject subject{o->sync.hostLayerId, inverse.mapPoint(point), o->name};
    if (mode == QLatin1String("focus"))
        return focusOn(subject).isEmpty();
    const bool ok = setRackEnd(mode, subject).isEmpty();
    if (ok)
        setPickMode({});
    return ok;
}

QString FocusTools::focusOn(const Subject &subject)
{
    if (!m_target)
        return tell(m_state.value(QStringLiteral("why")).toString(), true);
    const std::optional<double> depth = depthNow(subject);
    if (!depth || *depth < 1.0)
        return tell(tr("%1 is behind %2: a camera cannot focus there.").arg(subject.name, m_target->name), true);
    if (const QString why = setValue(QStringLiteral("focusDistance"), *depth); !why.isEmpty())
        return why;
    const bool keyed = m_state.value(QStringLiteral("keyed")).toBool();
    tell((keyed ? tr("%1 focuses on %2 at %3 (key at %4).")
                      .arg(m_target->name, subject.name, px(*depth), m_scene.timecodeAt(m_scene.time()))
                : tr("%1 focuses on %2 at %3.").arg(m_target->name, subject.name, px(*depth)))
             + noDepthOfFieldNote(),
         false);
    return {};
}

QString FocusTools::focusOnSelection()
{
    QString why;
    const auto subject = selectedSubject(&why);
    return subject ? focusOn(*subject) : tell(why, true);
}

QString FocusTools::setRackEnd(const QString &end, const Subject &subject)
{
    if (!m_target)
        return tell(m_state.value(QStringLiteral("why")).toString(), true);
    if (end == QLatin1String("from"))
        m_from = subject;
    else if (end == QLatin1String("to"))
        m_to = subject;
    else
        return tell(tr("unknown end \"%1\"").arg(end), true);
    refresh();
    tell({}, false);
    return {};
}

QString FocusTools::setRackEndToSelection(const QString &end)
{
    QString why;
    const auto subject = selectedSubject(&why);
    return subject ? setRackEnd(end, *subject) : tell(why, true);
}

void FocusTools::clearRackEnd(const QString &end)
{
    if (end == QLatin1String("from"))
        m_from.reset();
    else if (end == QLatin1String("to"))
        m_to.reset();
    refresh();
}

// --- Values -------------------------------------------------------------------------

QString FocusTools::setValue(const QString &name, const QVariant &value)
{
    if (!m_target)
        return tell(m_state.value(QStringLiteral("why")).toString(), true);
    static const QStringList kNames{QStringLiteral("focusDistance"), QStringLiteral("aperture"),
                                    QStringLiteral("blurLevel"), QStringLiteral("depthOfField")};
    if (!kNames.contains(name))
        return tell(tr("unknown focus value \"%1\"").arg(name), true);
    QString why;
    if (!m_target->rigId.isEmpty()) {
        why = name == QLatin1String("blurLevel")
                  ? tr("Rigs have no Blur Level: set it on the camera in After Effects.")
                  : m_scene.view()->rigs()->setRigValue(m_target->rigId, name, value);
    } else {
        const double v = name == QLatin1String("depthOfField") ? (value.toBool() ? 1.0 : 0.0) : value.toDouble();
        why = m_scene.setComponent(static_cast<qint64>(m_target->object.value), name, -1, 0, v);
    }
    return why.isEmpty() ? tell({}, false) : tell(why, true);
}

QString FocusTools::beginDrag(const QString &name)
{
    m_dragName.clear();
    if (!m_target)
        return tell(m_state.value(QStringLiteral("why")).toString(), true);
    if (m_target->rigId.isEmpty()) {
        const QString why = m_scene.beginScrub({static_cast<qint64>(m_target->object.value)}, name, -1, 0);
        return why.isEmpty() ? QString() : tell(why, true);
    }
    m_dragName = name;
    m_dragStart = m_state.value(name).toDouble();
    return {};
}

void FocusTools::dragBy(double delta)
{
    if (m_scene.scrubbing())
        m_scene.scrubBy(delta);
    else if (!m_dragName.isEmpty()) // changes in a row are one undo step
        setValue(m_dragName, m_dragStart + delta);
}

void FocusTools::endDrag(double delta)
{
    if (m_scene.scrubbing()) {
        if (const QString why = m_scene.endScrub(delta); !why.isEmpty())
            tell(why, true);
    } else {
        dragBy(delta);
    }
    m_dragName.clear();
}

void FocusTools::cancelDrag()
{
    if (m_scene.scrubbing())
        m_scene.cancelScrub();
    else
        dragBy(0.0);
    m_dragName.clear();
}

// --- Focus animation ----------------------------------------------------------------

QString FocusTools::writeKeys(const std::function<QString(QList<Keyframe> &, double)> &edit, const QString &what)
{
    const QString channel = m_target->rigId.isEmpty()
                                ? QStringLiteral("L|%1|focusDistance|-1").arg(m_target->layerId)
                                : QStringLiteral("R|%1|focusDistance").arg(m_target->rigId);
    const double sameTime = 0.5 * std::max(1e-6, m_scene.frameDuration());
    const QString why =
        m_scene.keys()->replaceKeys(channel, [&](QList<Keyframe> &keys) { return edit(keys, sameTime); }, what);
    refresh();
    return why;
}

QString FocusTools::createRack(double duration, const QString &ease, bool replace)
{
    if (!m_target)
        return tell(m_state.value(QStringLiteral("why")).toString(), true);
    if (!m_to)
        return tell(tr("Choose what the rack ends on first (To)."), true);
    const double frame = m_scene.frameDuration();
    if (!(frame > 0.0) || !std::isfinite(duration))
        return tell(tr("The composition's frame rate is not known."), true);
    const Target target = *m_target;
    const double start = m_scene.time();
    const double end = start + std::max(1.0, std::round(duration / frame)) * frame;
    if (end > m_scene.scene().settings().duration + frame * 0.5)
        return tell(tr("The rack would end after the composition: move the playhead or shorten it."), true);
    bool asRead = false;
    const std::optional<double> from = m_from ? depthAt(target, *m_from, start, &asRead)
                                              : std::optional(target.lens.focusDistance);
    const std::optional<double> to = depthAt(target, *m_to, end, &asRead);
    if (!from || *from < 1.0 || !to || *to < 1.0)
        return tell(tr("%1 is not in front of %2 at that time.")
                        .arg(!from || *from < 1.0 ? m_from->name : m_to->name, target.name),
                    true);
    const QString why = writeKeys(
        [&](QList<Keyframe> &keys, double sameTime) {
            return camera::rackFocus(keys, start, *from, end, *to, ease, replace, sameTime);
        },
        QStringLiteral("rack focus"));
    if (!why.isEmpty())
        return tell(why, true);
    tell(tr("Rack focus: %1 to %2, %3 to %4. Play to check the plane; Commit writes it to After Effects.")
                 .arg(px(*from), px(*to), m_scene.timecodeAt(start), m_scene.timecodeAt(end))
             + (asRead ? tr(" An expression is involved: its value at the read time was used.") : QString())
             + noDepthOfFieldNote(),
         false);
    return {};
}

QString FocusTools::followSelection(double duration, bool replace)
{
    if (!m_target)
        return tell(m_state.value(QStringLiteral("why")).toString(), true);
    QString why;
    const auto subject = selectedSubject(&why);
    if (!subject)
        return tell(why, true);
    const double frame = m_scene.frameDuration();
    if (!(frame > 0.0) || !std::isfinite(duration))
        return tell(tr("The composition's frame rate is not known."), true);
    const Target target = *m_target;
    const double start = m_scene.time();
    const int frames = std::max(1, static_cast<int>(std::lround(duration / frame)));
    if (start + frames * frame > m_scene.scene().settings().duration + frame * 0.5)
        return tell(tr("The range would end after the composition: move the playhead or shorten it."), true);
    bool asRead = false;
    QList<Keyframe> follow;
    follow.reserve(frames + 1);
    for (int i = 0; i <= frames; ++i) {
        const double t = start + i * frame;
        const std::optional<double> d = depthAt(target, *subject, t, &asRead);
        if (!d || *d < 1.0)
            return tell(tr("%1 is not in front of %2 at %3.").arg(subject->name, target.name, m_scene.timecodeAt(t)),
                        true);
        Keyframe k;
        k.time = t;
        k.value = anim::Value::scalar(*d);
        follow << k;
    }
    follow = camera::thinLinearKeys(follow, kFollowTolerance);
    why = writeKeys([&](QList<Keyframe> &keys, double sameTime) { return camera::followFocus(keys, follow, replace, sameTime); },
                    QStringLiteral("follow focus"));
    if (!why.isEmpty())
        return tell(why, true);
    tell(tr("%1 stays in focus from %2 to %3 (%n key(s)). The keys do not follow later changes: run it again after "
            "moving the camera or the layer.",
            "", static_cast<int>(follow.size()))
                 .arg(subject->name, m_scene.timecodeAt(start), m_scene.timecodeAt(start + frames * frame))
             + (asRead ? tr(" An expression is involved: its value at the read time was used.") : QString())
             + noDepthOfFieldNote(),
         false);
    return {};
}

} // namespace spatialae::ui

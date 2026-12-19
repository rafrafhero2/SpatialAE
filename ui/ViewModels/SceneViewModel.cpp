#include "SceneViewModel.h"

#include "AeCompReader.h"
#include "AeLink.h"
#include "Camera/CameraMath.h"
#include "SceneTreeModel.h"
#include "Selection/ScenePicking.h"
#include "ViewportController.h"

#include <QtCore/QJsonArray>
#include <QtCore/QJsonObject>
#include <QtCore/QLoggingCategory>

#include <algorithm>
#include <cmath>

Q_LOGGING_CATEGORY(lcScene, "raf3d.scene")

namespace raf3d::ui {

using math::Vec3;
using namespace raf3d::scene;
using sync::AeLayer;
using sync::AeProperty;

namespace {

// --- Formatting -----------------------------------------------------------------

QString number(double v, int decimals = 2)
{
    if (!std::isfinite(v))
        return QStringLiteral("?");
    QString s = QString::number(v, 'f', decimals);
    if (s.contains(QLatin1Char('.'))) {
        while (s.endsWith(QLatin1Char('0')))
            s.chop(1);
        if (s.endsWith(QLatin1Char('.')))
            s.chop(1);
    }
    if (s == QLatin1String("-0"))
        s = QStringLiteral("0");
    return s;
}

QString values(const QList<double> &v, int count, int decimals = 2)
{
    QStringList parts;
    for (int i = 0; i < std::min<int>(count, static_cast<int>(v.size())); ++i)
        parts << number(v[i], decimals);
    return parts.join(QStringLiteral(", "));
}

QString vec(const Vec3 &v)
{
    return QStringLiteral("%1, %2, %3").arg(number(v.x), number(v.y), number(v.z));
}

// AE-style timecode, H:MM:SS:FF (non-drop-frame), for `fps` frames a second.
QString timecode(double seconds, double fps)
{
    if (!(fps > 0.0) || !std::isfinite(seconds))
        return number(seconds, 3) + QStringLiteral(" s");
    const int base = std::max(1, static_cast<int>(std::lround(fps)));
    const qint64 totalFrames = std::llround(seconds * fps);
    const qint64 frames = std::abs(totalFrames);
    const qint64 f = frames % base;
    const qint64 s = (frames / base) % 60;
    const qint64 m = (frames / base / 60) % 60;
    const qint64 h = frames / base / 3600;
    return QStringLiteral("%1%2:%3:%4:%5")
        .arg(totalFrames < 0 ? QStringLiteral("-") : QString())
        .arg(h)
        .arg(m, 2, 10, QLatin1Char('0'))
        .arg(s, 2, 10, QLatin1Char('0'))
        .arg(f, 2, 10, QLatin1Char('0'));
}

QString colorHex(const QList<double> &rgb)
{
    if (rgb.size() < 3)
        return QStringLiteral("?");
    QString s = QStringLiteral("#");
    for (int i = 0; i < 3; ++i)
        s += QStringLiteral("%1").arg(std::clamp(static_cast<int>(std::lround(rgb[i] * 255.0)), 0, 255), 2, 16,
                                      QLatin1Char('0'));
    return s.toUpper();
}

QVariantMap row(const QString &label, const QString &value, const QStringList &badges = {},
                const QString &tone = {})
{
    return {{QStringLiteral("label"), label},
            {QStringLiteral("value"), value},
            {QStringLiteral("badges"), badges},
            {QStringLiteral("tone"), tone}};
}

QVariantMap section(const QString &title, const QVariantList &rows)
{
    return {{QStringLiteral("title"), title}, {QStringLiteral("rows"), rows}};
}

QStringList badgesFor(const AeProperty &p)
{
    QStringList b;
    if (p.keys > 0)
        b << (p.keys == 1 ? QStringLiteral("1 key") : QStringLiteral("%1 keys").arg(p.keys));
    if (p.hasExpression)
        b << (p.expressionEnabled ? QStringLiteral("expression") : QStringLiteral("expression off"));
    if (p.expressionTruncated)
        b << QStringLiteral("expression cut");
    if (p.separated)
        b << QStringLiteral("separated");
    return b;
}

// One AE property as a row (skipped when the layer has no such property).
void addProperty(QVariantList &rows, const QString &label, const AeProperty &p, int count, int decimals = 2,
                 const QString &unit = {})
{
    if (!p.present)
        return;
    QString text = p.value.isEmpty() ? QStringLiteral("(no value)") : values(p.value, count, decimals);
    if (!unit.isEmpty() && !p.value.isEmpty())
        text += unit;
    rows << row(label, text, badgesFor(p), p.animated() ? QStringLiteral("muted") : QString());
}

QString onOff(bool v)
{
    return v ? QStringLiteral("On") : QStringLiteral("Off");
}

} // namespace

// --- SceneViewModel --------------------------------------------------------------

SceneViewModel::SceneViewModel(ae::AeLink *link, StatusSink status, QObject *parent)
    : QObject(parent),
      m_link(link),
      m_status(std::move(status)),
      m_tree(std::make_unique<SceneTreeModel>())
{
    m_view = std::make_unique<ViewportController>(*this);
    m_tree->reset(&m_scene, {});
    m_compFrame = viewport::drawCompFrame(m_scene.settings());
    m_grid = viewport::drawGrid(m_scene.settings());
    if (m_link) {
        m_reader = std::make_unique<ae::AeCompReader>(m_link.data());
        connect(m_reader.get(), &ae::AeCompReader::finished, this, &SceneViewModel::onReadFinished);
        connect(m_reader.get(), &ae::AeCompReader::failed, this, &SceneViewModel::onReadFailed);
        connect(m_link.data(), &ae::AeLink::stateChanged, this, &SceneViewModel::onLinkState);
    }
    rebuildInspector();
}

SceneViewModel::~SceneViewModel() = default;

QString SceneViewModel::compName() const
{
    return m_hasScene ? m_scene.settings().name : QString();
}

QString SceneViewModel::compSummary() const
{
    if (!m_hasScene)
        return {};
    const SceneSettings &s = m_scene.settings();
    QString text = QStringLiteral("%1 \u00d7 %2").arg(s.width).arg(s.height);
    if (s.pixelAspect != 1.0)
        text += QStringLiteral(" (PAR %1)").arg(number(s.pixelAspect, 4));
    text += QStringLiteral(", %1 fps, %2").arg(number(s.frameRate, 3), timecode(s.duration, s.frameRate));
    return text;
}

int SceneViewModel::warningCount() const
{
    return static_cast<int>(std::count_if(m_issues.begin(), m_issues.end(), [](const sync::AeImportIssue &i) {
        return i.severity == sync::AeImportIssue::Severity::Warning;
    }));
}

bool SceneViewModel::reading() const
{
    return m_reader && m_reader->busy();
}

bool SceneViewModel::canRead() const
{
    return m_link && m_link->state() == ae::AeLink::State::Connected && !reading();
}

qint64 SceneViewModel::selectedId() const
{
    const QList<ObjectId> &sel = m_scene.selection();
    return sel.isEmpty() ? 0 : static_cast<qint64>(sel.last().value);
}

double SceneViewModel::defaultCameraDistance() const
{
    if (m_hasScene && m_snapshot.comp.defaultCameraDistance)
        return *m_snapshot.comp.defaultCameraDistance;
    // Only before a comp was read (the Bridge sends AE's own value): 2666.67 px
    // was measured for a 1920 wide comp; scaling with the width is an
    // approximation for the empty editor's initial view.
    const SceneSettings &s = m_scene.settings();
    return 2666.67 * s.width * s.pixelAspect / 1920.0;
}

void SceneViewModel::onLinkState()
{
    emit canReadChanged();
    if (!m_link || m_link->state() != ae::AeLink::State::Connected) {
        if (m_reader && m_reader->busy()) {
            m_reader->cancel();
            emit readingChanged();
            setReadStatus(QStringLiteral("Reading stopped: the connection to After Effects was lost"), true);
        }
        return;
    }
    // Read once per connection, so the editor shows the comp right away.
    if (m_autoReadConnection != m_link->connectionCount()) {
        m_autoReadConnection = m_link->connectionCount();
        readActiveComp();
    }
}

void SceneViewModel::readActiveComp()
{
    if (!m_reader || !m_link || m_link->state() != ae::AeLink::State::Connected) {
        setReadStatus(QStringLiteral("Not connected to After Effects"), true);
        return;
    }
    m_reader->read(0);
    emit readingChanged();
    emit canReadChanged();
    setReadStatus(QStringLiteral("Reading the active composition\u2026"), false);
}

void SceneViewModel::onReadFinished(const QJsonObject &data)
{
    emit readingChanged();
    emit canReadChanged();
    if (m_rawSink)
        m_rawSink(data);
    if (!loadAeComp(data))
        return;
    QString text = QStringLiteral("Read \u201c%1\u201d: %2 layers at %3 (After Effects %4 ms, total %5 ms)")
                       .arg(m_scene.settings().name)
                       .arg(m_snapshot.layers.size())
                       .arg(timecode(m_sampleTime, m_scene.settings().frameRate))
                       .arg(number(data.value(QStringLiteral("readMs")).toDouble(), 0))
                       .arg(number(data.value(QStringLiteral("elapsedMs")).toDouble(), 0));
    if (const int w = warningCount())
        text += QStringLiteral("; %1 warning%2").arg(w).arg(w == 1 ? QString() : QStringLiteral("s"));
    setReadStatus(text, false);
}

void SceneViewModel::onReadFailed(const QString &code, const QString &message)
{
    emit readingChanged();
    emit canReadChanged();
    QString text;
    if (code == QLatin1String("not_found"))
        text = message.isEmpty() ? QStringLiteral("No composition is active in After Effects") : message;
    else if (code == QLatin1String("host_busy"))
        text = QStringLiteral("After Effects is busy (%1); try again").arg(message);
    else
        text = QStringLiteral("Reading the composition failed (%1): %2").arg(code, message);
    // Keep showing the last scene; it is still a valid (older) snapshot.
    setReadStatus(text, true);
}

bool SceneViewModel::loadAeComp(const QJsonObject &data)
{
    sync::AeParseResult parsed = sync::parseAeComp(data);
    if (!parsed.snapshot) {
        qCWarning(lcScene, "comp data rejected: %s", qPrintable(parsed.error));
        setReadStatus(QStringLiteral("After Effects sent composition data RAF 3D cannot use: %1").arg(parsed.error),
                      true);
        return false;
    }
    sync::AeImportResult imported = sync::importAeComp(*parsed.snapshot);
    if (!imported.ok()) {
        qCWarning(lcScene, "comp import failed: %s", qPrintable(imported.error));
        setReadStatus(QStringLiteral("The composition could not be shown: %1").arg(imported.error), true);
        return false;
    }

    // Keep the view when the same comp is read again (refresh).
    const bool sameComp = m_hasScene && m_scene.settings().hostCompId == imported.scene.settings().hostCompId;
    const qint64 previousSelection = sameComp ? selectedId() : 0;
    qint64 reselectLayer = 0;
    if (previousSelection != 0)
        reselectLayer = m_scene.object(ObjectId(static_cast<quint64>(previousSelection)))->sync.hostLayerId;

    m_snapshot = std::move(*parsed.snapshot);
    m_scene = std::move(imported.scene);
    m_hasScene = true;
    m_layerIndex.clear();
    for (int i = 0; i < m_snapshot.layers.size(); ++i)
        m_layerIndex.insert(imported.objectForLayer.value(m_snapshot.layers[i].id), i);
    m_matrixChecks = std::move(imported.matrixChecks);
    m_issues = std::move(imported.issues);
    m_activeCamera = imported.activeCamera;
    m_sampleTime = imported.sampleTime;
    if (reselectLayer != 0 && imported.objectForLayer.contains(reselectLayer))
        m_scene.select({imported.objectForLayer.value(reselectLayer)});
    m_scene.takeChanges();

    QSet<ObjectId> warned;
    for (const sync::AeImportIssue &i : m_issues) {
        if (i.layerId != 0)
            warned.insert(imported.objectForLayer.value(i.layerId));
    }
    m_tree->reset(&m_scene, warned);
    m_compFrame = viewport::drawCompFrame(m_scene.settings());
    m_grid = viewport::drawGrid(m_scene.settings());
    rebuildDrawing();
    m_view->sceneReplaced(sameComp);
    qCInfo(lcScene, "showing comp \"%s\" (%lld): %d layers, %d matrices checked, %d differ",
           qPrintable(m_scene.settings().name), static_cast<long long>(m_scene.settings().hostCompId),
           static_cast<int>(m_snapshot.layers.size()), imported.matricesChecked, imported.matricesMismatched);
    for (const sync::AeImportIssue &i : m_issues)
        qCInfo(lcScene, "import note: %s", qPrintable(i.message));
    emit sceneChanged();
    emit selectionChanged();
    rebuildInspector();
    return true;
}

void SceneViewModel::setReadStatus(const QString &text, bool failed)
{
    m_readStatus = text;
    m_readFailed = failed;
    emit readStatusChanged();
    if (m_status)
        m_status(text);
}

void SceneViewModel::select(qint64 id)
{
    const QList<ObjectId> before = m_scene.selection();
    if (id == 0)
        m_scene.select({}, SelectionMode::Replace);
    else if (m_scene.select({ObjectId(static_cast<quint64>(id))}, SelectionMode::Replace) != SceneError::None)
        return;
    m_scene.takeChanges();
    const QList<ObjectId> after = m_scene.selection();
    if (before == after)
        return;
    m_tree->selectionChanged(QSet<ObjectId>(before.begin(), before.end()), QSet<ObjectId>(after.begin(), after.end()));
    rebuildDrawing();
    emit selectionChanged();
    rebuildInspector();
}

void SceneViewModel::pick(const QVector3D &rayOrigin, const QVector3D &rayPoint)
{
    const Vec3 o{rayOrigin.x(), rayOrigin.y(), rayOrigin.z()};
    const Vec3 p{rayPoint.x(), rayPoint.y(), rayPoint.z()};
    viewport::DrawOptions options;
    options.activeCamera = m_activeCamera;
    const viewport::PickHit hit = viewport::pickObject(m_scene, {o, p - o}, options);
    select(hit.id.isValid() ? static_cast<qint64>(hit.id.value) : 0);
}

void SceneViewModel::rebuildDrawing()
{
    viewport::DrawOptions options;
    const QList<ObjectId> &sel = m_scene.selection();
    options.selected = QSet<ObjectId>(sel.begin(), sel.end());
    options.activeCamera = m_activeCamera;
    m_drawing = viewport::drawScene(m_scene, options);
    emit drawingChanged();
}

bool SceneViewModel::selectionBounds(Vec3 *min, Vec3 *max) const
{
    viewport::DrawOptions options;
    const QList<ObjectId> &sel = m_scene.selection();
    bool any = false;
    Vec3 lo, hi;
    const auto include = [&](const Vec3 &p) {
        if (!any) {
            lo = hi = p;
            any = true;
            return;
        }
        lo = {std::min(lo.x, p.x), std::min(lo.y, p.y), std::min(lo.z, p.z)};
        hi = {std::max(hi.x, p.x), std::max(hi.y, p.y), std::max(hi.z, p.z)};
    };
    const QList<ObjectId> ids = sel.isEmpty() ? m_scene.depthFirstOrder() : sel;
    for (const ObjectId id : ids) {
        const SceneObject *o = m_scene.object(id);
        const auto world = m_scene.worldMatrix(id);
        if (!o || !world)
            continue;
        const viewport::ObjectShape shape = viewport::objectShape(m_scene, *o, options);
        include(world->translationPart());
        for (const Vec3 &p : shape.segments)
            include(world->mapPoint(p));
        if (shape.hasQuad)
            for (const Vec3 &p : shape.quad)
                include(world->mapPoint(p));
    }
    if (sel.isEmpty()) { // everything: include the comp frame
        const SceneSettings &s = m_scene.settings();
        include({-s.width * s.pixelAspect * 0.5, -s.height * 0.5, 0});
        include({s.width * s.pixelAspect * 0.5, s.height * 0.5, 0});
    }
    if (!any)
        return false;
    *min = lo;
    *max = hi;
    return true;
}

ObjectId SceneViewModel::cameraToLookThrough() const
{
    for (const ObjectId id : m_scene.selection()) {
        const SceneObject *o = m_scene.object(id);
        if (o && o->type == ObjectType::Camera)
            return id;
    }
    return m_activeCamera;
}

const AeLayer *SceneViewModel::layerFor(ObjectId id) const
{
    const auto it = m_layerIndex.constFind(id);
    return it == m_layerIndex.cend() ? nullptr : &m_snapshot.layers[*it];
}

// --- Inspector ------------------------------------------------------------------

void SceneViewModel::rebuildInspector()
{
    m_inspectorSections.clear();
    const SceneSettings &s = m_scene.settings();
    const double fps = s.frameRate;
    const ObjectId selected(static_cast<quint64>(selectedId()));
    const SceneObject *o = m_scene.object(selected);

    if (!m_hasScene) {
        m_inspectorTitle.clear();
        m_inspectorSubtitle.clear();
        emit inspectorChanged();
        return;
    }

    if (!o) {
        // The composition.
        const sync::AeComp &c = m_snapshot.comp;
        m_inspectorTitle = s.name;
        m_inspectorSubtitle = QStringLiteral("Composition, read at %1").arg(timecode(m_sampleTime, fps));
        QVariantList comp;
        comp << row(QStringLiteral("Size"), QStringLiteral("%1 \u00d7 %2 px").arg(s.width).arg(s.height));
        comp << row(QStringLiteral("Pixel aspect"),
                    s.pixelAspect == 1.0 ? QStringLiteral("1 (square)") : number(s.pixelAspect, 4));
        comp << row(QStringLiteral("Frame rate"), number(fps, 3) + QStringLiteral(" fps"));
        comp << row(QStringLiteral("Duration"), timecode(s.duration, fps));
        comp << row(QStringLiteral("Start"), timecode(c.displayStartTime, fps));
        comp << row(QStringLiteral("Current time"), timecode(m_sampleTime, fps), {},
                    QStringLiteral("muted"));
        comp << row(QStringLiteral("Layers"), QString::number(m_snapshot.layers.size()));
        const QJsonArray bg = c.record.value(QStringLiteral("backgroundColor")).toArray();
        if (bg.size() >= 3)
            comp << row(QStringLiteral("Background"),
                        colorHex({bg[0].toDouble(), bg[1].toDouble(), bg[2].toDouble()}));
        comp << row(QStringLiteral("AE item id"), QString::number(c.id), {}, QStringLiteral("muted"));
        m_inspectorSections << section(QStringLiteral("Composition"), comp);

        QVariantList cam;
        if (const SceneObject *active = m_scene.object(m_activeCamera)) {
            const auto *d = std::get_if<CameraData>(&active->data);
            cam << row(QStringLiteral("Active camera"), active->name,
                       {QStringLiteral("derived")});
            if (d) {
                cam << row(QStringLiteral("Zoom"), number(d->zoom) + QStringLiteral(" px"));
                cam << row(QStringLiteral("Angle of view"),
                           number(camera::zoomToHorizontalFovDegrees(d->zoom, s.compFrame())) +
                               QStringLiteral("\u00b0"));
            }
        } else {
            cam << row(QStringLiteral("Active camera"), QStringLiteral("None: AE's default camera"));
        }
        cam << row(QStringLiteral("Default zoom"), number(defaultCameraDistance()) + QStringLiteral(" px"), {},
                   QStringLiteral("muted"));
        m_inspectorSections << section(QStringLiteral("Camera"), cam);

        QVariantList check;
        int checked = 0, mismatched = 0;
        for (const sync::AeMatrixCheck &m : m_matrixChecks) {
            checked += m.checked ? 1 : 0;
            mismatched += m.checked && !m.matches ? 1 : 0;
        }
        check << row(QStringLiteral("Placement"),
                     mismatched == 0 ? QStringLiteral("%1 of %1 layers match AE").arg(checked)
                                     : QStringLiteral("%1 of %2 layers differ from AE").arg(mismatched).arg(checked),
                     {}, mismatched == 0 ? QStringLiteral("good") : QStringLiteral("warning"));
        m_inspectorSections << section(QStringLiteral("Accuracy"), check);

        QVariantList notes;
        for (const sync::AeImportIssue &i : m_issues) {
            notes << row(QString(), i.message, {},
                         i.severity == sync::AeImportIssue::Severity::Warning ? QStringLiteral("warning")
                                                                               : QStringLiteral("muted"));
        }
        if (!notes.isEmpty())
            m_inspectorSections << section(QStringLiteral("Notes"), notes);
        emit inspectorChanged();
        return;
    }

    const AeLayer *l = layerFor(o->id);
    m_inspectorTitle = o->name;
    QString kind;
    switch (o->type) {
    case ObjectType::Camera: {
        const auto *d = std::get_if<CameraData>(&o->data);
        kind = d && d->twoNode ? QStringLiteral("Camera, two-node") : QStringLiteral("Camera, one-node");
        break;
    }
    case ObjectType::Light: {
        const auto *d = std::get_if<LightData>(&o->data);
        kind = QStringLiteral("%1 light").arg(d ? lightTypeName(d->type) : QString());
        kind[0] = kind[0].toUpper();
        break;
    }
    case ObjectType::Null: kind = QStringLiteral("Null"); break;
    case ObjectType::Model: kind = QStringLiteral("3D model"); break;
    case ObjectType::Layer: kind = o->is3D ? QStringLiteral("3D layer") : QStringLiteral("2D layer"); break;
    }
    m_inspectorSubtitle = l ? QStringLiteral("Layer %1, %2").arg(l->index + 1).arg(kind) : kind;
    if (!l) {
        emit inspectorChanged();
        return;
    }
    const bool cameraOrLight = l->isCamera() || l->isLight();
    const bool flat = !l->is3D && !cameraOrLight;

    QVariantList layer;
    layer << row(QStringLiteral("AE layer"), QStringLiteral("%1 (id %2)").arg(l->index + 1).arg(l->id));
    if (!l->name.isEmpty() && !l->sourceName.isEmpty() && l->name != l->sourceName)
        layer << row(QStringLiteral("Source name"), l->sourceName, {}, QStringLiteral("muted"));
    QString parent = QStringLiteral("None");
    if (l->parentId != 0) {
        for (const AeLayer &p : m_snapshot.layers) {
            if (p.id == l->parentId)
                parent = QStringLiteral("%1 (%2)").arg(p.displayName()).arg(p.index + 1);
        }
    }
    layer << row(QStringLiteral("Parent"), parent);
    layer << row(QStringLiteral("Video"), onOff(l->videoActive));
    layer << row(QStringLiteral("Locked"), l->locked ? QStringLiteral("Yes") : QStringLiteral("No"));
    if (!cameraOrLight)
        layer << row(QStringLiteral("3D layer"), l->is3D ? QStringLiteral("Yes") : QStringLiteral("No"));
    QStringList flagBadges;
    for (const char *f : {"null", "adjustment", "guide", "shy", "solo", "autoOrientAlongPath", "lookAtCamera",
                          "timeRemapping", "motionBlur", "environment"}) {
        if (l->flags.contains(QLatin1String(f)))
            flagBadges << QString::fromLatin1(f);
    }
    if (!flagBadges.isEmpty())
        layer << row(QStringLiteral("Switches"), QString(), flagBadges);
    layer << row(QStringLiteral("In / out"), QStringLiteral("%1 \u2192 %2")
                                                 .arg(timecode(l->inPoint, fps), timecode(l->inPoint + l->duration, fps)));
    if (l->source) {
        QString src = l->source->name;
        if (l->source->width > 0)
            src += QStringLiteral(" (%1 \u00d7 %2)").arg(l->source->width).arg(l->source->height);
        layer << row(QStringLiteral("Source"), src,
                     l->source->missing ? QStringList{QStringLiteral("missing")} : QStringList{l->source->kind});
    }
    m_inspectorSections << section(QStringLiteral("Layer"), layer);

    QVariantList t;
    const int n = flat ? 2 : 3;
    addProperty(t, cameraOrLight ? QStringLiteral("Point of Interest") : QStringLiteral("Anchor Point"),
                l->anchorPoint, cameraOrLight ? 3 : n);
    addProperty(t, QStringLiteral("Position"), l->position, n);
    if (!cameraOrLight)
        addProperty(t, QStringLiteral("Scale"), l->scale, n, 2, QStringLiteral(" %"));
    if (!flat) {
        addProperty(t, QStringLiteral("Orientation"), l->orientation, 3, 2, QStringLiteral("\u00b0"));
        addProperty(t, QStringLiteral("X Rotation"), l->rotationX, 1, 2, QStringLiteral("\u00b0"));
        addProperty(t, QStringLiteral("Y Rotation"), l->rotationY, 1, 2, QStringLiteral("\u00b0"));
        addProperty(t, QStringLiteral("Z Rotation"), l->rotationZ, 1, 2, QStringLiteral("\u00b0"));
    } else {
        addProperty(t, QStringLiteral("Rotation"), l->rotationZ, 1, 2, QStringLiteral("\u00b0"));
    }
    if (!cameraOrLight)
        addProperty(t, QStringLiteral("Opacity"), l->opacity, 1, 1, QStringLiteral(" %"));
    m_inspectorSections << section(QStringLiteral("Transform at %1").arg(timecode(m_sampleTime, fps)), t);

    if (l->isCamera()) {
        QVariantList c;
        c << row(QStringLiteral("Type"), l->lookAtPointOfInterest ? QStringLiteral("Two-node") : QStringLiteral("One-node"),
                 l->cameraType == QLatin1String("orthographic") ? QStringList{QStringLiteral("orthographic")}
                                                                 : QStringList{});
        addProperty(c, QStringLiteral("Zoom"), l->zoom, 1, 2, QStringLiteral(" px"));
        if (const auto *d = std::get_if<CameraData>(&o->data))
            c << row(QStringLiteral("Angle of view"),
                     number(camera::zoomToHorizontalFovDegrees(d->zoom, s.compFrame())) + QStringLiteral("\u00b0"));
        if (l->depthOfField.present)
            c << row(QStringLiteral("Depth of field"), onOff(l->depthOfField.scalar() > 0.5),
                     badgesFor(l->depthOfField));
        addProperty(c, QStringLiteral("Focus distance"), l->focusDistance, 1, 2, QStringLiteral(" px"));
        addProperty(c, QStringLiteral("Aperture"), l->aperture, 1, 2, QStringLiteral(" px"));
        addProperty(c, QStringLiteral("Blur level"), l->blurLevel, 1, 1, QStringLiteral(" %"));
        c << row(QStringLiteral("Active"), o->id == m_activeCamera ? QStringLiteral("Yes (renders the comp)")
                                                                   : QStringLiteral("No"),
                 o->id == m_activeCamera ? QStringList{QStringLiteral("derived")} : QStringList{});
        m_inspectorSections << section(QStringLiteral("Camera"), c);
    } else if (l->isLight()) {
        QVariantList c;
        c << row(QStringLiteral("Type"), l->lightType);
        addProperty(c, QStringLiteral("Intensity"), l->intensity, 1, 1, QStringLiteral(" %"));
        if (l->color.present)
            c << row(QStringLiteral("Color"), colorHex(l->color.value), badgesFor(l->color));
        addProperty(c, QStringLiteral("Cone angle"), l->coneAngle, 1, 1, QStringLiteral("\u00b0"));
        addProperty(c, QStringLiteral("Cone feather"), l->coneFeather, 1, 1, QStringLiteral(" %"));
        if (l->castsShadows.present)
            c << row(QStringLiteral("Casts shadows"), onOff(l->castsShadows.scalar() > 0.5));
        m_inspectorSections << section(QStringLiteral("Light"), c);
    }

    QVariantList raf;
    if (const auto world = m_scene.worldMatrix(o->id))
        raf << row(QStringLiteral("World position"), vec(world->translationPart()), {}, QStringLiteral("muted"));
    const sync::AeMatrixCheck check = m_matrixChecks.value(o->id);
    if (check.checked) {
        raf << row(QStringLiteral("Placement"),
                   check.matches ? QStringLiteral("Matches AE")
                                 : QStringLiteral("Off by up to %1 px").arg(number(check.positionError, 3)),
                   {}, check.matches ? QStringLiteral("good") : QStringLiteral("warning"));
        if (!check.matches && !check.likelyCause.isEmpty())
            raf << row(QStringLiteral("Likely cause"), check.likelyCause, {}, QStringLiteral("warning"));
    } else {
        raf << row(QStringLiteral("Placement"), QStringLiteral("Not checked (AE sent no matrix)"), {},
                   QStringLiteral("muted"));
    }
    if (flat && o->visible)
        raf << row(QStringLiteral("Viewport"),
                   QStringLiteral("Drawn on the comp plane: AE composites 2D layers flat over the 3D scene"), {},
                   QStringLiteral("muted"));
    else if (!o->visible)
        raf << row(QStringLiteral("Viewport"), QStringLiteral("Not drawn: video switch is off"), {},
                   QStringLiteral("muted"));
    m_inspectorSections << section(QStringLiteral("RAF 3D"), raf);

    // What AE reported that RAF 3D does not model yet: kept, listed here.
    QVariantList kept;
    const QJsonObject &rec = o->sync.preservedHostData;
    const int effects = rec.value(QStringLiteral("effectCount")).toInt();
    const int masks = rec.value(QStringLiteral("maskCount")).toInt();
    if (effects > 0)
        kept << row(QStringLiteral("Effects"), QString::number(effects), {}, QStringLiteral("muted"));
    if (masks > 0)
        kept << row(QStringLiteral("Masks"), QString::number(masks), {}, QStringLiteral("muted"));
    const QJsonObject transfer = rec.value(QStringLiteral("transferMode")).toObject();
    if (!transfer.isEmpty())
        kept << row(QStringLiteral("Blending mode"), QStringLiteral("AE code %1").arg(transfer.value(QStringLiteral("mode")).toInt()), {},
                    QStringLiteral("muted"));
    kept << row(QStringLiteral("AE record"), QStringLiteral("%1 fields kept unchanged").arg(rec.size()), {},
                QStringLiteral("muted"));
    m_inspectorSections << section(QStringLiteral("Preserved from AE"), kept);

    QVariantList notes;
    for (const sync::AeImportIssue &i : m_issues) {
        if (i.layerId == l->id)
            notes << row(QString(), i.message, {},
                         i.severity == sync::AeImportIssue::Severity::Warning ? QStringLiteral("warning")
                                                                               : QStringLiteral("muted"));
    }
    if (!notes.isEmpty())
        m_inspectorSections << section(QStringLiteral("Notes"), notes);
    emit inspectorChanged();
}

} // namespace raf3d::ui

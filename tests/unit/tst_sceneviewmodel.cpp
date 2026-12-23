// The scene view model's data for the editor UI: the timeline (layer spans
// and keyframes as read, pending edits marked), project information,
// timecodes, and the Scene panel / Inspector edits (rename, switches,
// reorder, parenting, camera and light options, several layers at once),
// and camera rigs, switching and bookmarks, which never touch the scene.
// No QML and no After Effects connection.
#include "SceneViewModel.h"
#include "ViewportController.h"
#include "Math/AeCoordinates.h"
#include "CameraRigs.h"
#include "Camera/CameraSetup.h"

#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QJsonArray>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtCore/QTemporaryDir>
#include <QtTest/QSignalSpy>
#include <QtTest/QTest>

#include <algorithm>

using spatialae::ui::SceneViewModel;
using spatialae::ui::CameraRigs;
using spatialae::ui::KeyframeEditor;
using spatialae::ui::ViewportController;

namespace {

constexpr qint64 kCardB = 34;   // separated Position, 2 keys on X
constexpr qint64 kWiggler = 30; // Position expression
constexpr qint64 kFlyer = 28;   // 2 Position keys
constexpr qint64 kCameraOne = 41;
constexpr qint64 kKeyLight = 40;
constexpr qint64 kCardAChild = 38;
constexpr qint64 kCardA = 36;
constexpr qint64 kRig = 32;
constexpr qint64 kBackground = 16; // locked in AE

QJsonObject key(qint64 value, qint64 scale, const QJsonValue &v)
{
    return {{QStringLiteral("t"), QJsonArray{value, scale}},
            {QStringLiteral("time"), static_cast<double>(value) / static_cast<double>(scale)},
            {QStringLiteral("value"), v},
            {QStringLiteral("in"), QStringLiteral("linear")},
            {QStringLiteral("out"), QStringLiteral("linear")},
            {QStringLiteral("inEase"), QJsonArray{QJsonObject{{QStringLiteral("speed"), 0.0},
                                                             {QStringLiteral("influence"), 16.666667}}}},
            {QStringLiteral("outEase"), QJsonArray{QJsonObject{{QStringLiteral("speed"), 0.0},
                                                              {QStringLiteral("influence"), 16.666667}}}},
            {QStringLiteral("flags"), QJsonArray{}}};
}

QJsonObject capture()
{
    QFile file(QString::fromUtf8(SPATIALAE_AE_COMPS_DIR) + QStringLiteral("/live-ae26.3-read-test-hd.json"));
    if (!file.open(QIODevice::ReadOnly))
        qFatal("cannot open the HD capture");
    return QJsonDocument::fromJson(file.readAll()).object();
}

// The capture with keyframe lists (it predates them) and a project.
QJsonObject withKeyframes()
{
    QJsonObject json = capture();
    QJsonObject comp = json.value(QStringLiteral("comp")).toObject();
    comp.insert(QStringLiteral("frameDurationExact"), QJsonArray{1, 25});
    comp.insert(QStringLiteral("currentTimeExact"), QJsonArray{0, 25});
    comp.insert(QStringLiteral("project"), QJsonObject{{QStringLiteral("name"), QStringLiteral("Shots.aep")},
                                                       {QStringLiteral("path"), QStringLiteral("C:/Work/Shots.aep")}});
    json.insert(QStringLiteral("comp"), comp);
    QJsonArray layers = json.value(QStringLiteral("layers")).toArray();
    for (qsizetype i = 0; i < layers.size(); ++i) {
        QJsonObject l = layers[i].toObject();
        QJsonObject t = l.value(QStringLiteral("transform")).toObject();
        QJsonObject pos = t.value(QStringLiteral("position")).toObject();
        const qint64 id = static_cast<qint64>(l.value(QStringLiteral("id")).toDouble());
        if (id == kFlyer) {
            pos.insert(QStringLiteral("keyframes"),
                       QJsonArray{key(0, 25, QJsonArray{200, 800, 0}), key(100, 25, QJsonArray{1700, 300, 0})});
        } else if (id == kCardB) {
            QJsonArray dims = pos.value(QStringLiteral("dimensions")).toArray();
            const double values[3] = {-100, -150, 150};
            for (int d = 0; d < 3; ++d) {
                QJsonObject dim = dims[d].toObject();
                dim.insert(QStringLiteral("value"), values[d]);
                dim.insert(QStringLiteral("keyframes"),
                           d == 0 ? QJsonArray{key(0, 25, -100), key(50, 25, 300)} : QJsonArray{});
                dims[d] = dim;
            }
            pos.insert(QStringLiteral("dimensions"), dims);
        } else {
            continue;
        }
        t.insert(QStringLiteral("position"), pos);
        l.insert(QStringLiteral("transform"), t);
        layers[i] = l;
    }
    json.insert(QStringLiteral("layers"), layers);
    return json;
}

QVariantMap trackOf(const SceneViewModel &model, qint64 layerId)
{
    const QVariantList tracks = model.timeline().value(QStringLiteral("tracks")).toList();
    for (const QVariant &t : tracks) {
        if (t.toMap().value(QStringLiteral("layerId")).toLongLong() == layerId)
            return t.toMap();
    }
    return {};
}

QVariantList keysOf(const SceneViewModel &model, qint64 layerId)
{
    return trackOf(model, layerId).value(QStringLiteral("keys")).toList();
}

qint64 objectOf(const SceneViewModel &model, qint64 layerId)
{
    return trackOf(model, layerId).value(QStringLiteral("objectId")).toLongLong();
}

// Layer ids top to bottom, as the timeline shows them (the preview).
QList<qint64> stack(const SceneViewModel &model)
{
    QList<std::pair<int, qint64>> byIndex;
    for (const QVariant &t : model.timeline().value(QStringLiteral("tracks")).toList())
        byIndex.append({t.toMap().value(QStringLiteral("index")).toInt(), t.toMap().value(QStringLiteral("layerId")).toLongLong()});
    std::sort(byIndex.begin(), byIndex.end());
    QList<qint64> ids;
    for (const auto &[i, id] : byIndex)
        ids << id;
    return ids;
}

// The inspector row `label` in section `title` (prefix match), or empty.
QVariantMap inspectorRow(const SceneViewModel &model, const QString &title, const QString &label)
{
    for (const QVariant &sec : model.inspectorSections()) {
        const QVariantMap m = sec.toMap();
        if (!m.value(QStringLiteral("title")).toString().startsWith(title))
            continue;
        for (const QVariant &r : m.value(QStringLiteral("rows")).toList())
            if (r.toMap().value(QStringLiteral("label")).toString() == label)
                return r.toMap();
    }
    return {};
}

// Every object's world matrix, by AE layer id.
// Every After Effects layer's world matrix (layers not in AE yet, such as
// SpatialAe's own camera rig layers, left out).
QHash<qint64, spatialae::math::Mat4> worldMatrices(const SceneViewModel &model)
{
    QHash<qint64, spatialae::math::Mat4> out;
    const spatialae::scene::SceneData &s = model.scene();
    for (const spatialae::scene::ObjectId id : s.depthFirstOrder())
        if (const auto m = s.worldMatrix(id); m && s.object(id)->sync.hostLayerId > 0)
            out.insert(s.object(id)->sync.hostLayerId, *m);
    return out;
}

bool near(const QVector3D &a, const QVector3D &b, float eps = 0.05f)
{
    return (a - b).length() <= eps * std::max(1.0f, b.length() * 1e-3f);
}

} // namespace

class TestSceneViewModel : public QObject
{
    Q_OBJECT

private slots:
    void timelineListsLayersInAeOrder()
    {
        SceneViewModel model(nullptr);
        QVERIFY(model.loadAeComp(withKeyframes()));
        const QVariantMap tl = model.timeline();
        QCOMPARE(tl.value(QStringLiteral("frameRate")).toDouble(), 25.0);
        QCOMPARE(tl.value(QStringLiteral("duration")).toDouble(), 10.0);
        QCOMPARE(tl.value(QStringLiteral("time")).toDouble(), 0.0);
        const QVariantList tracks = tl.value(QStringLiteral("tracks")).toList();
        QCOMPARE(tracks.size(), 17);
        for (int i = 0; i < tracks.size(); ++i)
            QCOMPARE(tracks[i].toMap().value(QStringLiteral("index")).toInt(), i + 1);
        const QVariantMap first = tracks.first().toMap();
        QCOMPARE(first.value(QStringLiteral("name")).toString(), QStringLiteral("Camera Two-Node"));
        QCOMPARE(first.value(QStringLiteral("kind")).toString(), QStringLiteral("camera"));
        QCOMPARE(first.value(QStringLiteral("inPoint")).toDouble(), 0.0);
        QCOMPARE(first.value(QStringLiteral("outPoint")).toDouble(), 10.0);
        QVERIFY(first.value(QStringLiteral("objectId")).toLongLong() != 0);
        // Hidden: video switch off; Background: locked.
        QCOMPARE(tracks[15].toMap().value(QStringLiteral("shown")).toBool(), false);
        QCOMPARE(tracks[16].toMap().value(QStringLiteral("locked")).toBool(), true);
    }

    void timelineKeyframesFromTheRead()
    {
        SceneViewModel model(nullptr);
        QVERIFY(model.loadAeComp(withKeyframes()));
        const QVariantList flyer = keysOf(model, kFlyer);
        QCOMPARE(flyer.size(), 2);
        QCOMPARE(flyer[0].toMap().value(QStringLiteral("time")).toDouble(), 0.0);
        QCOMPARE(flyer[1].toMap().value(QStringLiteral("time")).toDouble(), 4.0);
        QCOMPARE(flyer[1].toMap().value(QStringLiteral("props")).toStringList(), QStringList{QStringLiteral("Position")});
        QCOMPARE(flyer[1].toMap().value(QStringLiteral("interpolation")).toString(), QStringLiteral("linear"));
        QCOMPARE(flyer[1].toMap().value(QStringLiteral("edited")).toBool(), false);
        // Separated dimensions are named per dimension.
        const QVariantList cardB = keysOf(model, kCardB);
        QCOMPARE(cardB.size(), 2);
        QCOMPARE(cardB[1].toMap().value(QStringLiteral("time")).toDouble(), 2.0);
        QCOMPARE(cardB[1].toMap().value(QStringLiteral("props")).toStringList(),
                 QStringList{QStringLiteral("X Position")});
        QCOMPARE(trackOf(model, kCardB).value(QStringLiteral("keysUnlisted")).toInt(), 0);
        QCOMPARE(trackOf(model, kWiggler).value(QStringLiteral("expression")).toBool(), true);
        QCOMPARE(trackOf(model, kFlyer).value(QStringLiteral("expression")).toBool(), false);
    }

    void keysWithoutTimesAreCountedNotInvented()
    {
        // The capture as recorded: key counts, no keyframe lists.
        SceneViewModel model(nullptr);
        QVERIFY(model.loadAeComp(capture()));
        QVERIFY(keysOf(model, kFlyer).isEmpty());
        QCOMPARE(trackOf(model, kFlyer).value(QStringLiteral("keysUnlisted")).toInt(), 2);
        QCOMPARE(trackOf(model, kCardB).value(QStringLiteral("keysUnlisted")).toInt(), 2);
        // Without a project record the project is unknown, not guessed.
        QCOMPARE(model.projectName(), QString());
    }

    void pendingEditsAreMarkedOnTheirKeys()
    {
        SceneViewModel model(nullptr);
        QVERIFY(model.loadAeComp(withKeyframes()));
        const qint64 flyer = trackOf(model, kFlyer).value(QStringLiteral("objectId")).toLongLong();
        // The current time is 0, where Flyer has a key: the edit changes it.
        QCOMPARE(model.setComponent(flyer, QStringLiteral("position"), -1, 0, 250.0), QString());
        const QVariantList keys = keysOf(model, kFlyer);
        QCOMPARE(keys.size(), 2);
        QCOMPARE(keys[0].toMap().value(QStringLiteral("edited")).toBool(), true);
        QCOMPARE(keys[1].toMap().value(QStringLiteral("edited")).toBool(), false);
        QCOMPARE(trackOf(model, kFlyer).value(QStringLiteral("edited")).toBool(), true);
        QCOMPARE(trackOf(model, kCardB).value(QStringLiteral("edited")).toBool(), false);
        model.undoEdit();
        QCOMPARE(keysOf(model, kFlyer)[0].toMap().value(QStringLiteral("edited")).toBool(), false);
    }

    void playheadSamplesKeysAndKeysEditsThere()
    {
        SceneViewModel model(nullptr);
        QVERIFY(model.loadAeComp(withKeyframes()));
        const qint64 flyer = objectOf(model, kFlyer);
        const auto worldX = [&] {
            const auto m = model.scene().worldMatrix(
                spatialae::scene::ObjectId(static_cast<quint64>(objectOf(model, kFlyer))));
            return m ? m->mapPoint({0, 0, 0}).x : qQNaN();
        };
        const double x0 = worldX();
        QSignalSpy timeSpy(&model, &SceneViewModel::timeChanged);
        // Flyer: Position x 200 -> 1700 over 100 frames, linear. Half way:
        // 750 px to the right (SpatialAe +X is AE +X).
        model.setTime(2.0);
        QCOMPARE(model.time(), 2.0);
        QVERIFY(timeSpy.count() >= 1);
        QVERIFY2(std::abs(worldX() - x0 - 750.0) < 1e-6, qPrintable(QString::number(worldX() - x0)));
        QCOMPARE(model.timeline().value(QStringLiteral("tracks")).toList().size(), 17);
        // Snapped to frames, clamped to the comp.
        model.setTime(2.013);
        QCOMPARE(model.time(), 2.0);
        model.setTime(-5);
        QCOMPARE(model.time(), 0.0);
        model.stepFrames(3);
        QCOMPARE(model.time(), 0.12);
        model.setTime(1e9);
        QCOMPARE(model.time(), 10.0 - 0.04);

        // An edit at the playhead puts a key there, between AE's two.
        model.setTime(2.0);
        QCOMPARE(model.setComponent(flyer, QStringLiteral("position"), -1, 1, 100.0), QString());
        const QVariantList keys = keysOf(model, kFlyer);
        QCOMPARE(keys.size(), 3);
        QCOMPARE(keys[1].toMap().value(QStringLiteral("time")).toDouble(), 2.0);
        QCOMPARE(keys[1].toMap().value(QStringLiteral("edited")).toBool(), true);
        QCOMPARE(model.time(), 2.0); // the edit does not move the playhead
        model.undoEdit();
        QCOMPARE(keysOf(model, kFlyer).size(), 2);

        // Back to AE's time: as read.
        model.goToReadTime();
        QCOMPARE(model.time(), 0.0);
        QVERIFY(std::abs(worldX() - x0) < 1e-9);
        QCOMPARE(model.timeNote(), QString());
    }

    void offsetNullForMovesBetweenKeys()
    {
        SceneViewModel model(nullptr);
        QVERIFY(model.loadAeComp(withKeyframes()));
        constexpr qint64 kCamera = 42; // Camera Two-Node
        const qint64 cam = objectOf(model, kCamera);
        const auto camX = [&] {
            const auto m = model.scene().worldMatrix(spatialae::scene::ObjectId(static_cast<quint64>(objectOf(model, kCamera))));
            return m ? m->mapPoint({0, 0, 0}).x : qQNaN();
        };
        // Keys at 0 s and 4 s (the second is not between two keys: a plain key).
        QCOMPARE(model.toggleKeyAtCurrentTime(cam, QStringLiteral("position"), -1), QString());
        model.setTime(4.0);
        QCOMPARE(model.setComponent(cam, QStringLiteral("position"), -1, 0, 1500.0), QString());
        QCOMPARE(keysOf(model, kCamera).size(), 2);
        QCOMPARE(model.timeline().value(QStringLiteral("tracks")).toList().size(), 17);

        // Between them: the move goes to a new null, the camera keeps its keys.
        model.setTime(2.0);
        const double before = camX();
        const QVariantList tracksBefore = model.timeline().value(QStringLiteral("tracks")).toList();
        QVariantMap camTrack;
        for (const QVariant &t : tracksBefore)
            if (t.toMap().value(QStringLiteral("layerId")).toLongLong() == kCamera)
                camTrack = t.toMap();
        QVERIFY(!camTrack.isEmpty());
        const int editsBefore = model.editCount();
        double xAt2 = qQNaN();
        for (const spatialae::sync::AeLayer &l : model.shownComp().layers)
            if (l.id == kCamera)
                xAt2 = l.position.value.value(0);
        QCOMPARE(model.setComponent(cam, QStringLiteral("position"), -1, 0, xAt2 + 100.0), QString());
        QCOMPARE(keysOf(model, kCamera).size(), 2);
        QCOMPARE(model.timeline().value(QStringLiteral("tracks")).toList().size(), 18);
        const QVariantList nullKeys = keysOf(model, -1);
        QCOMPARE(nullKeys.size(), 3);
        QCOMPARE(nullKeys[0].toMap().value(QStringLiteral("time")).toDouble(), 0.0);
        QCOMPARE(nullKeys[1].toMap().value(QStringLiteral("time")).toDouble(), 2.0);
        QCOMPARE(nullKeys[2].toMap().value(QStringLiteral("time")).toDouble(), 4.0);
        // The camera moved by the edit at the playhead, and not at the keys.
        QVERIFY2(std::abs(camX() - before - 100.0) < 1e-6, qPrintable(QString::number(camX() - before)));
        model.setTime(4.0);
        const double at4 = camX();
        model.setTime(2.0);
        model.undoEdit(); // one undo step
        QCOMPARE(model.editCount(), editsBefore);
        QCOMPARE(model.timeline().value(QStringLiteral("tracks")).toList().size(), 17);
        model.setTime(4.0);
        QVERIFY(std::abs(camX() - at4) < 1e-6);
    }

    void cameraPathToNewAndExistingCamera()
    {
        SceneViewModel model(nullptr);
        QVERIFY(model.loadAeComp(withKeyframes()));
        ViewportController *view = model.view();
        CameraRigs *rigs = view->rigs();
        view->setViewportSize(1600, 900);
        model.setTime(1.0);
        const QString id = view->newPath(QStringLiteral("dollyIn"), qQNaN(), 4.0);
        QVERIFY(!id.isEmpty());
        const spatialae::camera::CameraPath *path = rigs->findPath(id);
        QVERIFY(path);
        const spatialae::camera::PathKeys keys = rigs->keysOf(*path);

        // Unified Path/Preset rig stays a single layer in SpatialAe with manual timing (no fixed duration)
        // and expands into a two-node AE camera only at commit time.
        QCOMPARE(path->timing, spatialae::camera::PathTiming::Manual);
        QVERIFY(model.commitCount() >= 1);
        QVERIFY(rigs->movePathPoint(id, 1, 2.8).isEmpty());
        QVERIFY(std::abs(rigs->keysOf(*rigs->findPath(id)).end() - 2.8) < 0.05);
        // Trim bar in/out points independently of keyframes.
        QCOMPARE(rigs->setRigSpan(id, 0.5, 4.0), QString());
        QVERIFY(std::abs(rigs->rig(id).value(QStringLiteral("inPoint")).toDouble() - 0.5) < 1e-6);
        QVERIFY(std::abs(rigs->rig(id).value(QStringLiteral("outPoint")).toDouble() - 4.0) < 1e-6);
        // Shift rig bar + keyframes.
        QCOMPARE(rigs->shiftRig(id, 0.5), QString());
        QVERIFY(std::abs(rigs->rig(id).value(QStringLiteral("inPoint")).toDouble() - 1.0) < 1e-6);
        QVERIFY(std::abs(rigs->rig(id).value(QStringLiteral("outPoint")).toDouble() - 4.5) < 1e-6);
        // SpatialAe's timeline layer stack stays clean (no exploded null stack).
        QCOMPARE(model.timeline().value(QStringLiteral("tracks")).toList().size(), 17);
        // Commit expands unified rig cleanly via expandRigForCommit.
        spatialae::sync::AeEditSession expanded = model.edits();
        qint64 tempId = spatialae::sync::kAeNativeIdMax - 10000;
        spatialae::sync::NativeRigWrite w;
        w.frameDuration = expanded.base().comp.frameDurationExact;
        w.now = expanded.base().comp.currentTimeExact;
        w.nextId = &tempId;
        const QString expWhy = spatialae::sync::expandRigForCommit(
            expanded, *rigs->find(id), rigs->targetPoint(*rigs->find(id)), rigs->compFrame(), w, rigs->pathContext());
        QVERIFY2(expWhy.isEmpty(), qPrintable(expWhy));
        const QJsonArray ops = expanded.plan(QStringLiteral("test")).params.value(QStringLiteral("ops")).toArray();
        QCOMPARE(ops.first().toObject().value(QStringLiteral("op")).toString(), QStringLiteral("createLayer"));
        bool tangents = false;
        for (const QJsonValue &op : ops)
            tangents = tangents || op.toObject().contains(QStringLiteral("inTangent"));
        QVERIFY(tangents);
    }

    void cameraPathPreviewAndEditing()
    {
        SceneViewModel model(nullptr);
        QVERIFY(model.loadAeComp(withKeyframes()));
        ViewportController *view = model.view();
        CameraRigs *rigs = view->rigs();
        view->setViewportSize(1600, 900);
        model.setTime(1.0);
        const QString id = view->newPath(QStringLiteral("orbit"), 90.0, 4.0);
        QVERIFY(!id.isEmpty());
        // A path is a rig in Path mode.
        QCOMPARE(view->camera(), QStringLiteral("rig:") + id);
        QCOMPARE(view->activePath(), id);
        QCOMPARE(rigs->editedPath(), id);
        QCOMPARE(rigs->selectedRig(), id); // the Inspector shows it
        QCOMPARE(view->cameraChoices().last().toMap().value(QStringLiteral("kind")).toString(), QStringLiteral("rig"));
        QCOMPARE(view->cameraChoices().last().toMap().value(QStringLiteral("mode")).toString(), QStringLiteral("path"));
        QCOMPARE(rigs->rigs().size(), 1);
        const QVariantMap path = rigs->path(id);
        QCOMPARE(path.value(QStringLiteral("start")).toDouble(), 1.0);
        QVERIFY(std::abs(path.value(QStringLiteral("end")).toDouble() - 5.0) < 1e-9);
        QCOMPARE(path.value(QStringLiteral("points")).toList().size(), 3);

        // Scrubbing moves the camera looked through along the path.
        const auto eye = [&] {
            const QVector3D p = view->position();
            return spatialae::math::Vec3{p.x(), p.y(), p.z()};
        };
        const auto onPath = [&](double t) { return rigs->pathPose(*rigs->findPath(id), t).position; };
        QVERIFY((eye() - onPath(1.0)).length() < 0.05);
        model.setTime(3.0);
        QVERIFY((eye() - onPath(3.0)).length() < 0.05);
        QVERIFY((onPath(3.0) - onPath(1.0)).length() > 100.0);
        QCOMPARE(model.editCount(), 0); // a preview changes nothing in After Effects

        // A point's value, then Ctrl+Z.
        QCOMPARE(rigs->setPointValue(id, 1, QStringLiteral("positionY"), 123.0), QString());
        QCOMPARE(rigs->path(id).value(QStringLiteral("points")).toList()[1].toMap()
                     .value(QStringLiteral("position")).toList()[1].toDouble(), 123.0);
        QVERIFY(model.canUndoEdit());
        model.undoEdit();
        QVERIFY(rigs->path(id).value(QStringLiteral("points")).toList()[1].toMap()
                    .value(QStringLiteral("position")).toList()[1].toDouble() != 123.0);
        // A time makes the timing manual.
        QCOMPARE(rigs->setPointValue(id, 1, QStringLiteral("time"), 1.0), QString());
        QCOMPARE(rigs->path(id).value(QStringLiteral("timing")).toString(), QStringLiteral("manual"));
        QVERIFY(std::abs(rigs->path(id).value(QStringLiteral("points")).toList()[1].toMap()
                             .value(QStringLiteral("absoluteTime")).toDouble() - 2.0) < 1e-9);
        // Rebuild from another preset.
        QCOMPARE(rigs->applyPreset(id, QStringLiteral("dollyIn"), 500.0), QString());
        QCOMPARE(rigs->path(id).value(QStringLiteral("points")).toList().size(), 2);
        QCOMPARE(rigs->path(id).value(QStringLiteral("preset")).toString(), QStringLiteral("dollyIn"));

        // Dragging the end point (from the free view: a path's handles are
        // not offered while looking through it).
        view->freeView();
        QCOMPARE(view->activePath(), QString());
        const spatialae::camera::CameraPath before = *rigs->findPath(id);
        const auto frame = rigs->compFrame();
        const auto screen = view->projection().project(
            spatialae::math::aeCompPointToSpatial(frame, before.points[1].position));
        QVERIFY(screen.has_value());
        const QVariantMap hit = view->pathHandleAt(screen->x, screen->y);
        QCOMPARE(hit.value(QStringLiteral("part")).toString(), QStringLiteral("point"));
        QVERIFY(view->beginPathDrag(screen->x, screen->y));
        view->dragPath(screen->x + 40, screen->y, false);
        view->dragPath(screen->x + 80, screen->y, false);
        view->endPathDrag();
        QVERIFY((rigs->findPath(id)->points[1].position - before.points[1].position).length() > 1.0);
        model.undoEdit(); // the whole drag is one step
        QCOMPARE(*rigs->findPath(id), before);

        // The selected rig's path is the edited one: leaving Path mode stops
        // editing it, an animation preset (Path again) edits it again.
        QCOMPARE(rigs->setRigMode(id, QStringLiteral("orbit")), QString());
        QCOMPARE(rigs->selectedRig(), id);
        QVERIFY(rigs->editedPath().isEmpty());
        QCOMPARE(rigs->applyRigPreset(id, QStringLiteral("dollyIn"), 400.0, 3.0), QString());
        QCOMPARE(rigs->rig(id).value(QStringLiteral("mode")).toString(), QStringLiteral("path"));
        QCOMPARE(rigs->editedPath(), id);
        rigs->setSelectedRig(QStringLiteral("no such rig"));
        QVERIFY(rigs->selectedRig().isEmpty());
        QVERIFY(rigs->editedPath().isEmpty());
        rigs->setSelectedRig(id);
        QCOMPARE(rigs->editedPath(), id);

        QVERIFY(rigs->deleteRig(id));
        QVERIFY(rigs->rigs().isEmpty());
        QVERIFY(!rigs->findPath(id));
        QVERIFY(rigs->selectedRig().isEmpty());
        QVERIFY(rigs->editedPath().isEmpty());
    }

    void rigMotionLayers()
    {
        SceneViewModel model(nullptr);
        QVERIFY(model.loadAeComp(withKeyframes()));
        ViewportController *view = model.view();
        CameraRigs *rigs = view->rigs();
        KeyframeEditor *keys = model.keys();
        view->setViewportSize(1600, 900);
        const QString id = view->newRig(QStringLiteral("orbit"));
        const QString az = QStringLiteral("azimuth"), rigTrack = QStringLiteral("R|") + id;
        const auto total = [&] { return rigs->rig(id).value(az).toDouble(); };
        const auto info = [&](const QString &param) {
            for (const QVariant &p : rigs->rig(id).value(QStringLiteral("params")).toList())
                if (p.toMap().value(QStringLiteral("id")).toString() == param)
                    return p.toMap();
            return QVariantMap{};
        };
        const auto layers = [&] { return info(az).value(QStringLiteral("layers")).toList(); };
        QCOMPARE(rigs->setRigValue(id, az, 10.0), QString());
        // The value is keyed 10 -> 30, a layer on it 0 -> 100.
        QCOMPARE(rigs->setRigAnimated(id, az, true), QString());
        model.setTime(2.0);
        QCOMPARE(rigs->setRigValue(id, az, 30.0), QString());
        model.setTime(0.0);
        const QString one = rigs->addMotionLayer(id, az), two = rigs->addMotionLayer(id, az);
        QCOMPARE(layers().size(), 2);
        QCOMPARE(layers()[1].toMap().value(QStringLiteral("name")).toString(), QStringLiteral("Azimuth Layer 2"));
        QCOMPARE(total(), 10.0);
        QVERIFY(rigs->addMotionLayer(id, QStringLiteral("nope")).isEmpty());
        QCOMPARE(rigs->setRigAnimated(id, one, true), QString());
        model.setTime(2.0);
        QCOMPARE(rigs->setTrackValue(id, one, 0, 100.0), QString());
        QCOMPARE(rigs->setTrackValue(id, two, 0, 7.0), QString()); // no keys: a fixed offset
        QCOMPARE(total(), 137.0);
        QCOMPARE(info(az).value(QStringLiteral("value")).toList(), (QVariantList{30.0}));
        model.setTime(1.0);
        QCOMPARE(total(), 20.0 + 50.0 + 7.0);
        QCOMPARE(rigs->rigKeys(id, az).size(), 2);
        QCOMPARE(rigs->rigKeys(id, one).size(), 2);
        // The view looks from the sum.
        const QVector3D eye = view->position();
        QCOMPARE(rigs->setMotionLayerEnabled(id, one, false), QString());
        QCOMPARE(total(), 27.0);
        QVERIFY((view->position() - eye).length() > 1.0);
        QCOMPARE(rigs->setMotionLayerEnabled(id, one, true), QString());

        // Steering changes the value's own track, never a layer.
        const auto layerKeys = rigs->rigKeys(id, one);
        view->orbit(50, 0);
        QCOMPARE(rigs->rigKeys(id, one), layerKeys);
        QCOMPARE(rigs->rigKeys(id, az).size(), 3);
        model.undoEdit();
        QCOMPARE(rigs->rigKeys(id, az).size(), 2);

        // The Timeline: one row each, also for a layer without keys; the
        // Graph Editor: one curve each.
        const QVariantList rows = keys->rows(rigTrack);
        QCOMPARE(rows.size(), 3);
        QCOMPARE(rows[1].toMap().value(QStringLiteral("label")).toString(), QStringLiteral("Azimuth Layer 1"));
        QCOMPARE(rows[1].toMap().value(QStringLiteral("keys")).toList().size(), 2);
        QCOMPARE(rows[2].toMap().value(QStringLiteral("keys")).toList().size(), 0);
        const QString ch0 = rigTrack + QStringLiteral("|azimuth"), ch1 = rigTrack + QLatin1Char('|') + one;
        QCOMPARE(rows[1].toMap().value(QStringLiteral("channel")).toString(), ch1);
        keys->setGraphChannels({ch0, ch1});
        const QVariantList curves = keys->graph(QStringLiteral("value"), 0.0, 2.0, 32).value(QStringLiteral("curves")).toList();
        QCOMPARE(curves.size(), 2);
        QVERIFY(curves[0].toMap().value(QStringLiteral("points")) != curves[1].toMap().value(QStringLiteral("points")));
        // Easing a layer's key leaves the value's own keys alone.
        const auto own = rigs->rigKeys(id, az);
        keys->select({keys->rows(rigTrack)[1].toMap().value(QStringLiteral("keys")).toList()[1].toMap()
                          .value(QStringLiteral("id")).toString()}, QStringLiteral("replace"));
        QCOMPARE(keys->applyEase(QStringLiteral("easyEase")), QString());
        QCOMPARE(rigs->rigKeys(id, one)[1].inInterpolation, spatialae::anim::Interpolation::Bezier);
        QCOMPARE(rigs->rigKeys(id, az), own);

        // Rename, delete, undo.
        QCOMPARE(rigs->renameMotionLayer(id, one, QStringLiteral("Drift")), QString());
        QVERIFY(!rigs->renameMotionLayer(id, one, QString()).isEmpty());
        QCOMPARE(keys->rows(rigTrack)[1].toMap().value(QStringLiteral("label")).toString(), QStringLiteral("Drift"));
        const double before = total();
        QCOMPARE(rigs->removeMotionLayer(id, one), QString());
        QCOMPARE(layers().size(), 1);
        QCOMPARE(keys->rows(rigTrack).size(), 2);
        model.undoEdit();
        QCOMPARE(layers().size(), 2);
        QCOMPARE(total(), before);
        // Another mode sees the same picture, and keeps the layers.
        const QVector3D at = view->position();
        QCOMPARE(rigs->setRigMode(id, QStringLiteral("free")), QString());
        QVERIFY((view->position() - at).length() < 1e-3);
        QCOMPARE(layers().size(), 2);
        const QString p = rigs->addMotionLayer(id, QStringLiteral("position"));
        QCOMPARE(rigs->setTrackValue(id, p, 1, 40.0), QString());
        const double y = rigs->rig(id).value(QStringLiteral("position")).toList()[1].toDouble();
        QCOMPARE(info(QStringLiteral("position")).value(QStringLiteral("value")).toList()[1].toDouble(), y - 40.0);
    }

    void rigKeyframesAndKeyEditor()
    {
        SceneViewModel model(nullptr);
        QVERIFY(model.loadAeComp(withKeyframes()));
        ViewportController *view = model.view();
        CameraRigs *rigs = view->rigs();
        KeyframeEditor *keys = model.keys();
        view->setViewportSize(1600, 900);
        const QString id = view->newRig(QStringLiteral("orbit"));
        QVERIFY(!id.isEmpty());
        const QString track = QStringLiteral("R|") + id;
        const QString azimuth = track + QStringLiteral("|azimuth");
        const auto keyTimes = [&](const QString &param) {
            QList<double> t;
            for (const auto &k : rigs->rigKeys(id, param))
                t << k.time;
            return t;
        };

        // Stopwatch at 0 s, a value at 2 s keys it there.
        const double a0 = rigs->rig(id).value(QStringLiteral("azimuth")).toDouble();
        QCOMPARE(rigs->setRigAnimated(id, QStringLiteral("azimuth"), true), QString());
        model.setTime(2.0);
        QCOMPARE(rigs->setRigValue(id, QStringLiteral("azimuth"), a0 + 90.0), QString());
        QCOMPARE(keyTimes(QStringLiteral("azimuth")), (QList<double>{0.0, 2.0}));
        model.setTime(1.0);
        QVERIFY(std::abs(rigs->rig(id).value(QStringLiteral("azimuth")).toDouble() - (a0 + 45.0)) < 1e-9);
        // Looking through it, the view follows the playhead.
        const QVector3D at1 = view->position();
        model.setTime(2.0);
        QVERIFY((view->position() - at1).length() > 1.0);
        // Steering a keyed value keys it at the playhead (no new key at 2 s).
        view->orbit(50, 0);
        QCOMPARE(keyTimes(QStringLiteral("azimuth")).size(), 2);
        QVERIFY(std::abs(rigs->rigKeys(id, QStringLiteral("azimuth"))[1].value.v[0] - (a0 + 90.0)) > 1.0);
        QCOMPARE(model.editCount(), 0); // rigs are SpatialAe's own

        // The Timeline row and its keys.
        const QVariantList rows = keys->rows(track);
        QCOMPARE(rows.size(), 1);
        QCOMPARE(rows[0].toMap().value(QStringLiteral("label")).toString(), QStringLiteral("Azimuth"));
        QCOMPARE(rows[0].toMap().value(QStringLiteral("keys")).toList().size(), 2);
        QCOMPARE(keys->trackKeys(track).size(), 2);

        // F9 on the key at 2 s, then undo.
        keys->selectAt(track, 2.0, QStringLiteral("replace"));
        QCOMPARE(keys->selectionCount(), 1);
        QCOMPARE(keys->applyEase(QStringLiteral("easyEase")), QString());
        QCOMPARE(rigs->rigKeys(id, QStringLiteral("azimuth"))[1].inInterpolation, spatialae::anim::Interpolation::Bezier);
        model.undoEdit();
        QCOMPARE(rigs->rigKeys(id, QStringLiteral("azimuth"))[1].inInterpolation, spatialae::anim::Interpolation::Linear);

        // Retime by whole frames; it stays selected.
        keys->selectAt(track, 2.0, QStringLiteral("replace"));
        QCOMPARE(keys->moveSelected(0.41), QString());
        QCOMPARE(keyTimes(QStringLiteral("azimuth")), (QList<double>{0.0, 2.4}));
        QCOMPARE(keys->selectionCount(), 1);
        // Not onto another key.
        QVERIFY(!keys->moveSelected(-2.4).isEmpty());
        // Copy the first key, paste at 3 s.
        keys->selectAt(azimuth, 0.0, QStringLiteral("replace"));
        QCOMPARE(keys->copySelected(), QString());
        model.setTime(3.0);
        QCOMPARE(keys->paste(), QString());
        QCOMPARE(keyTimes(QStringLiteral("azimuth")), (QList<double>{0.0, 2.4, 3.0}));
        // Delete it again.
        keys->selectAt(azimuth, 3.0, QStringLiteral("replace"));
        QCOMPARE(keys->deleteSelected(), QString());
        QCOMPARE(keyTimes(QStringLiteral("azimuth")).size(), 2);

        // Graph: one value curve, a handle drag with a readout, one undo step.
        keys->selectAt(azimuth, 2.4, QStringLiteral("replace"));
        QVariantMap g = keys->graph(QStringLiteral("value"), qQNaN(), qQNaN(), 100);
        QCOMPARE(g.value(QStringLiteral("curves")).toList().size(), 1);
        const QString k2 = keys->selection().front();
        const auto before = rigs->rigKeys(id, QStringLiteral("azimuth"));
        QVERIFY(keys->beginHandleDrag(k2));
        QVariantMap readout = keys->dragHandle(k2, QStringLiteral("in"), 0, QStringLiteral("value"), 1.8, 0.0,
                                               QStringLiteral("none"), false);
        QVERIFY2(readout.value(QStringLiteral("ok")).toBool(), qPrintable(readout.value(QStringLiteral("why")).toString()));
        readout = keys->dragHandle(k2, QStringLiteral("in"), 0, QStringLiteral("value"), 1.2, 0.0,
                                   QStringLiteral("influence"), false);
        QVERIFY(std::abs(readout.value(QStringLiteral("influence")).toDouble() - 50.0) < 1e-6);
        keys->endHandleDrag();
        QVERIFY(rigs->rigKeys(id, QStringLiteral("azimuth")) != before);
        model.undoEdit();
        QCOMPARE(rigs->rigKeys(id, QStringLiteral("azimuth")), before);

        // Multi-handle drag across two properties (azimuth + roll) moves both together.
        const QString roll = QStringLiteral("R|%1|roll").arg(id);
        model.setTime(0.0);
        QCOMPARE(rigs->setRigAnimated(id, QStringLiteral("roll"), true), QString());
        model.setTime(0.0);
        QCOMPARE(rigs->setRigValue(id, QStringLiteral("roll"), 0.0), QString());
        model.setTime(2.4);
        QCOMPARE(rigs->setRigValue(id, QStringLiteral("roll"), 90.0), QString());
        keys->selectAt(azimuth, 2.4, QStringLiteral("replace"));
        keys->selectAt(roll, 2.4, QStringLiteral("add"));
        const QString azKey = QStringLiteral("%1@2.400000").arg(azimuth);
        const QString rollKey = QStringLiteral("%1@2.400000").arg(roll);
        const QVariantList multiHandles{
            QVariantMap{{QStringLiteral("keyId"), azKey}, {QStringLiteral("side"), QStringLiteral("in")}, {QStringLiteral("dimension"), 0}},
            QVariantMap{{QStringLiteral("keyId"), rollKey}, {QStringLiteral("side"), QStringLiteral("in")}, {QStringLiteral("dimension"), 0}}
        };
        QVERIFY(keys->beginMultiHandleDrag(multiHandles, azKey, QStringLiteral("in"), 0, QStringLiteral("value")));
        const QVariantMap mr = keys->dragHandles(azKey, QStringLiteral("in"), 0, QStringLiteral("value"),
                                                 1.2, 0.0, QStringLiteral("influence"), false);
        QVERIFY(mr.value(QStringLiteral("ok")).toBool());
        QCOMPARE(mr.value(QStringLiteral("count")).toInt(), 2);
        keys->endHandleDrag();
        const double azInf = rigs->rigKeys(id, QStringLiteral("azimuth")).back().inEase.front().influence;
        const double rollInf = rigs->rigKeys(id, QStringLiteral("roll")).back().inEase.front().influence;
        QVERIFY(std::abs(azInf - 50.0) < 1e-3);
        QVERIFY(std::abs(rollInf - 50.0) < 1e-3);

        // Copy / Paste Ease across properties.
        keys->selectAt(azimuth, 2.4, QStringLiteral("replace"));
        QCOMPARE(keys->copyEase(), QString());
        QVERIFY(keys->canPasteEase());
        keys->selectAt(roll, 0.0, QStringLiteral("replace"));
        QCOMPARE(keys->pasteEase(), QString());
        QVERIFY(std::abs(rigs->rigKeys(id, QStringLiteral("roll")).front().inEase.front().influence - azInf) < 1e-3);

        // Stopwatch off: the keys go, the value at the playhead stays.
        model.setTime(1.0);
        const double here = rigs->rig(id).value(QStringLiteral("azimuth")).toDouble();
        QCOMPARE(rigs->setRigAnimated(id, QStringLiteral("azimuth"), false), QString());
        QVERIFY(keyTimes(QStringLiteral("azimuth")).isEmpty());
        QCOMPARE(rigs->rig(id).value(QStringLiteral("azimuth")).toDouble(), here);
    }

    void keyEditorOnAfterEffectsKeys()
    {
        SceneViewModel model(nullptr);
        QVERIFY(model.loadAeComp(withKeyframes()));
        KeyframeEditor *keys = model.keys();
        const QString track = QStringLiteral("L|%1").arg(kFlyer);
        const QVariantList rows = keys->rows(track);
        QCOMPARE(rows.size(), 1);
        const QString position = rows[0].toMap().value(QStringLiteral("channel")).toString();
        QCOMPARE(rows[0].toMap().value(QStringLiteral("label")).toString(), QStringLiteral("Position"));
        QVERIFY(rows[0].toMap().value(QStringLiteral("editable")).toBool());
        // Separated dimensions are rows of their own.
        const QVariantList card = keys->rows(QStringLiteral("L|%1").arg(kCardB));
        QCOMPARE(card.size(), 1);
        QCOMPARE(card[0].toMap().value(QStringLiteral("label")).toString(), QStringLiteral("X Position"));

        // Easy Ease on both keys: pending interpolation edits.
        keys->selectAt(track, 0.0, QStringLiteral("replace"));
        keys->selectAt(track, 4.0, QStringLiteral("add"));
        QCOMPARE(keys->selectionCount(), 2);
        QCOMPARE(keys->applyEase(QStringLiteral("easyEase")), QString());
        QVERIFY(model.editCount() > 0);
        for (const QVariant &k : keysOf(model, kFlyer))
            QCOMPARE(k.toMap().value(QStringLiteral("interpolation")).toString(), QStringLiteral("bezier"));
        // A path cannot overshoot.
        QVERIFY(!keys->applyEase(QStringLiteral("overshoot")).isEmpty());
        model.undoEdit();
        QCOMPARE(model.editCount(), 0);

        // Retime the last key one second earlier, then undo.
        keys->selectAt(position, 4.0, QStringLiteral("replace"));
        QCOMPARE(keys->moveSelected(-1.0), QString());
        QVariantList now = keysOf(model, kFlyer);
        QCOMPARE(now.size(), 2);
        QCOMPARE(now[1].toMap().value(QStringLiteral("time")).toDouble(), 3.0);
        // The plan deletes the old key and sets the new one with its ease.
        const QJsonArray ops = model.edits().plan(QStringLiteral("test")).params.value(QStringLiteral("ops")).toArray();
        QStringList kinds;
        for (const QJsonValue &op : ops)
            kinds << op.toObject().value(QStringLiteral("op")).toString();
        QVERIFY2(kinds.contains(QStringLiteral("deleteKey")) && kinds.contains(QStringLiteral("setKey")),
                 qPrintable(kinds.join(QLatin1Char(','))));
        model.undoEdit();
        QCOMPARE(keysOf(model, kFlyer)[1].toMap().value(QStringLiteral("time")).toDouble(), 4.0);

        // Delete, then undo.
        keys->selectAt(position, 0.0, QStringLiteral("replace"));
        QCOMPARE(keys->deleteSelected(), QString());
        QCOMPARE(keysOf(model, kFlyer).size(), 1);
        model.undoEdit();
        QCOMPARE(keysOf(model, kFlyer).size(), 2);

        // Graph: Position's values (X, Y, Z) have no handles; its speed is one curve that has.
        keys->setGraphChannels({position});
        const QVariantList value = keys->graph(QStringLiteral("value"), qQNaN(), qQNaN(), 50)
                                       .value(QStringLiteral("curves")).toList();
        QCOMPARE(value.size(), 3);
        QVERIFY(!value[0].toMap().value(QStringLiteral("handlesNote")).toString().isEmpty());
        const QVariantList speed = keys->graph(QStringLiteral("speed"), qQNaN(), qQNaN(), 50)
                                       .value(QStringLiteral("curves")).toList();
        QCOMPARE(speed.size(), 1);
        const QVariantMap firstKey = speed[0].toMap().value(QStringLiteral("keys")).toList()[0].toMap();
        QVERIFY(firstKey.value(QStringLiteral("out")).toMap().value(QStringLiteral("valid")).toBool());
        // Dragging the speed handle: one pending undo step.
        const QString k0 = firstKey.value(QStringLiteral("id")).toString();
        QVERIFY(keys->beginHandleDrag(k0));
        QVERIFY(keys->dragHandle(k0, QStringLiteral("out"), 0, QStringLiteral("speed"), 1.0, 100.0,
                                 QStringLiteral("none"), false).value(QStringLiteral("ok")).toBool());
        QVERIFY(keys->dragHandle(k0, QStringLiteral("out"), 0, QStringLiteral("speed"), 1.2, 50.0,
                                 QStringLiteral("none"), false).value(QStringLiteral("ok")).toBool());
        keys->endHandleDrag();
        QVERIFY(model.editCount() > 0);
        model.undoEdit();
        QCOMPARE(model.editCount(), 0);
    }

    void renameAndSwitches()
    {
        SceneViewModel model(nullptr);
        QVERIFY(model.loadAeComp(withKeyframes()));
        const qint64 rig = objectOf(model, kRig);
        QCOMPARE(model.renameObject(rig, QStringLiteral("Rig Main")), QString());
        QCOMPARE(trackOf(model, kRig).value(QStringLiteral("name")).toString(), QStringLiteral("Rig Main"));
        QCOMPARE(trackOf(model, kRig).value(QStringLiteral("edited")).toBool(), true);
        QVERIFY(!model.renameObject(rig, QStringLiteral("   ")).isEmpty());
        QVERIFY(model.canUndoEdit());
        model.undoEdit();
        QCOMPARE(trackOf(model, kRig).value(QStringLiteral("name")).toString(), QStringLiteral("Rig"));
        QCOMPARE(model.renameObject(rig, QStringLiteral("Rig Main")), QString());
        model.select(rig);
        const QVariantMap name = inspectorRow(model, QStringLiteral("Layer"), QStringLiteral("Name"));
        QCOMPARE(name.value(QStringLiteral("kind")).toString(), QStringLiteral("name"));
        QCOMPARE(name.value(QStringLiteral("edited")).toBool(), true);
        QCOMPARE(name.value(QStringLiteral("baseName")).toString(), QStringLiteral("Rig"));

        // Video off, then lock: a locked layer takes no other edit.
        QCOMPARE(model.setLayerSwitch({rig}, QStringLiteral("video"), false), QString());
        QCOMPARE(trackOf(model, kRig).value(QStringLiteral("shown")).toBool(), false);
        QCOMPARE(model.selectionVisible(), false);
        QCOMPARE(model.setLayerSwitch({rig}, QStringLiteral("locked"), true), QString());
        QCOMPARE(model.selectionLocked(), true);
        QVERIFY(!model.setComponents({rig}, QStringLiteral("rotationZ"), -1, 0, 30.0).isEmpty());
        QVERIFY(!model.setLayerSwitch({rig}, QStringLiteral("video"), true).isEmpty());
        QVERIFY(!model.renameObject(rig, QStringLiteral("Other")).isEmpty());
        QCOMPARE(inspectorRow(model, QStringLiteral("Layer"), QStringLiteral("Video")).value(QStringLiteral("editable")).toBool(),
                 false);
        QCOMPARE(model.setLayerSwitch({rig}, QStringLiteral("locked"), false), QString());
        QCOMPARE(model.setComponents({rig}, QStringLiteral("rotationZ"), -1, 0, 30.0), QString());
        QVERIFY(!model.setLayerSwitch({rig}, QStringLiteral("sideways"), true).isEmpty());

        // AE's locked Background: only unlocking.
        const qint64 bg = objectOf(model, kBackground);
        QVERIFY(!model.renameObject(bg, QStringLiteral("BG")).isEmpty());
        QCOMPARE(model.setLayerSwitch({bg}, QStringLiteral("locked"), false), QString());
        QCOMPARE(model.renameObject(bg, QStringLiteral("BG")), QString());
    }

    void severalLayersAllOrNothing()
    {
        SceneViewModel model(nullptr);
        QVERIFY(model.loadAeComp(withKeyframes()));
        const qint64 a = objectOf(model, kCardA), rig = objectOf(model, kRig), bg = objectOf(model, kBackground);
        const int before = model.editCount();
        QCOMPARE(model.setComponents({a, rig}, QStringLiteral("opacity"), -1, 0, 40.0), QString());
        QCOMPARE(trackOf(model, kCardA).value(QStringLiteral("edited")).toBool(), true);
        QCOMPARE(trackOf(model, kRig).value(QStringLiteral("edited")).toBool(), true);
        // One undo step for the whole call.
        model.undoEdit();
        QCOMPARE(model.editCount(), before);
        QCOMPARE(trackOf(model, kRig).value(QStringLiteral("edited")).toBool(), false);
        // The locked layer refuses: nothing changes, and the reason names it.
        const QString why = model.setComponents({a, rig, bg}, QStringLiteral("opacity"), -1, 0, 40.0);
        QVERIFY(why.contains(QStringLiteral("Background")));
        QCOMPARE(model.editCount(), before);
        QCOMPARE(trackOf(model, kCardA).value(QStringLiteral("edited")).toBool(), false);

        // The inspector of two layers: shared rows, differing values mixed.
        model.select(a);
        model.selectObject(rig, SceneViewModel::Add);
        QCOMPARE(model.inspectorTitle(), QStringLiteral("2 layers"));
        const QVariantMap pos = inspectorRow(model, QStringLiteral("Transform"), QStringLiteral("Position"));
        QCOMPARE(pos.value(QStringLiteral("objectIds")).toList().size(), 2);
        const QVariantList numbers = pos.value(QStringLiteral("numbers")).toList();
        QVERIFY(std::any_of(numbers.begin(), numbers.end(), [](const QVariant &v) { return qIsNaN(v.toDouble()); }));
        QCOMPARE(model.setComponents(pos.value(QStringLiteral("objectIds")).toList(), QStringLiteral("position"), -1, 2,
                                     -50.0),
                 QString());
        const QVariantMap after = inspectorRow(model, QStringLiteral("Transform"), QStringLiteral("Position"));
        QCOMPARE(after.value(QStringLiteral("numbers")).toList()[2].toDouble(), -50.0);
        QCOMPARE(after.value(QStringLiteral("edited")).toBool(), true);
        QCOMPARE(after.value(QStringLiteral("canKey")).toBool(), false);
        QVERIFY(!inspectorRow(model, QStringLiteral("Layers"), QStringLiteral("Locked")).isEmpty());
    }

    // Shift+click: the range from the anchor in the order the panel shows;
    // the anchor stays, the clicked object is active; Ctrl+Shift adds.
    void shiftRangeFollowsTheListOrder()
    {
        SceneViewModel model(nullptr);
        QVERIFY(model.loadAeComp(withKeyframes()));
        QVariantList order;
        for (const QVariant &t : model.timeline().value(QStringLiteral("tracks")).toList())
            order << t.toMap().value(QStringLiteral("objectId"));
        QVERIFY(order.size() >= 8);
        model.select(order[2].toLongLong());
        model.selectRange(order[5].toLongLong(), order, false);
        QCOMPARE(model.selectedObjectIds().size(), 4);
        QCOMPARE(model.selectedId(), order[5].toLongLong());
        for (int i = 2; i <= 5; ++i)
            QVERIFY(model.selectedObjectIds().contains(order[i]));
        // From the same anchor upwards: replaces, not extends.
        model.selectRange(order[0].toLongLong(), order, false);
        QCOMPARE(model.selectedObjectIds().size(), 3);
        QVERIFY(!model.selectedObjectIds().contains(order[5]));
        // Another order (a panel showing the layers reversed).
        QVariantList reversed = order;
        std::reverse(reversed.begin(), reversed.end());
        model.select(order[1].toLongLong());
        model.selectRange(order[3].toLongLong(), reversed, false);
        QCOMPARE(model.selectedObjectIds().size(), 3);
        // Ctrl toggles; Ctrl+Shift adds a range to it.
        model.select(order[0].toLongLong());
        model.selectObject(order[7].toLongLong(), SceneViewModel::Toggle);
        QCOMPARE(model.selectedObjectIds().size(), 2);
        model.selectRange(order[5].toLongLong(), order, true);
        QCOMPARE(model.selectedObjectIds().size(), 4); // 0, 5, 6, 7
        QVERIFY(model.selectedObjectIds().contains(order[0]));
        QVERIFY(model.selectedObjectIds().contains(order[6]));
        // No anchor in the list: the object alone.
        model.select(0);
        model.selectRange(order[4].toLongLong(), order, false);
        QCOMPARE(model.selectedObjectIds().size(), 1);
    }

    // Delete: an After Effects layer is deleted by the commit (pending,
    // one undo step); its child stays, unparented in place; a locked layer
    // is refused.
    void deleteIsPendingAndUndoable()
    {
        SceneViewModel model(nullptr);
        QVERIFY(model.loadAeComp(withKeyframes()));
        const int before = model.editCount();
        QVERIFY(!trackOf(model, kCardAChild).isEmpty());
        model.select(objectOf(model, kCardA));
        QCOMPARE(model.deleteSelected(), QString());
        QVERIFY(trackOf(model, kCardA).isEmpty());
        QVERIFY(!trackOf(model, kCardAChild).isEmpty()); // the child stays
        QVERIFY(model.editCount() >= before + 2);        // delete + unparent
        QVERIFY(model.editSummary().join(QLatin1Char('\n')).contains(QStringLiteral("delete")));
        QVERIFY(model.canUndoEdit());
        model.undoEdit();
        QCOMPARE(model.editCount(), before);
        QVERIFY(!trackOf(model, kCardA).isEmpty());
        model.select(objectOf(model, kBackground));
        QVERIFY(!model.deleteSelected().isEmpty());
        QCOMPARE(model.editCount(), before);
    }

    // Dragging a number in the Inspector: each step replaces the last, the
    // value stays in range, the end applies the exact final delta, and the
    // whole drag is one undo step. Cancel puts everything back.
    void scrubIsOneUndoStep()
    {
        SceneViewModel model(nullptr);
        QVERIFY(model.loadAeComp(withKeyframes()));
        const qint64 a = objectOf(model, kCardA), rig = objectOf(model, kRig), bg = objectOf(model, kBackground);
        const auto valueOf = [&](qint64 object, const QString &label, int component) {
            model.select(object);
            return inspectorRow(model, QStringLiteral("Transform"), label)
                .value(QStringLiteral("numbers"))
                .toList()
                .value(component, qQNaN())
                .toDouble();
        };
        const QString position = QStringLiteral("Position");
        const double startA = valueOf(a, position, 0), startRig = valueOf(rig, position, 0);
        QVERIFY(std::isfinite(startA) && std::isfinite(startRig));

        // Two layers, Position X: each moves by the same amount from its own start.
        QCOMPARE(model.beginScrub({a, rig}, QStringLiteral("position"), -1, 0), QString());
        QVERIFY(model.scrubbing());
        model.scrubBy(5.0);  // applied at once
        model.scrubBy(10.0); // throttled: waits for the interval...
        model.scrubBy(300.0);
        model.undoEdit(); // refused while dragging
        QVERIFY(model.scrubbing());
        QCOMPARE(trackOf(model, kCardA).value(QStringLiteral("edited")).toBool(), true);
        // ...but the end applies the exact final delta.
        QCOMPARE(model.endScrub(25.5), QString());
        QVERIFY(!model.scrubbing());
        QCOMPARE(valueOf(a, position, 0), startA + 25.5);
        QCOMPARE(valueOf(rig, position, 0), startRig + 25.5);
        QCOMPARE(trackOf(model, kRig).value(QStringLiteral("edited")).toBool(), true);
        // One undo step for the whole drag.
        model.undoEdit();
        QCOMPARE(trackOf(model, kCardA).value(QStringLiteral("edited")).toBool(), false);
        QCOMPARE(trackOf(model, kRig).value(QStringLiteral("edited")).toBool(), false);
        QCOMPARE(valueOf(a, position, 0), startA);

        // Kept in range: Opacity stops at 0.
        QCOMPARE(model.beginScrub({a}, QStringLiteral("opacity"), -1, 0), QString());
        QCOMPARE(model.endScrub(-1000.0), QString());
        QCOMPARE(valueOf(a, QStringLiteral("Opacity"), 0), 0.0);
        model.undoEdit();

        // Cancel: back to the start, nothing to undo.
        QCOMPARE(model.beginScrub({a}, QStringLiteral("position"), -1, 1), QString());
        model.scrubBy(40.0);
        model.cancelScrub();
        QVERIFY(!model.scrubbing());
        QCOMPARE(trackOf(model, kCardA).value(QStringLiteral("edited")).toBool(), false);

        // A locked layer refuses before anything changes; switches cannot be dragged.
        QVERIFY(model.beginScrub({a, bg}, QStringLiteral("opacity"), -1, 0).contains(QStringLiteral("Background")));
        QVERIFY(!model.scrubbing());
        QVERIFY(!model.beginScrub({a}, QStringLiteral("castsShadows"), -1, 0).isEmpty());
        QVERIFY(!model.scrubbing());
    }

    void reorderAndArrange()
    {
        SceneViewModel model(nullptr);
        QVERIFY(model.loadAeComp(withKeyframes()));
        const QList<qint64> original = stack(model);
        const qint64 rig = objectOf(model, kRig), flyer = objectOf(model, kFlyer);
        QCOMPARE(model.moveObjectsTo({rig}, 0), QString());
        QCOMPARE(stack(model).first(), kRig);
        QCOMPARE(trackOf(model, kRig).value(QStringLiteral("edited")).toBool(), true);
        // Only what moved counts as edited, not what shifted.
        QCOMPARE(trackOf(model, original.first()).value(QStringLiteral("edited")).toBool(), false);
        model.undoEdit();
        QCOMPARE(stack(model), original);

        // Arrange, as AE: one step forward, then to the back.
        model.select(flyer);
        const int at = static_cast<int>(original.indexOf(kFlyer));
        QCOMPARE(model.arrangeSelection(QStringLiteral("forward")), QString());
        QCOMPARE(stack(model).indexOf(kFlyer), at - 1);
        QCOMPARE(model.arrangeSelection(QStringLiteral("back")), QString());
        // The locked Background is at the bottom and cannot move.
        const QList<qint64> now = stack(model);
        QVERIFY(now.indexOf(kFlyer) > now.indexOf(kRig));
        QVERIFY(!model.arrangeSelection(QStringLiteral("sideways")).isEmpty());

        // A drop above or below a row moves the layers next to it.
        QCOMPARE(model.dropObjects({rig}, objectOf(model, kCardA), QStringLiteral("below"), true), QString());
        const QList<qint64> dropped = stack(model);
        QCOMPARE(dropped.indexOf(kRig), dropped.indexOf(kCardA) + 1);
    }

    void dropToParentAndUnparent()
    {
        SceneViewModel model(nullptr);
        QVERIFY(model.loadAeComp(withKeyframes()));
        const qint64 a = objectOf(model, kCardA), child = objectOf(model, kCardAChild), flyer = objectOf(model, kFlyer),
                     b = objectOf(model, kCardB);
        // Onto its own child: a parenting loop, refused.
        QVERIFY(!model.dropObjects({a}, child, QStringLiteral("onto"), true).isEmpty());
        // Flyer auto-orients along its path: keeping its position is refused
        // (the edit layer explains why); keeping its values works.
        QVERIFY(model.dropObjects({flyer}, b, QStringLiteral("onto"), true).contains(QStringLiteral("orients")));
        QCOMPARE(model.dropObjects({flyer}, b, QStringLiteral("onto"), false), QString());
        model.select(flyer);
        QCOMPARE(inspectorRow(model, QStringLiteral("Layer"), QStringLiteral("Parent")).value(QStringLiteral("parentObjectId"))
                     .toLongLong(),
                 objectOf(model, kCardB));
        QCOMPARE(model.dropObjects({flyer}, 0, QStringLiteral("root"), false), QString());
        QCOMPARE(inspectorRow(model, QStringLiteral("Layer"), QStringLiteral("Parent")).value(QStringLiteral("parentObjectId"))
                     .toLongLong(),
                 0);
        // Parent choices for two layers leave out both and their children.
        const QVariantList choices = model.parentChoicesFor({a, flyer});
        QVERIFY(choices.size() > 1);
        for (const QVariant &c : choices) {
            const qint64 id = c.toMap().value(QStringLiteral("id")).toLongLong();
            QVERIFY(id != a && id != flyer && id != child);
        }
    }

    void cameraAndLightOptions()
    {
        SceneViewModel model(nullptr);
        QVERIFY(model.loadAeComp(withKeyframes()));
        const qint64 cam = objectOf(model, kCameraOne), light = objectOf(model, kKeyLight);
        model.select(cam);
        const QVariantMap zoom = inspectorRow(model, QStringLiteral("Camera options"), QStringLiteral("Zoom"));
        QCOMPARE(zoom.value(QStringLiteral("kind")).toString(), QStringLiteral("values"));
        QCOMPARE(zoom.value(QStringLiteral("editable")).toBool(), true);
        QVERIFY(inspectorRow(model, QStringLiteral("Transform"), QStringLiteral("Opacity")).isEmpty());
        QCOMPARE(model.setComponents({cam}, QStringLiteral("zoom"), -1, 0, 1500.0), QString());
        QCOMPARE(inspectorRow(model, QStringLiteral("Camera options"), QStringLiteral("Zoom"))
                     .value(QStringLiteral("numbers")).toList()[0].toDouble(),
                 1500.0);
        QCOMPARE(model.setComponents({cam}, QStringLiteral("depthOfField"), -1, 0, 1.0), QString());
        QCOMPARE(inspectorRow(model, QStringLiteral("Camera options"), QStringLiteral("Depth of Field"))
                     .value(QStringLiteral("checked")).toBool(),
                 true);
        QVERIFY(!model.setComponents({cam}, QStringLiteral("zoom"), -1, 0, -5.0).isEmpty());

        model.select(light);
        QCOMPARE(model.setColor({light}, QStringLiteral("color"), QStringLiteral("#FF8000")), QString());
        QCOMPARE(inspectorRow(model, QStringLiteral("Light options"), QStringLiteral("Color")).value(QStringLiteral("hex"))
                     .toString(),
                 QStringLiteral("#FF8000"));
        QVERIFY(!model.setColor({light}, QStringLiteral("color"), QStringLiteral("orange")).isEmpty());
        QCOMPARE(model.setComponents({light}, QStringLiteral("intensity"), -1, 0, 150.0), QString());
        // A camera option on a light is refused.
        QVERIFY(!model.setComponents({light}, QStringLiteral("zoom"), -1, 0, 900.0).isEmpty());
    }

    // A damaged rig file is kept, not replaced by the next save, and saves
    // that fail are reported until they work again.
    void damagedAndUnwritableFilesAreReported()
    {
        QTemporaryDir dir;
        const auto write = [](const QString &path, const QByteArray &bytes) {
            QFile f(path);
            return f.open(QIODevice::WriteOnly) && f.write(bytes) == bytes.size();
        };
        const auto damagedIn = [&](const QString &name) {
            return QDir(dir.path()).entryList({name + QStringLiteral(".damaged-*")}, QDir::Files);
        };
        const QByteArray half = "{\"version\": 1, \"comps\": {\"other project";
        const QString cameras = dir.filePath(QStringLiteral("cameras.json"));
        const QString pending = dir.filePath(QStringLiteral("pending.json"));
        QVERIFY(write(cameras, half));
        QVERIFY(write(pending, half));

        SceneViewModel model(nullptr);
        spatialae::ui::ViewportController &view = *model.view();
        model.setNativeStore(dir.filePath(QStringLiteral("native")));
        view.setCameraStorage(cameras);
        model.setRecoveryFile(pending);
        QVERIFY(!model.recoveryProblem().isEmpty());
        QCOMPARE(damagedIn(QStringLiteral("pending.json")).size(), 1);
        QVERIFY(model.loadAeComp(withKeyframes()));
        QVERIFY(!view.rigs()->storageProblem().isEmpty());

        QVERIFY(!view.newRig(QStringLiteral("orbit")).isEmpty());
        QTRY_COMPARE(damagedIn(QStringLiteral("cameras.json")).size(), 1);
        QFile kept(dir.filePath(damagedIn(QStringLiteral("cameras.json")).first()));
        QVERIFY(kept.open(QIODevice::ReadOnly));
        QCOMPARE(kept.readAll(), half);
        QTRY_VERIFY(QFile::exists(cameras));

        // A folder that is not there cannot be written to; later it can.
        const QString gone = dir.filePath(QStringLiteral("gone"));
        view.setCameraStorage(gone + QStringLiteral("/cameras.json"));
        QVERIFY(view.rigs()->storageProblem().isEmpty());
        const QString rig = view.newRig(QStringLiteral("orbit"));
        QVERIFY(!rig.isEmpty());
        QTRY_VERIFY(!view.rigs()->storageProblem().isEmpty());
        QVERIFY(QDir().mkpath(gone));
        QTRY_VERIFY_WITH_TIMEOUT(view.rigs()->storageProblem().isEmpty(), 8000); // it tries again by itself
        QVERIFY(QFile::exists(gone + QStringLiteral("/cameras.json")));

        // Pending edits: the same, with a folder where the file should be.
        const QString blocked = dir.filePath(QStringLiteral("blocked"));
        model.setRecoveryFile(blocked);
        QVERIFY(QDir().mkpath(blocked + QStringLiteral("/x")));
        const qint64 light = objectOf(model, kKeyLight);
        QCOMPARE(model.setComponents({light}, QStringLiteral("intensity"), -1, 0, 150.0), QString());
        QTRY_VERIFY(!model.recoveryProblem().isEmpty());
        QVERIFY(QDir(blocked).removeRecursively());
        QTRY_VERIFY_WITH_TIMEOUT(model.recoveryProblem().isEmpty(), 8000);
        QVERIFY(QFileInfo(blocked).isFile());
    }

    // Camera rigs, switching cameras and bookmarks move only the view: no
    // pending AE edit, no scene object changed. A rig aimed at a layer
    // follows it; rigs and bookmarks are kept per comp.
    void cameraRigsNeverTouchTheScene()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString file = dir.filePath(QStringLiteral("cameras.json"));
        const QString native = dir.filePath(QStringLiteral("native"));
        SceneViewModel model(nullptr);
        spatialae::ui::ViewportController &view = *model.view();
        model.setNativeStore(native);
        view.setCameraStorage(file);
        QVERIFY(model.loadAeComp(withKeyframes()));
        const auto before = worldMatrices(model);
        QCOMPARE(model.editCount(), 0);
        QCOMPARE(view.camera(), QStringLiteral("free"));

        // An AE camera: looked through, and left (not moved) by navigating.
        const QString aeKey = QStringLiteral("ae:%1").arg(kCameraOne);
        bool listed = false;
        for (const QVariant &c : view.cameraChoices())
            listed |= c.toMap().value(QStringLiteral("key")).toString() == aeKey;
        QVERIFY(listed);
        QVERIFY(view.switchTo(aeKey));
        QCOMPARE(view.camera(), aeKey);
        QVERIFY(!view.cameraName().isEmpty());
        view.orbit(40, 15);
        view.pan(10, 5);
        QCOMPARE(view.camera(), QStringLiteral("free"));
        QCOMPARE(worldMatrices(model), before);

        // Each rig mode: created from the view, steered, switched.
        QStringList ids;
        for (const QString mode : {QStringLiteral("free"), QStringLiteral("orbit"), QStringLiteral("advanced")}) {
            const QVector3D eye = view.position();
            const QString id = view.newRig(mode);
            QVERIFY(!id.isEmpty());
            ids << id;
            QCOMPARE(view.camera(), QStringLiteral("rig:") + id);
            QCOMPARE(view.activeRig(), id);
            QVERIFY2(near(view.position(), eye), qPrintable(mode)); // made where the view was
            const QVector3D start = view.position();
            const QQuaternion turn = view.rotation();
            view.orbit(60, -20);
            view.look(10, 5);
            view.pan(30, 12);
            view.dolly(1.5);
            QVERIFY(view.fly(1, 0.5, 0.25));
            QCOMPARE(view.camera(), QStringLiteral("rig:") + id); // still on the rig
            QVERIFY(!near(view.position(), start) || !qFuzzyCompare(view.rotation(), turn));
            // The view is the rig's pose.
            const QVariantMap rig = view.rigs()->rig(id);
            QCOMPARE(rig.value(QStringLiteral("mode")).toString(), mode);
            // Changing mode keeps the view.
            const QVector3D at = view.position();
            const QString other = mode == QLatin1String("free") ? QStringLiteral("orbit") : QStringLiteral("free");
            QCOMPARE(view.rigs()->setRigMode(id, other), QString());
            QVERIFY2(near(view.position(), at), qPrintable(mode));
            QCOMPARE(view.rigs()->setRigMode(id, mode), QString());
            QVERIFY2(near(view.position(), at), qPrintable(mode));
            QCOMPARE(model.editCount(), 0);
            QCOMPARE(worldMatrices(model), before);
        }
        QCOMPARE(view.rigs()->setup().rigs.size(), 3);

        // Parameters: kept within range; the lens in AE's terms.
        const QString orbitRig = ids[1];
        QVERIFY(view.switchTo(QStringLiteral("rig:") + orbitRig));
        QCOMPARE(view.rigs()->setRigValue(orbitRig, QStringLiteral("elevation"), 400), QString());
        QCOMPARE(view.rigs()->rig(orbitRig).value(QStringLiteral("elevation")).toDouble(), 400.0); // more than a turn
        QCOMPARE(view.rigs()->setRigValue(orbitRig, QStringLiteral("elevation"), 30), QString());
        QCOMPARE(view.rigs()->setRigValue(orbitRig, QStringLiteral("focalLength"), 50), QString());
        QVERIFY(std::abs(view.rigs()->rig(orbitRig).value(QStringLiteral("focalLength")).toDouble() - 50) < 1e-6);
        QVERIFY(!view.rigs()->setRigValue(orbitRig, QStringLiteral("nonsense"), 1).isEmpty());
        QVERIFY(!view.rigs()->setRigValue(orbitRig, QStringLiteral("zoom"), QStringLiteral("abc")).isEmpty());

        // Aimed at a layer, the rig is placed where the layer is: a rig made
        // of layers does not follow it (docs/decisions/0002); aiming again
        // does. Moving the layer is a pending edit, the only one here.
        model.select(objectOf(model, kCardA));
        QCOMPARE(view.aimRigAtSelection(), QString());
        QCOMPARE(view.rigs()->rig(orbitRig).value(QStringLiteral("targetLayerId")).toLongLong(), kCardA);
        const QVector3D aimed = view.position();
        const QQuaternion aimedTurn = view.rotation();
        const auto sameTurn = [](const QQuaternion &a, const QQuaternion &b) {
            return std::abs(QQuaternion::dotProduct(a, b)) > 1.0f - 1e-5f;
        };
        QCOMPARE(model.setComponents({objectOf(model, kCardA)}, QStringLiteral("position"), -1, 0, 1500.0), QString());
        QCOMPARE(model.editCount(), 1);
        QCOMPARE(view.camera(), QStringLiteral("rig:") + orbitRig);
        QVERIFY(near(view.position(), aimed));
        QVERIFY(sameTurn(view.rotation(), aimedTurn));
        // Aimed again: the camera stays and turns to where the layer is now.
        model.select(objectOf(model, kCardA));
        QCOMPARE(view.aimRigAtSelection(), QString());
        QVERIFY(near(view.position(), aimed));
        QVERIFY(!sameTurn(view.rotation(), aimedTurn));
        model.undoEdit(); // the aim
        QVERIFY(sameTurn(view.rotation(), aimedTurn));
        model.undoEdit(); // the move
        QCOMPARE(model.editCount(), 0);
        QVERIFY(near(view.position(), aimed));
        QCOMPARE(worldMatrices(model), before);

        // Switching: free view, AE cameras in layer order, the rigs, then
        // around again.
        view.freeView();
        QCOMPARE(view.camera(), QStringLiteral("free"));
        QStringList expected;
        for (const QVariant &c : view.cameraChoices())
            expected << c.toMap().value(QStringLiteral("key")).toString();
        QCOMPARE(expected.first(), QStringLiteral("free"));
        QVERIFY(expected.contains(aeKey));
        QCOMPARE(expected.mid(expected.size() - 3),
                 QStringList({QStringLiteral("rig:") + ids[0], QStringLiteral("rig:") + ids[1], QStringLiteral("rig:") + ids[2]}));
        QStringList seen{view.camera()};
        for (qsizetype i = 1; i < expected.size(); ++i) {
            view.nextCamera(1);
            seen << view.camera();
        }
        QCOMPARE(seen, expected);
        view.nextCamera(1);
        QCOMPARE(view.camera(), QStringLiteral("free"));
        view.nextCamera(-1);
        QCOMPARE(view.camera(), QStringLiteral("rig:") + ids[2]);

        // Bookmarks: save, wander off, come back.
        view.freeView();
        view.orbit(-80, 20);
        const QVector3D marked = view.position();
        const QQuaternion markedTurn = view.rotation();
        const QString bookmark = view.addBookmark();
        QVERIFY(!bookmark.isEmpty());
        view.orbit(120, -40);
        view.dolly(3);
        QVERIFY(!near(view.position(), marked));
        QVERIFY(view.goToBookmarkNumber(1));
        QVERIFY(near(view.position(), marked));
        QVERIFY(qFuzzyCompare(view.rotation(), markedTurn) || qFuzzyCompare(view.rotation(), -markedTurn));
        QVERIFY(!view.goToBookmarkNumber(2));
        QCOMPARE(view.rigs()->renameBookmark(bookmark, QStringLiteral("Wide")), QString());

        // Deleting the rig looked through leaves the view where it was.
        QVERIFY(view.switchTo(QStringLiteral("rig:") + ids[0]));
        const QVector3D last = view.position();
        QVERIFY(view.rigs()->deleteRig(ids[0]));
        QCOMPARE(view.camera(), QStringLiteral("free"));
        QVERIFY(near(view.position(), last));
        QCOMPARE(model.editCount(), 0);
        QCOMPARE(worldMatrices(model), before);

        // Kept for this comp (as SpatialAe layers): another session finds them.
        view.rigs()->flush();
        model.flushNative();
        SceneViewModel again(nullptr);
        again.setNativeStore(native);
        again.view()->setCameraStorage(file);
        QVERIFY(again.loadAeComp(withKeyframes()));
        QCOMPARE(again.view()->rigs()->setup().rigs.size(), 2);
        QCOMPARE(again.view()->rigs()->setup().bookmarks.size(), 1);
        QCOMPARE(again.view()->rigs()->setup().bookmarks[0].name, QStringLiteral("Wide"));
        QCOMPARE(again.view()->rigs()->rig(orbitRig).value(QStringLiteral("targetLayerId")).toLongLong(), kCardA);
        // Another comp has its own (none).
        QJsonObject other = withKeyframes();
        QJsonObject comp = other.value(QStringLiteral("comp")).toObject();
        comp.insert(QStringLiteral("id"), 999999);
        other.insert(QStringLiteral("comp"), comp);
        QVERIFY(again.loadAeComp(other));
        QCOMPARE(again.view()->rigs()->setup().rigs.size(), 0);
    }

    // A rig applied to an AE camera: pending edits that make the camera see
    // what the rig sees; one Ctrl+Z step. Ctrl+Z undoes rig changes and AE
    // edits in the order they were made.
    void rigAppliedToAeCameraAndUndoOrder()
    {
        SceneViewModel model(nullptr);
        spatialae::ui::ViewportController &view = *model.view();
        spatialae::ui::CameraRigs &rigs = *view.rigs();
        QVERIFY(model.loadAeComp(withKeyframes()));
        const auto before = worldMatrices(model);
        QVERIFY(!model.canUndoEdit());

        // 1: a rig (an undo step of its own).
        view.orbit(35, 10);
        const QString id = view.newRig(QStringLiteral("orbit"));
        QVERIFY(!id.isEmpty());
        QVERIFY(model.canUndoEdit());
        QCOMPARE(rigs.setRigValue(id, QStringLiteral("roll"), 8.0), QString());
        QCOMPARE(rigs.setRigValue(id, QStringLiteral("zoom"), 1900.0), QString());
        QCOMPARE(model.editCount(), 0);

        // 2: applied to both AE cameras (two-node 42, one-node 41).
        for (const qint64 layer : {qint64(42), kCameraOne}) {
            const QVariantMap r = view.applyRigToAeCamera(id, layer);
            QVERIFY2(r.value(QStringLiteral("ok")).toBool(), qPrintable(r.value(QStringLiteral("message")).toString()));
            const spatialae::camera::RigPose pose = rigs.pose(*rigs.find(id));
            const spatialae::scene::SceneData &s = model.scene();
            const spatialae::scene::ObjectId cam{static_cast<quint64>(objectOf(model, layer))};
            const spatialae::math::Mat4 w = *s.worldMatrix(cam);
            QVERIFY(((w.mapPoint({0, 0, 0})) - pose.position).length() < 1e-6);
            for (const spatialae::math::Vec3 axis : {spatialae::math::Vec3{1, 0, 0}, spatialae::math::Vec3{0, 1, 0}})
                QVERIFY((w.mapDirection(axis).normalized() - pose.rotation.rotate(axis)).length() < 1e-6);
            QCOMPARE(s.object(cam)->camera()->zoom, 1900.0);
            // Applying again changes nothing more.
            const int edits = model.editCount();
            QVERIFY(view.applyRigToAeCamera(id, layer).value(QStringLiteral("ok")).toBool());
            QCOMPARE(model.editCount(), edits);
        }
        QVERIFY(model.editCount() > 0);
        // Only the two cameras moved.
        const auto applied = worldMatrices(model);
        for (auto it = before.cbegin(); it != before.cend(); ++it)
            if (it.key() != 42 && it.key() != kCameraOne)
                QCOMPARE(applied.value(it.key()), it.value());
        // Refused: not a camera, an unknown rig.
        QVERIFY(!view.applyRigToAeCamera(id, kCardA).value(QStringLiteral("ok")).toBool());
        QVERIFY(!view.applyRigToAeCamera(QStringLiteral("nope"), 42).value(QStringLiteral("ok")).toBool());

        // 3: the rig changes again: a dragged value is one step.
        for (double d = 1; d <= 5; ++d)
            QCOMPARE(rigs.setRigValue(id, QStringLiteral("azimuth"), 10.0 * d), QString());
        QCOMPARE(rigs.rig(id).value(QStringLiteral("azimuth")).toDouble(), 50.0);

        // Undo: the azimuth drag (rig), then camera 41, then camera 42 (AE),
        // then zoom, roll and the new rig.
        const int edits = model.editCount();
        model.undoEdit();
        QVERIFY(rigs.rig(id).value(QStringLiteral("azimuth")).toDouble() != 50.0);
        QCOMPARE(model.editCount(), edits);
        model.undoEdit();
        model.undoEdit();
        QCOMPARE(model.editCount(), 0);
        QCOMPARE(worldMatrices(model), before);
        QCOMPARE(rigs.rig(id).value(QStringLiteral("zoom")).toDouble(), 1900.0);
        model.undoEdit();
        QVERIFY(rigs.rig(id).value(QStringLiteral("zoom")).toDouble() != 1900.0);
        model.undoEdit();
        QCOMPARE(rigs.rig(id).value(QStringLiteral("roll")).toDouble(), 0.0);
        QCOMPARE(view.activeRig(), id);
        model.undoEdit();
        QVERIFY(!rigs.find(id)); // the rig is gone, and the view left it
        QVERIFY(view.activeRig().isEmpty());
        QVERIFY(!model.canUndoEdit());

        // A drag back to where it started leaves no step; delete comes back.
        const QString again = view.newRig(QStringLiteral("free"));
        const double x = rigs.rig(again).value(QStringLiteral("position")).toList().value(0).toDouble();
        QCOMPARE(rigs.setRigValue(again, QStringLiteral("positionX"), x + 40), QString());
        QCOMPARE(rigs.setRigValue(again, QStringLiteral("positionX"), x), QString());
        QVERIFY(rigs.deleteRig(again));
        model.undoEdit();
        QVERIFY(rigs.find(again));
        model.undoEdit(); // the creation: the empty drag was no step
        QVERIFY(!rigs.find(again));
        QVERIFY(!model.canUndoEdit());
    }

    // Rigs kept by an older SpatialAe (cameras.json) become SpatialAe layers once,
    // with a copy of cameras.json kept and no undo step; Path rigs stay
    // where they are. Redo, and a rig's layer opening its rig.
    void nativeRigsMigrateRedoAndOpen()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString file = dir.filePath(QStringLiteral("cameras.json"));
        const QString native = dir.filePath(QStringLiteral("native"));
        QString key;
        {
            SceneViewModel probe(nullptr);
            probe.view()->setCameraStorage(file);
            QVERIFY(probe.loadAeComp(withKeyframes()));
            key = probe.view()->rigs()->comp();
        }
        QVERIFY(!key.isEmpty());
        spatialae::camera::CameraSetup old;
        spatialae::camera::CameraRig orbit;
        orbit.id = QStringLiteral("{aaaaaaaa-0000-4000-8000-000000000001}");
        orbit.name = QStringLiteral("Old Orbit");
        orbit.mode = spatialae::camera::RigMode::Orbit;
        orbit.target = {0, {960.0, 540.0, 0.0}};
        orbit.azimuth = 30.0;
        orbit.elevation = 12.0;
        orbit.distance = 1800.0;
        orbit.zoom = 1500.0;
        old.rigs << orbit;
        spatialae::camera::CameraRig path = orbit;
        path.id = QStringLiteral("{aaaaaaaa-0000-4000-8000-000000000002}");
        path.name = QStringLiteral("Old Path");
        path.mode = spatialae::camera::RigMode::Path;
        path.path.id = path.id;
        path.path.name = path.name;
        for (const double x : {200.0, 1700.0}) {
            spatialae::camera::PathPoint p;
            p.position = {x, 540.0, -1500.0};
            p.time = x / 1000.0;
            path.path.points << p;
        }
        old.rigs << path;
        {
            QFile f(file);
            QVERIFY(f.open(QIODevice::WriteOnly));
            const QJsonObject comps{{key, spatialae::camera::cameraSetupToJson(old)}};
            f.write(QJsonDocument(QJsonObject{{QStringLiteral("version"), 1}, {QStringLiteral("comps"), comps}}).toJson());
        }

        SceneViewModel model(nullptr);
        spatialae::ui::ViewportController &view = *model.view();
        spatialae::ui::CameraRigs &rigs = *view.rigs();
        model.setNativeStore(native);
        view.setCameraStorage(file);
        QVERIFY(model.loadAeComp(withKeyframes()));
        QCoreApplication::processEvents();
        // Unified rigs stay single layers inside SpatialAe (never expanded into native stacks on load).
        QVERIFY(!rigs.isNative(orbit.id));
        QVERIFY(!rigs.isNative(path.id));
        QCOMPARE(rigs.setup().rigs.size(), 2);
        const QVariantMap moved = rigs.rig(orbit.id);
        QCOMPARE(moved.value(QStringLiteral("name")).toString(), orbit.name);
        QVERIFY(std::abs(moved.value(QStringLiteral("azimuth")).toDouble() - 30.0) < 1e-6);
        QVERIFY(std::abs(moved.value(QStringLiteral("distance")).toDouble() - 1800.0) < 1e-6);
        QVERIFY(std::abs(moved.value(QStringLiteral("zoom")).toDouble() - 1500.0) < 1e-6);
        QCOMPARE(model.editCount(), 0);

        // Undo and redo of a unified rig change.
        QCOMPARE(rigs.setRigValue(orbit.id, QStringLiteral("azimuth"), 75.0), QString());
        QVERIFY(model.canUndoEdit());
        QVERIFY(!model.canRedoEdit());
        model.undoEdit();
        QVERIFY(std::abs(rigs.rig(orbit.id).value(QStringLiteral("azimuth")).toDouble() - 30.0) < 1e-6);
        QVERIFY(model.canRedoEdit());
        model.redoEdit();
        QVERIFY(std::abs(rigs.rig(orbit.id).value(QStringLiteral("azimuth")).toDouble() - 75.0) < 1e-6);
        QVERIFY(!model.canRedoEdit());
        QCOMPARE(model.editCount(), 0); // unified rigs are not raw AE edits

        // A stopwatch on a unified rig keys it directly.
        QCOMPARE(rigs.toggleRigKey(orbit.id, QStringLiteral("azimuth")), QString());
        QCOMPARE(rigs.rigKeys(orbit.id, QStringLiteral("azimuth")).size(), 1);
        model.undoEdit();
        QCOMPARE(rigs.rigKeys(orbit.id, QStringLiteral("azimuth")).size(), 0);

        // Another session reloads both unified rigs intact.
        model.flushNative();
        rigs.flush();
        SceneViewModel again(nullptr);
        again.setNativeStore(native);
        again.view()->setCameraStorage(file);
        QVERIFY(again.loadAeComp(withKeyframes()));
        QCoreApplication::processEvents();
        QVERIFY(!again.view()->rigs()->isNative(orbit.id));
        QCOMPARE(again.view()->rigs()->setup().rigs.size(), 2);
        QVERIFY(std::abs(again.view()->rigs()->rig(orbit.id).value(QStringLiteral("azimuth")).toDouble() - 75.0) < 1e-6);
    }

    void committedRigKeepsSingleEditableTrackAndHidesBakedAeLayers()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString file = dir.filePath(QStringLiteral("cameras.json"));
        const QString nativeDir = dir.filePath(QStringLiteral("native"));

        // Clone a real null and camera from the captured fixture so every AE field is valid.
        QJsonObject base = withKeyframes();
        QJsonArray layers = base.value(QStringLiteral("layers")).toArray();
        QJsonObject nullTemplate, camTemplate;
        for (const QJsonValue &lv : std::as_const(layers)) {
            const QJsonObject lo = lv.toObject();
            const QString t = lo.value(QStringLiteral("objectType")).toString();
            const QJsonArray f = lo.value(QStringLiteral("flags")).toArray();
            if (nullTemplate.isEmpty() && f.contains(QStringLiteral("null")))
                nullTemplate = lo;
            if (camTemplate.isEmpty() && t == QLatin1String("camera"))
                camTemplate = lo;
        }
        QVERIFY(!nullTemplate.isEmpty());
        QVERIFY(!camTemplate.isEmpty());
        auto cloneLayer = [](QJsonObject tmpl, qint64 id, const QString &name, int index, qint64 parentId) {
            tmpl.insert(QStringLiteral("id"), static_cast<double>(id));
            tmpl.insert(QStringLiteral("index"), index);
            tmpl.insert(QStringLiteral("name"), name);
            tmpl.insert(QStringLiteral("parentId"), static_cast<double>(parentId));
            return tmpl;
        };
        const int baseCount = static_cast<int>(layers.size());
        constexpr qint64 kBakedRoot = 9001;
        constexpr qint64 kBakedAz = 9002;
        constexpr qint64 kBakedEl = 9003;
        constexpr qint64 kBakedCam = 9004;
        layers.append(cloneLayer(nullTemplate, kBakedRoot, QStringLiteral("Hero Orbit Root"), baseCount, 0));
        layers.append(cloneLayer(nullTemplate, kBakedAz, QStringLiteral("Hero Orbit Azimuth"), baseCount + 1, kBakedRoot));
        layers.append(cloneLayer(nullTemplate, kBakedEl, QStringLiteral("Hero Orbit Elevation"), baseCount + 2, kBakedAz));
        layers.append(cloneLayer(camTemplate, kBakedCam, QStringLiteral("Hero Orbit"), baseCount + 3, kBakedEl));
        base.insert(QStringLiteral("layers"), layers);
        QJsonObject compObj = base.value(QStringLiteral("comp")).toObject();
        compObj.insert(QStringLiteral("layerCount"), layers.size());
        base.insert(QStringLiteral("comp"), compObj);

        const int ordinaryLayerCount = baseCount;

        // First load once to compute the comp storage key and fingerprint.
        QString key;
        spatialae::sync::NativeCompFingerprint fp;
        {
            SceneViewModel probe(nullptr);
            probe.view()->setCameraStorage(file);
            QVERIFY(probe.loadAeComp(base));
            key = probe.view()->rigs()->comp();
            fp = spatialae::sync::NativeCompFingerprint::of(probe.editSession().base().comp);
        }

        // Persist a unified committed rig with keyframes in cameras.json.
        spatialae::camera::CameraRig rig;
        rig.id = QStringLiteral("{bbbbbbbb-0000-4000-8000-000000000001}");
        rig.name = QStringLiteral("Hero Orbit");
        rig.mode = spatialae::camera::RigMode::Orbit;
        rig.target = {0, {960.0, 540.0, 0.0}};
        rig.azimuth = 15.0;
        rig.elevation = 10.0;
        rig.distance = 1800.0;
        rig.zoom = 1500.0;
        rig.inPoint = 0.5;
        rig.outPoint = 4.0;
        spatialae::anim::Keyframe k0, k1;
        k0.time = 0.5; k0.value = spatialae::anim::Value::scalar(0.0);
        k1.time = 2.5; k1.value = spatialae::anim::Value::scalar(90.0);
        QCOMPARE(spatialae::camera::setRigKeys(rig, u"azimuth", {k0, k1}), QString());
        spatialae::camera::CameraSetup setup;
        setup.rigs << rig;
        {
            QFile f(file);
            QVERIFY(f.open(QIODevice::WriteOnly));
            QJsonObject saved = spatialae::camera::cameraSetupToJson(setup);
            saved.insert(QStringLiteral("committed"), spatialae::camera::cameraSetupToJson(setup)); // as committed
            const QJsonObject comps{{key, saved}};
            f.write(QJsonDocument(QJsonObject{{QStringLiteral("version"), 1}, {QStringLiteral("comps"), comps}}).toJson());
        }

        // Persist the baked-output tags for the 4 AE layers in NativeStore.
        spatialae::sync::NativeStore store(nativeDir);
        spatialae::sync::NativeCompData nData;
        nData.uuid = spatialae::sync::NativeStore::newUuid();
        nData.fingerprint = fp;
        nData.aeTags.insert(kBakedRoot, {QStringLiteral("spatialae:rig=") + rig.id, QStringLiteral("spatialae:part=root"), QString::fromLatin1(spatialae::sync::kBakedOutputTag)});
        nData.aeTags.insert(kBakedAz, {QStringLiteral("spatialae:rig=") + rig.id, QStringLiteral("spatialae:part=azimuth"), QString::fromLatin1(spatialae::sync::kBakedOutputTag)});
        nData.aeTags.insert(kBakedEl, {QStringLiteral("spatialae:rig=") + rig.id, QStringLiteral("spatialae:part=elevation"), QString::fromLatin1(spatialae::sync::kBakedOutputTag)});
        nData.aeTags.insert(kBakedCam, {QStringLiteral("spatialae:rig=") + rig.id, QStringLiteral("spatialae:part=camera"), QStringLiteral("spatialae:mode=orbit"), QString::fromLatin1(spatialae::sync::kBakedOutputTag)});
        QVERIFY(store.save(nData).isEmpty());

        SceneViewModel model(nullptr);
        model.setNativeStore(nativeDir);
        model.view()->setCameraStorage(file);
        QVERIFY(model.loadAeComp(base));

        // 1. Original unified rig stays visible & editable (NOT hijacked into m_native) with all keyframes & span intact.
        spatialae::ui::CameraRigs &rigs = *model.view()->rigs();
        QVERIFY(!rigs.isNative(rig.id));
        QCOMPARE(rigs.setup().rigs.size(), 1);
        QCOMPARE(rigs.rigKeys(rig.id, QStringLiteral("azimuth")).size(), 2);
        QVERIFY(rigs.rig(rig.id).value(QStringLiteral("committedToAe")).toBool());
        QCOMPARE(rigs.rig(rig.id).value(QStringLiteral("inPoint")).toDouble(), 0.5);
        QCOMPARE(rigs.rig(rig.id).value(QStringLiteral("outPoint")).toDouble(), 4.0);
        const QVariantList rigTracks = model.keys()->rigTracks();
        QCOMPARE(rigTracks.size(), 1);
        QCOMPARE(rigTracks.first().toMap().value(QStringLiteral("rigId")).toString(), rig.id);
        QCOMPARE(rigTracks.first().toMap().value(QStringLiteral("keyCount")).toInt(), 2);

        // 2. Generated AE baked-output layers are hidden; all ordinary AE layers (including cameras/nulls) remain visible.
        QCOMPARE(model.hiddenObjects().size(), 4);
        const QVariantList tracks = model.timeline().value(QStringLiteral("tracks")).toList();
        QCOMPARE(tracks.size(), ordinaryLayerCount);
        for (const QVariant &tv : tracks) {
            const qint64 lid = tv.toMap().value(QStringLiteral("layerId")).toLongLong();
            QVERIFY(lid != kBakedRoot && lid != kBakedAz && lid != kBakedEl && lid != kBakedCam);
        }

        // 3. Refreshing after the generated AE camera is deleted keeps the unified rig intact and marks it ready to re-commit.
        QJsonObject withoutBaked = withKeyframes();
        QVERIFY(model.loadAeComp(withoutBaked));
        QVERIFY(!rigs.isNative(rig.id));
        QCOMPARE(rigs.rigKeys(rig.id, QStringLiteral("azimuth")).size(), 2);
        QVERIFY(!rigs.rig(rig.id).value(QStringLiteral("committedToAe")).toBool());
        QCOMPARE(model.keys()->rigTracks().size(), 1);
        QCOMPARE(model.hiddenObjects().size(), 0);
    }

    void projectAndTimecode()
    {
        SceneViewModel model(nullptr);
        QCOMPARE(model.projectName(), QString());
        QVERIFY(model.loadAeComp(withKeyframes()));
        QCOMPARE(model.projectName(), QStringLiteral("Shots.aep"));
        QCOMPARE(model.projectPath(), QStringLiteral("C:/Work/Shots.aep"));
        QCOMPARE(model.timecodeAt(4.0), QStringLiteral("0:00:04:00"));
        QCOMPARE(model.timecodeAt(2.48), QStringLiteral("0:00:02:12"));
    }
};

QTEST_GUILESS_MAIN(TestSceneViewModel)
#include "tst_sceneviewmodel.moc"

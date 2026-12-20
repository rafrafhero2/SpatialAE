// The scene view model's data for the editor UI: the timeline (layer spans
// and keyframes as read, pending edits marked), project information,
// timecodes, and the Scene panel / Inspector edits (rename, switches,
// reorder, parenting, camera and light options, several layers at once),
// and camera rigs, switching and bookmarks, which never touch the scene.
// No QML and no After Effects connection.
#include "SceneViewModel.h"
#include "ViewportController.h"

#include <QtCore/QFile>
#include <QtCore/QJsonArray>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtCore/QTemporaryDir>
#include <QtTest/QTest>

#include <algorithm>

using raf3d::ui::SceneViewModel;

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
    QFile file(QString::fromUtf8(RAF3D_AE_COMPS_DIR) + QStringLiteral("/live-ae26.3-read-test-hd.json"));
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
QHash<qint64, raf3d::math::Mat4> worldMatrices(const SceneViewModel &model)
{
    QHash<qint64, raf3d::math::Mat4> out;
    const raf3d::scene::SceneData &s = model.scene();
    for (const raf3d::scene::ObjectId id : s.depthFirstOrder())
        if (const auto m = s.worldMatrix(id))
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

    // Camera rigs, switching cameras and bookmarks move only the view: no
    // pending AE edit, no scene object changed. A rig aimed at a layer
    // follows it; rigs and bookmarks are kept per comp.
    void cameraRigsNeverTouchTheScene()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString file = dir.filePath(QStringLiteral("cameras.json"));
        SceneViewModel model(nullptr);
        raf3d::ui::ViewportController &view = *model.view();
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
        QCOMPARE(view.rigs()->rig(orbitRig).value(QStringLiteral("elevation")).toDouble(), 89.9);
        QCOMPARE(view.rigs()->setRigValue(orbitRig, QStringLiteral("focalLength"), 50), QString());
        QVERIFY(std::abs(view.rigs()->rig(orbitRig).value(QStringLiteral("focalLength")).toDouble() - 50) < 1e-6);
        QVERIFY(!view.rigs()->setRigValue(orbitRig, QStringLiteral("nonsense"), 1).isEmpty());
        QVERIFY(!view.rigs()->setRigValue(orbitRig, QStringLiteral("zoom"), QStringLiteral("abc")).isEmpty());

        // Aimed at a layer, the rig follows it when the layer moves (here
        // by a pending edit, which is the only thing that adds an edit).
        model.select(objectOf(model, kCardA));
        QCOMPARE(view.aimRigAtSelection(), QString());
        QCOMPARE(view.rigs()->rig(orbitRig).value(QStringLiteral("targetLayerId")).toLongLong(), kCardA);
        const QVector3D aimed = view.position();
        QCOMPARE(model.setComponents({objectOf(model, kCardA)}, QStringLiteral("position"), -1, 0, 1500.0), QString());
        QCOMPARE(model.editCount(), 1);
        QCOMPARE(view.camera(), QStringLiteral("rig:") + orbitRig);
        QVERIFY(!near(view.position(), aimed));
        model.undoEdit();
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

        // Kept for this comp: another session finds them.
        view.rigs()->flush();
        SceneViewModel again(nullptr);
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
        raf3d::ui::ViewportController &view = *model.view();
        raf3d::ui::CameraRigs &rigs = *view.rigs();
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
            const raf3d::camera::RigPose pose = rigs.pose(*rigs.find(id));
            const raf3d::scene::SceneData &s = model.scene();
            const raf3d::scene::ObjectId cam{static_cast<quint64>(objectOf(model, layer))};
            const raf3d::math::Mat4 w = *s.worldMatrix(cam);
            QVERIFY(((w.mapPoint({0, 0, 0})) - pose.position).length() < 1e-6);
            for (const raf3d::math::Vec3 axis : {raf3d::math::Vec3{1, 0, 0}, raf3d::math::Vec3{0, 1, 0}})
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

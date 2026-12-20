// The scene view model's data for the editor UI: the timeline (layer spans
// and keyframes as read, pending edits marked), project information and
// timecodes. No QML and no After Effects connection.
#include "SceneViewModel.h"

#include <QtCore/QFile>
#include <QtCore/QJsonArray>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtTest/QTest>

using raf3d::ui::SceneViewModel;

namespace {

constexpr qint64 kCardB = 34;   // separated Position, 2 keys on X
constexpr qint64 kWiggler = 30; // Position expression
constexpr qint64 kFlyer = 28;   // 2 Position keys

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

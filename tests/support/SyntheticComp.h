#pragma once

// Compositions of any size for benchmarks and stability tests: records of a
// real capture (fixtures/ae-comps/live-ae26.3-read-test-hd.json) repeated
// with new ids, places, parents and keys, in the form ae.readComp returns.
// The property records are After Effects' own; the comp itself is made up.

#include <QtCore/QFile>
#include <QtCore/QJsonArray>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>

namespace spatialae::testing {

struct SyntheticOptions
{
    int layers = 200;
    int cameras = 4;
    int parentDepth = 8;  // chains of this many layers, each the parent of the next
    int keyedEvery = 4;   // every n-th layer has Position and Z Rotation keys (0: none)
    int keysPerProperty = 12;
};

inline QJsonObject captureOfReadTest(const QString &compsDirectory)
{
    QFile file(compsDirectory + QStringLiteral("/live-ae26.3-read-test-hd.json"));
    if (!file.open(QIODevice::ReadOnly))
        qFatal("cannot open the HD capture");
    return QJsonDocument::fromJson(file.readAll()).object();
}

inline QJsonObject withValue(QJsonObject record, const QString &group, const QString &property, const QJsonValue &value)
{
    QJsonObject g = record.value(group).toObject();
    QJsonObject p = g.value(property).toObject();
    p.insert(QStringLiteral("value"), value);
    g.insert(property, p);
    record.insert(group, g);
    return record;
}

inline QJsonObject syntheticComp(const QString &compsDirectory, const SyntheticOptions &o = {})
{
    const QJsonObject capture = captureOfReadTest(compsDirectory);
    QJsonObject comp = capture.value(QStringLiteral("comp")).toObject();
    QJsonObject card, cameraLayer;
    for (const QJsonValue &l : capture.value(QStringLiteral("layers")).toArray()) {
        if (l[QStringLiteral("id")].toInt() == 36)
            card = l.toObject();
        if (l[QStringLiteral("id")].toInt() == 42)
            cameraLayer = l.toObject();
    }
    const auto keyed = [&](QJsonObject record, const QString &property, bool spatial, const auto &valueAt) {
        QJsonObject g = record.value(QStringLiteral("transform")).toObject();
        QJsonObject p = g.value(property).toObject();
        QJsonArray keys;
        const QJsonObject ease{{QStringLiteral("speed"), 0.0}, {QStringLiteral("influence"), 33.3}};
        for (int k = 0; k < o.keysPerProperty; ++k) {
            const int frame = k * 240 / std::max(1, o.keysPerProperty - 1);
            QJsonObject key{{QStringLiteral("t"), QJsonArray{frame, 25}},
                            {QStringLiteral("time"), frame / 25.0},
                            {QStringLiteral("value"), valueAt(k)},
                            {QStringLiteral("in"), QStringLiteral("bezier")},
                            {QStringLiteral("out"), QStringLiteral("bezier")},
                            {QStringLiteral("inEase"), QJsonArray{ease}},
                            {QStringLiteral("outEase"), QJsonArray{ease}},
                            {QStringLiteral("flags"), QJsonArray{}}};
            if (spatial) {
                key.insert(QStringLiteral("inTangent"), QJsonArray{-20, 5, 0});
                key.insert(QStringLiteral("outTangent"), QJsonArray{20, -5, 0});
            }
            keys << key;
        }
        p.insert(QStringLiteral("keyframes"), keys);
        p.insert(QStringLiteral("keys"), keys.size());
        p.insert(QStringLiteral("varying"), true);
        p.insert(QStringLiteral("value"), valueAt(0));
        g.insert(property, p);
        record.insert(QStringLiteral("transform"), g);
        return record;
    };

    QJsonArray layers;
    for (int i = 0; i < o.layers; ++i) {
        const bool camera = i < o.cameras;
        const int id = 1000 + i;
        QJsonObject l = camera ? cameraLayer : card;
        l.remove(QStringLiteral("toWorld")); // AE's matrix is another layer's
        l.insert(QStringLiteral("id"), id);
        l.insert(QStringLiteral("index"), i);
        l.insert(QStringLiteral("name"), QStringLiteral("%1 %2").arg(camera ? QStringLiteral("Camera") : QStringLiteral("Layer")).arg(i));
        l.insert(QStringLiteral("fp"), QStringLiteral("%1:0").arg(id));
        const int chain = o.parentDepth > 0 ? (i - o.cameras) % o.parentDepth : 0;
        const bool child = !camera && chain > 0;
        l.insert(QStringLiteral("parentId"), child ? id - 1 : 0);
        const double x = child ? 60.0 : (i % 25) * 160.0 - 1000.0;
        const double y = child ? 40.0 : (i / 25) * 130.0 - 300.0;
        const double z = child ? 30.0 : (i % 7) * 300.0 - (camera ? 3000.0 : 0.0);
        l = withValue(l, QStringLiteral("transform"), QStringLiteral("position"), QJsonArray{x, y, z});
        if (!camera && o.keyedEvery > 0 && i % o.keyedEvery == 0) {
            l = keyed(l, QStringLiteral("position"), true,
                      [&](int k) { return QJsonValue(QJsonArray{x + k * 30.0, y + (k % 2) * 60.0, z}); });
            l = keyed(l, QStringLiteral("rotationZ"), false, [&](int k) { return QJsonValue(k * 15.0); });
        }
        layers << l;
    }
    comp.insert(QStringLiteral("name"), QStringLiteral("Synthetic %1").arg(o.layers));
    comp.insert(QStringLiteral("id"), 7000 + o.layers);
    comp.insert(QStringLiteral("layerCount"), layers.size());
    comp.insert(QStringLiteral("fp"), QStringLiteral("comp:0"));
    comp.insert(QStringLiteral("frameDurationExact"), QJsonArray{1, 25});
    comp.insert(QStringLiteral("currentTimeExact"), QJsonArray{0, 25});
    comp.insert(QStringLiteral("project"), QJsonObject{{QStringLiteral("name"), QStringLiteral("Bench.aep")},
                                                       {QStringLiteral("path"), QStringLiteral("C:/Work/Bench.aep")}});
    return {{QStringLiteral("comp"), comp}, {QStringLiteral("layers"), layers}, {QStringLiteral("readMs"), 1.0}};
}

} // namespace spatialae::testing

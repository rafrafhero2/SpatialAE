// Incremental sync with After Effects (core/Sync/AeSync): ae.compState
// parsing, what to read again, merging a partial read, and naming what AE
// changed.
//
// Base data: "Read Test HD" read live from After Effects 26.3
// (fixtures/ae-comps), with fingerprints and a project identity added the
// way the current Bridge sends them.

#include "Sync/AeCompSnapshot.h"
#include "Sync/AeSync.h"

#include <QtCore/QFile>
#include <QtCore/QJsonArray>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtTest/QTest>

#include <functional>

using namespace spatialae::sync;

namespace {

constexpr qint64 kCardAChild = 38;
constexpr qint64 kCardA = 36;
constexpr qint64 kCardB = 34;
constexpr qint64 kRig = 32;
constexpr qint64 kTitle = 22;

const QJsonObject kProject{{QStringLiteral("name"), QStringLiteral("SpatialAe Read Test.aep")},
                           {QStringLiteral("path"), QStringLiteral("D:\\AE\\SpatialAe Read Test.aep")}};

// The capture, every record fingerprinted "<id>:0" (comp: "comp:0").
QJsonObject hdJson()
{
    QFile file(QString::fromUtf8(SPATIALAE_AE_COMPS_DIR) + QStringLiteral("/live-ae26.3-read-test-hd.json"));
    if (!file.open(QIODevice::ReadOnly))
        qFatal("cannot open the HD capture");
    QJsonObject json = QJsonDocument::fromJson(file.readAll()).object();
    QJsonObject comp = json.value(QStringLiteral("comp")).toObject();
    comp.insert(QStringLiteral("project"), kProject);
    comp.insert(QStringLiteral("fp"), QStringLiteral("comp:0"));
    json.insert(QStringLiteral("comp"), comp);
    QJsonArray layers = json.value(QStringLiteral("layers")).toArray();
    for (qsizetype i = 0; i < layers.size(); ++i) {
        QJsonObject l = layers[i].toObject();
        l.insert(QStringLiteral("fp"), QStringLiteral("%1:0").arg(l.value(QStringLiteral("id")).toInteger()));
        layers[i] = l;
    }
    json.insert(QStringLiteral("layers"), layers);
    return json;
}

AeCompSnapshot parse(const QJsonObject &json)
{
    const AeParseResult r = parseAeComp(json);
    if (!r.snapshot)
        qFatal("%s", qPrintable(r.error));
    return *r.snapshot;
}

QJsonObject layerRecord(const QJsonObject &json, qint64 id)
{
    for (const QJsonValue &v : json.value(QStringLiteral("layers")).toArray())
        if (v.toObject().value(QStringLiteral("id")).toInteger() == id)
            return v.toObject();
    qFatal("no layer %lld", static_cast<long long>(id));
    return {};
}

// The ae.compState answer for a comp JSON.
QJsonObject stateOf(const QJsonObject &json)
{
    const QJsonObject comp = json.value(QStringLiteral("comp")).toObject();
    QJsonArray layers;
    for (const QJsonValue &v : json.value(QStringLiteral("layers")).toArray())
        layers.append(QJsonObject{{QStringLiteral("id"), v.toObject().value(QStringLiteral("id"))},
                                  {QStringLiteral("fp"), v.toObject().value(QStringLiteral("fp"))}});
    return {{QStringLiteral("project"), comp.value(QStringLiteral("project"))},
            {QStringLiteral("activeCompId"), comp.value(QStringLiteral("id"))},
            {QStringLiteral("comp"),
             QJsonObject{{QStringLiteral("id"), comp.value(QStringLiteral("id"))},
                         {QStringLiteral("name"), comp.value(QStringLiteral("name"))},
                         {QStringLiteral("fp"), comp.value(QStringLiteral("fp"))},
                         {QStringLiteral("layerCount"), layers.size()}}},
            {QStringLiteral("layers"), layers},
            {QStringLiteral("readMs"), 1.5}};
}

AeCompState state(const QJsonObject &json)
{
    const AeCompStateParse p = parseAeCompState(stateOf(json));
    if (!p.state)
        qFatal("%s", qPrintable(p.error));
    return *p.state;
}

// Changes AE "made": edits records, renumbers indices, updates layerCount.
QJsonObject changed(QJsonObject json, const std::function<void(QJsonArray &layers)> &fn)
{
    QJsonArray layers = json.value(QStringLiteral("layers")).toArray();
    fn(layers);
    for (qsizetype i = 0; i < layers.size(); ++i) {
        QJsonObject l = layers[i].toObject();
        l.insert(QStringLiteral("index"), static_cast<double>(i));
        layers[i] = l;
    }
    json.insert(QStringLiteral("layers"), layers);
    QJsonObject comp = json.value(QStringLiteral("comp")).toObject();
    comp.insert(QStringLiteral("layerCount"), layers.size());
    json.insert(QStringLiteral("comp"), comp);
    return json;
}

qsizetype indexOf(const QJsonArray &layers, qint64 id)
{
    for (qsizetype i = 0; i < layers.size(); ++i)
        if (layers[i].toObject().value(QStringLiteral("id")).toInteger() == id)
            return i;
    return -1;
}

void modify(QJsonArray &layers, qint64 id, const std::function<void(QJsonObject &)> &fn)
{
    const qsizetype i = indexOf(layers, id);
    QJsonObject l = layers[i].toObject();
    fn(l);
    l.insert(QStringLiteral("fp"), QStringLiteral("%1:1").arg(id));
    layers[i] = l;
}

// The page ae.readComp {"layerIds"} would answer for `after`.
QJsonObject pageFor(const QJsonObject &after, const QList<qint64> &ids)
{
    QJsonArray layers;
    for (const QJsonValue &v : after.value(QStringLiteral("layers")).toArray())
        if (ids.contains(v.toObject().value(QStringLiteral("id")).toInteger()))
            layers.append(v);
    return {{QStringLiteral("comp"), after.value(QStringLiteral("comp"))},
            {QStringLiteral("layers"), layers},
            {QStringLiteral("missingIds"), QJsonArray{}},
            {QStringLiteral("nextIndex"), QJsonValue::Null}};
}

} // namespace

class TestAeSync : public QObject
{
    Q_OBJECT

private slots:
    void parsesCompState()
    {
        const QJsonObject json = hdJson();
        const AeCompState s = state(json);
        QCOMPARE(s.projectOpen, true);
        QCOMPARE(s.project.name, QStringLiteral("SpatialAe Read Test.aep"));
        QCOMPARE(s.layerIds.size(), json.value(QStringLiteral("layers")).toArray().size());
        QCOMPARE(s.layerFps[0], layerRecord(json, s.layerIds[0]).value(QStringLiteral("fp")).toString());
        QCOMPARE(s.readMs, 1.5);

        QJsonObject twice = stateOf(json);
        QJsonArray layers = twice.value(QStringLiteral("layers")).toArray();
        layers[1] = layers[0];
        twice.insert(QStringLiteral("layers"), layers);
        QVERIFY(parseAeCompState(twice).error.contains(QStringLiteral("twice")));

        QJsonObject count = stateOf(json);
        QJsonObject comp = count.value(QStringLiteral("comp")).toObject();
        comp.insert(QStringLiteral("layerCount"), 3);
        count.insert(QStringLiteral("comp"), comp);
        QVERIFY(parseAeCompState(count).error.contains(QStringLiteral("layerCount")));

        const AeCompStateParse none = parseAeCompState(
            QJsonObject{{QStringLiteral("project"), QJsonValue::Null}, {QStringLiteral("activeCompId"), QJsonValue::Null},
                        {QStringLiteral("comp"), QJsonValue::Null}, {QStringLiteral("layers"), QJsonArray{}}});
        QVERIFY(none.state);
        QVERIFY(!none.state->projectOpen);
        QVERIFY(!none.state->hasComp);
    }

    void projectIdentity()
    {
        const AeCompSnapshot snap = parse(hdJson());
        const auto p = projectOf(snap.comp);
        QVERIFY(p);
        QVERIFY(sameProject(p, AeProjectIdentity{QStringLiteral("x"), QStringLiteral("d:\\ae\\SpatialAe read test.aep")}));
        QVERIFY(!sameProject(p, AeProjectIdentity{p->name, QString()}));
        QVERIFY(sameProject(AeProjectIdentity{QStringLiteral("Untitled Project.aep"), {}},
                            AeProjectIdentity{QStringLiteral("Untitled Project.aep"), {}}));
        QVERIFY(!sameProject(std::nullopt, p));
    }

    void nothingChanged()
    {
        const QJsonObject json = hdJson();
        const AeSyncPlan plan = planSync(parse(json), state(json));
        QCOMPARE(plan.action, AeSyncAction::None);
    }

    void readsOnlyChangedLayers()
    {
        const QJsonObject before = hdJson();
        // In AE: Card A moved, Card B deleted, a layer added at the top,
        // Rig moved to the bottom of the stack.
        const QJsonObject after = changed(before, [](QJsonArray &layers) {
            modify(layers, kCardA, [](QJsonObject &l) {
                QJsonObject t = l.value(QStringLiteral("transform")).toObject();
                QJsonObject p = t.value(QStringLiteral("position")).toObject();
                p.insert(QStringLiteral("value"), QJsonArray{123, 456, 0});
                t.insert(QStringLiteral("position"), p);
                l.insert(QStringLiteral("transform"), t);
            });
            layers.removeAt(indexOf(layers, kCardB));
            QJsonObject added = layers[indexOf(layers, kTitle)].toObject();
            added.insert(QStringLiteral("id"), 99);
            added.insert(QStringLiteral("name"), QStringLiteral("New Title"));
            added.insert(QStringLiteral("parentId"), 0);
            added.insert(QStringLiteral("fp"), QStringLiteral("99:0"));
            layers.prepend(added);
            const QJsonValue rig = layers[indexOf(layers, kRig)];
            layers.removeAt(indexOf(layers, kRig));
            layers.append(rig);
        });
        const AeCompSnapshot known = parse(before);
        const AeCompState s = state(after);
        const AeSyncPlan plan = planSync(known, s);
        QCOMPARE(plan.action, AeSyncAction::ReadLayers);
        QCOMPARE(plan.layerIds, (QList<qint64>{99, kCardA}));
        QCOMPARE(plan.removed, 1);
        QVERIFY(plan.reordered);
        QVERIFY(!plan.compChanged);

        const AeMergeResult merged = mergeLayerRead(known, s, pageFor(after, plan.layerIds));
        QCOMPARE(merged.error, QString());
        const AeCompSnapshot result = parse(merged.data);
        QCOMPARE(result.layers.size(), s.layerIds.size());
        for (int i = 0; i < result.layers.size(); ++i) {
            QCOMPARE(result.layers[i].id, s.layerIds[i]);
            QCOMPARE(result.layers[i].index, i);
            QCOMPARE(result.layers[i].record.value(QStringLiteral("fp")).toString(), s.layerFps[i]);
        }
        // The merge equals a full read.
        QCOMPARE(QJsonDocument(merged.data.value(QStringLiteral("layers")).toArray()).toJson(),
                 QJsonDocument(after.value(QStringLiteral("layers")).toArray()).toJson());
        QCOMPARE(planSync(result, s).action, AeSyncAction::None);

        const AeSyncDelta d = diffSnapshots(known, result);
        QCOMPARE(d.added, (QList<qint64>{99}));
        QCOMPARE(d.removed, (QList<qint64>{kCardB}));
        QCOMPARE(d.changed, (QList<qint64>{kCardA}));
        QVERIFY(d.reordered);
        QVERIFY(d.structural());
        const QString text = describeDelta(d, known, result).join(u'\n');
        QVERIFY2(text.contains(QStringLiteral("added \u201cNew Title\u201d")) &&
                     text.contains(QStringLiteral("deleted \u201cCard B\u201d")),
                 qPrintable(text));
    }

    void mergeRefusesWhatDoesNotFit()
    {
        const QJsonObject before = hdJson();
        const QJsonObject after = changed(before, [](QJsonArray &layers) {
            modify(layers, kCardA, [](QJsonObject &l) { l.insert(QStringLiteral("name"), QStringLiteral("A2")); });
        });
        const AeCompSnapshot known = parse(before);
        const AeCompState s = state(after);
        const AeSyncPlan plan = planSync(known, s);
        QCOMPARE(plan.layerIds, (QList<qint64>{kCardA}));

        // A layer was deleted between ae.compState and the read.
        QJsonObject page = pageFor(after, plan.layerIds);
        page.insert(QStringLiteral("missingIds"), QJsonArray{kCardA});
        QVERIFY(!mergeLayerRead(known, s, page).error.isEmpty());
        // A layer was added meanwhile: the counts disagree.
        page = pageFor(changed(after, [](QJsonArray &l) { l.append(l[0]); }), plan.layerIds);
        QVERIFY(!mergeLayerRead(known, s, page).error.isEmpty());
        // A layer SpatialAe did not read changed again meanwhile (its known
        // fingerprint is not the one ae.compState reported).
        AeCompState stale = s;
        stale.layerFps[indexOf(after.value(QStringLiteral("layers")).toArray(), kRig)] = QStringLiteral("x");
        QVERIFY(!mergeLayerRead(known, stale, pageFor(after, plan.layerIds)).error.isEmpty());
    }

    void renameReparentAndTime()
    {
        const QJsonObject before = hdJson();
        QJsonObject after = changed(before, [](QJsonArray &layers) {
            modify(layers, kCardA, [](QJsonObject &l) { l.insert(QStringLiteral("name"), QStringLiteral("Card One")); });
            modify(layers, kCardAChild, [](QJsonObject &l) { l.insert(QStringLiteral("parentId"), kRig); });
        });
        QJsonObject comp = after.value(QStringLiteral("comp")).toObject();
        comp.insert(QStringLiteral("currentTime"), 2.0);
        comp.insert(QStringLiteral("fp"), QStringLiteral("comp:1"));
        after.insert(QStringLiteral("comp"), comp);

        const AeCompSnapshot known = parse(before);
        const AeSyncPlan plan = planSync(known, state(after));
        QCOMPARE(plan.action, AeSyncAction::ReadLayers);
        QVERIFY(plan.compChanged);
        const AeCompSnapshot result = parse(mergeLayerRead(known, state(after), pageFor(after, plan.layerIds)).data);
        const AeSyncDelta d = diffSnapshots(known, result);
        QCOMPARE(d.renamed, (QList<qint64>{kCardA}));
        QCOMPARE(d.reparented, (QList<qint64>{kCardAChild}));
        QVERIFY(d.changed.isEmpty());
        QVERIFY(d.timeChanged);
        QVERIFY(!d.compSettingsChanged);
        QVERIFY(!d.reordered);
        const QString text = describeDelta(d, known, result).join(u'\n');
        QVERIFY2(text.contains(QStringLiteral("\u201cCard A\u201d renamed to \u201cCard One\u201d")), qPrintable(text));

        // Only the time moved: the comp record is read, no layer.
        QJsonObject timeOnly = before;
        timeOnly.insert(QStringLiteral("comp"), comp);
        const AeSyncPlan p2 = planSync(known, state(timeOnly));
        QCOMPARE(p2.action, AeSyncAction::ReadLayers);
        QVERIFY(p2.layerIds.isEmpty());
        const AeMergeResult m2 = mergeLayerRead(known, state(timeOnly), pageFor(timeOnly, {}));
        QCOMPARE(m2.error, QString());
        QCOMPARE(parse(m2.data).comp.currentTime, 2.0);
    }

    void otherCompProjectOrNone()
    {
        const QJsonObject json = hdJson();
        const AeCompSnapshot known = parse(json);
        AeCompState s = state(json);

        AeCompState other = s;
        other.compId = 7;
        QCOMPARE(planSync(known, other).action, AeSyncAction::ReadAll);

        AeCompState gone = s;
        gone.hasComp = false;
        QCOMPARE(planSync(known, gone).action, AeSyncAction::CompGone);

        AeCompState project = s;
        project.project.path = QStringLiteral("D:\\AE\\Other.aep");
        QCOMPARE(planSync(known, project).action, AeSyncAction::ProjectChanged);

        AeCompState closed = s;
        closed.projectOpen = false;
        QCOMPARE(planSync(known, closed).action, AeSyncAction::NoProject);

        // Many changes: one full read is cheaper than many ids.
        AeCompState many = s;
        for (QString &fp : many.layerFps)
            fp += QStringLiteral("!");
        QCOMPARE(planSync(known, many, 3).action, AeSyncAction::ReadAll);

        // A read from a Bridge without fingerprints: read everything.
        QJsonObject old = json;
        QJsonArray layers = old.value(QStringLiteral("layers")).toArray();
        QJsonObject first = layers[0].toObject();
        first.remove(QStringLiteral("fp"));
        layers[0] = first;
        old.insert(QStringLiteral("layers"), layers);
        QCOMPARE(planSync(parse(old), s).action, AeSyncAction::ReadAll);
    }
};

QTEST_GUILESS_MAIN(TestAeSync)
#include "tst_aesync.moc"

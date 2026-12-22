#include "Sync/AeSync.h"

#include <QtCore/QHash>
#include <QtCore/QJsonArray>
#include <QtCore/QSet>

#include <limits>

namespace spatialae::sync {

namespace {

const QString kFp = QStringLiteral("fp");

QString fpOf(const QJsonObject &record)
{
    return record.value(kFp).toString();
}

// A positive integer id, or 0.
qint64 idValue(const QJsonValue &v)
{
    if (!v.isDouble())
        return 0;
    const double d = v.toDouble();
    if (d < 1 || d > 9007199254740991.0 || d != static_cast<double>(static_cast<qint64>(d)))
        return 0;
    return static_cast<qint64>(d);
}

// The ids of `ids` that are also in `other`, in order.
QList<qint64> commonOrder(const QList<qint64> &ids, const QSet<qint64> &other)
{
    QList<qint64> out;
    for (const qint64 id : ids)
        if (other.contains(id))
            out.push_back(id);
    return out;
}

QJsonObject without(QJsonObject o, std::initializer_list<const char *> keys)
{
    for (const char *k : keys)
        o.remove(QLatin1String(k));
    return o;
}

QString quoted(const QString &name)
{
    return QStringLiteral("\u201c%1\u201d").arg(name);
}

} // namespace

std::optional<AeProjectIdentity> projectOf(const AeComp &comp)
{
    const QJsonValue v = comp.record.value(QStringLiteral("project"));
    if (!v.isObject())
        return std::nullopt;
    const QJsonObject o = v.toObject();
    if (!o.value(QStringLiteral("name")).isString() || !o.value(QStringLiteral("path")).isString())
        return std::nullopt;
    return AeProjectIdentity{o.value(QStringLiteral("name")).toString(), o.value(QStringLiteral("path")).toString()};
}

bool sameProject(const std::optional<AeProjectIdentity> &a, const std::optional<AeProjectIdentity> &b)
{
    if (!a || !b)
        return false;
    if (!a->path.isEmpty() || !b->path.isEmpty())
        return a->path.compare(b->path, Qt::CaseInsensitive) == 0;
    return a->name == b->name;
}

AeCompStateParse parseAeCompState(const QJsonObject &json)
{
    AeCompStateParse out;
    AeCompState s;
    const QJsonValue project = json.value(QStringLiteral("project"));
    if (project.isObject()) {
        const QJsonObject p = project.toObject();
        if (!p.value(QStringLiteral("name")).isString() || !p.value(QStringLiteral("path")).isString()) {
            out.error = QStringLiteral("project: needs name and path strings");
            return out;
        }
        s.projectOpen = true;
        s.project = {p.value(QStringLiteral("name")).toString(), p.value(QStringLiteral("path")).toString()};
    } else if (!project.isNull()) {
        out.error = QStringLiteral("project: must be an object or null");
        return out;
    }
    const QJsonValue active = json.value(QStringLiteral("activeCompId"));
    if (!active.isNull() && !active.isUndefined()) {
        s.activeCompId = idValue(active);
        if (s.activeCompId == 0) {
            out.error = QStringLiteral("activeCompId: must be a positive integer or null");
            return out;
        }
    }
    const QJsonValue comp = json.value(QStringLiteral("comp"));
    const QJsonValue layers = json.value(QStringLiteral("layers"));
    if (!layers.isArray()) {
        out.error = QStringLiteral("layers: must be an array");
        return out;
    }
    if (comp.isObject()) {
        const QJsonObject c = comp.toObject();
        s.hasComp = true;
        s.compId = idValue(c.value(QStringLiteral("id")));
        s.compName = c.value(QStringLiteral("name")).toString();
        s.compFp = c.value(kFp).toString();
        const QJsonValue count = c.value(QStringLiteral("layerCount"));
        if (s.compId == 0 || s.compFp.isEmpty() || !count.isDouble()) {
            out.error = QStringLiteral("comp: needs id, fp and layerCount");
            return out;
        }
        QSet<qint64> seen;
        const QJsonArray list = layers.toArray();
        for (qsizetype i = 0; i < list.size(); ++i) {
            const QJsonObject l = list[i].toObject();
            const qint64 id = idValue(l.value(QStringLiteral("id")));
            const QString fp = fpOf(l);
            if (id == 0 || fp.isEmpty()) {
                out.error = QStringLiteral("layers[%1]: needs id and fp").arg(i);
                return out;
            }
            if (seen.contains(id)) {
                out.error = QStringLiteral("layers[%1]: layer id %2 appears twice").arg(i).arg(id);
                return out;
            }
            seen.insert(id);
            s.layerIds.push_back(id);
            s.layerFps.push_back(fp);
        }
        if (count.toDouble() != static_cast<double>(s.layerIds.size())) {
            out.error = QStringLiteral("comp: layerCount %1 does not match %2 layers")
                            .arg(count.toDouble())
                            .arg(s.layerIds.size());
            return out;
        }
    } else if (!comp.isNull()) {
        out.error = QStringLiteral("comp: must be an object or null");
        return out;
    } else if (!layers.toArray().isEmpty()) {
        out.error = QStringLiteral("layers: must be empty without a comp");
        return out;
    }
    s.readMs = json.value(QStringLiteral("readMs")).toDouble();
    out.state = std::move(s);
    return out;
}

AeSyncPlan planSync(const AeCompSnapshot &known, const AeCompState &state, int maxLayerIds)
{
    AeSyncPlan plan;
    plan.compId = state.compId;
    if (!state.projectOpen) {
        plan.action = AeSyncAction::NoProject;
        plan.reason = QStringLiteral("no project is open in After Effects");
        return plan;
    }
    if (!sameProject(projectOf(known.comp), state.project)) {
        plan.action = AeSyncAction::ProjectChanged;
        plan.reason = QStringLiteral("After Effects has another project open (%1)").arg(state.project.name);
        return plan;
    }
    if (!state.hasComp) {
        plan.action = AeSyncAction::CompGone;
        plan.compId = known.comp.id;
        plan.reason = QStringLiteral("the composition no longer exists");
        return plan;
    }
    if (state.compId != known.comp.id) {
        plan.action = AeSyncAction::ReadAll;
        plan.reason = QStringLiteral("another composition (%1)").arg(state.compName);
        return plan;
    }
    QHash<qint64, QString> knownFp;
    QList<qint64> knownIds;
    for (const AeLayer &l : known.layers) {
        const QString fp = fpOf(l.record);
        if (fp.isEmpty()) {
            plan.action = AeSyncAction::ReadAll;
            plan.reason = QStringLiteral("the last read has no fingerprints");
            return plan;
        }
        knownFp.insert(l.id, fp);
        knownIds.push_back(l.id);
    }
    const QString knownCompFp = fpOf(known.comp.record);
    if (knownCompFp.isEmpty()) {
        plan.action = AeSyncAction::ReadAll;
        plan.reason = QStringLiteral("the last read has no fingerprints");
        return plan;
    }
    const QSet<qint64> stateSet(state.layerIds.cbegin(), state.layerIds.cend());
    for (qsizetype i = 0; i < state.layerIds.size(); ++i) {
        const auto it = knownFp.constFind(state.layerIds[i]);
        if (it == knownFp.cend() || *it != state.layerFps[i])
            plan.layerIds.push_back(state.layerIds[i]);
    }
    for (const qint64 id : knownIds)
        if (!stateSet.contains(id))
            ++plan.removed;
    const QSet<qint64> knownSet(knownIds.cbegin(), knownIds.cend());
    plan.reordered = commonOrder(knownIds, stateSet) != commonOrder(state.layerIds, knownSet);
    plan.compChanged = knownCompFp != state.compFp;
    if (plan.layerIds.isEmpty() && plan.removed == 0 && !plan.reordered && !plan.compChanged) {
        plan.action = AeSyncAction::None;
        return plan;
    }
    if (plan.layerIds.size() > maxLayerIds) {
        plan.action = AeSyncAction::ReadAll;
        plan.reason = QStringLiteral("%1 layers changed").arg(plan.layerIds.size());
        return plan;
    }
    plan.action = AeSyncAction::ReadLayers;
    plan.reason = QStringLiteral("%1 changed or new, %2 removed%3%4")
                      .arg(plan.layerIds.size())
                      .arg(plan.removed)
                      .arg(plan.reordered ? QStringLiteral(", reordered") : QString())
                      .arg(plan.compChanged ? QStringLiteral(", comp record changed") : QString());
    return plan;
}

AeMergeResult mergeLayerRead(const AeCompSnapshot &known, const AeCompState &state, const QJsonObject &page)
{
    AeMergeResult out;
    const QJsonObject comp = page.value(QStringLiteral("comp")).toObject();
    if (idValue(comp.value(QStringLiteral("id"))) != state.compId || known.comp.id != state.compId) {
        out.error = QStringLiteral("the answer is for another composition");
        return out;
    }
    if (comp.value(QStringLiteral("layerCount")).toDouble(-1) != static_cast<double>(state.layerIds.size())) {
        out.error = QStringLiteral("the layer count changed again");
        return out;
    }
    if (!page.value(QStringLiteral("missingIds")).toArray().isEmpty()) {
        out.error = QStringLiteral("a layer was deleted meanwhile");
        return out;
    }
    QHash<qint64, int> position;
    for (qsizetype i = 0; i < state.layerIds.size(); ++i)
        position.insert(state.layerIds[i], static_cast<int>(i));
    QHash<qint64, QJsonObject> fresh;
    for (const QJsonValue &v : page.value(QStringLiteral("layers")).toArray()) {
        const QJsonObject l = v.toObject();
        const qint64 id = idValue(l.value(QStringLiteral("id")));
        const auto pos = position.constFind(id);
        if (pos == position.cend() || l.value(QStringLiteral("index")).toDouble(-1) != *pos) {
            out.error = QStringLiteral("the layer order changed again");
            return out;
        }
        fresh.insert(id, l);
    }
    QHash<qint64, const AeLayer *> old;
    for (const AeLayer &l : known.layers)
        old.insert(l.id, &l);
    QJsonArray layers;
    for (qsizetype i = 0; i < state.layerIds.size(); ++i) {
        const qint64 id = state.layerIds[i];
        if (const auto f = fresh.constFind(id); f != fresh.cend()) {
            layers.append(*f);
            continue;
        }
        const AeLayer *l = old.value(id);
        if (!l || fpOf(l->record) != state.layerFps[i]) {
            out.error = QStringLiteral("layer %1 was not read and is not known unchanged").arg(id);
            return out;
        }
        QJsonObject record = l->record;
        if (l->index != i) // writing would copy the record
            record.insert(QStringLiteral("index"), static_cast<double>(i));
        layers.append(record);
    }
    out.data = QJsonObject{{QStringLiteral("comp"), comp}, {QStringLiteral("layers"), layers}};
    return out;
}

AeSyncDelta diffSnapshots(const AeCompSnapshot &before, const AeCompSnapshot &after)
{
    AeSyncDelta d;
    const auto settings = [](const QJsonObject &c) {
        return without(c, {"currentTime", "currentTimeExact", "fp", "layerCount", "project"});
    };
    d.compSettingsChanged = settings(before.comp.record) != settings(after.comp.record) ||
                            before.comp.name != after.comp.name;
    d.timeChanged = before.comp.currentTime != after.comp.currentTime;

    QHash<qint64, const AeLayer *> old;
    QList<qint64> oldIds, newIds;
    for (const AeLayer &l : before.layers) {
        old.insert(l.id, &l);
        oldIds.push_back(l.id);
    }
    QSet<qint64> newSet;
    for (const AeLayer &n : after.layers) {
        newIds.push_back(n.id);
        newSet.insert(n.id);
        const AeLayer *o = old.value(n.id);
        if (!o) {
            d.added.push_back(n.id);
            continue;
        }
        if (o->displayName() != n.displayName())
            d.renamed.push_back(n.id);
        if (o->parentId != n.parentId)
            d.reparented.push_back(n.id);
        const auto content = [](const QJsonObject &r) {
            return without(r, {"index", "fp", "name", "sourceName", "parentId"});
        };
        if (content(o->record) != content(n.record))
            d.changed.push_back(n.id);
    }
    for (const qint64 id : oldIds)
        if (!newSet.contains(id))
            d.removed.push_back(id);
    const QSet<qint64> oldSet(oldIds.cbegin(), oldIds.cend());
    d.reordered = commonOrder(oldIds, newSet) != commonOrder(newIds, oldSet);
    return d;
}

QStringList describeDelta(const AeSyncDelta &delta, const AeCompSnapshot &before, const AeCompSnapshot &after,
                          int maxNames)
{
    const auto nameIn = [](const AeCompSnapshot &s, qint64 id) {
        for (const AeLayer &l : s.layers)
            if (l.id == id)
                return l.displayName();
        return QString::number(id);
    };
    const auto names = [&](const QList<qint64> &ids, const AeCompSnapshot &s) {
        QStringList parts;
        for (int i = 0; i < ids.size() && i < maxNames; ++i)
            parts << quoted(nameIn(s, ids[i]));
        QString text = parts.join(QStringLiteral(", "));
        if (ids.size() > maxNames)
            text += QStringLiteral(" and %1 more").arg(ids.size() - maxNames);
        return text;
    };
    QStringList lines;
    if (delta.compSettingsChanged)
        lines << QStringLiteral("composition settings changed");
    if (!delta.added.isEmpty())
        lines << QStringLiteral("added %1").arg(names(delta.added, after));
    if (!delta.removed.isEmpty())
        lines << QStringLiteral("deleted %1").arg(names(delta.removed, before));
    if (delta.renamed.size() == 1)
        lines << QStringLiteral("%1 renamed to %2")
                     .arg(quoted(nameIn(before, delta.renamed[0])), quoted(nameIn(after, delta.renamed[0])));
    else if (!delta.renamed.isEmpty())
        lines << QStringLiteral("renamed %1").arg(names(delta.renamed, after));
    if (!delta.reparented.isEmpty())
        lines << QStringLiteral("new parent for %1").arg(names(delta.reparented, after));
    if (!delta.changed.isEmpty())
        lines << QStringLiteral("changed %1").arg(names(delta.changed, after));
    if (delta.reordered)
        lines << QStringLiteral("layer order changed");
    if (delta.timeChanged && lines.isEmpty())
        lines << QStringLiteral("current time changed");
    return lines;
}

} // namespace spatialae::sync

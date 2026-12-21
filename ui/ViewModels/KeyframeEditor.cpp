#include "ViewModels/KeyframeEditor.h"

#include "Animation/Sampling.h"
#include "Camera/RigAnimation.h"
#include "Sync/AeTimeSampling.h"
#include "ViewModels/CameraRigs.h"
#include "ViewModels/SceneViewModel.h"

#include <QtCore/QLoggingCategory>

#include <algorithm>
#include <cmath>
#include <map>
#include <numeric>

Q_LOGGING_CATEGORY(lcKeys, "raf3d.keys")

namespace raf3d::ui {

using anim::ChannelKind;
using anim::GraphMode;
using anim::Interpolation;
using anim::KeySide;
using anim::Keyframe;
using sync::AeEditProperty;
using sync::AeKeyframe;
using sync::AeTime;

namespace {

constexpr double kSameTime = 1e-5; // seconds: AE times differ in their last digits between scales

QString unitOf(AeEditProperty p)
{
    switch (p) {
    case AeEditProperty::Orientation:
    case AeEditProperty::RotationX:
    case AeEditProperty::RotationY:
    case AeEditProperty::RotationZ:
    case AeEditProperty::ConeAngle: return QStringLiteral("\u00b0");
    case AeEditProperty::Scale:
    case AeEditProperty::Opacity:
    case AeEditProperty::Intensity:
    case AeEditProperty::ConeFeather:
    case AeEditProperty::ShadowDarkness:
    case AeEditProperty::BlurLevel: return QStringLiteral("%");
    case AeEditProperty::Color:
    case AeEditProperty::DepthOfField:
    case AeEditProperty::CastsShadows: return {};
    default: return QStringLiteral("px");
    }
}

Interpolation interpolationOf(const QString &name)
{
    if (name == QLatin1String("linear"))
        return Interpolation::Linear;
    if (name == QLatin1String("hold"))
        return Interpolation::Hold;
    return Interpolation::Bezier;
}

QString nameOf(Interpolation i)
{
    switch (i) {
    case Interpolation::Linear: return QStringLiteral("linear");
    case Interpolation::Hold: return QStringLiteral("hold");
    case Interpolation::Bezier: break;
    }
    return QStringLiteral("bezier");
}

QString keyLook(const Keyframe &k)
{
    return k.inInterpolation == k.outInterpolation ? nameOf(k.inInterpolation) : QStringLiteral("mixed");
}

// AE takes as many ease entries as it reported (its temporal dimensions).
QList<sync::AeEase> fitEases(const QList<anim::TemporalEase> &list, int count)
{
    QList<sync::AeEase> out;
    for (int i = 0; i < count; ++i) {
        anim::TemporalEase e{0.0, 100.0 / 6.0};
        if (!list.isEmpty())
            e = list.at(std::min<qsizetype>(i, list.size() - 1));
        out.append({e.speed, std::clamp(e.influence, 0.1, 100.0)});
    }
    return out;
}

bool sameTiming(const Keyframe &a, const Keyframe &b)
{
    return a.inInterpolation == b.inInterpolation && a.outInterpolation == b.outInterpolation
           && a.inEase == b.inEase && a.outEase == b.outEase && a.temporalContinuous == b.temporalContinuous
           && a.temporalAutoBezier == b.temporalAutoBezier;
}

bool sameValue(const Keyframe &a, const Keyframe &b)
{
    return a.value == b.value;
}

QString colorOf(int dimension, int dimensions)
{
    if (dimensions <= 1)
        return QStringLiteral("a");
    static const char *const names[] = {"x", "y", "z", "w"};
    return QLatin1String(names[std::clamp(dimension, 0, 3)]);
}

} // namespace

KeyframeEditor::KeyframeEditor(SceneViewModel &scene, CameraRigs &rigs, QObject *parent)
    : QObject(parent), m_scene(scene), m_rigs(rigs)
{
    connect(&scene, &SceneViewModel::sceneChanged, this, &KeyframeEditor::bump);
    connect(&scene, &SceneViewModel::editsChanged, this, &KeyframeEditor::bump);
    connect(&rigs, &CameraRigs::rigsChanged, this, &KeyframeEditor::bump);
}

void KeyframeEditor::bump()
{
    ++m_revision;
    emit changed();
}

void KeyframeEditor::setMessage(const QString &message)
{
    if (message == m_message)
        return;
    m_message = message;
    emit messageChanged();
}

double KeyframeEditor::frameDuration() const
{
    const double fd = m_scene.frameDuration();
    return fd > 0.0 ? fd : 1.0 / 30.0;
}

QString KeyframeEditor::keyId(const QString &channel, double seconds)
{
    return channel + QLatin1Char('@') + QString::number(seconds, 'f', 6);
}

QVariantList KeyframeEditor::easePresets()
{
    QVariantList out;
    for (const anim::EasePreset &p : anim::easePresets())
        out << QVariantMap{{QStringLiteral("id"), p.id},
                           {QStringLiteral("name"), p.name},
                           {QStringLiteral("side"), p.side == KeySide::In    ? QStringLiteral("in")
                                                    : p.side == KeySide::Out ? QStringLiteral("out")
                                                                             : QStringLiteral("both")},
                           {QStringLiteral("curated"), p.id == QLatin1String("snappyPop")
                                                           || p.id == QLatin1String("smoothSettle")
                                                           || p.id == QLatin1String("overshoot")}};
    return out;
}

// --- Reading channels ---------------------------------------------------------------

std::optional<KeyframeEditor::Channel> KeyframeEditor::channel(const QString &id) const
{
    const QStringList parts = id.split(QLatin1Char('|'));
    Channel c;
    c.id = id;
    if (parts.size() == 3 && parts[0] == QLatin1String("R")) {
        const camera::CameraRig *r = m_rigs.find(parts[1]);
        const camera::RigParam *p = camera::rigParam(parts[2]);
        if (!r || !p)
            return std::nullopt;
        c.rig = true;
        c.rigId = parts[1];
        c.param = parts[2];
        c.label = p->label;
        c.unit = p->unit;
        c.dimensions = p->dimensions;
        c.kind = ChannelKind::Generic;
        c.keys = camera::rigKeys(*r, c.param);
        return c;
    }
    if (parts.size() != 4 || parts[0] != QLatin1String("L"))
        return std::nullopt;
    bool ok = false;
    c.layerId = parts[1].toLongLong(&ok);
    const auto property = sync::aeEditPropertyFromName(parts[2]);
    c.dimension = parts[3].toInt();
    if (!ok || !property)
        return std::nullopt;
    c.property = *property;
    const sync::AeLayer *layer = nullptr;
    for (const sync::AeLayer &l : m_scene.m_unsampled.layers)
        if (l.id == c.layerId)
            layer = &l;
    if (!layer)
        return std::nullopt;
    const sync::AeProperty &p = sync::aeLayerProperty(*layer, c.property);
    if (!p.present)
        return std::nullopt;
    const sync::AeTarget target{c.layerId, c.property, c.dimension};
    c.label = sync::aeEditPropertyLabel(c.property, *layer, c.dimension);
    c.unit = unitOf(c.property);
    c.kind = c.dimension >= 0 ? ChannelKind::Generic : sync::aeChannelKind(c.property, p);
    c.dimensions = c.dimension >= 0 ? 1 : std::max<int>(1, static_cast<int>(p.value.size()));
    if (c.kind != ChannelKind::Generic)
        c.dimensions = 3;
    c.ae = m_scene.m_edits.keyframes(target);
    c.keys = sync::aeKeysToAnim(c.ae, c.kind, &c.missingTangents);
    for (Keyframe &k : c.keys)
        k.value.dimensions = c.dimensions;
    if (const QString blocked = m_scene.editBlocked(); !blocked.isEmpty())
        c.why = blocked;
    else if (const QString why = m_scene.m_edits.whyNotEditable(target); !why.isEmpty())
        c.why = why;
    else if (const QString noKeys = m_scene.m_edits.whyNoKeyEdits(target); !noKeys.isEmpty())
        c.why = noKeys;
    return c;
}

QList<KeyframeEditor::Channel> KeyframeEditor::trackChannels(const QString &track) const
{
    QList<Channel> out;
    const QStringList parts = track.split(QLatin1Char('|'));
    if (parts.size() != 2)
        return out;
    if (parts[0] == QLatin1String("R")) {
        const camera::CameraRig *r = m_rigs.find(parts[1]);
        if (!r)
            return out;
        for (const camera::RigParam &p : camera::rigParams()) {
            if (!camera::isRigParamAnimated(*r, p.id))
                continue;
            if (auto c = channel(QStringLiteral("R|%1|%2").arg(r->id, p.id)))
                out << *c;
        }
        return out;
    }
    if (parts[0] != QLatin1String("L"))
        return out;
    const qint64 layerId = parts[1].toLongLong();
    const sync::AeLayer *layer = nullptr;
    for (const sync::AeLayer &l : m_scene.m_unsampled.layers)
        if (l.id == layerId)
            layer = &l;
    if (!layer)
        return out;
    for (const AeEditProperty prop : sync::kAeEditProperties) {
        const sync::AeProperty &p = sync::aeLayerProperty(*layer, prop);
        if (!p.present)
            continue;
        const QString name = sync::aeEditPropertyName(prop);
        if (p.separated) {
            for (int d = 0; d < p.dimensions.size() && d < 3; ++d) {
                if (m_scene.m_edits.keyframes({layerId, prop, d}).isEmpty())
                    continue;
                if (auto c = channel(QStringLiteral("L|%1|%2|%3").arg(layerId).arg(name).arg(d)))
                    out << *c;
            }
        } else if (!m_scene.m_edits.keyframes({layerId, prop, -1}).isEmpty()) {
            if (auto c = channel(QStringLiteral("L|%1|%2|-1").arg(layerId).arg(name)))
                out << *c;
        }
    }
    return out;
}

QVariantList KeyframeEditor::rows(const QString &track) const
{
    QVariantList out;
    for (const Channel &c : trackChannels(track)) {
        QVariantList keys;
        for (int i = 0; i < c.keys.size(); ++i) {
            const QString id = keyId(c.id, c.keys[i].time);
            const bool edited = !c.rig && i < c.ae.size()
                                && m_scene.m_edits.isKeyEdited({c.layerId, c.property, c.dimension}, c.ae[i].t);
            keys << QVariantMap{{QStringLiteral("id"), id},
                                {QStringLiteral("time"), c.keys[i].time},
                                {QStringLiteral("interpolation"), keyLook(c.keys[i])},
                                {QStringLiteral("selected"), m_selection.contains(id)},
                                {QStringLiteral("edited"), edited}};
        }
        out << QVariantMap{{QStringLiteral("channel"), c.id},
                           {QStringLiteral("label"), c.label},
                           {QStringLiteral("unit"), c.unit},
                           {QStringLiteral("keys"), keys},
                           {QStringLiteral("editable"), c.why.isEmpty()},
                           {QStringLiteral("why"), c.why}};
    }
    return out;
}

QVariantList KeyframeEditor::trackKeys(const QString &track) const
{
    struct Merged
    {
        bool selected = false;
        QString look;
    };
    std::map<qint64, Merged> byFrame; // by rounded microseconds
    for (const Channel &c : trackChannels(track)) {
        for (const Keyframe &k : c.keys) {
            Merged &m = byFrame[std::llround(k.time * 1e6)];
            m.selected = m.selected || m_selection.contains(keyId(c.id, k.time));
            const QString look = keyLook(k);
            m.look = m.look.isEmpty() || m.look == look ? look : QStringLiteral("mixed");
        }
    }
    QVariantList out;
    for (const auto &[t, m] : byFrame)
        out << QVariantMap{{QStringLiteral("time"), static_cast<double>(t) / 1e6},
                           {QStringLiteral("selected"), m.selected},
                           {QStringLiteral("interpolation"), m.look}};
    return out;
}

QVariantList KeyframeEditor::rigTracks() const
{
    QVariantList out;
    for (const camera::CameraRig &r : m_rigs.setup().rigs) {
        if (m_rigs.isNative(r.id))
            continue; // its layers have rows of their own
        int count = 0;
        for (const anim::Channel &c : r.animation.channels())
            count += static_cast<int>(c.keyframes.size());
        out << QVariantMap{{QStringLiteral("track"), QStringLiteral("R|") + r.id},
                           {QStringLiteral("rigId"), r.id},
                           {QStringLiteral("name"), r.name},
                           {QStringLiteral("mode"), camera::rigModeName(r.mode)},
                           {QStringLiteral("keyCount"), count}};
    }
    return out;
}

// --- Selection ------------------------------------------------------------------------

void KeyframeEditor::select(const QStringList &keyIds, const QString &mode)
{
    if (mode == QLatin1String("replace"))
        m_selection.clear();
    for (const QString &id : keyIds) {
        if (mode == QLatin1String("toggle") && m_selection.contains(id))
            m_selection.removeAll(id);
        else if (!m_selection.contains(id))
            m_selection << id;
    }
    if (!keyIds.isEmpty()) {
        const QStringList parts = keyIds.back().section(QLatin1Char('@'), 0, 0).split(QLatin1Char('|'));
        if (parts.size() >= 2)
            m_focusTrack = parts[0] + QLatin1Char('|') + parts[1];
    }
    bump();
}

void KeyframeEditor::selectAt(const QString &trackOrChannel, double time, const QString &mode)
{
    const double near = 0.5 * frameDuration();
    QList<Channel> channels;
    if (trackOrChannel.count(QLatin1Char('|')) >= 2) {
        if (auto c = channel(trackOrChannel))
            channels << *c;
    } else {
        channels = trackChannels(trackOrChannel);
    }
    QStringList ids;
    for (const Channel &c : channels)
        for (const Keyframe &k : c.keys)
            if (std::abs(k.time - time) < near)
                ids << keyId(c.id, k.time);
    if (ids.isEmpty() && mode == QLatin1String("replace")) {
        clearSelection();
        return;
    }
    // Toggling a merged diamond: all off when all were on.
    if (mode == QLatin1String("toggle")) {
        const bool allOn = std::all_of(ids.begin(), ids.end(), [&](const QString &id) { return m_selection.contains(id); });
        for (const QString &id : ids) {
            if (allOn)
                m_selection.removeAll(id);
            else if (!m_selection.contains(id))
                m_selection << id;
        }
        bump();
        return;
    }
    select(ids, mode);
    const QStringList parts = trackOrChannel.split(QLatin1Char('|'));
    m_focusTrack = parts.value(0) + QLatin1Char('|') + parts.value(1);
}

void KeyframeEditor::selectBetween(const QStringList &tracksOrChannels, double from, double to, const QString &mode)
{
    if (from > to)
        std::swap(from, to);
    QStringList ids;
    for (const QString &t : tracksOrChannels) {
        QList<Channel> channels;
        if (t.count(QLatin1Char('|')) >= 2) {
            if (auto c = channel(t))
                channels << *c;
        } else {
            channels = trackChannels(t);
        }
        for (const Channel &c : channels)
            for (const Keyframe &k : c.keys)
                if (k.time >= from - kSameTime && k.time <= to + kSameTime)
                    ids << keyId(c.id, k.time);
    }
    select(ids, mode == QLatin1String("toggle") ? QStringLiteral("add") : mode);
}

void KeyframeEditor::clearSelection()
{
    if (m_selection.isEmpty())
        return;
    m_selection.clear();
    bump();
}

void KeyframeEditor::setGraphChannels(const QStringList &channels)
{
    if (channels == m_graphChannels)
        return;
    m_graphChannels = channels;
    bump();
}

void KeyframeEditor::pruneSelection()
{
    const qsizetype before = m_selection.size();
    QHash<QString, std::optional<Channel>> cache;
    m_selection.removeIf([&](const QString &id) {
        const QString ch = id.section(QLatin1Char('@'), 0, 0);
        if (!cache.contains(ch))
            cache.insert(ch, channel(ch));
        const std::optional<Channel> &c = cache[ch];
        if (!c)
            return true;
        const double t = id.section(QLatin1Char('@'), 1).toDouble();
        return std::none_of(c->keys.begin(), c->keys.end(),
                            [&](const Keyframe &k) { return std::abs(k.time - t) < kSameTime; });
    });
    if (m_selection.size() != before)
        bump();
}

QList<QPair<KeyframeEditor::Channel, QList<int>>> KeyframeEditor::selectedByChannel() const
{
    QList<QPair<Channel, QList<int>>> out;
    QMap<QString, QList<double>> times;
    for (const QString &id : m_selection)
        times[id.section(QLatin1Char('@'), 0, 0)] << id.section(QLatin1Char('@'), 1).toDouble();
    for (auto it = times.cbegin(); it != times.cend(); ++it) {
        std::optional<Channel> c = channel(it.key());
        if (!c)
            continue;
        QList<int> indices;
        for (int i = 0; i < c->keys.size(); ++i)
            for (const double t : it.value())
                if (std::abs(c->keys[i].time - t) < kSameTime && !indices.contains(i))
                    indices << i;
        if (!indices.isEmpty())
            out.append({*c, indices});
    }
    return out;
}

// --- Writing --------------------------------------------------------------------------

std::optional<AeTime> KeyframeEditor::aeTimeAt(double seconds) const
{
    if (!m_scene.m_edits.hasBase() || !m_scene.m_edits.base().comp.frameDurationExact)
        return std::nullopt;
    const AeTime fd = *m_scene.m_edits.base().comp.frameDurationExact;
    if (fd.value <= 0 || fd.scale <= 0)
        return std::nullopt;
    const qint64 frames = std::llround(seconds / fd.seconds());
    return AeTime{frames * fd.value, fd.scale};
}

std::optional<AeTime> KeyframeEditor::aeShifted(const AeTime &t, qint64 frames) const
{
    if (!m_scene.m_edits.hasBase() || !m_scene.m_edits.base().comp.frameDurationExact)
        return std::nullopt;
    const AeTime fd = *m_scene.m_edits.base().comp.frameDurationExact;
    if (fd.value <= 0 || fd.scale <= 0 || t.scale <= 0)
        return std::nullopt;
    AeTime out;
    if (t.scale == fd.scale) {
        out = {t.value + frames * fd.value, t.scale};
    } else {
        out = {t.value * fd.scale + frames * fd.value * t.scale, t.scale * fd.scale};
        const qint64 g = std::gcd(std::abs(out.value), out.scale);
        if (g > 1)
            out = {out.value / g, out.scale / g};
    }
    return out;
}

QString KeyframeEditor::write(const Channel &before, const Edit &after, const QString &mergeKey)
{
    if (!before.why.isEmpty())
        return QStringLiteral("%1: %2").arg(before.label, before.why);
    if (before.rig)
        return m_rigs.setRigKeys(before.rigId, before.param, after.keys, mergeKey);

    sync::AeEditSession &edits = m_scene.m_edits;
    const sync::AeTarget target{before.layerId, before.property, before.dimension};
    const bool spatial = before.kind == ChannelKind::Spatial;
    const auto easeCount = [&](int origin) {
        if (origin >= 0 && origin < before.ae.size() && !before.ae[origin].inEase.isEmpty())
            return static_cast<int>(before.ae[origin].inEase.size());
        for (const AeKeyframe &k : before.ae)
            if (!k.inEase.isEmpty())
                return static_cast<int>(k.inEase.size());
        return anim::easeCount(before.kind, before.dimensions);
    };
    const auto interpolation = [&](const Keyframe &k, int origin, bool full) {
        sync::AeKeyInterpolation i;
        i.in = nameOf(k.inInterpolation);
        i.out = nameOf(k.outInterpolation);
        const int n = easeCount(origin);
        i.inEase = fitEases(k.inEase, n);
        i.outEase = fitEases(k.outEase, n);
        i.temporalContinuous = k.temporalContinuous;
        i.temporalAutoBezier = k.temporalAutoBezier;
        if (spatial && full && !before.missingTangents) {
            i.inTangent = {k.inTangent.x, k.inTangent.y, k.inTangent.z};
            i.outTangent = {k.outTangent.x, k.outTangent.y, k.outTangent.z};
            i.spatialContinuous = k.spatialContinuous;
        }
        return i;
    };
    const auto values = [&](const Keyframe &k) {
        QList<double> v;
        const int n = before.dimension >= 0 ? 1 : std::max(1, k.value.dimensions);
        for (int d = 0; d < n && d < anim::kMaxDimensions; ++d)
            v << k.value.v[d];
        return v;
    };

    // Keys that go away or move: removed first, so moved keys may swap.
    QList<bool> kept(before.keys.size(), false);
    for (qsizetype i = 0; i < after.keys.size(); ++i) {
        const int o = after.origin[i];
        if (o >= 0 && std::abs(after.keys[i].time - before.keys[o].time) < kSameTime)
            kept[o] = true;
    }
    for (int o = 0; o < before.keys.size(); ++o) {
        if (!kept[o])
            if (const QString why = edits.deleteKey(target, before.ae[o].t); !why.isEmpty())
                return why;
    }
    for (qsizetype i = 0; i < after.keys.size(); ++i) {
        const Keyframe &k = after.keys[i];
        const int o = after.origin[i];
        const bool stays = o >= 0 && kept[o];
        if (stays) {
            if (!sameValue(k, before.keys[o]))
                if (const QString why = edits.setKey(target, before.ae[o].t, values(k)); !why.isEmpty())
                    return why;
            if (!sameTiming(k, before.keys[o]))
                if (const QString why = edits.setInterpolation(target, before.ae[o].t, interpolation(k, o, false));
                    !why.isEmpty())
                    return why;
            continue;
        }
        const AeTime t = after.aeTimes[i];
        if (const QString why = edits.setKey(target, t, values(k)); !why.isEmpty())
            return why;
        if (const QString why = edits.setInterpolation(target, t, interpolation(k, o, true)); !why.isEmpty())
            return why;
    }
    return {};
}

QString KeyframeEditor::run(const QList<Channel> &channels,
                            const std::function<QString(const Channel &, Edit &)> &edit, const QString &what)
{
    if (channels.isEmpty()) {
        setMessage(tr("Select keyframes first."));
        return m_message;
    }
    for (const Channel &c : channels) {
        if (!c.why.isEmpty()) {
            setMessage(tr("%1 was not changed: %2").arg(c.label, c.why));
            return m_message;
        }
    }
    QList<QPair<Channel, Edit>> planned;
    for (const Channel &c : channels) {
        Edit e;
        e.keys = c.keys;
        for (int i = 0; i < c.keys.size(); ++i) {
            e.origin << i;
            e.aeTimes << (c.rig ? AeTime{} : c.ae.value(i).t);
        }
        if (const QString why = edit(c, e); !why.isEmpty()) {
            setMessage(why);
            return why;
        }
        planned.append({c, e});
    }
    const QString merge = QStringLiteral("keys:%1").arg(++m_opCount);
    bool anyAe = false;
    for (const auto &[c, e] : planned)
        anyAe = anyAe || !c.rig;
    if (anyAe)
        m_scene.m_edits.beginGroup();
    QString why;
    bool rigWritten = false;
    for (const auto &[c, e] : planned) {
        const quint64 before = m_rigs.lastUndoSerial();
        why = write(c, e, merge);
        rigWritten = rigWritten || (c.rig && m_rigs.lastUndoSerial() != before);
        if (!why.isEmpty())
            break;
    }
    if (anyAe) {
        const bool changedAe = m_scene.m_edits.groupChanged();
        m_scene.m_edits.endGroup();
        if (!why.isEmpty() && changedAe)
            m_scene.m_edits.undo(); // nothing half done
        m_scene.edited(QString());
    }
    if (!why.isEmpty()) {
        // Rig keys written before the refusal are undone with them (one
        // merged step).
        if (rigWritten && m_rigs.canUndo())
            m_rigs.undo();
        qCInfo(lcKeys, "%s refused: %s", qUtf8Printable(what), qUtf8Printable(why));
        setMessage(why);
        return why;
    }
    setMessage({});
    pruneSelection();
    bump();
    return {};
}

QString KeyframeEditor::moveSelected(double seconds)
{
    const double fd = frameDuration();
    const qint64 frames = std::llround(seconds / fd);
    if (frames == 0)
        return {};
    const auto selected = selectedByChannel();
    QList<Channel> channels;
    QHash<QString, QList<int>> indices;
    for (const auto &[c, list] : selected) {
        channels << c;
        indices.insert(c.id, list);
    }
    const double duration = m_scene.scene().settings().duration;
    QStringList moved;
    const QString why = run(channels, [&](const Channel &c, Edit &e) -> QString {
        const QList<int> &sel = indices[c.id];
        for (const int i : sel) {
            const double t = c.keys[i].time + frames * fd;
            if (t < -kSameTime || (duration > 0.0 && t > duration + kSameTime))
                return tr("Keys cannot move outside the comp (0 to %1 s).").arg(duration, 0, 'f', 2);
            e.keys[i].time = t;
            if (!c.rig) {
                const auto at = aeShifted(c.ae[i].t, frames);
                if (!at)
                    return tr("Moving After Effects keys needs the comp's exact frame timing: read the comp again.");
                e.aeTimes[i] = *at;
                e.keys[i].time = at->seconds();
            }
            moved << keyId(c.id, e.keys[i].time);
        }
        for (int i = 0; i < c.keys.size(); ++i) {
            if (sel.contains(i))
                continue;
            for (const int j : sel)
                if (std::abs(c.keys[i].time - e.keys[j].time) < kSameTime)
                    return tr("%1 already has a key at %2 s.").arg(c.label).arg(e.keys[j].time, 0, 'f', 2);
        }
        // Back in time order, origins with them.
        QList<int> order(e.keys.size());
        std::iota(order.begin(), order.end(), 0);
        std::sort(order.begin(), order.end(), [&](int a, int b) { return e.keys[a].time < e.keys[b].time; });
        Edit sorted;
        for (const int o : order) {
            sorted.keys << e.keys[o];
            sorted.origin << e.origin[o];
            sorted.aeTimes << e.aeTimes[o];
        }
        e = sorted;
        return {};
    }, QStringLiteral("move keys"));
    if (why.isEmpty()) {
        m_selection = moved;
        bump();
    }
    return why;
}

QString KeyframeEditor::deleteSelected()
{
    const auto selected = selectedByChannel();
    QList<Channel> channels;
    QHash<QString, QList<int>> indices;
    for (const auto &[c, list] : selected) {
        channels << c;
        indices.insert(c.id, list);
    }
    const QString why = run(channels, [&](const Channel &c, Edit &e) -> QString {
        Edit kept;
        for (int i = 0; i < e.keys.size(); ++i) {
            if (indices[c.id].contains(i))
                continue;
            kept.keys << e.keys[i];
            kept.origin << e.origin[i];
            kept.aeTimes << e.aeTimes[i];
        }
        e = kept;
        return {};
    }, QStringLiteral("delete keys"));
    if (why.isEmpty())
        clearSelection();
    return why;
}

QString KeyframeEditor::copySelected()
{
    const auto selected = selectedByChannel();
    if (selected.isEmpty()) {
        setMessage(tr("Select keyframes first."));
        return m_message;
    }
    double first = std::numeric_limits<double>::infinity();
    for (const auto &[c, list] : selected)
        for (const int i : list)
            first = std::min(first, c.keys[i].time);
    m_keyClipboard.clear();
    for (const auto &[c, list] : selected) {
        for (const int i : list) {
            CopiedKey k;
            k.channel = c.id;
            k.offset = c.keys[i].time - first;
            k.key = c.keys[i];
            k.easeCount = !c.rig && !c.ae[i].inEase.isEmpty() ? static_cast<int>(c.ae[i].inEase.size())
                                                               : anim::easeCount(c.kind, c.dimensions);
            m_keyClipboard << k;
        }
    }
    setMessage(tr("%n keyframe(s) copied.", "", static_cast<int>(m_keyClipboard.size())));
    bump();
    return {};
}

QString KeyframeEditor::paste()
{
    if (m_keyClipboard.isEmpty()) {
        setMessage(tr("Copy keyframes first."));
        return m_message;
    }
    // Onto the focused track when every key came from one track of its kind.
    QSet<QString> tracks;
    for (const CopiedKey &k : m_keyClipboard)
        tracks.insert(k.channel.section(QLatin1Char('|'), 0, 1));
    const QString from = tracks.size() == 1 ? *tracks.begin() : QString();
    const bool retarget = !from.isEmpty() && !m_focusTrack.isEmpty() && m_focusTrack != from
                          && m_focusTrack.section(QLatin1Char('|'), 0, 0) == from.section(QLatin1Char('|'), 0, 0);
    QMap<QString, QList<CopiedKey>> byChannel;
    for (CopiedKey k : m_keyClipboard) {
        if (retarget)
            k.channel = m_focusTrack + k.channel.mid(from.size());
        byChannel[k.channel] << k;
    }
    QList<Channel> channels;
    QStringList missing;
    for (auto it = byChannel.cbegin(); it != byChannel.cend(); ++it) {
        if (auto c = channel(it.key()))
            channels << *c;
        else
            missing << it.key().section(QLatin1Char('|'), 2, 2);
    }
    if (channels.isEmpty()) {
        setMessage(tr("Nothing to paste onto: the copied properties are not here."));
        return m_message;
    }
    const double now = m_scene.time();
    const double fd = frameDuration();
    QStringList pasted;
    const QString why = run(channels, [&](const Channel &c, Edit &e) -> QString {
        for (const CopiedKey &k : byChannel[c.id]) {
            Keyframe key = k.key;
            key.value.dimensions = c.dimensions;
            const double t = now + std::llround(k.offset / fd) * fd;
            AeTime at;
            if (!c.rig) {
                const auto exact = aeTimeAt(t);
                if (!exact)
                    return tr("Pasting After Effects keys needs the comp's exact frame timing.");
                at = *exact;
                key.time = at.seconds();
            } else {
                key.time = t;
            }
            // Replaces a key at that time, as After Effects does.
            for (int i = 0; i < e.keys.size(); ++i) {
                if (std::abs(e.keys[i].time - key.time) < kSameTime) {
                    e.keys.removeAt(i);
                    e.origin.removeAt(i);
                    e.aeTimes.removeAt(i);
                    break;
                }
            }
            const auto pos = std::lower_bound(e.keys.begin(), e.keys.end(), key.time,
                                              [](const Keyframe &a, double b) { return a.time < b; });
            const qsizetype i = pos - e.keys.begin();
            e.keys.insert(i, key);
            e.origin.insert(i, -1);
            e.aeTimes.insert(i, at);
            pasted << keyId(c.id, key.time);
        }
        return {};
    }, QStringLiteral("paste keys"));
    if (why.isEmpty()) {
        m_selection = pasted;
        if (!missing.isEmpty())
            setMessage(tr("Not pasted (not on this layer): %1").arg(missing.join(QStringLiteral(", "))));
        bump();
    }
    return why;
}

QString KeyframeEditor::applyEase(const QString &preset)
{
    const anim::EasePreset *p = anim::easePreset(preset);
    if (!p) {
        setMessage(tr("Unknown ease \"%1\".").arg(preset));
        return m_message;
    }
    const auto selected = selectedByChannel();
    QList<Channel> channels;
    QHash<QString, QList<int>> indices;
    for (const auto &[c, list] : selected) {
        channels << c;
        indices.insert(c.id, list);
    }
    return run(channels, [&](const Channel &c, Edit &e) -> QString {
        for (const int i : indices[c.id]) {
            if (preset == QLatin1String("easyEase") || preset == QLatin1String("easeIn")
                || preset == QLatin1String("easeOut")) {
                anim::easyEase(e.keys[i], c.kind, c.dimensions, p->side);
            } else if (preset == QLatin1String("linear")) {
                anim::makeLinear(e.keys[i], KeySide::Both);
            } else if (preset == QLatin1String("hold")) {
                anim::makeHold(e.keys[i], KeySide::Out);
            } else if (const QString why = anim::applyEaseShape(e.keys, i, c.kind, c.dimensions, p->shape, p->side);
                       !why.isEmpty()) {
                return tr("%1: %2").arg(c.label, why);
            }
        }
        return {};
    }, preset);
}

QString KeyframeEditor::copyEase()
{
    const auto selected = selectedByChannel();
    if (selected.isEmpty()) {
        setMessage(tr("Select the keyframe whose ease to copy."));
        return m_message;
    }
    const auto &[c, list] = selected.front();
    m_easeClipboard = anim::easeShapeOf(c.keys, list.front(), c.kind);
    setMessage(tr("Ease copied from %1.").arg(c.label));
    bump();
    return {};
}

QString KeyframeEditor::pasteEase()
{
    if (!m_easeClipboard) {
        setMessage(tr("Copy an ease first."));
        return m_message;
    }
    const anim::EaseShape shape = *m_easeClipboard;
    const auto selected = selectedByChannel();
    QList<Channel> channels;
    QHash<QString, QList<int>> indices;
    for (const auto &[c, list] : selected) {
        channels << c;
        indices.insert(c.id, list);
    }
    return run(channels, [&](const Channel &c, Edit &e) -> QString {
        for (const int i : indices[c.id])
            if (const QString why = anim::applyEaseShape(e.keys, i, c.kind, c.dimensions, shape, KeySide::Both);
                !why.isEmpty())
                return tr("%1: %2").arg(c.label, why);
        return {};
    }, QStringLiteral("paste ease"));
}

// --- Graph ------------------------------------------------------------------------------

QVariantMap KeyframeEditor::graph(const QString &modeName, double t0, double t1, int samples) const
{
    const GraphMode mode = modeName == QLatin1String("speed") ? GraphMode::Speed : GraphMode::Value;
    QStringList ids = m_graphChannels;
    if (ids.isEmpty()) {
        for (const QString &k : m_selection) {
            const QString ch = k.section(QLatin1Char('@'), 0, 0);
            if (!ids.contains(ch))
                ids << ch;
        }
    }
    QVariantList curves;
    double tMin = qInf(), tMax = -qInf(), vMin = qInf(), vMax = -qInf();
    const auto grow = [&](double t, double v) {
        if (!std::isfinite(t) || !std::isfinite(v))
            return;
        tMin = std::min(tMin, t);
        tMax = std::max(tMax, t);
        vMin = std::min(vMin, v);
        vMax = std::max(vMax, v);
    };
    for (const QString &id : std::as_const(ids)) {
        const std::optional<Channel> c = channel(id);
        if (!c || c->keys.isEmpty())
            continue;
        // A path's speed is one curve; values are one per dimension.
        const bool alongPath = mode == GraphMode::Speed && c->kind != ChannelKind::Generic;
        const int curvesHere = alongPath ? 1 : c->dimensions;
        for (int d = 0; d < curvesHere; ++d) {
            const double a = std::isfinite(t0) ? t0 : c->keys.front().time;
            const double b = std::isfinite(t1) && t1 > a ? t1 : std::max(a + frameDuration(), c->keys.back().time);
            QVariantList points;
            for (const anim::GraphPoint &p : anim::graphCurve(c->keys, c->kind, c->dimensions, d, mode, a, b,
                                                              std::clamp(samples, 8, 4000))) {
                points << p.t << p.v;
                if (p.t >= c->keys.front().time - 1e-9 && p.t <= c->keys.back().time + 1e-9)
                    grow(p.t, p.v);
            }
            QVariantList keys;
            for (int i = 0; i < c->keys.size(); ++i) {
                const anim::GraphPoint k = anim::graphKeyPoint(c->keys, i, c->kind, c->dimensions, d, mode);
                grow(k.t, k.v);
                QVariantMap handles[2];
                const KeySide sides[2] = {KeySide::In, KeySide::Out};
                for (int s = 0; s < 2; ++s) {
                    const anim::GraphHandle h = anim::graphHandle(c->keys, i, sides[s], c->kind, c->dimensions, d, mode);
                    handles[s] = {{QStringLiteral("valid"), h.valid},
                                  {QStringLiteral("t"), h.point.t},
                                  {QStringLiteral("v"), h.point.v},
                                  {QStringLiteral("influence"), h.influence},
                                  {QStringLiteral("speed"), h.speed}};
                }
                const QString kid = keyId(c->id, c->keys[i].time);
                keys << QVariantMap{{QStringLiteral("id"), kid},
                                    {QStringLiteral("index"), i},
                                    {QStringLiteral("t"), k.t},
                                    {QStringLiteral("v"), k.v},
                                    {QStringLiteral("interpolation"), keyLook(c->keys[i])},
                                    {QStringLiteral("selected"), m_selection.contains(kid)},
                                    {QStringLiteral("in"), handles[0]},
                                    {QStringLiteral("out"), handles[1]}};
            }
            QString note;
            if (mode == GraphMode::Value && c->kind == ChannelKind::Spatial)
                note = tr("Motion path eases are speeds along the path: shape them in the Speed graph.");
            else if (c->kind == ChannelKind::Orientation)
                note = tr("Orientation eases are shown, not edited (After Effects' units were not measured).");
            static const char *const axes[] = {"X", "Y", "Z", "W"};
            QString label = c->label;
            if (!alongPath && c->dimensions > 1)
                label += QLatin1Char(' ') + QLatin1String(axes[std::clamp(d, 0, 3)]);
            if (ids.size() > 1)
                label = c->id.startsWith(QLatin1Char('R'))
                            ? QStringLiteral("%1 \u00b7 %2").arg(m_rigs.find(c->rigId) ? m_rigs.find(c->rigId)->name
                                                                                       : QString(),
                                                                 label)
                            : label;
            curves << QVariantMap{{QStringLiteral("channel"), c->id},
                                  {QStringLiteral("dimension"), d},
                                  {QStringLiteral("label"), label},
                                  {QStringLiteral("color"), alongPath ? QStringLiteral("a") : colorOf(d, c->dimensions)},
                                  {QStringLiteral("unit"), mode == GraphMode::Speed ? c->unit + QStringLiteral("/s")
                                                                                    : c->unit},
                                  {QStringLiteral("editable"), c->why.isEmpty()},
                                  {QStringLiteral("points"), points},
                                  {QStringLiteral("keys"), keys},
                                  {QStringLiteral("handlesNote"), note}};
        }
    }
    if (!std::isfinite(tMin)) {
        tMin = 0.0;
        tMax = 1.0;
        vMin = 0.0;
        vMax = 1.0;
    }
    return {{QStringLiteral("curves"), curves},
            {QStringLiteral("channels"), ids},
            {QStringLiteral("tMin"), tMin},
            {QStringLiteral("tMax"), tMax},
            {QStringLiteral("vMin"), vMin},
            {QStringLiteral("vMax"), vMax}};
}

bool KeyframeEditor::beginHandleDrag(const QString &keyId)
{
    if (m_handleDrag)
        endHandleDrag();
    const std::optional<Channel> c = channel(keyId.section(QLatin1Char('@'), 0, 0));
    if (!c || !c->why.isEmpty()) {
        setMessage(c ? c->why : tr("That keyframe no longer exists."));
        return false;
    }
    m_handleDrag = true;
    m_handleChanged = false;
    m_handleAe = !c->rig;
    m_handleMerge = QStringLiteral("graph:%1").arg(++m_opCount);
    if (m_handleAe)
        m_scene.m_edits.beginGroup();
    return true;
}

QVariantMap KeyframeEditor::dragHandle(const QString &keyId, const QString &side, int dimension,
                                       const QString &modeName, double t, double v, const QString &lock, bool smooth,
                                       double snap)
{
    const auto fail = [&](const QString &why) {
        return QVariantMap{{QStringLiteral("ok"), false}, {QStringLiteral("why"), why}};
    };
    if (!m_handleDrag)
        return fail(tr("No handle is being dragged."));
    const std::optional<Channel> c = channel(keyId.section(QLatin1Char('@'), 0, 0));
    if (!c)
        return fail(tr("That keyframe no longer exists."));
    const double at = keyId.section(QLatin1Char('@'), 1).toDouble();
    int index = -1;
    for (int i = 0; i < c->keys.size(); ++i)
        if (std::abs(c->keys[i].time - at) < kSameTime)
            index = i;
    if (index < 0)
        return fail(tr("That keyframe no longer exists."));
    const GraphMode mode = modeName == QLatin1String("speed") ? GraphMode::Speed : GraphMode::Value;
    const KeySide s = side == QLatin1String("in") ? KeySide::In : KeySide::Out;
    const anim::HandleLock l = lock == QLatin1String("influence") ? anim::HandleLock::Influence
                               : lock == QLatin1String("speed")   ? anim::HandleLock::Speed
                                                                  : anim::HandleLock::None;
    Edit e;
    e.keys = c->keys;
    for (int i = 0; i < c->keys.size(); ++i) {
        e.origin << i;
        e.aeTimes << (c->rig ? AeTime{} : c->ae.value(i).t);
    }
    const anim::GraphHandle h =
        anim::dragGraphHandle(e.keys, index, s, c->kind, c->dimensions, dimension, mode, {t, v}, l, smooth, snap);
    if (!h.valid)
        return fail(tr("This side of the key has no ease to drag."));
    if (const QString why = write(*c, e, m_handleMerge); !why.isEmpty()) {
        setMessage(why);
        return fail(why);
    }
    m_handleChanged = true;
    if (m_handleAe)
        m_scene.edited(QString());
    bump();
    return {{QStringLiteral("ok"), true},
            {QStringLiteral("influence"), h.influence},
            {QStringLiteral("speed"), h.speed},
            {QStringLiteral("snapped"), h.snapped},
            {QStringLiteral("unit"), c->unit + QStringLiteral("/s")}};
}

void KeyframeEditor::endHandleDrag()
{
    if (!m_handleDrag)
        return;
    m_handleDrag = false;
    if (m_handleAe) {
        m_scene.m_edits.endGroup();
        m_scene.edited(QString());
    }
}

void KeyframeEditor::cancelHandleDrag()
{
    if (!m_handleDrag)
        return;
    m_handleDrag = false;
    if (m_handleAe) {
        const bool changedAe = m_scene.m_edits.groupChanged();
        m_scene.m_edits.endGroup();
        if (changedAe)
            m_scene.m_edits.undo();
        m_scene.edited(QString());
    } else if (m_handleChanged && m_rigs.canUndo()) {
        m_rigs.undo(); // the drag's one step (merged)
    }
    m_handleChanged = false;
    bump();
}

} // namespace raf3d::ui

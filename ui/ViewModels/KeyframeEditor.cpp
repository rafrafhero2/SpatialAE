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

Q_LOGGING_CATEGORY(lcKeys, "spatialae.keys")

namespace spatialae::ui {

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
    if (m_suppressBump)
        return;
    ++m_revision;
    emit changed();
    if (!m_rowsQueued) {
        // One edit announces itself several times (scene, edits, rigs): the
        // Timeline's rows are rebuilt once, before the next frame.
        m_rowsQueued = true;
        QMetaObject::invokeMethod(this, &KeyframeEditor::refreshRows, Qt::QueuedConnection);
    }
}

void KeyframeEditor::setExpandedTracks(const QStringList &tracks)
{
    if (tracks == m_expandedTracks)
        return;
    m_expandedTracks = tracks;
    emit expandedTracksChanged();
    refreshRows();
}

void KeyframeEditor::refreshRows()
{
    m_rowsQueued = false;
    const QSet<QString> open(m_expandedTracks.cbegin(), m_expandedTracks.cend());
    QVariantList out;
    const auto properties = [&](const QString &track) {
        for (const Channel &c : trackChannels(track)) {
            QVariantList keys;
            for (int i = 0; i < c.keys.size(); ++i) {
                const bool edited = !c.rig && i < c.ae.size()
                                    && m_scene.m_edits.isKeyEdited({c.layerId, c.property, c.dimension}, c.ae[i].t);
                keys << QVariantMap{{QStringLiteral("id"), keyId(c.id, c.keys[i].time)},
                                    {QStringLiteral("time"), c.keys[i].time},
                                    {QStringLiteral("interpolation"), keyLook(c.keys[i])},
                                    {QStringLiteral("edited"), edited}};
            }
            out << QVariantMap{{QStringLiteral("type"), QStringLiteral("prop")},
                               {QStringLiteral("track"), track},
                               {QStringLiteral("data"), QVariantMap{{QStringLiteral("channel"), c.id},
                                                                    {QStringLiteral("label"), c.label},
                                                                    {QStringLiteral("unit"), c.unit},
                                                                    {QStringLiteral("keys"), keys},
                                                                    {QStringLiteral("editable"), c.why.isEmpty()},
                                                                    {QStringLiteral("why"), c.why},
                                                                    {QStringLiteral("rigId"), c.rigId},
                                                                    {QStringLiteral("rigTrack"), c.param},
                                                                    {QStringLiteral("motionLayer"), c.motionLayer},
                                                                    {QStringLiteral("enabled"), c.enabled}}}};
        }
    };
    for (const QVariant &v : m_scene.timeline().value(QStringLiteral("tracks")).toList()) {
        const QString track = QStringLiteral("L|%1").arg(v.toMap().value(QStringLiteral("layerId")).toLongLong());
        out << QVariantMap{{QStringLiteral("type"), QStringLiteral("layer")},
                           {QStringLiteral("track"), track},
                           {QStringLiteral("data"), v},
                           {QStringLiteral("open"), open.contains(track)}};
        if (open.contains(track))
            properties(track);
    }
    for (const QVariant &v : rigTracks()) {
        const QString track = v.toMap().value(QStringLiteral("track")).toString();
        QVariantList keys;
        for (const QVariant &k : trackKeys(track))
            keys << QVariantMap{{QStringLiteral("time"), k.toMap().value(QStringLiteral("time"))},
                                {QStringLiteral("interpolation"), k.toMap().value(QStringLiteral("interpolation"))}};
        out << QVariantMap{{QStringLiteral("type"), QStringLiteral("rig")},
                           {QStringLiteral("track"), track},
                           {QStringLiteral("data"), v},
                           {QStringLiteral("open"), open.contains(track)},
                           {QStringLiteral("keys"), keys}};
        if (open.contains(track))
            properties(track);
    }
    if (out == m_timelineRows)
        return; // what is shown keeps its items (and a key being pressed)
    m_timelineRows = out;
    emit timelineRowsChanged();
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
        if (r && parts[2] == QLatin1String("path")) {
            // One key per point of the path, as the commit writes Position.
            if (r->mode != camera::RigMode::Path || r->path.points.size() < 2)
                return std::nullopt;
            c.rig = true;
            c.path = true;
            c.rigId = parts[1];
            c.param = parts[2];
            c.label = tr("Motion Path");
            c.unit = QStringLiteral("px");
            c.kind = ChannelKind::Spatial;
            c.dimensions = 3;
            c.keys = m_rigs.keysOf(r->path).position;
            for (Keyframe &k : c.keys)
                k.value.dimensions = 3;
            return c;
        }
        const camera::RigParam *p = camera::rigParam(parts[2]);
        if (!r || !p || !camera::hasRigTrack(*r, parts[2]))
            return std::nullopt;
        c.rig = true;
        c.rigId = parts[1];
        c.param = parts[2];
        c.label = p->label;
        if (const camera::RigMotionLayer *l = camera::rigMotionLayer(*r, parts[2])) {
            c.label = l->name;
            c.motionLayer = true;
            c.enabled = l->enabled;
        }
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
        if (auto c = channel(QStringLiteral("R|%1|path").arg(r->id)))
            out << *c;
        for (const camera::RigParam &p : camera::rigParams()) {
            if (camera::isRigParamAnimated(*r, p.id))
                if (auto c = channel(QStringLiteral("R|%1|%2").arg(r->id, p.id)))
                    out << *c;
            // Its motion layers below it, also before they have keys.
            for (const camera::RigMotionLayer &l : camera::rigMotionLayers(*r, p.id))
                if (auto c = channel(QStringLiteral("R|%1|%2").arg(r->id, camera::rigTrackId(l.param, l.id))))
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
                                {QStringLiteral("selected"), m_selected.contains(id)},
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
            m.selected = m.selected || m_selected.contains(keyId(c.id, k.time));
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
    const double compDur = m_scene.hasScene() ? m_scene.scene().settings().duration : 0.0;
    QVariantList out;
    for (const camera::CameraRig &r : m_rigs.setup().rigs) {
        if (m_rigs.isNative(r.id))
            continue;
        int count = 0;
        for (const anim::Channel &c : r.animation.channels())
            count += static_cast<int>(c.keyframes.size());
        if (r.mode == camera::RigMode::Path && r.path.points.size() >= 2)
            count += static_cast<int>(r.path.points.size());
        const auto [inP, outP] = camera::rigSpan(r, compDur);
        out << QVariantMap{{QStringLiteral("track"), QStringLiteral("R|") + r.id},
                           {QStringLiteral("rigId"), r.id},
                           {QStringLiteral("name"), r.name},
                           {QStringLiteral("mode"), camera::rigModeName(r.mode)},
                           {QStringLiteral("keyCount"), count},
                           {QStringLiteral("motionLayers"), r.motionLayers.size()},
                           {QStringLiteral("inPoint"), inP},
                           {QStringLiteral("outPoint"), outP}};
    }
    return out;
}

QVariantMap KeyframeEditor::animatedTracksToggle(const QStringList &expanded) const
{
    const QStringList selected = m_scene.selectedItems();
    QStringList tracks;
    for (const sync::AeLayer &l : m_scene.m_unsampled.layers) {
        const scene::ObjectId object = m_scene.objectForLayer(l.id);
        if (m_scene.hiddenObjects().contains(object)
            || (!selected.isEmpty() && !selected.contains(QStringLiteral("obj:%1").arg(object.value))))
            continue;
        const QString track = QStringLiteral("L|%1").arg(l.id);
        if (!trackChannels(track).isEmpty())
            tracks << track;
    }
    for (const camera::CameraRig &r : m_rigs.setup().rigs) {
        if (m_rigs.isNative(r.id) || (!selected.isEmpty() && !selected.contains(QStringLiteral("rig:") + r.id)))
            continue;
        const QString track = QStringLiteral("R|") + r.id;
        if (!trackChannels(track).isEmpty())
            tracks << track;
    }
    const bool allOpen = std::all_of(tracks.cbegin(), tracks.cend(), [&](const QString &t) { return expanded.contains(t); });
    return {{QStringLiteral("tracks"), tracks}, {QStringLiteral("open"), !allOpen}};
}

// --- Selection ------------------------------------------------------------------------

void KeyframeEditor::select(const QStringList &keyIds, const QString &mode)
{
    if (mode == QLatin1String("replace"))
        m_selection.clear();
    if (mode == QLatin1String("toggle")) {
        for (const QString &id : keyIds) {
            if (m_selection.contains(id))
                m_selection.removeAll(id);
            else
                m_selection << id;
        }
    } else {
        addSelected(keyIds);
    }
    if (!keyIds.isEmpty()) {
        const QStringList parts = keyIds.back().section(QLatin1Char('@'), 0, 0).split(QLatin1Char('|'));
        if (parts.size() >= 2)
            m_focusTrack = parts[0] + QLatin1Char('|') + parts[1];
        // A path's key is its point: the rig panel and the viewport show it.
        if (parts.size() == 3 && parts[2] == QLatin1String("path") && m_rigs.editedPath() == parts[1])
            if (const std::optional<Channel> c = channel(parts.join(QLatin1Char('|'))))
                for (int i = 0; i < c->keys.size(); ++i)
                    if (keyId(c->id, c->keys[i].time) == keyIds.back())
                        m_rigs.setEditedPoint(i);
    }
    selectionWasChanged();
}

void KeyframeEditor::selectionWasChanged()
{
    m_selected = QSet<QString>(m_selection.cbegin(), m_selection.cend());
    // For the Timeline's marks: by track and by channel, times in ms.
    QHash<QString, QVariantMap> times;
    for (const QString &id : std::as_const(m_selection)) {
        const qsizetype at = id.lastIndexOf(QLatin1Char('@'));
        const QString ms = QString::number(std::llround(id.mid(at + 1).toDouble() * 1000.0));
        const QString channelId = id.left(at);
        times[channelId].insert(ms, true);
        times[channelId.section(QLatin1Char('|'), 0, 1)].insert(ms, true);
    }
    m_selectedTimes.clear();
    for (auto it = times.cbegin(); it != times.cend(); ++it)
        m_selectedTimes.insert(it.key(), it.value());
    emit selectionChanged();
}

void KeyframeEditor::addSelected(const QStringList &ids)
{
    QSet<QString> have(m_selection.cbegin(), m_selection.cend());
    for (const QString &id : ids) {
        if (have.contains(id))
            continue;
        have.insert(id);
        m_selection << id;
    }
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
        selectionWasChanged();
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
    selectionWasChanged();
}

void KeyframeEditor::setGraphChannels(const QStringList &channels)
{
    if (channels == m_graphChannels)
        return;
    m_graphChannels = channels;
    selectionWasChanged();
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
        selectionWasChanged();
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
    if (before.path)
        return m_rigs.setPathKeys(before.rigId, before.keys, after.keys, after.origin, mergeKey);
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
    bool aeWritten = false;
    if (anyAe) {
        const bool changedAe = m_scene.m_edits.groupChanged();
        aeWritten = changedAe;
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
    if (anyAe && rigWritten && aeWritten)
        m_scene.linkUndoSteps(m_rigs.lastUndoSerial(), m_scene.m_edits.lastUndoSerial());
    setMessage({});
    pruneSelection();
    bump();
    return {};
}

QString KeyframeEditor::replaceKeys(const QString &channelId,
                                    const std::function<QString(QList<Keyframe> &)> &edit, const QString &what)
{
    const std::optional<Channel> c = channel(channelId);
    if (!c)
        return tr("That property is not there.");
    return run({*c}, [&](const Channel &before, Edit &e) -> QString {
        if (const QString why = edit(e.keys); !why.isEmpty())
            return why;
        e.origin.clear();
        e.aeTimes.clear();
        for (Keyframe &k : e.keys) {
            int origin = -1;
            for (int i = 0; i < before.keys.size() && origin < 0; ++i)
                if (std::abs(before.keys[i].time - k.time) < kSameTime)
                    origin = i;
            AeTime at;
            if (!before.rig) {
                const auto exact = origin >= 0 ? std::optional(before.ae[origin].t) : aeTimeAt(k.time);
                if (!exact)
                    return tr("After Effects keys need the comp's exact frame timing: read the comp again.");
                at = *exact;
                k.time = at.seconds();
            }
            e.origin << origin;
            e.aeTimes << at;
        }
        return {};
    }, what);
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
        selectionWasChanged();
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
        selectionWasChanged();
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
    const anim::EaseShape &s = *m_easeClipboard;
    setMessage(tr("Ease copied from %1 (in %2%, out %3%).")
                   .arg(c.label)
                   .arg(s.inInfluence, 0, 'f', 1)
                   .arg(s.outInfluence, 0, 'f', 1));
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
    int count = 0;
    for (const auto &[c, list] : selected)
        count += static_cast<int>(list.size());
    const QString why = run(channels, [&](const Channel &c, Edit &e) -> QString {
        for (const int i : indices[c.id])
            if (const QString w = anim::applyEaseShape(e.keys, i, c.kind, c.dimensions, shape, KeySide::Both);
                !w.isEmpty())
                return tr("%1: %2").arg(c.label, w);
        return {};
    }, QStringLiteral("paste ease"));
    if (why.isEmpty())
        setMessage(tr("Ease pasted onto %n keyframe(s).", "", count));
    return why;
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
                                    {QStringLiteral("selected"), m_selected.contains(kid)},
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
            if (!c->enabled)
                label += tr(" (off)");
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
    m_handleMulti = false;
    m_handleChanged = false;
    m_handleAe = !c->rig;
    m_handleRig = c->rig;
    m_handleMerge = QStringLiteral("graph:%1").arg(++m_opCount);
    m_dragHandles.clear();
    m_dragChannels.clear();
    if (m_handleAe)
        m_scene.m_edits.beginGroup();
    return true;
}

bool KeyframeEditor::beginMultiHandleDrag(const QVariantList &handles, const QString &anchorKeyId,
                                          const QString &anchorSide, int anchorDimension, const QString &modeName)
{
    if (m_handleDrag)
        endHandleDrag();
    const GraphMode mode = modeName == QLatin1String("speed") ? GraphMode::Speed : GraphMode::Value;
    const KeySide aSide = anchorSide == QLatin1String("in") ? KeySide::In : KeySide::Out;

    QHash<QString, DragChannelSnapshot> snapshots;
    QList<DragHandleRef> refs;
    bool anyAe = false;
    bool anyRig = false;
    bool foundAnchor = false;

    const auto addRef = [&](const QString &kId, KeySide side, int dim) {
        const QString chId = kId.section(QLatin1Char('@'), 0, 0);
        if (!snapshots.contains(chId)) {
            const std::optional<Channel> c = channel(chId);
            if (!c || !c->why.isEmpty())
                return;
            DragChannelSnapshot snap;
            snap.channel = *c;
            snap.baseEdit.keys = c->keys;
            for (int i = 0; i < c->keys.size(); ++i) {
                snap.baseEdit.origin << i;
                snap.baseEdit.aeTimes << (c->rig ? AeTime{} : c->ae.value(i).t);
            }
            snapshots.insert(chId, std::move(snap));
        }
        const DragChannelSnapshot &snap = snapshots[chId];
        const double at = kId.section(QLatin1Char('@'), 1).toDouble();
        int idx = -1;
        for (int i = 0; i < snap.channel.keys.size(); ++i)
            if (std::abs(snap.channel.keys[i].time - at) < kSameTime)
                idx = i;
        if (idx < 0)
            return;
        const int clampedDim = std::clamp(dim, 0, std::max(0, snap.channel.dimensions - 1));
        const anim::GraphHandle h = anim::graphHandle(snap.channel.keys, idx, side, snap.channel.kind,
                                                      snap.channel.dimensions, clampedDim, mode);
        if (!h.valid)
            return;
        for (const DragHandleRef &existing : std::as_const(refs)) {
            if (existing.channelId == chId && existing.keyIndex == idx && existing.side == side &&
                existing.dimension == clampedDim)
                return;
        }
        DragHandleRef r;
        r.channelId = chId;
        r.keyId = kId;
        r.keyIndex = idx;
        r.side = side;
        r.dimension = clampedDim;
        r.startInfluence = h.influence;
        r.startSpeed = h.speed;
        r.valid = true;
        refs << r;
        anyAe = anyAe || !snap.channel.rig;
        anyRig = anyRig || snap.channel.rig;
        if (kId == anchorKeyId && side == aSide && clampedDim == anchorDimension)
            foundAnchor = true;
    };

    for (const QVariant &item : handles) {
        const QVariantMap m = item.toMap();
        const QString kId = m.value(QStringLiteral("keyId")).toString();
        const KeySide s = m.value(QStringLiteral("side")).toString() == QLatin1String("in") ? KeySide::In : KeySide::Out;
        const int dim = m.value(QStringLiteral("dimension")).toInt();
        addRef(kId, s, dim);
    }
    if (!foundAnchor)
        addRef(anchorKeyId, aSide, anchorDimension);
    if (refs.isEmpty()) {
        setMessage(tr("No editable ease handle selected."));
        return false;
    }

    m_handleDrag = true;
    m_handleMulti = true;
    m_handleChanged = false;
    m_handleAe = anyAe;
    m_handleRig = anyRig;
    m_handleMerge = QStringLiteral("graph:%1").arg(++m_opCount);
    m_handleAnchorKeyId = anchorKeyId;
    m_handleAnchorSide = aSide;
    m_handleAnchorDim = anchorDimension;
    m_dragHandles = std::move(refs);
    m_dragChannels = std::move(snapshots);
    if (m_handleAe)
        m_scene.m_edits.beginGroup();
    return true;
}

QVariantMap KeyframeEditor::dragHandles(const QString &anchorKeyId, const QString &anchorSide, int anchorDimension,
                                        const QString &modeName, double t, double v, const QString &lock, bool smooth,
                                        double snap)
{
    const auto fail = [&](const QString &why) {
        return QVariantMap{{QStringLiteral("ok"), false}, {QStringLiteral("why"), why}};
    };
    if (!m_handleDrag || !m_handleMulti)
        return dragHandle(anchorKeyId, anchorSide, anchorDimension, modeName, t, v, lock, smooth, snap);

    const GraphMode mode = modeName == QLatin1String("speed") ? GraphMode::Speed : GraphMode::Value;
    const KeySide aSide = anchorSide == QLatin1String("in") ? KeySide::In : KeySide::Out;
    const anim::HandleLock l = lock == QLatin1String("influence") ? anim::HandleLock::Influence
                               : lock == QLatin1String("speed")   ? anim::HandleLock::Speed
                                                                  : anim::HandleLock::None;

    const DragHandleRef *anchor = nullptr;
    for (const DragHandleRef &r : std::as_const(m_dragHandles)) {
        if (r.keyId == anchorKeyId && r.side == aSide && r.dimension == anchorDimension) {
            anchor = &r;
            break;
        }
    }
    if (!anchor && !m_dragHandles.isEmpty())
        anchor = &m_dragHandles.first();
    if (!anchor)
        return fail(tr("No handle is being dragged."));

    // Compute anchor's new handle from its drag-start snapshot (zero drift).
    const DragChannelSnapshot &anchorSnap = m_dragChannels[anchor->channelId];
    QList<Keyframe> anchorKeys = anchorSnap.baseEdit.keys;
    const anim::GraphHandle anchorAfter =
        anim::dragGraphHandle(anchorKeys, anchor->keyIndex, anchor->side, anchorSnap.channel.kind,
                              anchorSnap.channel.dimensions, anchor->dimension, mode, {t, v}, l, smooth, snap);
    if (!anchorAfter.valid)
        return fail(tr("This side of the key has no ease to drag."));

    const double dInfluence = anchorAfter.influence - anchor->startInfluence;
    const double dSpeed = anchorAfter.speed - anchor->startSpeed;

    // Build updated Edit per touched channel from its clean start snapshot.
    QHash<QString, Edit> edits;
    for (auto it = m_dragChannels.cbegin(); it != m_dragChannels.cend(); ++it)
        edits.insert(it.key(), it.value().baseEdit);

    for (const DragHandleRef &r : std::as_const(m_dragHandles)) {
        const DragChannelSnapshot &cs = m_dragChannels[r.channelId];
        Edit &e = edits[r.channelId];
        if (r.keyIndex < 0 || r.keyIndex >= e.keys.size())
            continue;
        if (&r == anchor) {
            // Apply exact anchor move.
            anim::dragGraphHandle(e.keys, r.keyIndex, r.side, cs.channel.kind, cs.channel.dimensions, r.dimension,
                                  mode, {t, v}, l, smooth, snap);
            continue;
        }
        const double nextInf = (l == anim::HandleLock::Speed)
                                   ? r.startInfluence
                                   : std::clamp(r.startInfluence + dInfluence, 0.1, 100.0);
        double nextSpd = (l == anim::HandleLock::Influence)
                             ? r.startSpeed
                             : (anchorAfter.snapped ? 0.0 : r.startSpeed + dSpeed);
        if (cs.channel.kind != ChannelKind::Generic)
            nextSpd = std::max(0.0, nextSpd);
        Keyframe &k = e.keys[r.keyIndex];
        const int n = anim::easeCount(cs.channel.kind, cs.channel.dimensions);
        const int d = cs.channel.kind == ChannelKind::Generic ? std::clamp(r.dimension, 0, n - 1) : 0;
        while (k.inEase.size() < n)
            k.inEase.append({0.0, 100.0 / 6.0});
        while (k.outEase.size() < n)
            k.outEase.append({0.0, 100.0 / 6.0});
        QList<anim::TemporalEase> &list = r.side == KeySide::In ? k.inEase : k.outEase;
        (r.side == KeySide::In ? k.inInterpolation : k.outInterpolation) = Interpolation::Bezier;
        list[d] = {nextSpd, nextInf};
        k.temporalAutoBezier = false;
        if (smooth) {
            const bool otherHasSegment = r.side == KeySide::In ? r.keyIndex + 1 < e.keys.size() : r.keyIndex > 0;
            QList<anim::TemporalEase> &other = r.side == KeySide::In ? k.outEase : k.inEase;
            Interpolation &otherInterp = r.side == KeySide::In ? k.outInterpolation : k.inInterpolation;
            if (otherHasSegment && otherInterp != Interpolation::Hold) {
                otherInterp = Interpolation::Bezier;
                other[d].speed = nextSpd;
            }
            k.temporalContinuous = true;
        } else {
            k.temporalContinuous = false;
        }
    }

    // Write every channel in ONE pass and emit ONE bump() (no per-channel spam).
    m_suppressBump = true;
    QString writeErr;
    for (auto it = edits.cbegin(); it != edits.cend(); ++it) {
        const Channel &c = m_dragChannels[it.key()].channel;
        if (const QString why = write(c, it.value(), m_handleMerge); !why.isEmpty()) {
            writeErr = why;
            break;
        }
    }
    m_suppressBump = false;
    if (!writeErr.isEmpty()) {
        setMessage(writeErr);
        return fail(writeErr);
    }
    m_handleChanged = true;
    bump();
    return {{QStringLiteral("ok"), true},
            {QStringLiteral("influence"), anchorAfter.influence},
            {QStringLiteral("speed"), anchorAfter.speed},
            {QStringLiteral("snapped"), anchorAfter.snapped},
            {QStringLiteral("count"), static_cast<int>(m_dragHandles.size())},
            {QStringLiteral("unit"), anchorSnap.channel.unit + QStringLiteral("/s")}};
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
    m_handleMulti = false;
    m_dragHandles.clear();
    m_dragChannels.clear();
    if (m_handleAe) {
        const bool changedAe = m_scene.m_edits.groupChanged();
        m_scene.m_edits.endGroup();
        if (changedAe && m_handleRig && m_handleChanged)
            m_scene.linkUndoSteps(m_rigs.lastUndoSerial(), m_scene.m_edits.lastUndoSerial());
        m_scene.edited(QString());
    }
    m_handleAe = false;
    m_handleRig = false;
}

void KeyframeEditor::cancelHandleDrag()
{
    if (!m_handleDrag)
        return;
    m_handleDrag = false;
    m_handleMulti = false;
    m_dragHandles.clear();
    m_dragChannels.clear();
    if (m_handleAe) {
        const bool changedAe = m_scene.m_edits.groupChanged();
        m_scene.m_edits.endGroup();
        if (changedAe)
            m_scene.m_edits.undo();
        m_scene.edited(QString());
    }
    if (m_handleRig && m_handleChanged && m_rigs.canUndo()) {
        m_rigs.undo(); // the drag's one step (merged)
    }
    m_handleAe = false;
    m_handleRig = false;
    m_handleChanged = false;
    bump();
}

} // namespace spatialae::ui

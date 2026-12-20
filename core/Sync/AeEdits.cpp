#include "Sync/AeEdits.h"

#include "Undo/UndoSerial.h"

#include "Math/AeCoordinates.h"
#include "Scene/SceneData.h"
#include "Sync/AeSceneImport.h"

#include <QtCore/QJsonArray>
#include <QtCore/QSet>

#include <algorithm>
#include <cmath>
#include <functional>
#include <utility>

namespace raf3d::sync {

namespace {

constexpr int kMaxUndo = 200;

bool nearly(double a, double b, bool wraps = false)
{
    double d = std::fabs(a - b);
    if (wraps) {
        d = std::fmod(d, 360.0);
        d = std::min(d, 360.0 - d);
    }
    return d <= 1e-6 * std::max({1.0, std::fabs(a), std::fabs(b)});
}

bool wraps(AeEditProperty p)
{
    return p == AeEditProperty::Orientation; // AE stores Orientation within 0-360 (measured)
}

bool sameValues(const QList<double> &a, const QList<double> &b, bool wrap = false)
{
    if (a.size() != b.size())
        return false;
    for (qsizetype i = 0; i < a.size(); ++i)
        if (!nearly(a[i], b[i], wrap))
            return false;
    return true;
}

bool sameEases(const QList<AeEase> &a, const QList<AeEase> &b)
{
    if (a.size() != b.size())
        return false;
    for (qsizetype i = 0; i < a.size(); ++i)
        if (!nearly(a[i].speed, b[i].speed) || !nearly(a[i].influence, b[i].influence))
            return false;
    return true;
}

// Whether `key` has the eases `interp` asks for. The ease of a Hold side is
// not compared: AE does not store it (measured in AE 26.3: the outgoing
// ease of a key set to hold out kept its old value), and it has no effect.
bool easesMatch(const AeKeyframe &key, const AeKeyInterpolation &interp)
{
    if (interp.inEase.isEmpty())
        return true;
    const bool inOk = interp.in == QLatin1String("hold") || sameEases(key.inEase, interp.inEase);
    const bool outOk = interp.out == QLatin1String("hold") || sameEases(key.outEase, interp.outEase);
    return inOk && outOk;
}

QJsonValue valueJson(const QList<double> &v)
{
    if (v.size() == 1)
        return v.front();
    QJsonArray a;
    for (double d : v)
        a.push_back(d);
    return a;
}

QJsonArray timeJson(AeTime t)
{
    return {static_cast<double>(t.value), static_cast<double>(t.scale)};
}

const AeLayer *findLayer(const AeCompSnapshot &snap, qint64 id)
{
    for (const AeLayer &l : snap.layers)
        if (l.id == id)
            return &l;
    return nullptr;
}

AeLayer *findLayer(AeCompSnapshot &snap, qint64 id)
{
    for (AeLayer &l : snap.layers)
        if (l.id == id)
            return &l;
    return nullptr;
}

const AeKeyframe *keyAt(const QList<AeKeyframe> &keys, AeTime t)
{
    for (const AeKeyframe &k : keys)
        if (k.t == t)
            return &k;
    return nullptr;
}

QList<AeKeyframe> keyframesOf(const AeProperty &p, int dimension)
{
    if (dimension >= 0)
        return dimension < p.dimensions.size() ? p.dimensions[dimension].keyframes : QList<AeKeyframe>{};
    return p.keyframes;
}

int keyCountOf(const AeProperty &p, int dimension)
{
    if (dimension >= 0)
        return dimension < p.dimensions.size() ? p.dimensions[dimension].keys : 0;
    return p.keys;
}

QList<double> valueOf(const AeProperty &p, AeEditProperty property, int dimension)
{
    if (dimension >= 0) {
        if (dimension < p.dimensions.size() && !p.dimensions[dimension].value.isEmpty())
            return p.dimensions[dimension].value.mid(0, 1);
        return dimension < p.value.size() ? QList<double>{p.value[dimension]} : QList<double>{};
    }
    return p.value.mid(0, aeEditValueCount(property, -1));
}

bool expressionOn(const AeProperty &p, int dimension)
{
    if (dimension >= 0)
        return dimension < p.dimensions.size() && p.dimensions[dimension].expressionEnabled;
    return p.expressionEnabled;
}

bool flatProperty(AeEditProperty p)
{
    return p == AeEditProperty::Position || p == AeEditProperty::AnchorPoint || p == AeEditProperty::Scale ||
           p == AeEditProperty::RotationZ || p == AeEditProperty::Opacity;
}

bool transformProperty(AeEditProperty p)
{
    for (AeEditProperty t : kAeTransformProperties)
        if (t == p)
            return true;
    return false;
}

QString settingName(AeLayerSetting s)
{
    switch (s) {
    case AeLayerSetting::Parent: return QStringLiteral("parent");
    case AeLayerSetting::Name: return QStringLiteral("name");
    case AeLayerSetting::Video: return QStringLiteral("video");
    case AeLayerSetting::Locked: return QStringLiteral("locked");
    case AeLayerSetting::Order: return QStringLiteral("order");
    case AeLayerSetting::None: break;
    }
    return {};
}

std::optional<AeLayerSetting> settingFromName(const QString &name)
{
    for (AeLayerSetting s : {AeLayerSetting::Parent, AeLayerSetting::Name, AeLayerSetting::Video,
                             AeLayerSetting::Locked, AeLayerSetting::Order})
        if (settingName(s) == name)
            return s;
    return std::nullopt;
}

AeLayerSetting settingOf(AeLayerSwitch w)
{
    return w == AeLayerSwitch::Video ? AeLayerSetting::Video : AeLayerSetting::Locked;
}

bool switchOf(const AeLayer &l, AeLayerSwitch w)
{
    return w == AeLayerSwitch::Video ? l.videoActive : l.locked;
}

void setSwitchOf(AeLayer &l, AeLayerSwitch w, bool on)
{
    const QString flag = w == AeLayerSwitch::Video ? QStringLiteral("videoActive") : QStringLiteral("locked");
    (w == AeLayerSwitch::Video ? l.videoActive : l.locked) = on;
    l.flags.removeAll(flag);
    if (on)
        l.flags << flag;
}

// Every property of a layer RAF 3D reads, for the "nothing else changed"
// check after a commit.
void forEachProperty(const AeLayer &l, const std::function<void(const QString &, const AeProperty &)> &fn)
{
    const std::pair<const char *, const AeProperty *> all[] = {
        {"anchorPoint", &l.anchorPoint}, {"position", &l.position},         {"scale", &l.scale},
        {"orientation", &l.orientation}, {"rotationX", &l.rotationX},       {"rotationY", &l.rotationY},
        {"rotationZ", &l.rotationZ},     {"opacity", &l.opacity},           {"zoom", &l.zoom},
        {"depthOfField", &l.depthOfField}, {"focusDistance", &l.focusDistance}, {"aperture", &l.aperture},
        {"blurLevel", &l.blurLevel},     {"intensity", &l.intensity},       {"color", &l.color},
        {"coneAngle", &l.coneAngle},     {"coneFeather", &l.coneFeather},   {"castsShadows", &l.castsShadows},
        {"shadowDarkness", &l.shadowDarkness}, {"shadowDiffusion", &l.shadowDiffusion},
    };
    for (const auto &[name, p] : all)
        fn(QString::fromLatin1(name), *p);
}

std::optional<AeEditProperty> editPropertyOf(const QString &name)
{
    return aeEditPropertyFromName(name);
}

// Keyframes equal in time, value and interpolation; `full` also compares
// eases and flags (AE recomputes auto-Bezier eases next to an edited key).
bool sameKey(const AeKeyframe &a, const AeKeyframe &b, bool full, bool wrap)
{
    if (!(a.t == b.t) || !sameValues(a.value, b.value, wrap) || a.in != b.in || a.out != b.out)
        return false;
    return !full || (sameEases(a.inEase, b.inEase) && sameEases(a.outEase, b.outEase) && a.flags == b.flags);
}

bool sameKeyList(const QList<AeKeyframe> &a, const QList<AeKeyframe> &b, bool full, bool wrap)
{
    if (a.size() != b.size())
        return false;
    for (qsizetype i = 0; i < a.size(); ++i)
        if (!sameKey(a[i], b[i], full, wrap))
            return false;
    return true;
}

// The target as RAF 3D read it, compared between two reads.
bool sameTargetState(const AeProperty &a, const AeProperty &b, AeEditProperty property, int dimension)
{
    return a.present == b.present && keyCountOf(a, dimension) == keyCountOf(b, dimension) &&
           expressionOn(a, dimension) == expressionOn(b, dimension) && a.separated == b.separated &&
           sameValues(valueOf(a, property, dimension), valueOf(b, property, dimension), wraps(property)) &&
           sameKeyList(keyframesOf(a, dimension), keyframesOf(b, dimension), true, wraps(property));
}

// The target as the user authored it in AE: its static value, or its
// keyframes, or its expression. Unlike sameTargetState, the value AE samples
// at its current time is compared only for static properties, so moving AE's
// current time changes nothing here.
bool sameAuthoredState(const AeProperty &a, const AeProperty &b, AeEditProperty property, int dimension)
{
    if (a.present != b.present || a.separated != b.separated || keyCountOf(a, dimension) != keyCountOf(b, dimension) ||
        expressionOn(a, dimension) != expressionOn(b, dimension))
        return false;
    if (!sameKeyList(keyframesOf(a, dimension), keyframesOf(b, dimension), true, wraps(property)))
        return false;
    const bool animated = keyCountOf(a, dimension) > 0 || expressionOn(a, dimension);
    if (expressionOn(a, dimension) && dimension < 0 && a.expression != b.expression)
        return false;
    return animated || sameValues(valueOf(a, property, dimension), valueOf(b, property, dimension), wraps(property));
}

QString numbersText(const QList<double> &v)
{
    QStringList parts;
    for (double d : v)
        parts << QString::number(d, 'g', 7);
    return parts.join(QStringLiteral(", "));
}

// "800, 300, 0", "3 keyframes", "an expression": the target's authored state.
QString authoredText(const AeProperty &p, AeEditProperty property, int dimension)
{
    if (!p.present)
        return QStringLiteral("absent");
    if (expressionOn(p, dimension))
        return QStringLiteral("driven by an expression");
    const int keys = keyCountOf(p, dimension);
    if (keys > 0)
        return QStringLiteral("%1 keyframe%2").arg(keys).arg(keys == 1 ? QString() : QStringLiteral("s"));
    return numbersText(valueOf(p, property, dimension));
}

AeTime timeFromJson(const QJsonValue &v, bool *ok)
{
    const QJsonArray a = v.toArray();
    *ok = a.size() == 2 && a[0].isDouble() && a[1].isDouble() && a[1].toDouble() >= 1 &&
          a[0].toDouble() == std::floor(a[0].toDouble()) && a[1].toDouble() == std::floor(a[1].toDouble());
    return *ok ? AeTime{static_cast<qint64>(a[0].toDouble()), static_cast<qint64>(a[1].toDouble())} : AeTime{};
}

QList<double> numbersFromJson(const QJsonValue &v)
{
    QList<double> out;
    for (const QJsonValue &e : v.toArray())
        if (e.isDouble())
            out << e.toDouble();
    return out;
}

QJsonArray easesJson(const QList<AeEase> &list)
{
    QJsonArray a;
    for (const AeEase &e : list)
        a.push_back(QJsonObject{{QStringLiteral("speed"), e.speed}, {QStringLiteral("influence"), e.influence}});
    return a;
}

QList<AeEase> easesFromJson(const QJsonValue &v)
{
    QList<AeEase> out;
    for (const QJsonValue &e : v.toArray())
        out.push_back({e.toObject().value(QStringLiteral("speed")).toDouble(),
                       e.toObject().value(QStringLiteral("influence")).toDouble()});
    return out;
}

} // namespace

// --- Property helpers ----------------------------------------------------------

QString aeEditPropertyName(AeEditProperty p)
{
    switch (p) {
    case AeEditProperty::Position: return QStringLiteral("position");
    case AeEditProperty::AnchorPoint: return QStringLiteral("anchorPoint");
    case AeEditProperty::Scale: return QStringLiteral("scale");
    case AeEditProperty::Orientation: return QStringLiteral("orientation");
    case AeEditProperty::RotationX: return QStringLiteral("rotationX");
    case AeEditProperty::RotationY: return QStringLiteral("rotationY");
    case AeEditProperty::RotationZ: return QStringLiteral("rotationZ");
    case AeEditProperty::Opacity: return QStringLiteral("opacity");
    case AeEditProperty::Zoom: return QStringLiteral("zoom");
    case AeEditProperty::DepthOfField: return QStringLiteral("depthOfField");
    case AeEditProperty::FocusDistance: return QStringLiteral("focusDistance");
    case AeEditProperty::Aperture: return QStringLiteral("aperture");
    case AeEditProperty::BlurLevel: return QStringLiteral("blurLevel");
    case AeEditProperty::Intensity: return QStringLiteral("intensity");
    case AeEditProperty::Color: return QStringLiteral("color");
    case AeEditProperty::ConeAngle: return QStringLiteral("coneAngle");
    case AeEditProperty::ConeFeather: return QStringLiteral("coneFeather");
    case AeEditProperty::CastsShadows: return QStringLiteral("castsShadows");
    case AeEditProperty::ShadowDarkness: return QStringLiteral("shadowDarkness");
    case AeEditProperty::ShadowDiffusion: return QStringLiteral("shadowDiffusion");
    }
    return {};
}

std::optional<AeEditProperty> aeEditPropertyFromName(QStringView name)
{
    for (AeEditProperty p : kAeEditProperties)
        if (name == aeEditPropertyName(p))
            return p;
    return std::nullopt;
}

QString aeEditPropertyLabel(AeEditProperty p, const AeLayer &layer, int dimension)
{
    switch (p) {
    case AeEditProperty::Position:
        if (dimension >= 0 && dimension < 3)
            return QStringLiteral("%1 Position").arg(QChar(u"XYZ"[dimension]));
        return QStringLiteral("Position");
    case AeEditProperty::AnchorPoint:
        return layer.isCamera() || layer.isLight() ? QStringLiteral("Point of Interest") : QStringLiteral("Anchor Point");
    case AeEditProperty::Scale: return QStringLiteral("Scale");
    case AeEditProperty::Orientation: return QStringLiteral("Orientation");
    case AeEditProperty::RotationX: return QStringLiteral("X Rotation");
    case AeEditProperty::RotationY: return QStringLiteral("Y Rotation");
    case AeEditProperty::RotationZ:
        return layer.is3D || layer.isCamera() || layer.isLight() ? QStringLiteral("Z Rotation")
                                                                  : QStringLiteral("Rotation");
    case AeEditProperty::Opacity: return QStringLiteral("Opacity");
    case AeEditProperty::Zoom: return QStringLiteral("Zoom");
    case AeEditProperty::DepthOfField: return QStringLiteral("Depth of Field");
    case AeEditProperty::FocusDistance: return QStringLiteral("Focus Distance");
    case AeEditProperty::Aperture: return QStringLiteral("Aperture");
    case AeEditProperty::BlurLevel: return QStringLiteral("Blur Level");
    case AeEditProperty::Intensity: return QStringLiteral("Intensity");
    case AeEditProperty::Color: return QStringLiteral("Color");
    case AeEditProperty::ConeAngle: return QStringLiteral("Cone Angle");
    case AeEditProperty::ConeFeather: return QStringLiteral("Cone Feather");
    case AeEditProperty::CastsShadows: return QStringLiteral("Casts Shadows");
    case AeEditProperty::ShadowDarkness: return QStringLiteral("Shadow Darkness");
    case AeEditProperty::ShadowDiffusion: return QStringLiteral("Shadow Diffusion");
    }
    return {};
}

const AeProperty &aeLayerProperty(const AeLayer &l, AeEditProperty p)
{
    switch (p) {
    case AeEditProperty::Position: return l.position;
    case AeEditProperty::AnchorPoint: return l.anchorPoint;
    case AeEditProperty::Scale: return l.scale;
    case AeEditProperty::Orientation: return l.orientation;
    case AeEditProperty::RotationX: return l.rotationX;
    case AeEditProperty::RotationY: return l.rotationY;
    case AeEditProperty::RotationZ: return l.rotationZ;
    case AeEditProperty::Opacity: return l.opacity;
    case AeEditProperty::Zoom: return l.zoom;
    case AeEditProperty::DepthOfField: return l.depthOfField;
    case AeEditProperty::FocusDistance: return l.focusDistance;
    case AeEditProperty::Aperture: return l.aperture;
    case AeEditProperty::BlurLevel: return l.blurLevel;
    case AeEditProperty::Intensity: return l.intensity;
    case AeEditProperty::Color: return l.color;
    case AeEditProperty::ConeAngle: return l.coneAngle;
    case AeEditProperty::ConeFeather: return l.coneFeather;
    case AeEditProperty::CastsShadows: return l.castsShadows;
    case AeEditProperty::ShadowDarkness: return l.shadowDarkness;
    case AeEditProperty::ShadowDiffusion: return l.shadowDiffusion;
    }
    return l.position;
}

AeProperty &aeLayerProperty(AeLayer &l, AeEditProperty p)
{
    return const_cast<AeProperty &>(aeLayerProperty(std::as_const(l), p));
}

int aeEditValueCount(AeEditProperty p, int dimension)
{
    if (dimension >= 0)
        return 1;
    switch (p) {
    case AeEditProperty::Position:
    case AeEditProperty::AnchorPoint:
    case AeEditProperty::Scale:
    case AeEditProperty::Orientation: return 3;
    case AeEditProperty::Color: return 4;
    default: return 1;
    }
}

AeValueRange aeEditValueRange(AeEditProperty p)
{
    const double c = AeEditSession::kMaxCoordinate, a = AeEditSession::kMaxAngle;
    switch (p) {
    case AeEditProperty::Position:
    case AeEditProperty::AnchorPoint: return {-c, c};
    case AeEditProperty::Scale: return {-AeEditSession::kMaxScale, AeEditSession::kMaxScale};
    case AeEditProperty::Orientation:
    case AeEditProperty::RotationX:
    case AeEditProperty::RotationY:
    case AeEditProperty::RotationZ: return {-a, a};
    case AeEditProperty::Opacity: return {0.0, 100.0};
    case AeEditProperty::Zoom: return {0.001, c};
    case AeEditProperty::DepthOfField:
    case AeEditProperty::CastsShadows: return {0.0, 1.0, true};
    case AeEditProperty::FocusDistance:
    case AeEditProperty::Aperture:
    case AeEditProperty::ShadowDiffusion: return {0.0, c};
    case AeEditProperty::BlurLevel: return {0.0, AeEditSession::kMaxScale};
    case AeEditProperty::Intensity: return {-AeEditSession::kMaxScale, AeEditSession::kMaxScale};
    case AeEditProperty::Color: return {0.0, 1.0};
    case AeEditProperty::ConeAngle: return {0.0, 180.0};
    case AeEditProperty::ConeFeather:
    case AeEditProperty::ShadowDarkness: return {0.0, 100.0};
    }
    return {-c, c};
}

// --- Session ---------------------------------------------------------------------

void AeEditSession::setBase(AeCompSnapshot snapshot)
{
    m_base = std::move(snapshot);
    m_hasBase = true;
    m_state = {};
    m_undo.clear();
    m_undoSerials.clear();
    m_conflicts.clear();
    m_parentConflicts.clear();
    m_settingConflicts.clear();
}

const AeLayer *AeEditSession::layer(qint64 id) const
{
    return m_hasBase ? findLayer(m_base, id) : nullptr;
}

QString AeEditSession::whyNotEditableLayer(qint64 layerId) const
{
    if (!m_hasBase)
        return QStringLiteral("no composition has been read");
    const AeLayer *l = layer(layerId);
    if (!l)
        return QStringLiteral("the layer is not in this composition");
    if (switchAfterEdits(layerId, AeLayerSwitch::Locked))
        return l->locked && !m_state.locks.contains(layerId)
                   ? QStringLiteral("\"%1\" is locked in After Effects; unlock it first").arg(l->displayName())
                   : QStringLiteral("\"%1\" is locked (pending); unlock it first").arg(l->displayName());
    return {};
}

QString AeEditSession::whyNotEditable(const AeTarget &t) const
{
    QString why = whyNotEditableLayer(t.layerId);
    if (!why.isEmpty())
        return why;
    const AeLayer &l = *layer(t.layerId);
    const AeProperty &p = aeLayerProperty(l, t.property);
    const QString label = aeEditPropertyLabel(t.property, l, t.dimension);
    if (!p.present)
        return QStringLiteral("\"%1\" has no %2").arg(l.displayName(), label);
    if (!l.is3D && !l.isCamera() && !l.isLight() && !flatProperty(t.property))
        return QStringLiteral("%1 has no effect on a 2D layer").arg(label);
    if ((l.isCamera() || l.isLight()) && t.property == AeEditProperty::Opacity)
        return QStringLiteral("cameras and lights have no Opacity");
    // AE reports these streams on cameras and lights but does not use them
    // (its UI hides them): writing them would be an invisible change.
    if ((l.isCamera() || l.isLight()) && t.property == AeEditProperty::Scale)
        return QStringLiteral("cameras and lights have no Scale");
    if ((l.isCamera() || l.isLight()) && t.property == AeEditProperty::AnchorPoint && !l.lookAtPointOfInterest)
        return QStringLiteral("\"%1\" does not aim at a point of interest").arg(l.displayName());
    if (t.dimension < 0 && p.separated)
        return QStringLiteral("Position has separated dimensions: edit X, Y and Z Position");
    if (t.dimension >= 0 && (!p.separated || t.dimension >= p.dimensions.size()))
        return QStringLiteral("%1 does not have separated dimensions").arg(label);
    if (expressionOn(p, t.dimension))
        return QStringLiteral("%1 is driven by an enabled expression; RAF 3D does not write under it").arg(label);
    return {};
}

QString AeEditSession::whyNoKeyEdits(const AeTarget &t) const
{
    QString why = whyNotEditable(t);
    if (!why.isEmpty())
        return why;
    if (!m_base.comp.frameDurationExact)
        return QStringLiteral("this read has no exact frame timing; read the composition again");
    const AeProperty &p = aeLayerProperty(*layer(t.layerId), t.property);
    if (keyCountOf(p, t.dimension) > 0 && (!p.keyframesListed || p.keyframesTruncated))
        return QStringLiteral("not all of its keyframes were read");
    return {};
}

QString AeEditSession::checkValue(const AeTarget &t, const QList<double> &value) const
{
    const int count = aeEditValueCount(t.property, t.dimension);
    if (value.size() != count)
        return QStringLiteral("%1 takes %2 value%3").arg(targetLabel(t)).arg(count).arg(count == 1 ? "" : "s");
    const AeValueRange range = aeEditValueRange(t.property);
    for (double v : value) {
        if (!std::isfinite(v) || v < range.min || v > range.max)
            return QStringLiteral("%1 must be between %2 and %3")
                .arg(targetLabel(t))
                .arg(range.min, 0, 'g', 7)
                .arg(range.max, 0, 'g', 7);
        if (range.integer && v != std::round(v))
            return QStringLiteral("%1 is on (1) or off (0)").arg(targetLabel(t));
    }
    return {};
}

QList<AeKeyframe> AeEditSession::baseKeyframes(const AeTarget &t) const
{
    const AeLayer *l = layer(t.layerId);
    return l ? keyframesOf(aeLayerProperty(*l, t.property), t.dimension) : QList<AeKeyframe>{};
}

int AeEditSession::baseKeyCount(const AeTarget &t) const
{
    const AeLayer *l = layer(t.layerId);
    return l ? keyCountOf(aeLayerProperty(*l, t.property), t.dimension) : 0;
}

QList<double> AeEditSession::baseValue(const AeTarget &t) const
{
    const AeLayer *l = layer(t.layerId);
    return l ? valueOf(aeLayerProperty(*l, t.property), t.property, t.dimension) : QList<double>{};
}

QList<AeKeyframe> AeEditSession::keyframes(const AeTarget &t) const
{
    QList<AeKeyframe> keys = baseKeyframes(t);
    const auto edits = m_state.keys.value(t);
    for (auto it = edits.begin(); it != edits.end(); ++it) {
        const AeTime time = it.key();
        const AeKeyEdit &e = it.value();
        auto pos = std::find_if(keys.begin(), keys.end(), [&](const AeKeyframe &k) { return k.t == time; });
        if (e.remove) {
            if (pos != keys.end())
                keys.erase(pos);
            continue;
        }
        if (pos == keys.end()) {
            AeKeyframe k;
            k.t = time;
            pos = keys.insert(std::lower_bound(keys.begin(), keys.end(), time,
                                               [](const AeKeyframe &a, AeTime b) { return a.t < b; }),
                              k);
        }
        if (e.value)
            pos->value = *e.value;
        if (e.interpolation) {
            pos->in = e.interpolation->in;
            pos->out = e.interpolation->out;
            if (!e.interpolation->inEase.isEmpty()) {
                // A Hold side keeps AE's ease (AE does not store a new one).
                if (e.interpolation->in != QLatin1String("hold") || pos->inEase.size() != e.interpolation->inEase.size())
                    pos->inEase = e.interpolation->inEase;
                if (e.interpolation->out != QLatin1String("hold") || pos->outEase.size() != e.interpolation->outEase.size())
                    pos->outEase = e.interpolation->outEase;
            }
        }
    }
    return keys;
}

bool AeEditSession::keyedAfterEdits(const AeTarget &t) const
{
    return baseKeyCount(t) > 0 ? !keyframes(t).isEmpty() || baseKeyCount(t) > baseKeyframes(t).size()
                               : !keyframes(t).isEmpty();
}

qint64 AeEditSession::parentAfterEdits(qint64 layerId) const
{
    if (m_state.parents.contains(layerId))
        return m_state.parents.value(layerId);
    const AeLayer *l = layer(layerId);
    return l ? l->parentId : 0;
}

QString AeEditSession::targetLabel(const AeTarget &t) const
{
    const AeLayer *l = layer(t.layerId);
    if (!l)
        return aeEditPropertyName(t.property);
    return QStringLiteral("\"%1\" %2").arg(l->displayName(), aeEditPropertyLabel(t.property, *l, t.dimension));
}

QString AeEditSession::timeLabel(AeTime t) const
{
    if (m_base.comp.frameDurationExact) {
        const AeTime fd = *m_base.comp.frameDurationExact;
        // frame = t / fd, exact when it divides.
        const qint64 num = t.value * fd.scale, den = fd.value * t.scale;
        if (den != 0 && num % den == 0)
            return QStringLiteral("frame %1").arg(num / den);
    }
    return QStringLiteral("%1 s").arg(t.seconds(), 0, 'f', 3);
}

void AeEditSession::beginGroup()
{
    m_groupOpen = true;
    m_groupPushed = false;
}

void AeEditSession::endGroup()
{
    m_groupOpen = false;
    m_groupPushed = false;
}

void AeEditSession::commit(State next)
{
    if (m_groupOpen && m_groupPushed) {
        m_state = std::move(next); // the group's undo step already holds the state before it
        return;
    }
    m_groupPushed = m_groupOpen;
    m_undo.push_back(std::move(m_state));
    m_undoSerials.push_back(undo::nextUndoSerial());
    if (m_undo.size() > kMaxUndo) {
        m_undo.removeFirst();
        m_undoSerials.removeFirst();
    }
    m_state = std::move(next);
}

QString AeEditSession::setValue(const AeTarget &t, const QList<double> &value)
{
    QString why = whyNotEditable(t);
    if (why.isEmpty())
        why = checkValue(t, value);
    if (!why.isEmpty())
        return why;
    if (keyedAfterEdits(t)) {
        if (!m_base.comp.currentTimeExact)
            return QStringLiteral("this read has no exact current time; read the composition again");
        return setKey(t, *m_base.comp.currentTimeExact, value);
    }
    State next = m_state;
    if (sameValues(value, baseValue(t), wraps(t.property)))
        next.values.remove(t);
    else
        next.values.insert(t, value);
    if (next.values.value(t) == m_state.values.value(t) && next.values.contains(t) == m_state.values.contains(t))
        return {};
    commit(std::move(next));
    m_conflicts.remove(t); // a new value for it: the user has seen AE's
    return {};
}

QString AeEditSession::setKey(const AeTarget &t, AeTime time, const QList<double> &value)
{
    QString why = whyNoKeyEdits(t);
    if (why.isEmpty())
        why = checkValue(t, value);
    if (!why.isEmpty())
        return why;
    if (time.scale <= 0 || time.seconds() < 0.0 || time.seconds() > m_base.comp.duration + 1e-9)
        return QStringLiteral("%1 is outside the composition").arg(timeLabel(time));
    State next = m_state;
    auto &edits = next.keys[t];
    AeKeyEdit e = edits.value(time);
    e.remove = false;
    const AeKeyframe *base = keyAt(baseKeyframes(t), time);
    if (base && sameValues(base->value, value, wraps(t.property)))
        e.value.reset();
    else
        e.value = value;
    if (!base && !e.value) // a new key always carries its value
        e.value = value;
    if (!e.value && !e.interpolation)
        edits.remove(time);
    else
        edits.insert(time, e);
    if (edits.isEmpty())
        next.keys.remove(t);
    commit(std::move(next));
    m_conflicts.remove(t);
    return {};
}

QString AeEditSession::deleteKey(const AeTarget &t, AeTime time)
{
    const QString why = whyNoKeyEdits(t);
    if (!why.isEmpty())
        return why;
    if (!keyAt(keyframes(t), time))
        return QStringLiteral("%1 has no keyframe at %2").arg(targetLabel(t), timeLabel(time));
    State next = m_state;
    auto &edits = next.keys[t];
    if (keyAt(baseKeyframes(t), time))
        edits.insert(time, AeKeyEdit{true, std::nullopt, std::nullopt});
    else
        edits.remove(time); // a key added in RAF 3D: just forget it
    if (edits.isEmpty())
        next.keys.remove(t);
    commit(std::move(next));
    m_conflicts.remove(t);
    return {};
}

QString AeEditSession::setInterpolation(const AeTarget &t, AeTime time, const AeKeyInterpolation &interp)
{
    QString why = whyNoKeyEdits(t);
    if (!why.isEmpty())
        return why;
    const QList<AeKeyframe> keys = keyframes(t);
    const AeKeyframe *key = keyAt(keys, time);
    if (!key)
        return QStringLiteral("%1 has no keyframe at %2").arg(targetLabel(t), timeLabel(time));
    auto validName = [](const QString &n) {
        return n == QLatin1String("linear") || n == QLatin1String("bezier") || n == QLatin1String("hold");
    };
    if (!validName(interp.in) || !validName(interp.out))
        return QStringLiteral("interpolation must be linear, bezier or hold");
    if (interp.inEase.size() != interp.outEase.size())
        return QStringLiteral("in and out ease must be given together");
    if (!interp.inEase.isEmpty()) {
        // One ease per temporal dimension: Scale has 3, the others 1.
        const qsizetype dims = !key->inEase.isEmpty()
                                   ? key->inEase.size()
                                   : (t.property == AeEditProperty::Scale && t.dimension < 0 ? 3 : 1);
        if (interp.inEase.size() != dims)
            return QStringLiteral("%1 takes %2 ease value%3").arg(targetLabel(t)).arg(dims).arg(dims == 1 ? "" : "s");
        for (const QList<AeEase> *list : {&interp.inEase, &interp.outEase})
            for (const AeEase &e : *list) {
                if (!std::isfinite(e.speed) || std::fabs(e.speed) > kMaxSpeed)
                    return QStringLiteral("ease speed must be a finite number");
                // AE clamps influence outside 0.1-100 % without an error (measured).
                if (!(e.influence >= 0.1 && e.influence <= 100.0))
                    return QStringLiteral("ease influence must be 0.1-100 %");
            }
    }
    State next = m_state;
    auto &edits = next.keys[t];
    AeKeyEdit e = edits.value(time);
    e.interpolation = interp;
    if (const AeKeyframe *base = keyAt(baseKeyframes(t), time)) {
        const bool unchanged = base->in == interp.in && base->out == interp.out && easesMatch(*base, interp);
        if (unchanged)
            e.interpolation.reset();
    }
    if (!e.remove && !e.value && !e.interpolation)
        edits.remove(time);
    else
        edits.insert(time, e);
    if (edits.isEmpty())
        next.keys.remove(t);
    commit(std::move(next));
    m_conflicts.remove(t);
    return {};
}

QString AeEditSession::setParent(qint64 layerId, qint64 parentId, AeParentMode mode)
{
    QString why = whyNotEditableLayer(layerId);
    if (!why.isEmpty())
        return why;
    const AeLayer &l = *layer(layerId);
    if (parentId == layerId)
        return QStringLiteral("a layer cannot be its own parent");
    if (parentId != 0 && !layer(parentId))
        return QStringLiteral("the new parent is not in this composition");
    for (qint64 p = parentId; p != 0; p = parentAfterEdits(p))
        if (p == layerId)
            return QStringLiteral("\"%1\" would become its own ancestor").arg(l.displayName());
    if (parentId == parentAfterEdits(layerId))
        return {};

    State next = m_state;
    if (parentId == l.parentId)
        next.parents.remove(layerId), next.parentModes.remove(layerId);
    else
        next.parents.insert(layerId, parentId), next.parentModes.insert(layerId, mode);

    if (mode == AeParentMode::KeepPosition) {
        const QString prefix = QStringLiteral("Keep position is not possible: ");
        if (l.lookAtPointOfInterest)
            return prefix + QStringLiteral("\"%1\" aims at a point of interest, which would have to move too")
                                .arg(l.displayName());
        if (l.autoOrientAlongPath || l.lookAtCamera)
            return prefix + QStringLiteral("After Effects orients \"%1\" automatically").arg(l.displayName());
        QList<AeEditProperty> props = {AeEditProperty::Position, AeEditProperty::Scale, AeEditProperty::RotationZ};
        if (l.is3D)
            props << AeEditProperty::Orientation << AeEditProperty::RotationX << AeEditProperty::RotationY;
        for (AeEditProperty p : props) {
            const AeTarget t{layerId, p, -1};
            if (!aeLayerProperty(l, p).present)
                continue;
            if (aeLayerProperty(l, p).separated)
                return prefix + QStringLiteral("its Position has separated dimensions");
            const QString w = whyNotEditable(t);
            if (!w.isEmpty())
                return prefix + w;
            if (keyedAfterEdits(t))
                return prefix + QStringLiteral("%1 has keyframes").arg(targetLabel(t));
        }

        // World transforms of the comp as currently edited, through the same
        // conversion as a read.
        const AeImportResult imported = importAeComp(preview());
        if (!imported.ok())
            return prefix + imported.error;
        auto placedExactly = [&](qint64 id) {
            for (qint64 a = id; a != 0; a = parentAfterEdits(a)) {
                const AeMatrixCheck c = imported.matrixChecks.value(imported.objectForLayer.value(a));
                if (c.checked && !c.matches)
                    return false;
            }
            return true;
        };
        if (!placedExactly(layerId) || (parentId != 0 && !placedExactly(parentId)))
            return prefix + QStringLiteral("RAF 3D does not place this layer or its new parent exactly");
        scene::SceneData scene = imported.scene;
        const scene::ObjectId obj = imported.objectForLayer.value(layerId);
        const scene::ObjectId newParent = parentId ? imported.objectForLayer.value(parentId) : scene::ObjectId{};
        const scene::EditResult moved = scene.setParent(obj, newParent, -1, scene::ParentMode::KeepWorldTransform);
        if (moved.error == scene::SceneError::NotRepresentable)
            return prefix + QStringLiteral("it would need shear (a rotated layer under a non-uniformly scaled "
                                           "parent), which After Effects layers cannot express. Use Keep values.");
        if (!moved.ok())
            return prefix + QStringLiteral("RAF 3D could not compute it");
        const AeLayer *previewLayer = nullptr;
        const AeCompSnapshot pv = preview();
        previewLayer = findLayer(pv, layerId);
        const math::AeTransformResult ae = math::rafTransformToAe(
            scene.settings().compFrame(), scene.object(obj)->transform,
            parentId ? math::AeParenting::Parented : math::AeParenting::TopLevel,
            aeLayerTransformValues(*previewLayer));
        if (!ae.ok)
            return prefix + QStringLiteral("RAF 3D could not express it in After Effects values");
        const math::AeTransformValues &v = ae.values;
        if (!l.is3D && (!nearly(v.orientation.x, 0) || !nearly(v.orientation.y, 0) || !nearly(v.orientation.z, 0) ||
                        !nearly(v.rotation.x, 0) || !nearly(v.rotation.y, 0)))
            return prefix + QStringLiteral("a 2D layer would need a 3D rotation");

        auto put = [&](AeEditProperty p, QList<double> value) {
            const AeTarget t{layerId, p, -1};
            if (!aeLayerProperty(l, p).present)
                return;
            if (sameValues(value, baseValue(t), wraps(p)))
                next.values.remove(t);
            else
                next.values.insert(t, value);
        };
        const QList<double> pos = valueOf(previewLayer->position, AeEditProperty::Position, -1);
        const QList<double> scl = valueOf(previewLayer->scale, AeEditProperty::Scale, -1);
        // A 2D layer keeps the Z values AE ignores.
        put(AeEditProperty::Position, {v.position.x, v.position.y, l.is3D || pos.size() < 3 ? v.position.z : pos[2]});
        if (!l.isCamera() && !l.isLight())
            put(AeEditProperty::Scale, {v.scale.x, v.scale.y, l.is3D || scl.size() < 3 ? v.scale.z : scl[2]});
        put(AeEditProperty::RotationZ, {v.rotation.z});
        if (l.is3D) {
            // AE stores Orientation within 0-360.
            auto wrap = [](double a) {
                double w = std::fmod(a, 360.0);
                if (w < 0)
                    w += 360.0;
                return nearly(w, 360.0) ? 0.0 : w;
            };
            put(AeEditProperty::Orientation, {wrap(v.orientation.x), wrap(v.orientation.y), wrap(v.orientation.z)});
            put(AeEditProperty::RotationX, {v.rotation.x});
            put(AeEditProperty::RotationY, {v.rotation.y});
        }
        for (auto it = next.values.cbegin(); it != next.values.cend(); ++it) {
            const QString w = checkValue(it.key(), it.value());
            if (!w.isEmpty())
                return prefix + w;
        }
    }
    commit(std::move(next));
    m_parentConflicts.remove(layerId);
    pruneConflicts();
    return {};
}

// --- Layer settings ------------------------------------------------------------

QList<qint64> AeEditSession::orderOf(const AeCompSnapshot &snap)
{
    QList<const AeLayer *> sorted;
    for (const AeLayer &l : snap.layers)
        sorted << &l;
    std::stable_sort(sorted.begin(), sorted.end(), [](const AeLayer *a, const AeLayer *b) { return a->index < b->index; });
    QList<qint64> ids;
    for (const AeLayer *l : sorted)
        ids << l->id;
    return ids;
}

QList<qint64> AeEditSession::baseOrder() const
{
    return orderOf(m_base);
}

QSet<qint64> AeEditSession::movedLayers() const
{
    // The layers that move: all but the longest run that keeps its AE order
    // (the others only shift around them).
    QSet<qint64> moved;
    if (m_state.order.isEmpty())
        return moved;
    const QList<qint64> base = baseOrder();
    QList<int> seq;
    for (const qint64 id : m_state.order)
        seq << static_cast<int>(base.indexOf(id));
    QList<int> tails, tailAt, prev(seq.size(), -1);
    for (int i = 0; i < seq.size(); ++i) {
        const auto pos = std::lower_bound(tails.begin(), tails.end(), seq[i]) - tails.begin();
        if (pos == tails.size()) {
            tails << seq[i];
            tailAt << i;
        } else {
            tails[pos] = seq[i];
            tailAt[pos] = i;
        }
        prev[i] = pos > 0 ? tailAt[pos - 1] : -1;
    }
    QSet<int> keep;
    for (int i = tailAt.isEmpty() ? -1 : tailAt.last(); i >= 0; i = prev[i])
        keep.insert(i);
    for (int i = 0; i < seq.size(); ++i)
        if (!keep.contains(i))
            moved.insert(m_state.order[i]);
    return moved;
}

QList<qint64> AeEditSession::orderAfterEdits() const
{
    return m_state.order.isEmpty() ? baseOrder() : m_state.order;
}

QString AeEditSession::nameAfterEdits(qint64 layerId) const
{
    if (m_state.names.contains(layerId))
        return m_state.names.value(layerId);
    const AeLayer *l = layer(layerId);
    return l ? l->displayName() : QString();
}

bool AeEditSession::switchAfterEdits(qint64 layerId, AeLayerSwitch which) const
{
    const QMap<qint64, bool> &edits = which == AeLayerSwitch::Video ? m_state.video : m_state.locks;
    if (edits.contains(layerId))
        return edits.value(layerId);
    const AeLayer *l = layer(layerId);
    return l && switchOf(*l, which);
}

bool AeEditSession::isSettingEdited(qint64 layerId, AeLayerSetting setting) const
{
    switch (setting) {
    case AeLayerSetting::Parent: return m_state.parents.contains(layerId);
    case AeLayerSetting::Name: return m_state.names.contains(layerId);
    case AeLayerSetting::Video: return m_state.video.contains(layerId);
    case AeLayerSetting::Locked: return m_state.locks.contains(layerId);
    case AeLayerSetting::Order: {
        if (m_state.order.isEmpty())
            return false;
        if (layerId == 0)
            return true;
        return movedLayers().contains(layerId);
    }
    case AeLayerSetting::None: break;
    }
    return false;
}

bool AeEditSession::isSettingConflicted(qint64 layerId, AeLayerSetting setting) const
{
    if (setting == AeLayerSetting::Parent)
        return m_parentConflicts.contains(layerId);
    if (setting == AeLayerSetting::Order)
        return m_settingConflicts.contains({0, AeLayerSetting::Order});
    return m_settingConflicts.contains({layerId, setting});
}

QString AeEditSession::setName(qint64 layerId, const QString &name)
{
    QString why = whyNotEditableLayer(layerId);
    if (!why.isEmpty())
        return why;
    const AeLayer &l = *layer(layerId);
    if (name.trimmed().isEmpty())
        return QStringLiteral("a layer name cannot be empty");
    if (name.size() > kMaxNameLength)
        return QStringLiteral("a layer name can have at most %1 characters").arg(kMaxNameLength);
    for (const QChar c : name)
        if (c.category() == QChar::Other_Control)
            return QStringLiteral("a layer name cannot contain line breaks or control characters");
    if (name == nameAfterEdits(layerId))
        return {};
    State next = m_state;
    // A layer that shows its source name keeps showing it.
    if (name == l.name || (l.name.isEmpty() && name == l.displayName()))
        next.names.remove(layerId);
    else
        next.names.insert(layerId, name);
    commit(std::move(next));
    m_settingConflicts.remove({layerId, AeLayerSetting::Name});
    return {};
}

QString AeEditSession::setSwitch(qint64 layerId, AeLayerSwitch which, bool on)
{
    if (!m_hasBase)
        return QStringLiteral("no composition has been read");
    const AeLayer *l = layer(layerId);
    if (!l)
        return QStringLiteral("the layer is not in this composition");
    // Locking and unlocking work on locked layers; the video switch does not
    // (AE's UI refuses a locked layer's changes, and so does RAF 3D).
    if (which == AeLayerSwitch::Video) {
        const QString why = whyNotEditableLayer(layerId);
        if (!why.isEmpty())
            return why;
    }
    if (switchAfterEdits(layerId, which) == on)
        return {};
    State next = m_state;
    QMap<qint64, bool> &edits = which == AeLayerSwitch::Video ? next.video : next.locks;
    if (switchOf(*l, which) == on)
        edits.remove(layerId);
    else
        edits.insert(layerId, on);
    commit(std::move(next));
    m_settingConflicts.remove({layerId, settingOf(which)});
    return {};
}

QString AeEditSession::setOrder(const QList<qint64> &topToBottom)
{
    if (!m_hasBase)
        return QStringLiteral("no composition has been read");
    const QList<qint64> base = baseOrder();
    QList<qint64> a = topToBottom, b = base;
    std::sort(a.begin(), a.end());
    std::sort(b.begin(), b.end());
    if (a != b)
        return QStringLiteral("the new order must list every layer of the composition once");
    const QList<qint64> current = orderAfterEdits();
    if (topToBottom == current)
        return {};
    // A locked layer cannot be moved (as in AE's UI); it only shifts when
    // other layers move past it. Any order that keeps the locked layers in
    // the same order among themselves is reached by moving unlocked layers
    // only, which is what the Bridge does.
    QList<qint64> lockedBefore, lockedAfter;
    for (const qint64 id : current)
        if (switchAfterEdits(id, AeLayerSwitch::Locked))
            lockedBefore << id;
    for (const qint64 id : topToBottom)
        if (switchAfterEdits(id, AeLayerSwitch::Locked))
            lockedAfter << id;
    if (lockedBefore != lockedAfter)
        return QStringLiteral("locked layers cannot be moved past each other; unlock them first");
    State next = m_state;
    next.order = topToBottom == base ? QList<qint64>{} : topToBottom;
    commit(std::move(next));
    m_settingConflicts.remove({0, AeLayerSetting::Order});
    return {};
}

QString AeEditSession::moveLayers(const QList<qint64> &layerIds, int index)
{
    if (!m_hasBase)
        return QStringLiteral("no composition has been read");
    const QList<qint64> current = orderAfterEdits();
    QList<qint64> moving;
    for (const qint64 id : current)
        if (layerIds.contains(id))
            moving << id;
    if (moving.isEmpty() || moving.size() != QSet<qint64>(layerIds.begin(), layerIds.end()).size())
        return QStringLiteral("the layers are not in this composition");
    for (const qint64 id : moving) {
        const QString why = whyNotEditableLayer(id);
        if (!why.isEmpty())
            return why;
    }
    // `index` counts positions in the current stack; layers above it that
    // move do not count.
    int insertAt = std::clamp(index, 0, static_cast<int>(current.size()));
    for (int i = 0; i < std::min(insertAt, static_cast<int>(current.size())); ++i)
        if (moving.contains(current[i]))
            --insertAt;
    QList<qint64> rest;
    for (const qint64 id : current)
        if (!moving.contains(id))
            rest << id;
    insertAt = std::clamp(insertAt, 0, static_cast<int>(rest.size()));
    QList<qint64> order = rest.mid(0, insertAt);
    order << moving << rest.mid(insertAt);
    return setOrder(order);
}

bool AeEditSession::undo()
{
    m_groupPushed = false; // undoing inside a group starts it afresh
    if (m_undo.isEmpty())
        return false;
    m_state = m_undo.takeLast();
    m_undoSerials.removeLast();
    pruneConflicts();
    return true;
}

void AeEditSession::discard()
{
    m_groupPushed = false;
    m_state = {};
    m_undo.clear();
    m_undoSerials.clear();
    m_conflicts.clear();
    m_parentConflicts.clear();
    m_settingConflicts.clear();
}

int AeEditSession::editCount() const
{
    qsizetype n = m_state.values.size() + m_state.parents.size() + m_state.names.size() + m_state.video.size() +
                  m_state.locks.size() + (m_state.order.isEmpty() ? 0 : 1);
    for (const auto &k : m_state.keys)
        n += k.size();
    return static_cast<int>(n);
}

bool AeEditSession::hasEdits(qint64 layerId) const
{
    if (m_state.parents.contains(layerId) || m_state.names.contains(layerId) || m_state.video.contains(layerId) ||
        m_state.locks.contains(layerId) || isSettingEdited(layerId, AeLayerSetting::Order))
        return true;
    for (auto it = m_state.values.cbegin(); it != m_state.values.cend(); ++it)
        if (it.key().layerId == layerId)
            return true;
    for (auto it = m_state.keys.cbegin(); it != m_state.keys.cend(); ++it)
        if (it.key().layerId == layerId)
            return true;
    return false;
}

bool AeEditSession::isEdited(const AeTarget &t) const
{
    auto matches = [&](const AeTarget &k) {
        return k.layerId == t.layerId && k.property == t.property && (t.dimension < 0 || k.dimension == t.dimension);
    };
    for (auto it = m_state.values.cbegin(); it != m_state.values.cend(); ++it)
        if (matches(it.key()))
            return true;
    for (auto it = m_state.keys.cbegin(); it != m_state.keys.cend(); ++it)
        if (matches(it.key()))
            return true;
    return false;
}

bool AeEditSession::isKeyEdited(const AeTarget &t, AeTime time) const
{
    return m_state.keys.value(t).contains(time);
}

QStringList AeEditSession::describe() const
{
    QStringList out;
    auto num = [](const QList<double> &v) {
        QStringList parts;
        for (double d : v)
            parts << QString::number(d, 'g', 7);
        return parts.join(QStringLiteral(", "));
    };
    for (auto it = m_state.parents.cbegin(); it != m_state.parents.cend(); ++it) {
        const AeLayer *l = layer(it.key());
        const AeLayer *p = layer(it.value());
        out << QStringLiteral("\"%1\" parent: %2%3")
                   .arg(l ? l->displayName() : QString(), p ? QStringLiteral("\"%1\"").arg(p->displayName())
                                                             : QStringLiteral("none"),
                        m_state.parentModes.value(it.key()) == AeParentMode::KeepPosition
                            ? QStringLiteral(" (keeping its position)")
                            : QStringLiteral(" (keeping its values)"));
    }
    for (auto it = m_state.names.cbegin(); it != m_state.names.cend(); ++it)
        out << QStringLiteral("\"%1\" renamed \"%2\"").arg(layerLabel(it.key()), it.value());
    for (auto it = m_state.video.cbegin(); it != m_state.video.cend(); ++it)
        out << QStringLiteral("\"%1\" video %2").arg(layerLabel(it.key()), it.value() ? QStringLiteral("on")
                                                                                       : QStringLiteral("off"));
    for (auto it = m_state.locks.cbegin(); it != m_state.locks.cend(); ++it)
        out << QStringLiteral("\"%1\" %2").arg(layerLabel(it.key()), it.value() ? QStringLiteral("locked")
                                                                                 : QStringLiteral("unlocked"));
    if (!m_state.order.isEmpty()) {
        const QSet<qint64> movedIds = movedLayers();
        QStringList moved;
        for (qsizetype i = 0; i < m_state.order.size(); ++i)
            if (movedIds.contains(m_state.order[i]))
                moved << QStringLiteral("\"%1\" to %2").arg(layerLabel(m_state.order[i])).arg(i + 1);
        out << QStringLiteral("layer order: %1").arg(moved.join(QStringLiteral(", ")));
    }
    for (auto it = m_state.values.cbegin(); it != m_state.values.cend(); ++it)
        out << QStringLiteral("%1: %2").arg(targetLabel(it.key()), num(it.value()));
    for (auto it = m_state.keys.cbegin(); it != m_state.keys.cend(); ++it)
        for (auto k = it.value().cbegin(); k != it.value().cend(); ++k) {
            const AeKeyEdit &e = k.value();
            QStringList what;
            if (e.remove)
                what << QStringLiteral("delete keyframe");
            else if (e.value)
                what << (keyAt(baseKeyframes(it.key()), k.key()) ? QStringLiteral("keyframe %1").arg(num(*e.value))
                                                                  : QStringLiteral("new keyframe %1").arg(num(*e.value)));
            if (e.interpolation)
                what << QStringLiteral("%1 in / %2 out").arg(e.interpolation->in, e.interpolation->out);
            out << QStringLiteral("%1 at %2: %3").arg(targetLabel(it.key()), timeLabel(k.key()),
                                                      what.join(QStringLiteral(", ")));
        }
    return out;
}

bool AeEditSession::previewApproximate(const AeTarget &t) const
{
    // At most one key left: the value is known at every time (see preview()).
    if (!keyedAfterEdits(t) || !m_base.comp.currentTimeExact || keyframes(t).size() <= 1)
        return false;
    const auto edits = m_state.keys.value(t);
    for (auto it = edits.cbegin(); it != edits.cend(); ++it)
        if (!(it.key() == *m_base.comp.currentTimeExact))
            return true;
    return false;
}

AeCompSnapshot AeEditSession::preview() const
{
    AeCompSnapshot snap = m_base;
    QSet<qint64> changed;
    for (auto it = m_state.values.cbegin(); it != m_state.values.cend(); ++it) {
        AeLayer *l = findLayer(snap, it.key().layerId);
        if (!l)
            continue;
        AeProperty &p = aeLayerProperty(*l, it.key().property);
        const int d = it.key().dimension;
        if (d >= 0) {
            if (d < p.dimensions.size())
                p.dimensions[d].value = it.value();
            if (d < p.value.size())
                p.value[d] = it.value().front();
        } else {
            for (qsizetype i = 0; i < it.value().size(); ++i) {
                if (i < p.value.size())
                    p.value[i] = it.value()[i];
                else
                    p.value.push_back(it.value()[i]);
            }
        }
        if (transformProperty(it.key().property)) // Opacity and camera/light options move nothing
            changed.insert(l->id);
    }
    for (auto it = m_state.keys.cbegin(); it != m_state.keys.cend(); ++it) {
        AeLayer *l = findLayer(snap, it.key().layerId);
        if (!l)
            continue;
        AeProperty &p = aeLayerProperty(*l, it.key().property);
        const int d = it.key().dimension;
        const QList<AeKeyframe> keys = keyframes(it.key());
        if (d >= 0 && d < p.dimensions.size()) {
            p.dimensions[d].keyframes = keys;
            p.dimensions[d].keys = static_cast<int>(keys.size());
            int total = 0;
            for (const AeDimension &dim : p.dimensions)
                total += dim.keys;
            p.keys = total;
        } else {
            p.keyframes = keys;
            p.keys = static_cast<int>(keys.size());
        }
        // The value at the current time is known exactly where a key sits
        // there, and when at most one key is left: one key holds its value
        // at every time, and deleting every key leaves the value of the last
        // one deleted (measured in AE 26.3). plan() deletes in time order, so
        // that is the latest key.
        const QList<AeKeyframe> baseKeys = baseKeyframes(it.key());
        const AeKeyframe *k = nullptr;
        if (keys.size() == 1)
            k = &keys.front();
        else if (keys.isEmpty() && !baseKeys.isEmpty())
            k = &baseKeys.back();
        else if (m_base.comp.currentTimeExact)
            k = keyAt(keys, *m_base.comp.currentTimeExact);
        if (k && !k->value.isEmpty()) {
            {
                if (d >= 0) {
                    if (d < p.dimensions.size())
                        p.dimensions[d].value = k->value.mid(0, 1);
                    if (d < p.value.size())
                        p.value[d] = k->value.front();
                } else {
                    p.value = k->value;
                }
            }
        }
        if (transformProperty(it.key().property)) // Opacity and camera/light options move nothing
            changed.insert(l->id);
    }
    for (auto it = m_state.parents.cbegin(); it != m_state.parents.cend(); ++it)
        if (AeLayer *l = findLayer(snap, it.key())) {
            l->parentId = it.value();
            changed.insert(l->id);
        }
    // Layer settings: they do not move anything (the video switch only hides).
    for (auto it = m_state.names.cbegin(); it != m_state.names.cend(); ++it)
        if (AeLayer *l = findLayer(snap, it.key()))
            l->name = it.value();
    for (auto it = m_state.video.cbegin(); it != m_state.video.cend(); ++it)
        if (AeLayer *l = findLayer(snap, it.key()))
            setSwitchOf(*l, AeLayerSwitch::Video, it.value());
    for (auto it = m_state.locks.cbegin(); it != m_state.locks.cend(); ++it)
        if (AeLayer *l = findLayer(snap, it.key()))
            setSwitchOf(*l, AeLayerSwitch::Locked, it.value());
    if (!m_state.order.isEmpty() && m_state.order.size() == snap.layers.size()) {
        for (AeLayer &l : snap.layers)
            l.index = static_cast<int>(m_state.order.indexOf(l.id));
        std::stable_sort(snap.layers.begin(), snap.layers.end(),
                         [](const AeLayer &a, const AeLayer &b) { return a.index < b.index; });
    }
    // AE's matrices describe the comp before the edits: drop them for every
    // layer that moves (changed itself or below a changed layer).
    for (AeLayer &l : snap.layers) {
        int guard = 0;
        for (qint64 a = l.id; a != 0 && guard <= snap.layers.size(); ++guard) {
            if (changed.contains(a)) {
                l.toWorld.reset();
                break;
            }
            const AeLayer *al = findLayer(snap, a);
            a = al ? al->parentId : 0;
        }
    }
    return snap;
}

AeCommitPlan AeEditSession::plan(const QString &label) const
{
    QJsonArray ops;
    auto target = [](QJsonObject &op, const AeTarget &t) {
        op.insert(QStringLiteral("layerId"), static_cast<double>(t.layerId));
        op.insert(QStringLiteral("property"), aeEditPropertyName(t.property));
        if (t.dimension >= 0)
            op.insert(QStringLiteral("dimension"), t.dimension);
    };
    auto switchOp = [&](qint64 id, AeLayerSwitch which, bool on) {
        const AeLayer *l = layer(id);
        ops.push_back(QJsonObject{
            {QStringLiteral("op"), QStringLiteral("setSwitch")},
            {QStringLiteral("layerId"), static_cast<double>(id)},
            {QStringLiteral("switch"), which == AeLayerSwitch::Video ? QStringLiteral("video") : QStringLiteral("locked")},
            {QStringLiteral("value"), on},
            {QStringLiteral("expect"), QJsonObject{{QStringLiteral("value"), l ? switchOf(*l, which) : !on}}}});
    };
    // 0. Unlocks first: everything after may touch those layers. A layer
    // locked in AE that was unlocked, edited and locked again in RAF 3D is
    // unlocked for the commit and locked again at its end (as in AE's UI);
    // its lock is unchanged in the end.
    QList<qint64> relock;
    for (const AeLayer &l : m_base.layers) {
        const bool unlocking = m_state.locks.contains(l.id) && !m_state.locks.value(l.id);
        const bool touched = l.locked && !m_state.locks.contains(l.id) && hasEdits(l.id);
        if (unlocking)
            switchOp(l.id, AeLayerSwitch::Locked, false);
        else if (touched) {
            switchOp(l.id, AeLayerSwitch::Locked, false);
            relock << l.id;
        }
    }
    // 1. Parenting (AE keeps the layer's values; KeepPosition values follow).
    for (auto it = m_state.parents.cbegin(); it != m_state.parents.cend(); ++it) {
        const AeLayer *l = layer(it.key());
        QJsonObject op{{QStringLiteral("op"), QStringLiteral("setParent")},
                       {QStringLiteral("layerId"), static_cast<double>(it.key())},
                       {QStringLiteral("parentId"), static_cast<double>(it.value())},
                       {QStringLiteral("expect"),
                        QJsonObject{{QStringLiteral("parentId"), static_cast<double>(l ? l->parentId : 0)}}}};
        ops.push_back(op);
    }
    // 1b. Names and the layer order.
    for (auto it = m_state.names.cbegin(); it != m_state.names.cend(); ++it) {
        const AeLayer *l = layer(it.key());
        ops.push_back(QJsonObject{{QStringLiteral("op"), QStringLiteral("setName")},
                                  {QStringLiteral("layerId"), static_cast<double>(it.key())},
                                  {QStringLiteral("name"), it.value()},
                                  {QStringLiteral("expect"),
                                   QJsonObject{{QStringLiteral("name"), l ? l->name : QString()}}}});
    }
    if (!m_state.order.isEmpty()) {
        QJsonArray order, expect;
        for (const qint64 id : m_state.order)
            order.push_back(static_cast<double>(id));
        for (const qint64 id : baseOrder())
            expect.push_back(static_cast<double>(id));
        ops.push_back(QJsonObject{{QStringLiteral("op"), QStringLiteral("setOrder")},
                                  {QStringLiteral("order"), order},
                                  {QStringLiteral("expect"), QJsonObject{{QStringLiteral("order"), expect}}}});
    }
    // 2. Static values.
    for (auto it = m_state.values.cbegin(); it != m_state.values.cend(); ++it) {
        QJsonObject op{{QStringLiteral("op"), QStringLiteral("setValue")},
                       {QStringLiteral("value"), valueJson(it.value())},
                       {QStringLiteral("expect"), QJsonObject{{QStringLiteral("value"), valueJson(baseValue(it.key()))},
                                                              {QStringLiteral("keys"), baseKeyCount(it.key())}}}};
        target(op, it.key());
        ops.push_back(op);
    }
    // 3. Keyframes: deletions, then values, then interpolation (the key must exist).
    for (int pass = 0; pass < 3; ++pass)
        for (auto it = m_state.keys.cbegin(); it != m_state.keys.cend(); ++it) {
            const QList<AeKeyframe> base = baseKeyframes(it.key());
            for (auto k = it.value().cbegin(); k != it.value().cend(); ++k) {
                const AeKeyEdit &e = k.value();
                const AeKeyframe *baseKey = keyAt(base, k.key());
                QJsonObject expect{{QStringLiteral("keys"), baseKeyCount(it.key())}};
                if (baseKey)
                    expect.insert(QStringLiteral("value"), valueJson(baseKey->value));
                QJsonObject op{{QStringLiteral("time"), timeJson(k.key())}};
                if (pass == 0 && e.remove) {
                    op.insert(QStringLiteral("op"), QStringLiteral("deleteKey"));
                } else if (pass == 1 && !e.remove && e.value) {
                    op.insert(QStringLiteral("op"), QStringLiteral("setKey"));
                    op.insert(QStringLiteral("value"), valueJson(*e.value));
                } else if (pass == 2 && !e.remove && e.interpolation) {
                    op.insert(QStringLiteral("op"), QStringLiteral("setInterpolation"));
                    op.insert(QStringLiteral("in"), e.interpolation->in);
                    op.insert(QStringLiteral("out"), e.interpolation->out);
                    auto eases = [](const QList<AeEase> &list) {
                        QJsonArray a;
                        for (const AeEase &ease : list)
                            a.push_back(QJsonObject{{QStringLiteral("speed"), ease.speed},
                                                    {QStringLiteral("influence"), ease.influence}});
                        return a;
                    };
                    if (!e.interpolation->inEase.isEmpty()) {
                        op.insert(QStringLiteral("inEase"), eases(e.interpolation->inEase));
                        op.insert(QStringLiteral("outEase"), eases(e.interpolation->outEase));
                    }
                    if (e.value)
                        expect.remove(QStringLiteral("value")); // set by the setKey op before it
                } else {
                    continue;
                }
                op.insert(QStringLiteral("expect"), expect);
                target(op, it.key());
                ops.push_back(op);
            }
        }

    // 4. Video switches, then locks last.
    for (auto it = m_state.video.cbegin(); it != m_state.video.cend(); ++it)
        switchOp(it.key(), AeLayerSwitch::Video, it.value());
    for (auto it = m_state.locks.cbegin(); it != m_state.locks.cend(); ++it)
        if (it.value())
            switchOp(it.key(), AeLayerSwitch::Locked, true);
    for (const qint64 id : std::as_const(relock))
        switchOp(id, AeLayerSwitch::Locked, true); // expects AE's state as read (locked), like every op

    AeCommitPlan plan;
    plan.opCount = static_cast<int>(ops.size());
    plan.params = QJsonObject{{QStringLiteral("compId"), static_cast<double>(m_base.comp.id)},
                              {QStringLiteral("label"), label},
                              {QStringLiteral("ops"), ops}};
    return plan;
}

AeVerification AeEditSession::verify(const AeCompSnapshot &after) const
{
    AeVerification v;
    if (after.comp.id != m_base.comp.id) {
        v.notApplied << QStringLiteral("the read is of another composition");
        return v;
    }
    // --- What was asked.
    for (auto it = m_state.parents.cbegin(); it != m_state.parents.cend(); ++it) {
        ++v.checked;
        const AeLayer *l = findLayer(after, it.key());
        if (!l || l->parentId != it.value())
            v.notApplied << QStringLiteral("\"%1\" parent").arg(layer(it.key())->displayName());
    }
    for (auto it = m_state.names.cbegin(); it != m_state.names.cend(); ++it) {
        ++v.checked;
        const AeLayer *l = findLayer(after, it.key());
        if (!l || l->displayName() != it.value())
            v.notApplied << QStringLiteral("\"%1\" name").arg(layerLabel(it.key()));
    }
    for (const auto *edits : {&m_state.video, &m_state.locks}) {
        const AeLayerSwitch which = edits == &m_state.video ? AeLayerSwitch::Video : AeLayerSwitch::Locked;
        for (auto it = edits->cbegin(); it != edits->cend(); ++it) {
            ++v.checked;
            const AeLayer *l = findLayer(after, it.key());
            if (!l || switchOf(*l, which) != it.value())
                v.notApplied << QStringLiteral("\"%1\" %2").arg(layerLabel(it.key()),
                                                                 which == AeLayerSwitch::Video ? QStringLiteral("video switch")
                                                                                               : QStringLiteral("lock"));
        }
    }
    if (!m_state.order.isEmpty()) {
        ++v.checked;
        if (orderOf(after) != m_state.order)
            v.notApplied << QStringLiteral("layer order");
    }
    for (auto it = m_state.values.cbegin(); it != m_state.values.cend(); ++it) {
        ++v.checked;
        const AeLayer *l = findLayer(after, it.key().layerId);
        const AeProperty *p = l ? &aeLayerProperty(*l, it.key().property) : nullptr;
        if (!p || keyCountOf(*p, it.key().dimension) != 0 ||
            !sameValues(valueOf(*p, it.key().property, it.key().dimension), it.value(), wraps(it.key().property)))
            v.notApplied << QStringLiteral("%1 value").arg(targetLabel(it.key()));
    }
    for (auto it = m_state.keys.cbegin(); it != m_state.keys.cend(); ++it) {
        const AeLayer *l = findLayer(after, it.key().layerId);
        const QList<AeKeyframe> keys =
            l ? keyframesOf(aeLayerProperty(*l, it.key().property), it.key().dimension) : QList<AeKeyframe>{};
        for (auto k = it.value().cbegin(); k != it.value().cend(); ++k) {
            ++v.checked;
            const AeKeyframe *key = keyAt(keys, k.key());
            const AeKeyEdit &e = k.value();
            bool ok = e.remove ? key == nullptr : key != nullptr;
            if (ok && key && e.value)
                ok = sameValues(key->value, *e.value, wraps(it.key().property));
            if (ok && key && e.interpolation) {
                ok = key->in == e.interpolation->in && key->out == e.interpolation->out &&
                     easesMatch(*key, *e.interpolation);
            }
            if (!ok)
                v.notApplied << QStringLiteral("%1 keyframe at %2").arg(targetLabel(it.key()), timeLabel(k.key()));
        }
    }

    // --- Everything else must be as it was.
    if (after.layers.size() != m_base.layers.size())
        v.unexpected << QStringLiteral("the composition has %1 layers, it had %2")
                            .arg(after.layers.size())
                            .arg(m_base.layers.size());
    const bool sameTime = nearly(after.comp.currentTime, m_base.comp.currentTime);
    for (const AeLayer &b : m_base.layers) {
        const AeLayer *a = findLayer(after, b.id);
        const QString name = QStringLiteral("\"%1\"").arg(b.displayName());
        if (!a) {
            v.unexpected << name + QStringLiteral(" is gone");
            continue;
        }
        if (m_state.order.isEmpty() && a->index != b.index)
            v.unexpected << name + QStringLiteral(" moved in the layer stack");
        QStringList flagsBefore = b.flags, flagsAfter = a->flags;
        for (const auto &[edits, flag] : {std::pair{&m_state.video, QStringLiteral("videoActive")},
                                          std::pair{&m_state.locks, QStringLiteral("locked")}})
            if (edits->contains(b.id))
                flagsBefore.removeAll(flag), flagsAfter.removeAll(flag);
        if ((!m_state.names.contains(b.id) && a->name != b.name) || flagsBefore != flagsAfter ||
            !nearly(a->inPoint, b.inPoint) || !nearly(a->duration, b.duration))
            v.unexpected << name + QStringLiteral(" layer settings");
        if (!m_state.parents.contains(b.id) && a->parentId != b.parentId)
            v.unexpected << name + QStringLiteral(" parent");
        forEachProperty(b, [&](const QString &propName, const AeProperty &bp) {
            const auto editProp = editPropertyOf(propName);
            // the same property in the read after
            const AeProperty *ap = nullptr;
            forEachProperty(*a, [&](const QString &n, const AeProperty &p) {
                if (n == propName)
                    ap = &p;
            });
            const QString label = name + QLatin1Char(' ') + propName;
            if (!ap || ap->present != bp.present) {
                v.unexpected << label;
                return;
            }
            if (!bp.present)
                return;
            // Expressions are never changed by RAF 3D, edited property or not.
            if (ap->hasExpression != bp.hasExpression || ap->expressionEnabled != bp.expressionEnabled ||
                ap->expression != bp.expression || ap->separated != bp.separated)
                v.unexpected << label + QStringLiteral(" expression");
            const bool wrap = editProp && wraps(*editProp);
            auto checkTarget = [&](int dimension) {
                const AeTarget t{b.id, editProp.value_or(AeEditProperty::Position), dimension};
                const bool edited = editProp && (m_state.values.contains(t) || m_state.keys.contains(t));
                const QList<AeKeyframe> bk = keyframesOf(bp, dimension), ak = keyframesOf(*ap, dimension);
                if (!edited) {
                    if (keyCountOf(bp, dimension) != keyCountOf(*ap, dimension) || !sameKeyList(bk, ak, true, wrap))
                        v.unexpected << label + QStringLiteral(" keyframes");
                    const bool exprOn = expressionOn(bp, dimension);
                    if (!exprOn && (keyCountOf(bp, dimension) == 0 || sameTime) &&
                        !sameValues(dimension >= 0 ? valueOf(bp, AeEditProperty::Position, dimension) : bp.value,
                                    dimension >= 0 ? valueOf(*ap, AeEditProperty::Position, dimension) : ap->value,
                                    wrap))
                        v.unexpected << label + QStringLiteral(" value");
                    return;
                }
                // Edited: keys at times RAF 3D did not touch must remain.
                const auto edits = m_state.keys.value(t);
                for (const AeKeyframe &k : bk) {
                    if (edits.contains(k.t))
                        continue;
                    const AeKeyframe *now = keyAt(ak, k.t);
                    if (!now || !sameValues(now->value, k.value, wrap))
                        v.unexpected << label + QStringLiteral(" keyframe at %1").arg(timeLabel(k.t));
                }
            };
            if (bp.separated && editProp == AeEditProperty::Position) {
                for (int d = 0; d < bp.dimensions.size(); ++d)
                    checkTarget(d);
            } else {
                checkTarget(-1);
            }
        });
    }
    v.ok = v.notApplied.isEmpty() && v.unexpected.isEmpty();
    return v;
}

AeRebaseResult AeEditSession::rebase(const AeCompSnapshot &newBase)
{
    AeRebaseResult r;
    if (!m_hasBase || newBase.comp.id != m_base.comp.id) {
        if (hasEdits())
            r.dropped << QStringLiteral("all edits: another composition was read");
        setBase(newBase);
        return r;
    }
    const auto changed = [&](const AeTarget &t) {
        const AeLayer *o = findLayer(m_base, t.layerId);
        const AeLayer *n = findLayer(newBase, t.layerId);
        if (!o || !n)
            return true;
        return !sameAuthoredState(aeLayerProperty(*o, t.property), aeLayerProperty(*n, t.property), t.property,
                                  t.dimension);
    };
    const auto lockedNow = [&](qint64 id) {
        const AeLayer *o = findLayer(m_base, id);
        const AeLayer *n = findLayer(newBase, id);
        return n && n->locked && !(o && o->locked);
    };
    const auto parentMoved = [&](qint64 id) {
        const AeLayer *o = findLayer(m_base, id);
        const AeLayer *n = findLayer(newBase, id);
        return !o || !n || o->parentId != n->parentId;
    };
    const auto settingChanged = [&](qint64 id, AeLayerSetting setting) {
        const AeLayer *o = findLayer(m_base, id);
        const AeLayer *n = findLayer(newBase, id);
        if (!o || !n)
            return true;
        switch (setting) {
        case AeLayerSetting::Name: return o->name != n->name;
        case AeLayerSetting::Video: return o->videoActive != n->videoActive;
        case AeLayerSetting::Locked: return o->locked != n->locked;
        default: return false;
        }
    };
    const auto conflict = [&](const AeTarget &t, const QString &message) {
        if (!m_conflicts.contains(t))
            r.conflicts << targetLabel(t) + QStringLiteral(": ") + message;
        m_conflicts.insert(t, message);
    };
    const auto settingConflict = [&](qint64 id, AeLayerSetting setting, const QString &message) {
        if (!m_settingConflicts.contains({id, setting}))
            r.conflicts << (setting == AeLayerSetting::Order
                                ? QStringLiteral("layer order: ") + message
                                : QStringLiteral("\"%1\" %2: %3").arg(layerLabel(id), settingName(setting), message));
        m_settingConflicts.insert({id, setting}, message);
    };
    const auto parentConflict = [&](qint64 id, const QString &message) {
        if (!m_parentConflicts.contains(id))
            r.conflicts << QStringLiteral("\"%1\" parent: %2").arg(layerLabel(id), message);
        m_parentConflicts.insert(id, message);
    };

    // Undo states that name something AE changed cannot be restored safely.
    for (const State &old : std::as_const(m_undo)) {
        bool stale = false;
        for (auto it = old.values.cbegin(); it != old.values.cend() && !stale; ++it)
            stale = changed(it.key()) || lockedNow(it.key().layerId);
        for (auto it = old.keys.cbegin(); it != old.keys.cend() && !stale; ++it)
            stale = changed(it.key()) || lockedNow(it.key().layerId);
        for (auto it = old.parents.cbegin(); it != old.parents.cend() && !stale; ++it)
            stale = parentMoved(it.key()) || (it.value() && !findLayer(newBase, it.value())) || lockedNow(it.key());
        for (auto it = old.names.cbegin(); it != old.names.cend() && !stale; ++it)
            stale = settingChanged(it.key(), AeLayerSetting::Name) || lockedNow(it.key());
        for (auto it = old.video.cbegin(); it != old.video.cend() && !stale; ++it)
            stale = settingChanged(it.key(), AeLayerSetting::Video) || lockedNow(it.key());
        for (auto it = old.locks.cbegin(); it != old.locks.cend() && !stale; ++it)
            stale = settingChanged(it.key(), AeLayerSetting::Locked);
        if (!old.order.isEmpty() && !stale)
            stale = orderOf(newBase) != baseOrder();
        if (stale) {
            r.undoCleared = true;
            break;
        }
    }

    State next = m_state;
    // 1. Stale: layers AE deleted, and parents that no longer exist.
    QSet<qint64> layers;
    for (auto it = m_state.values.cbegin(); it != m_state.values.cend(); ++it)
        layers.insert(it.key().layerId);
    for (auto it = m_state.keys.cbegin(); it != m_state.keys.cend(); ++it)
        layers.insert(it.key().layerId);
    for (auto it = m_state.parents.cbegin(); it != m_state.parents.cend(); ++it)
        layers.insert(it.key());
    for (const auto *edits : {&m_state.video, &m_state.locks})
        for (auto it = edits->cbegin(); it != edits->cend(); ++it)
            layers.insert(it.key());
    for (auto it = m_state.names.cbegin(); it != m_state.names.cend(); ++it)
        layers.insert(it.key());
    for (const qint64 id : std::as_const(layers)) {
        if (findLayer(newBase, id))
            continue;
        next.names.remove(id);
        next.video.remove(id);
        next.locks.remove(id);
        for (auto it = next.values.begin(); it != next.values.end();)
            it = it.key().layerId == id ? next.values.erase(it) : std::next(it);
        for (auto it = next.keys.begin(); it != next.keys.end();)
            it = it.key().layerId == id ? next.keys.erase(it) : std::next(it);
        next.parents.remove(id);
        next.parentModes.remove(id);
        r.dropped << QStringLiteral("\"%1\": the layer was deleted in After Effects").arg(layerLabel(id));
    }
    for (auto it = next.parents.begin(); it != next.parents.end();) {
        if (it.value() != 0 && !findLayer(newBase, it.value())) {
            r.dropped << QStringLiteral("\"%1\" parent: \"%2\" was deleted in After Effects")
                             .arg(layerLabel(it.key()), layerLabel(it.value()));
            next.parentModes.remove(it.key());
            it = next.parents.erase(it);
        } else {
            ++it;
        }
    }

    // 2. Static values.
    for (const AeTarget &t : next.values.keys()) {
        const AeLayer *o = findLayer(m_base, t.layerId);
        const AeLayer *n = findLayer(newBase, t.layerId);
        if (changed(t)) {
            const AeProperty &np = aeLayerProperty(*n, t.property);
            const bool staticNow = keyCountOf(np, t.dimension) == 0 && !expressionOn(np, t.dimension);
            if (staticNow && sameValues(valueOf(np, t.property, t.dimension), next.values.value(t), wraps(t.property))) {
                next.values.remove(t);
                m_conflicts.remove(t);
                r.alreadyInAe << targetLabel(t);
                continue;
            }
            conflict(t, QStringLiteral("After Effects changed it from %1 to %2")
                            .arg(authoredText(aeLayerProperty(*o, t.property), t.property, t.dimension),
                                 authoredText(np, t.property, t.dimension)));
        } else if (lockedNow(t.layerId)) {
            conflict(t, QStringLiteral("the layer was locked in After Effects"));
        }
    }
    // 3. Keyframes.
    for (const AeTarget &t : next.keys.keys()) {
        const AeLayer *o = findLayer(m_base, t.layerId);
        const AeLayer *n = findLayer(newBase, t.layerId);
        if (changed(t)) {
            const AeProperty &np = aeLayerProperty(*n, t.property);
            // keyframes() applies the edits to the old base.
            if (!expressionOn(np, t.dimension) &&
                sameKeyList(keyframes(t), keyframesOf(np, t.dimension), false, wraps(t.property))) {
                next.keys.remove(t);
                m_conflicts.remove(t);
                r.alreadyInAe << targetLabel(t) + QStringLiteral(" keyframes");
                continue;
            }
            const QString before = authoredText(aeLayerProperty(*o, t.property), t.property, t.dimension);
            const QString after = authoredText(np, t.property, t.dimension);
            conflict(t, before == after ? QStringLiteral("After Effects changed its keyframes")
                                        : QStringLiteral("After Effects changed it from %1 to %2").arg(before, after));
        } else if (lockedNow(t.layerId)) {
            conflict(t, QStringLiteral("the layer was locked in After Effects"));
        }
    }
    // 4. Parents.
    for (auto it = next.parents.begin(); it != next.parents.end();) {
        const qint64 id = it.key();
        const AeLayer *o = findLayer(m_base, id);
        const AeLayer *n = findLayer(newBase, id);
        if (o->parentId != n->parentId) {
            if (n->parentId == it.value()) {
                r.alreadyInAe << QStringLiteral("\"%1\" parent").arg(layerLabel(id));
                m_parentConflicts.remove(id);
                next.parentModes.remove(id);
                it = next.parents.erase(it);
                continue;
            }
            const AeLayer *np = n->parentId ? findLayer(newBase, n->parentId) : nullptr;
            parentConflict(id, QStringLiteral("After Effects gave it %1")
                                   .arg(np ? QStringLiteral("the parent \"%1\"").arg(np->displayName())
                                           : QStringLiteral("no parent")));
        } else if (next.parentModes.value(id) == AeParentMode::KeepPosition) {
            // Keep-position values were computed from the old placement of
            // the layer and its new parent: they hold only if neither moved.
            const AeLayer *op = it.value() ? findLayer(m_base, it.value()) : nullptr;
            const AeLayer *nnp = it.value() ? findLayer(newBase, it.value()) : nullptr;
            const auto sameMatrix = [](const AeLayer *a, const AeLayer *b) {
                if (!a || !b)
                    return a == b;
                if (!a->toWorld || !b->toWorld)
                    return false;
                for (int i = 0; i < 16; ++i)
                    if (!nearly(a->toWorld->m[i], b->toWorld->m[i]))
                        return false;
                return true;
            };
            if (!sameMatrix(o, n) || !sameMatrix(op, nnp))
                parentConflict(id, QStringLiteral("it or its new parent moved in After Effects, so the values that "
                                                  "keep it in place must be computed again"));
            else if (lockedNow(id))
                parentConflict(id, QStringLiteral("the layer was locked in After Effects"));
        } else if (lockedNow(id)) {
            parentConflict(id, QStringLiteral("the layer was locked in After Effects"));
        }
        ++it;
    }

    // 5. Layer settings. A switch AE changed can only have changed to what
    // the edit asks (it has two states), so that edit is done.
    for (auto it = next.names.begin(); it != next.names.end();) {
        const qint64 id = it.key();
        const AeLayer *n = findLayer(newBase, id);
        if (settingChanged(id, AeLayerSetting::Name)) {
            if (n->displayName() == it.value()) {
                r.alreadyInAe << QStringLiteral("\"%1\" name").arg(layerLabel(id));
                m_settingConflicts.remove({id, AeLayerSetting::Name});
                it = next.names.erase(it);
                continue;
            }
            settingConflict(id, AeLayerSetting::Name,
                            QStringLiteral("After Effects renamed it \"%1\"").arg(n->displayName()));
        } else if (lockedNow(id)) {
            settingConflict(id, AeLayerSetting::Name, QStringLiteral("the layer was locked in After Effects"));
        }
        ++it;
    }
    for (auto *edits : {&next.video, &next.locks}) {
        const AeLayerSetting setting = edits == &next.video ? AeLayerSetting::Video : AeLayerSetting::Locked;
        for (auto it = edits->begin(); it != edits->end();) {
            const qint64 id = it.key();
            if (settingChanged(id, setting)) {
                r.alreadyInAe << QStringLiteral("\"%1\" %2").arg(layerLabel(id), settingName(setting));
                m_settingConflicts.remove({id, setting});
                it = edits->erase(it);
                continue;
            }
            if (setting == AeLayerSetting::Video && lockedNow(id))
                settingConflict(id, setting, QStringLiteral("the layer was locked in After Effects"));
            ++it;
        }
    }
    if (!next.order.isEmpty()) {
        const QList<qint64> aeNow = orderOf(newBase);
        if (aeNow != baseOrder()) {
            if (aeNow == next.order) {
                r.alreadyInAe << QStringLiteral("layer order");
                m_settingConflicts.remove({0, AeLayerSetting::Order});
                next.order.clear();
            } else {
                settingConflict(0, AeLayerSetting::Order,
                                aeNow.size() != next.order.size()
                                    ? QStringLiteral("layers were added or deleted in After Effects")
                                    : QStringLiteral("After Effects changed the layer order"));
            }
        }
    }

    m_base = newBase;
    m_state = std::move(next);
    if (r.undoCleared) {
        m_undo.clear();
        m_undoSerials.clear();
    }
    pruneConflicts();
    return r;
}

// --- Conflicts -------------------------------------------------------------------

QString AeEditSession::layerLabel(qint64 layerId) const
{
    const AeLayer *l = layer(layerId);
    return l ? l->displayName() : QString::number(layerId);
}

void AeEditSession::removeTarget(State &state, const AeTarget &target)
{
    state.values.remove(target);
    state.keys.remove(target);
}

void AeEditSession::pruneConflicts()
{
    for (auto it = m_conflicts.begin(); it != m_conflicts.end();)
        it = m_state.values.contains(it.key()) || m_state.keys.contains(it.key()) ? std::next(it)
                                                                                 : m_conflicts.erase(it);
    for (auto it = m_parentConflicts.begin(); it != m_parentConflicts.end();)
        it = m_state.parents.contains(it.key()) ? std::next(it) : m_parentConflicts.erase(it);
    for (auto it = m_settingConflicts.begin(); it != m_settingConflicts.end();) {
        const bool exists = it.key().second == AeLayerSetting::Order ? !m_state.order.isEmpty()
                                                                     : isSettingEdited(it.key().first, it.key().second);
        it = exists ? std::next(it) : m_settingConflicts.erase(it);
    }
}

QList<AeConflict> AeEditSession::conflicts() const
{
    QList<AeConflict> out;
    for (auto it = m_parentConflicts.cbegin(); it != m_parentConflicts.cend(); ++it) {
        AeConflict c;
        c.parent = true;
        c.layerId = it.key();
        c.label = QStringLiteral("\"%1\" parent").arg(layerLabel(it.key()));
        c.message = it.value();
        out << c;
    }
    for (auto it = m_settingConflicts.cbegin(); it != m_settingConflicts.cend(); ++it) {
        AeConflict c;
        c.setting = it.key().second;
        c.layerId = it.key().first;
        c.label = c.setting == AeLayerSetting::Order
                      ? QStringLiteral("Layer order")
                      : QStringLiteral("\"%1\" %2").arg(layerLabel(c.layerId), settingName(c.setting));
        c.message = it.value();
        out << c;
    }
    for (auto it = m_conflicts.cbegin(); it != m_conflicts.cend(); ++it) {
        AeConflict c;
        c.target = it.key();
        c.layerId = it.key().layerId;
        c.label = targetLabel(it.key());
        c.message = it.value();
        out << c;
    }
    return out;
}

bool AeEditSession::isConflicted(const AeTarget &t) const
{
    for (auto it = m_conflicts.cbegin(); it != m_conflicts.cend(); ++it)
        if (it.key().layerId == t.layerId && it.key().property == t.property &&
            (t.dimension < 0 || it.key().dimension == t.dimension))
            return true;
    return false;
}

QString AeEditSession::keepMine(const AeConflict &c)
{
    if (c.setting != AeLayerSetting::None && c.setting != AeLayerSetting::Parent) {
        const SettingKey key{c.setting == AeLayerSetting::Order ? 0 : c.layerId, c.setting};
        if (c.setting == AeLayerSetting::Order) {
            QList<qint64> mine = m_state.order, ae = baseOrder();
            std::sort(mine.begin(), mine.end());
            std::sort(ae.begin(), ae.end());
            if (!m_state.order.isEmpty() && mine != ae)
                return QStringLiteral("layers were added or deleted in After Effects; order them again");
            if (m_state.order == baseOrder()) {
                State next = m_state;
                next.order.clear();
                commit(std::move(next));
            }
        } else if (c.setting != AeLayerSetting::Locked) {
            const QString why = whyNotEditableLayer(c.layerId);
            if (!why.isEmpty())
                return why;
        }
        m_settingConflicts.remove(key);
        pruneConflicts();
        return {};
    }
    AeEditSession tmp = *this;
    if (c.parent) {
        if (!m_state.parents.contains(c.layerId)) {
            m_parentConflicts.remove(c.layerId);
            return {};
        }
        const qint64 parentId = m_state.parents.value(c.layerId);
        const AeParentMode mode = m_state.parentModes.value(c.layerId);
        tmp.m_state.parents.remove(c.layerId);
        tmp.m_state.parentModes.remove(c.layerId);
        // Computed again on what AE holds now (keep position: new values).
        const QString why = tmp.setParent(c.layerId, parentId, mode);
        if (!why.isEmpty())
            return why;
        commit(tmp.m_state);
        m_parentConflicts.remove(c.layerId);
        pruneConflicts();
        return {};
    }
    const AeTarget t = c.target;
    const std::optional<QList<double>> value =
        m_state.values.contains(t) ? std::optional(m_state.values.value(t)) : std::nullopt;
    const QMap<AeTime, AeKeyEdit> keys = m_state.keys.value(t);
    removeTarget(tmp.m_state, t);
    QString why;
    if (value)
        why = tmp.setValue(t, *value);
    for (auto it = keys.cbegin(); it != keys.cend() && why.isEmpty(); ++it) {
        const AeKeyEdit &e = it.value();
        if (e.remove) {
            if (keyAt(tmp.keyframes(t), it.key())) // AE may have deleted it already
                why = tmp.deleteKey(t, it.key());
            continue;
        }
        if (e.value)
            why = tmp.setKey(t, it.key(), *e.value);
        if (why.isEmpty() && e.interpolation && keyAt(tmp.keyframes(t), it.key()))
            why = tmp.setInterpolation(t, it.key(), *e.interpolation);
    }
    if (!why.isEmpty())
        return why;
    commit(tmp.m_state);
    m_conflicts.remove(t);
    pruneConflicts();
    return {};
}

void AeEditSession::takeAe(const AeConflict &c)
{
    State next = m_state;
    if (c.setting != AeLayerSetting::None && c.setting != AeLayerSetting::Parent) {
        switch (c.setting) {
        case AeLayerSetting::Name: next.names.remove(c.layerId); break;
        case AeLayerSetting::Video: next.video.remove(c.layerId); break;
        case AeLayerSetting::Locked: next.locks.remove(c.layerId); break;
        case AeLayerSetting::Order: next.order.clear(); break;
        default: break;
        }
        m_settingConflicts.remove({c.setting == AeLayerSetting::Order ? 0 : c.layerId, c.setting});
    } else if (c.parent) {
        if (next.parentModes.value(c.layerId) == AeParentMode::KeepPosition) {
            // The values that kept it in place mean nothing without the parent.
            for (AeEditProperty p : {AeEditProperty::Position, AeEditProperty::Scale, AeEditProperty::Orientation,
                                     AeEditProperty::RotationX, AeEditProperty::RotationY, AeEditProperty::RotationZ})
                next.values.remove(AeTarget{c.layerId, p, -1});
        }
        next.parents.remove(c.layerId);
        next.parentModes.remove(c.layerId);
        m_parentConflicts.remove(c.layerId);
    } else {
        removeTarget(next, c.target);
        m_conflicts.remove(c.target);
    }
    commit(std::move(next));
    pruneConflicts();
}

QStringList AeEditSession::resolveAll(bool keepMineAll)
{
    QStringList failed;
    for (const AeConflict &c : conflicts()) {
        if (!keepMineAll) {
            takeAe(c);
            continue;
        }
        const QString why = keepMine(c);
        if (!why.isEmpty())
            failed << c.label + QStringLiteral(": ") + why;
    }
    return failed;
}

QString AeEditSession::whyNotCommittable() const
{
    if (!hasConflicts())
        return {};
    const int n = conflictCount();
    return QStringLiteral("%1 pending edit%2 conflict%3 with changes made in After Effects: keep yours or take "
                          "AE's first")
        .arg(n)
        .arg(n == 1 ? QString() : QStringLiteral("s"))
        .arg(n == 1 ? QStringLiteral("s") : QString());
}

// --- Recovery --------------------------------------------------------------------

QJsonObject AeEditSession::exportEdits() const
{
    QJsonArray layers;
    for (const AeLayer &l : m_base.layers)
        layers.push_back(l.record);
    auto target = [](QJsonObject o, const AeTarget &t) {
        o.insert(QStringLiteral("layerId"), static_cast<double>(t.layerId));
        o.insert(QStringLiteral("property"), aeEditPropertyName(t.property));
        o.insert(QStringLiteral("dimension"), t.dimension);
        return o;
    };
    QJsonArray values, keys, parents, conflicts, parentConflicts;
    for (auto it = m_state.values.cbegin(); it != m_state.values.cend(); ++it)
        values.push_back(target(QJsonObject{{QStringLiteral("value"), valueJson(it.value())}}, it.key()));
    for (auto it = m_state.keys.cbegin(); it != m_state.keys.cend(); ++it)
        for (auto k = it.value().cbegin(); k != it.value().cend(); ++k) {
            const AeKeyEdit &e = k.value();
            QJsonObject o{{QStringLiteral("time"), timeJson(k.key())}, {QStringLiteral("remove"), e.remove}};
            if (e.value)
                o.insert(QStringLiteral("value"), valueJson(*e.value));
            if (e.interpolation) {
                o.insert(QStringLiteral("in"), e.interpolation->in);
                o.insert(QStringLiteral("out"), e.interpolation->out);
                o.insert(QStringLiteral("inEase"), easesJson(e.interpolation->inEase));
                o.insert(QStringLiteral("outEase"), easesJson(e.interpolation->outEase));
            }
            keys.push_back(target(o, it.key()));
        }
    for (auto it = m_state.parents.cbegin(); it != m_state.parents.cend(); ++it)
        parents.push_back(QJsonObject{
            {QStringLiteral("layerId"), static_cast<double>(it.key())},
            {QStringLiteral("parentId"), static_cast<double>(it.value())},
            {QStringLiteral("mode"), m_state.parentModes.value(it.key()) == AeParentMode::KeepPosition
                                         ? QStringLiteral("keepPosition")
                                         : QStringLiteral("keepValues")}});
    for (auto it = m_conflicts.cbegin(); it != m_conflicts.cend(); ++it)
        conflicts.push_back(target(QJsonObject{{QStringLiteral("message"), it.value()}}, it.key()));
    for (auto it = m_parentConflicts.cbegin(); it != m_parentConflicts.cend(); ++it)
        parentConflicts.push_back(QJsonObject{{QStringLiteral("layerId"), static_cast<double>(it.key())},
                                              {QStringLiteral("message"), it.value()}});
    QJsonArray settings, settingConflicts, order;
    for (auto it = m_state.names.cbegin(); it != m_state.names.cend(); ++it)
        settings.push_back(QJsonObject{{QStringLiteral("layerId"), static_cast<double>(it.key())},
                                       {QStringLiteral("setting"), QStringLiteral("name")},
                                       {QStringLiteral("value"), it.value()}});
    for (const auto *edits : {&m_state.locks, &m_state.video})
        for (auto it = edits->cbegin(); it != edits->cend(); ++it)
            settings.push_back(QJsonObject{
                {QStringLiteral("layerId"), static_cast<double>(it.key())},
                {QStringLiteral("setting"), edits == &m_state.video ? QStringLiteral("video") : QStringLiteral("locked")},
                {QStringLiteral("value"), it.value()}});
    for (const qint64 id : m_state.order)
        order.push_back(static_cast<double>(id));
    for (auto it = m_settingConflicts.cbegin(); it != m_settingConflicts.cend(); ++it)
        settingConflicts.push_back(QJsonObject{{QStringLiteral("layerId"), static_cast<double>(it.key().first)},
                                               {QStringLiteral("setting"), settingName(it.key().second)},
                                               {QStringLiteral("message"), it.value()}});
    return QJsonObject{{QStringLiteral("format"), QStringLiteral("raf3d-ae-edits")},
                       {QStringLiteral("version"), 2},
                       {QStringLiteral("settings"), settings},
                       {QStringLiteral("order"), order},
                       {QStringLiteral("settingConflicts"), settingConflicts},
                       {QStringLiteral("base"),
                        QJsonObject{{QStringLiteral("comp"), m_base.comp.record}, {QStringLiteral("layers"), layers}}},
                       {QStringLiteral("values"), values},
                       {QStringLiteral("keys"), keys},
                       {QStringLiteral("parents"), parents},
                       {QStringLiteral("conflicts"), conflicts},
                       {QStringLiteral("parentConflicts"), parentConflicts}};
}

QStringList AeEditSession::importEdits(const QJsonObject &json, QString *error)
{
    auto fail = [&](const QString &why) {
        if (error)
            *error = why;
        return QStringList{};
    };
    const int version = json.value(QStringLiteral("version")).toInt();
    if (json.value(QStringLiteral("format")).toString() != QLatin1String("raf3d-ae-edits") || version < 1 ||
        version > 2)
        return fail(QStringLiteral("not a RAF 3D edit file of version 1 or 2"));
    const AeParseResult parsed = parseAeComp(json.value(QStringLiteral("base")).toObject());
    if (!parsed.snapshot)
        return fail(QStringLiteral("its composition data is invalid: %1").arg(parsed.error));
    setBase(*parsed.snapshot);

    QStringList failed;
    auto readTarget = [&](const QJsonObject &o, AeTarget &t) {
        const auto p = aeEditPropertyFromName(o.value(QStringLiteral("property")).toString());
        const qint64 id = static_cast<qint64>(o.value(QStringLiteral("layerId")).toDouble());
        const int dim = o.value(QStringLiteral("dimension")).toInt(-1);
        if (!p || id <= 0 || dim < -1 || dim > 2)
            return false;
        t = AeTarget{id, *p, dim};
        return true;
    };
    auto note = [&](const QString &what, const QString &why) {
        if (!why.isEmpty())
            failed << what + QStringLiteral(": ") + why;
    };
    // Settings in commit order: unlocks first (they make the rest editable).
    const QJsonArray settings = json.value(QStringLiteral("settings")).toArray();
    auto applySettings = [&](bool lockPass, bool lockValue) {
        for (const QJsonValue &v : settings) {
            const QJsonObject o = v.toObject();
            const qint64 id = static_cast<qint64>(o.value(QStringLiteral("layerId")).toDouble());
            const auto setting = settingFromName(o.value(QStringLiteral("setting")).toString());
            if (!setting || id <= 0) {
                if (!lockPass && !lockValue)
                    failed << QStringLiteral("a layer setting RAF 3D cannot read");
                continue;
            }
            const QString what = QStringLiteral("\"%1\" %2").arg(layerLabel(id), settingName(*setting));
            if (*setting == AeLayerSetting::Locked) {
                if (lockPass && o.value(QStringLiteral("value")).toBool() == lockValue)
                    note(what, setSwitch(id, AeLayerSwitch::Locked, lockValue));
            } else if (!lockPass && *setting == AeLayerSetting::Name) {
                note(what, setName(id, o.value(QStringLiteral("value")).toString()));
            } else if (!lockPass && *setting == AeLayerSetting::Video) {
                note(what, setSwitch(id, AeLayerSwitch::Video, o.value(QStringLiteral("value")).toBool()));
            }
        }
    };
    applySettings(true, false);
    for (const QJsonValue &v : json.value(QStringLiteral("parents")).toArray()) {
        const QJsonObject o = v.toObject();
        const qint64 id = static_cast<qint64>(o.value(QStringLiteral("layerId")).toDouble());
        const qint64 parent = static_cast<qint64>(o.value(QStringLiteral("parentId")).toDouble());
        const AeParentMode mode = o.value(QStringLiteral("mode")).toString() == QLatin1String("keepPosition")
                                      ? AeParentMode::KeepPosition
                                      : AeParentMode::KeepValues;
        note(QStringLiteral("\"%1\" parent").arg(layerLabel(id)), setParent(id, parent, mode));
    }
    for (const QJsonValue &v : json.value(QStringLiteral("values")).toArray()) {
        AeTarget t;
        if (!readTarget(v.toObject(), t)) {
            failed << QStringLiteral("an edit RAF 3D cannot read");
            continue;
        }
        note(targetLabel(t), setValue(t, numbersFromJson(v.toObject().value(QStringLiteral("value")))));
    }
    for (const QJsonValue &v : json.value(QStringLiteral("keys")).toArray()) {
        const QJsonObject o = v.toObject();
        AeTarget t;
        bool ok = false;
        const AeTime time = timeFromJson(o.value(QStringLiteral("time")), &ok);
        if (!readTarget(o, t) || !ok) {
            failed << QStringLiteral("a keyframe edit RAF 3D cannot read");
            continue;
        }
        const QString what = QStringLiteral("%1 at %2").arg(targetLabel(t), timeLabel(time));
        if (o.value(QStringLiteral("remove")).toBool()) {
            note(what, deleteKey(t, time));
            continue;
        }
        QString why;
        if (o.contains(QStringLiteral("value")))
            why = setKey(t, time, numbersFromJson(o.value(QStringLiteral("value"))));
        if (why.isEmpty() && o.contains(QStringLiteral("in"))) {
            AeKeyInterpolation interp;
            interp.in = o.value(QStringLiteral("in")).toString();
            interp.out = o.value(QStringLiteral("out")).toString();
            interp.inEase = easesFromJson(o.value(QStringLiteral("inEase")));
            interp.outEase = easesFromJson(o.value(QStringLiteral("outEase")));
            why = setInterpolation(t, time, interp);
        }
        note(what, why);
    }
    applySettings(false, false);
    if (const QJsonArray order = json.value(QStringLiteral("order")).toArray(); !order.isEmpty()) {
        QList<qint64> ids;
        for (const QJsonValue &v : order)
            ids << static_cast<qint64>(v.toDouble());
        note(QStringLiteral("layer order"), setOrder(ids));
    }
    applySettings(true, true);
    for (const QJsonValue &v : json.value(QStringLiteral("settingConflicts")).toArray()) {
        const QJsonObject o = v.toObject();
        const auto setting = settingFromName(o.value(QStringLiteral("setting")).toString());
        if (setting && *setting != AeLayerSetting::Parent)
            m_settingConflicts.insert({static_cast<qint64>(o.value(QStringLiteral("layerId")).toDouble()), *setting},
                                      o.value(QStringLiteral("message")).toString());
    }
    for (const QJsonValue &v : json.value(QStringLiteral("conflicts")).toArray()) {
        AeTarget t;
        if (readTarget(v.toObject(), t))
            m_conflicts.insert(t, v.toObject().value(QStringLiteral("message")).toString());
    }
    for (const QJsonValue &v : json.value(QStringLiteral("parentConflicts")).toArray()) {
        const QJsonObject o = v.toObject();
        m_parentConflicts.insert(static_cast<qint64>(o.value(QStringLiteral("layerId")).toDouble()),
                                 o.value(QStringLiteral("message")).toString());
    }
    pruneConflicts();
    m_undo.clear();
    m_undoSerials.clear();
    return failed;
}

} // namespace raf3d::sync

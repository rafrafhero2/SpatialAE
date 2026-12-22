#include "Animation/Animation.h"

#include <QtCore/QSet>

#include <cmath>

namespace spatialae::anim {

namespace {

void validateValue(const Value &value, int dimensions, const QString &at, QStringList &errors)
{
    if (value.dimensions != dimensions) {
        errors << QStringLiteral("%1: value has %2 dimension(s), expected %3")
                      .arg(at)
                      .arg(value.dimensions)
                      .arg(dimensions);
    }
    for (int d = 0; d < kMaxDimensions; ++d) {
        if (!std::isfinite(value.v[static_cast<size_t>(d)]))
            errors << QStringLiteral("%1: value is not finite").arg(at);
    }
}

void validateKeyframes(const QList<Keyframe> &keys, int dimensions, ChannelKind kind,
                       const QString &where, QStringList &errors)
{
    for (qsizetype i = 0; i < keys.size(); ++i) {
        const Keyframe &k = keys.at(i);
        const QString at = QStringLiteral("%1 key %2").arg(where).arg(i);
        if (!std::isfinite(k.time))
            errors << QStringLiteral("%1: time is not finite").arg(at);
        if (i > 0 && !(k.time > keys.at(i - 1).time))
            errors << QStringLiteral("%1: times must be strictly increasing").arg(at);
        validateValue(k.value, dimensions, at, errors);
        const qsizetype easeCount = kind == ChannelKind::Generic ? dimensions : 1;
        for (const auto *ease : {&k.inEase, &k.outEase}) {
            if (!ease->isEmpty() && ease->size() != easeCount) {
                errors << QStringLiteral("%1: expected %2 ease entries, found %3")
                              .arg(at)
                              .arg(easeCount)
                              .arg(ease->size());
            }
            for (const TemporalEase &e : *ease) {
                if (!std::isfinite(e.speed) || !(e.influence >= 0.0 && e.influence <= 100.0))
                    errors << QStringLiteral("%1: ease speed/influence out of range").arg(at);
            }
        }
        if (!k.inTangent.isFinite() || !k.outTangent.isFinite())
            errors << QStringLiteral("%1: spatial tangent is not finite").arg(at);
        // AE reports tangents for Orientation too; they are kept but unused.
        if (kind == ChannelKind::Generic && (k.inTangent != math::Vec3{} || k.outTangent != math::Vec3{}))
            errors << QStringLiteral("%1: spatial tangents on a non-spatial property").arg(at);
    }
}

} // namespace

bool Channel::isAnimated() const
{
    if (!keyframes.isEmpty())
        return true;
    for (const auto &list : separatedKeyframes) {
        if (!list.isEmpty())
            return true;
    }
    return false;
}

QStringList validateChannel(const Channel &c)
{
    QStringList errors;
    const QString name = c.property.isEmpty() ? QStringLiteral("<unnamed>") : c.property;
    if (c.property.isEmpty())
        errors << QStringLiteral("channel has no property path");
    if (c.dimensions < 1 || c.dimensions > kMaxDimensions) {
        errors << QStringLiteral("%1: dimensions must be 1-%2").arg(name).arg(kMaxDimensions);
        return errors;
    }
    if (c.kind == ChannelKind::Spatial && c.dimensions != 2 && c.dimensions != 3)
        errors << QStringLiteral("%1: spatial channels have 2 or 3 dimensions").arg(name);
    if (c.kind == ChannelKind::Orientation && c.dimensions != 3)
        errors << QStringLiteral("%1: orientation channels have 3 dimensions").arg(name);
    if (c.staticValue)
        validateValue(*c.staticValue, c.dimensions, QStringLiteral("%1 static value").arg(name), errors);
    const QString exprAt = QStringLiteral("%1 expression").arg(name);
    for (qsizetype i = 0; i < c.expression.hostSamples.size(); ++i) {
        const ExpressionSample &s = c.expression.hostSamples.at(i);
        const QString at = QStringLiteral("%1 sample %2").arg(exprAt).arg(i);
        if (!std::isfinite(s.time))
            errors << QStringLiteral("%1: time is not finite").arg(at);
        if (i > 0 && !(s.time > c.expression.hostSamples.at(i - 1).time))
            errors << QStringLiteral("%1: times must be strictly increasing").arg(at);
        validateValue(s.value, c.dimensions, at, errors);
    }
    if (c.separated) {
        if (c.kind != ChannelKind::Generic)
            errors << QStringLiteral("%1: separated dimensions are generic scalar tracks").arg(name);
        if (c.dimensions < 2)
            errors << QStringLiteral("%1: only multi-dimensional properties can be separated").arg(name);
        if (!c.keyframes.isEmpty())
            errors << QStringLiteral("%1: separated channel must keep keys per dimension").arg(name);
        if (c.separatedKeyframes.size() != c.dimensions)
            errors << QStringLiteral("%1: expected %2 dimension tracks").arg(name).arg(c.dimensions);
        for (qsizetype d = 0; d < c.separatedKeyframes.size(); ++d) {
            // Separated dimensions are independent scalar, non-spatial tracks.
            validateKeyframes(c.separatedKeyframes.at(d), 1, ChannelKind::Generic,
                              QStringLiteral("%1[%2]").arg(name).arg(d), errors);
        }
    } else {
        if (!c.separatedKeyframes.isEmpty())
            errors << QStringLiteral("%1: dimension tracks on a non-separated channel").arg(name);
        validateKeyframes(c.keyframes, c.dimensions, c.kind, name, errors);
    }
    return errors;
}

const Channel *AnimationContainer::channel(QAnyStringView property) const
{
    for (const Channel &c : m_channels) {
        if (QAnyStringView::equal(c.property, property))
            return &c;
    }
    return nullptr;
}

bool AnimationContainer::setChannel(const Channel &channel, QString *error)
{
    const QStringList errors = validateChannel(channel);
    if (!errors.isEmpty()) {
        if (error)
            *error = errors.join(QStringLiteral("; "));
        return false;
    }
    for (Channel &c : m_channels) {
        if (c.property == channel.property) {
            c = channel;
            return true;
        }
    }
    m_channels.append(channel);
    return true;
}

bool AnimationContainer::removeChannel(QAnyStringView property)
{
    for (qsizetype i = 0; i < m_channels.size(); ++i) {
        if (QAnyStringView::equal(m_channels.at(i).property, property)) {
            m_channels.removeAt(i);
            return true;
        }
    }
    return false;
}

QStringList AnimationContainer::validate() const
{
    QStringList errors;
    QSet<QString> seen;
    for (const Channel &c : m_channels) {
        if (seen.contains(c.property))
            errors << QStringLiteral("duplicate channel %1").arg(c.property);
        seen.insert(c.property);
        errors << validateChannel(c);
    }
    return errors;
}

QString interpolationName(Interpolation interpolation)
{
    switch (interpolation) {
    case Interpolation::Linear:
        return QStringLiteral("linear");
    case Interpolation::Bezier:
        return QStringLiteral("bezier");
    case Interpolation::Hold:
        return QStringLiteral("hold");
    }
    return QStringLiteral("linear");
}

bool interpolationFromName(QStringView name, Interpolation *out)
{
    for (Interpolation i : {Interpolation::Linear, Interpolation::Bezier, Interpolation::Hold}) {
        if (name == interpolationName(i)) {
            *out = i;
            return true;
        }
    }
    return false;
}

QString channelKindName(ChannelKind kind)
{
    switch (kind) {
    case ChannelKind::Generic:
        return QStringLiteral("generic");
    case ChannelKind::Spatial:
        return QStringLiteral("spatial");
    case ChannelKind::Orientation:
        return QStringLiteral("orientation");
    }
    return QStringLiteral("generic");
}

bool channelKindFromName(QStringView name, ChannelKind *out)
{
    for (ChannelKind k : {ChannelKind::Generic, ChannelKind::Spatial, ChannelKind::Orientation}) {
        if (name == channelKindName(k)) {
            *out = k;
            return true;
        }
    }
    return false;
}

} // namespace spatialae::anim

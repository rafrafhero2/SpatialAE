#include "Sync/AeTimeSampling.h"

#include "Animation/Sampling.h"

#include <algorithm>
#include <cmath>

namespace spatialae::sync {

namespace {

anim::Interpolation interpolationOf(const QString &name)
{
    if (name == QLatin1String("bezier"))
        return anim::Interpolation::Bezier;
    if (name == QLatin1String("hold"))
        return anim::Interpolation::Hold;
    return anim::Interpolation::Linear; // "linear", and "other" (none of AE's three)
}

QList<anim::TemporalEase> easesOf(const QList<AeEase> &eases)
{
    QList<anim::TemporalEase> out;
    out.reserve(eases.size());
    for (const AeEase &e : eases)
        out.append({e.speed, e.influence});
    return out;
}

math::Vec3 vec(const QList<double> &v)
{
    return {v.value(0), v.value(1), v.value(2)};
}

// Samples `keys` and writes the first `count` numbers into `out`.
void sampleInto(const QList<AeKeyframe> &keys, anim::ChannelKind kind, double seconds, QList<double> &out,
                bool *missingTangents)
{
    const int dims = static_cast<int>(std::clamp<qsizetype>(keys.front().value.size(), 1, anim::kMaxDimensions));
    const anim::Value v = anim::sampleKeyframes(aeKeysToAnim(keys, kind, missingTangents), kind, dims, seconds);
    while (out.size() < dims)
        out.append(0.0);
    for (int i = 0; i < dims; ++i)
        out[i] = v.v[static_cast<std::size_t>(i)];
}

} // namespace

anim::ChannelKind aeChannelKind(AeEditProperty property, const AeProperty &p)
{
    if (property == AeEditProperty::Orientation)
        return anim::ChannelKind::Orientation;
    if (!p.separated && (property == AeEditProperty::Position || property == AeEditProperty::AnchorPoint)
        && p.streamType.contains(QLatin1String("spatial")))
        return anim::ChannelKind::Spatial;
    return anim::ChannelKind::Generic;
}

QList<anim::Keyframe> aeKeysToAnim(const QList<AeKeyframe> &keys, anim::ChannelKind kind, bool *missingTangents)
{
    QList<anim::Keyframe> out;
    out.reserve(keys.size());
    for (const AeKeyframe &k : keys) {
        anim::Keyframe a;
        a.time = k.t.seconds();
        a.value.dimensions = static_cast<int>(std::clamp<qsizetype>(k.value.size(), 1, anim::kMaxDimensions));
        for (int i = 0; i < a.value.dimensions; ++i)
            a.value.v[static_cast<std::size_t>(i)] = k.value[i];
        a.inInterpolation = interpolationOf(k.in);
        a.outInterpolation = interpolationOf(k.out);
        a.inEase = easesOf(k.inEase);
        a.outEase = easesOf(k.outEase);
        a.temporalContinuous = k.flags.contains(QLatin1String("temporalContinuous"));
        a.temporalAutoBezier = k.flags.contains(QLatin1String("temporalAutoBezier"));
        a.spatialContinuous = k.flags.contains(QLatin1String("spatialContinuous"));
        a.spatialAutoBezier = k.flags.contains(QLatin1String("spatialAutoBezier"));
        a.roving = k.flags.contains(QLatin1String("roving"));
        if (kind == anim::ChannelKind::Spatial) {
            if (k.inTangent.isEmpty() || k.outTangent.isEmpty()) {
                if (missingTangents && keys.size() > 1)
                    *missingTangents = true;
            } else {
                a.inTangent = vec(k.inTangent);
                a.outTangent = vec(k.outTangent);
            }
        }
        out.append(std::move(a));
    }
    return out;
}

AeTimeSample aeSnapshotAtTime(const AeCompSnapshot &snapshot, double seconds, std::optional<AeTime> exact)
{
    AeTimeSample r;
    r.snapshot = snapshot;
    const bool readTime = std::abs(seconds - snapshot.comp.currentTime) < 1e-9;
    r.snapshot.comp.currentTime = seconds;
    r.snapshot.comp.currentTimeExact = exact;
    if (readTime)
        r.snapshot.comp.currentTimeExact = exact ? exact : snapshot.comp.currentTimeExact;
    for (AeLayer &layer : r.snapshot.layers) {
        // At the read time AE's values are exact as read; SpatialAe's own
        // layers were never read: their keys give their values at any time.
        if (readTime && !layer.isNative())
            continue;
        layer.toWorld.reset(); // AE's matrix is the read time's
        for (const AeEditProperty prop : kAeEditProperties) {
            AeProperty &p = aeLayerProperty(layer, prop);
            if (!p.present || (p.keys == 0 && !(p.hasExpression && p.expressionEnabled)))
                continue;
            if (p.hasExpression && p.expressionEnabled) {
                ++r.expressionsNotEvaluated;
                continue;
            }
            if (!p.keyframesListed || p.keyframesTruncated) {
                ++r.keysNotListed;
                continue;
            }
            const anim::ChannelKind kind = aeChannelKind(prop, p);
            bool missing = false;
            if (p.separated) {
                for (qsizetype d = 0; d < p.dimensions.size(); ++d) {
                    AeDimension &dim = p.dimensions[d];
                    if (dim.hasExpression && dim.expressionEnabled) {
                        ++r.expressionsNotEvaluated;
                        continue;
                    }
                    if (dim.keyframes.isEmpty())
                        continue;
                    sampleInto(dim.keyframes, anim::ChannelKind::Generic, seconds, dim.value, nullptr);
                    if (d < p.value.size() && !dim.value.isEmpty())
                        p.value[d] = dim.value.front();
                }
                continue;
            }
            if (p.keyframes.isEmpty())
                continue;
            sampleInto(p.keyframes, kind, seconds, p.value, &missing);
            if (missing)
                ++r.pathsWithoutTangents;
        }
    }
    return r;
}

} // namespace spatialae::sync

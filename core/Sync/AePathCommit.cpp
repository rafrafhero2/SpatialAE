#include "Sync/AePathCommit.h"

#include <algorithm>
#include <cmath>

namespace spatialae::sync {

namespace {

constexpr double kDefaultInfluence = 16.666667;

AeEase easeOf(const QList<anim::TemporalEase> &eases)
{
    if (eases.isEmpty())
        return {};
    const anim::TemporalEase &e = eases.front();
    // The unused side of the first and last key: AE ignores it, but takes
    // influences of 0.1-100 % only.
    const double influence = e.influence >= 0.1 ? std::min(e.influence, 100.0) : kDefaultInfluence;
    return {e.speed, influence};
}

QString aeInterpolationName(anim::Interpolation i)
{
    switch (i) {
    case anim::Interpolation::Linear: return QStringLiteral("linear");
    case anim::Interpolation::Hold: return QStringLiteral("hold");
    case anim::Interpolation::Bezier: break;
    }
    return QStringLiteral("bezier");
}

QList<double> numbers(const anim::Value &v)
{
    QList<double> out;
    for (int i = 0; i < v.dimensions; ++i)
        out.append(v.v[static_cast<std::size_t>(i)]);
    return out;
}

} // namespace

AePathCommitPlan planPathOnCamera(const AeEditSession &session, qint64 layerId, const camera::PathKeys &keys,
                                  bool replaceInRange)
{
    AePathCommitPlan plan;
    const auto fail = [&](const QString &why) {
        plan.error = why;
        return plan;
    };
    if (!session.hasBase())
        return fail(QStringLiteral("no composition has been read"));
    // As it will be after the pending edits (a new camera, a new parent).
    const AeCompSnapshot pending = session.preview();
    const AeLayer *layer = nullptr;
    for (const AeLayer &l : pending.layers)
        if (l.id == layerId)
            layer = &l;
    if (!layer || !layer->isCamera())
        return fail(QStringLiteral("that After Effects camera is no longer in the comp"));
    if (!layer->lookAtPointOfInterest)
        return fail(QStringLiteral("\u201c%1\u201d is a one-node camera: a path needs a two-node camera "
                                   "(Auto-Orient towards Point of Interest)").arg(layer->name));
    if (layer->parentId != 0)
        return fail(QStringLiteral("\u201c%1\u201d has a parent: paths are written to unparented cameras only "
                                   "(the path is in comp space)").arg(layer->name));
    if (keys.position.size() < 2)
        return fail(QStringLiteral("the path needs at least two points"));
    const auto frame = session.base().comp.frameDurationExact;
    if (!frame || frame->value <= 0 || frame->scale <= 0)
        return fail(QStringLiteral("this read has no exact frame timing; read the composition again"));
    const double frameSeconds = frame->seconds();
    const auto aeTime = [&](double seconds) {
        return AeTime{static_cast<qint64>(std::llround(seconds / frameSeconds)) * frame->value, frame->scale};
    };

    struct Channel
    {
        AeEditProperty property;
        const QList<anim::Keyframe> *keys;
        bool spatial;
        const char *label;
    };
    QList<Channel> channels{{AeEditProperty::Position, &keys.position, true, "Position"},
                            {AeEditProperty::AnchorPoint, &keys.pointOfInterest, true, "Point of Interest"}};
    if (!keys.zoom.isEmpty())
        channels.append({AeEditProperty::Zoom, &keys.zoom, false, "Zoom"});
    if (!keys.roll.isEmpty())
        channels.append({AeEditProperty::RotationZ, &keys.roll, false, "Z Rotation"});
    if (keys.depthOfField && !keys.focusDistance.isEmpty())
        channels.append({AeEditProperty::FocusDistance, &keys.focusDistance, false, "Focus Distance"});
    if (keys.depthOfField && !keys.aperture.isEmpty())
        channels.append({AeEditProperty::Aperture, &keys.aperture, false, "Aperture"});

    if (keys.end() > session.base().comp.duration + 1e-9)
        return fail(QStringLiteral("the path ends at %1 s, after the composition's end (%2 s); shorten it or move "
                                   "its start").arg(keys.end(), 0, 'f', 2).arg(session.base().comp.duration, 0, 'f', 2));
    const AeTime first = aeTime(keys.start());
    const AeTime last = aeTime(keys.end());
    for (const Channel &c : channels) {
        const AeTarget t{layerId, c.property, -1};
        const AeProperty &p = aeLayerProperty(*layer, c.property);
        if (!p.present)
            return fail(QStringLiteral("\u201c%1\u201d has no %2").arg(layer->name, QLatin1String(c.label)));
        if (p.separated)
            return fail(QStringLiteral("\u201c%1\u201d %2 has separated dimensions; join them in After Effects first")
                            .arg(layer->name, QLatin1String(c.label)));
        if (p.hasExpression && p.expressionEnabled)
            return fail(QStringLiteral("\u201c%1\u201d %2 has an expression; SpatialAe keeps expressions and does not "
                                       "write under them").arg(layer->name, QLatin1String(c.label)));
        if (const QString why = session.whyNotEditable(t); !why.isEmpty())
            return fail(why);
        if (const QString why = session.whyNoKeyEdits(t); !why.isEmpty())
            return fail(why);
        // After Effects' keys in the path's range (as they will be after the
        // other pending edits).
        int inRange = 0;
        for (const AeKeyframe &k : session.keyframes(t)) {
            if (k.t < first || last < k.t)
                continue;
            ++inRange;
            plan.deletions.append({t, k.t});
        }
        if (inRange > 0)
            plan.keysInRange << QStringLiteral("%1: %2 key%3").arg(QLatin1String(c.label)).arg(inRange).arg(inRange == 1 ? "" : "s");
        for (const anim::Keyframe &k : *c.keys) {
            AePathKeyEdit e;
            e.target = t;
            e.time = aeTime(k.time);
            e.value = numbers(k.value);
            AeKeyInterpolation &i = e.interpolation;
            i.in = aeInterpolationName(k.inInterpolation);
            i.out = aeInterpolationName(k.outInterpolation);
            i.inEase = {easeOf(k.inEase)};
            i.outEase = {easeOf(k.outEase)};
            i.temporalContinuous = k.temporalContinuous;
            i.temporalAutoBezier = false;
            if (c.spatial) {
                i.inTangent = {k.inTangent.x, k.inTangent.y, k.inTangent.z};
                i.outTangent = {k.outTangent.x, k.outTangent.y, k.outTangent.z};
                i.spatialContinuous = k.spatialContinuous;
            }
            plan.keys.append(std::move(e));
        }
    }
    if (!plan.keysInRange.isEmpty() && !replaceInRange) {
        plan.deletions.clear();
        plan.keys.clear();
        return fail(QStringLiteral("\u201c%1\u201d already has keys between %2 and %3 (%4). Tick \u201cReplace keys in "
                                   "the path's range\u201d to replace them; keys outside the range stay.")
                        .arg(layer->name)
                        .arg(keys.start(), 0, 'f', 2)
                        .arg(keys.end(), 0, 'f', 2)
                        .arg(plan.keysInRange.join(QStringLiteral(", "))));
    }
    return plan;
}

} // namespace spatialae::sync

#include "Application/AeCepSelfTest.h"

#include "AeCompReader.h"
#include "AeLink.h"
#include "AeRouter.h"
#include "Diagnostics/Logging.h"
#include "Protocol.h"
#include "Sync/AeCompSnapshot.h"
#include "Sync/AeSceneImport.h"
#include "Sync/AeSync.h"

#include <QtCore/QEventLoop>
#include <QtCore/QJsonArray>
#include <QtCore/QTimer>

#include <cmath>
#include <optional>

namespace spatialae::app {

using ae::AeLink;
using ipc::Json;
using ipc::Message;
using sync::AeCompSnapshot;
using sync::AeLayer;
using sync::AeProperty;

namespace {

class Checks
{
public:
    void check(bool ok, const QString &what, const QString &detail = {})
    {
        if (ok) {
            ++m_pass;
            qCInfo(lcApp).noquote() << "PASS" << what << detail;
        } else {
            ++m_fail;
            qCWarning(lcApp).noquote() << "FAIL" << what << detail;
        }
    }
    static void note(const QString &what) { qCInfo(lcApp).noquote() << "NOTE" << what; }
    [[nodiscard]] int pass() const { return m_pass; }
    [[nodiscard]] int fail() const { return m_fail; }

private:
    int m_pass = 0;
    int m_fail = 0;
};

bool waitConnected(AeLink &link, int timeoutMs)
{
    if (link.state() == AeLink::State::Connected)
        return true;
    QEventLoop loop;
    QObject::connect(&link, &AeLink::stateChanged, &loop, [&] {
        if (link.state() == AeLink::State::Connected)
            loop.quit();
    });
    QTimer::singleShot(timeoutMs, &loop, &QEventLoop::quit);
    loop.exec();
    return link.state() == AeLink::State::Connected;
}

Message call(AeLink &link, std::string_view method, Json params, int timeoutMs = 20000)
{
    QEventLoop loop;
    std::optional<Message> reply;
    link.request(QString::fromLatin1(method.data(), static_cast<qsizetype>(method.size())), std::move(params), &loop,
                 [&](const Message &m, qint64) {
                     reply = m;
                     loop.quit();
                 },
                 timeoutMs);
    if (!reply)
        loop.exec();
    return *reply;
}

QString errorText(const Message &m)
{
    return QStringLiteral("%1: %2").arg(QString::fromLatin1(ipc::errorCodeName(*m.errorCode).data()),
                                        QString::fromStdString(m.errorMessage));
}

struct Read
{
    std::optional<AeCompSnapshot> snapshot;
    QJsonObject data;
    QString error;
};

Read readComp(AeLink &link, qint64 compId)
{
    ae::AeRouter router(&link, nullptr);
    ae::AeCompReader reader(&router);
    QEventLoop loop;
    Read r;
    QObject::connect(&reader, &ae::AeCompReader::finished, &loop, [&](const QJsonObject &data) {
        r.data = data;
        sync::AeParseResult parsed = sync::parseAeComp(data);
        if (parsed.snapshot)
            r.snapshot = std::move(*parsed.snapshot);
        else
            r.error = QStringLiteral("rejected by the parser: ") + parsed.error;
        loop.quit();
    });
    QObject::connect(&reader, &ae::AeCompReader::failed, &loop, [&](const QString &code, const QString &message) {
        r.error = code + QStringLiteral(": ") + message;
        loop.quit();
    });
    reader.read(compId);
    loop.exec();
    return r;
}

bool near(double a, double b)
{
    return std::fabs(a - b) <= 1e-4 * std::max(1.0, std::max(std::fabs(a), std::fabs(b)));
}

bool nearList(const QList<double> &a, const QList<double> &b)
{
    if (a.size() != b.size())
        return false;
    for (qsizetype i = 0; i < a.size(); ++i)
        if (!near(a[i], b[i]))
            return false;
    return true;
}

QString list(const QList<double> &v)
{
    QStringList s;
    for (double d : v)
        s << QString::number(d, 'g', 10);
    return QLatin1Char('[') + s.join(QStringLiteral(", ")) + QLatin1Char(']');
}

// Differences between one property as read natively and through CEP.
QStringList compareProperty(const QString &name, const AeProperty &n, const AeProperty &c)
{
    QStringList d;
    if (n.present != c.present)
        return {QStringLiteral("%1 present %2 / %3").arg(name).arg(n.present).arg(c.present)};
    if (!n.present)
        return {};
    if (n.streamType != c.streamType)
        d << QStringLiteral("%1 streamType %2 / %3").arg(name, n.streamType, c.streamType);
    if (!nearList(n.value, c.value))
        d << QStringLiteral("%1 value %2 / %3").arg(name, list(n.value), list(c.value));
    if (!n.preExpressionValue.isEmpty() && !nearList(n.preExpressionValue, c.preExpressionValue))
        d << QStringLiteral("%1 preExpressionValue %2 / %3").arg(name, list(n.preExpressionValue), list(c.preExpressionValue));
    if (n.keys != c.keys)
        d << QStringLiteral("%1 keys %2 / %3").arg(name).arg(n.keys).arg(c.keys);
    if (n.separated != c.separated)
        d << QStringLiteral("%1 separated %2 / %3").arg(name).arg(n.separated).arg(c.separated);
    if (n.hasExpression != c.hasExpression || n.expressionEnabled != c.expressionEnabled ||
        (!n.expressionTruncated && n.expression != c.expression))
        d << QStringLiteral("%1 expression differs").arg(name);
    if (n.keyframes.size() != c.keyframes.size()) {
        d << QStringLiteral("%1 listed keyframes %2 / %3").arg(name).arg(n.keyframes.size()).arg(c.keyframes.size());
    } else {
        for (qsizetype i = 0; i < n.keyframes.size(); ++i) {
            const auto &a = n.keyframes[i];
            const auto &b = c.keyframes[i];
            if (std::fabs(a.t.seconds() - b.t.seconds()) > 1e-5)
                d << QStringLiteral("%1 key %2 time %3 / %4").arg(name).arg(i).arg(a.t.seconds()).arg(b.t.seconds());
            if (!nearList(a.value, b.value))
                d << QStringLiteral("%1 key %2 value %3 / %4").arg(name).arg(i).arg(list(a.value), list(b.value));
            if (a.in != b.in || a.out != b.out)
                d << QStringLiteral("%1 key %2 interpolation %3-%4 / %5-%6").arg(name).arg(i).arg(a.in, a.out, b.in, b.out);
            if (a.inEase.size() != b.inEase.size() || a.outEase.size() != b.outEase.size()) {
                d << QStringLiteral("%1 key %2 ease dimensions differ").arg(name).arg(i);
            } else {
                for (qsizetype e = 0; e < a.inEase.size(); ++e)
                    if (!near(a.inEase[e].speed, b.inEase[e].speed) || !near(a.inEase[e].influence, b.inEase[e].influence) ||
                        !near(a.outEase[e].speed, b.outEase[e].speed) ||
                        !near(a.outEase[e].influence, b.outEase[e].influence))
                        d << QStringLiteral("%1 key %2 ease %3 differs").arg(name).arg(i).arg(e);
            }
            if (QSet<QString>(a.flags.begin(), a.flags.end()) != QSet<QString>(b.flags.begin(), b.flags.end()))
                d << QStringLiteral("%1 key %2 flags %3 / %4")
                         .arg(name)
                         .arg(i)
                         .arg(a.flags.join(QLatin1Char(',')), b.flags.join(QLatin1Char(',')));
        }
    }
    if (n.dimensions.size() != c.dimensions.size()) {
        d << QStringLiteral("%1 dimensions %2 / %3").arg(name).arg(n.dimensions.size()).arg(c.dimensions.size());
    } else {
        for (qsizetype i = 0; i < n.dimensions.size(); ++i)
            if (!nearList(n.dimensions[i].value, c.dimensions[i].value) || n.dimensions[i].keys != c.dimensions[i].keys ||
                n.dimensions[i].keyframes.size() != c.dimensions[i].keyframes.size())
                d << QStringLiteral("%1 dimension %2 differs").arg(name).arg(i);
    }
    return d;
}

QStringList compareLayer(const AeLayer &n, const AeLayer &c)
{
    QStringList d;
    auto same = [&](const QString &what, const auto &a, const auto &b) {
        if (a != b)
            d << QStringLiteral("%1 %2 / %3").arg(what, QVariant::fromValue(a).toString(), QVariant::fromValue(b).toString());
    };
    same(QStringLiteral("index"), n.index, c.index);
    same(QStringLiteral("name"), n.name, c.name);
    same(QStringLiteral("sourceName"), n.sourceName, c.sourceName);
    same(QStringLiteral("objectType"), n.objectType, c.objectType);
    same(QStringLiteral("parent"), n.parentId, c.parentId);
    // Flags the panel can read (docs/ae-integration-capabilities.md).
    static const QStringList kFlags{QStringLiteral("videoActive"), QStringLiteral("locked"), QStringLiteral("shy"),
                                    QStringLiteral("is3D"), QStringLiteral("null"), QStringLiteral("adjustment"),
                                    QStringLiteral("guide"), QStringLiteral("lookAtPointOfInterest"),
                                    QStringLiteral("autoOrientAlongPath"), QStringLiteral("solo"),
                                    QStringLiteral("motionBlur"), QStringLiteral("effectsActive"),
                                    QStringLiteral("timeRemapping"), QStringLiteral("collapse"),
                                    QStringLiteral("environment")};
    for (const QString &f : kFlags)
        if (n.flags.contains(f) != c.flags.contains(f))
            d << QStringLiteral("flag %1 %2 / %3").arg(f).arg(n.flags.contains(f)).arg(c.flags.contains(f));
    if (!near(n.inPoint, c.inPoint) || !near(n.duration, c.duration) || !near(n.startTime, c.startTime) ||
        !near(n.stretch, c.stretch))
        d << QStringLiteral("timing differs");
    if (n.source.has_value() != c.source.has_value()) {
        d << QStringLiteral("source present %1 / %2").arg(n.source.has_value()).arg(c.source.has_value());
    } else if (n.source) {
        same(QStringLiteral("source kind"), n.source->kind, c.source->kind);
        same(QStringLiteral("source name"), n.source->name, c.source->name);
        same(QStringLiteral("source width"), n.source->width, c.source->width);
        same(QStringLiteral("source height"), n.source->height, c.source->height);
    }
    same(QStringLiteral("lightType"), n.lightType, c.lightType);
    const std::pair<const char *, AeProperty AeLayer::*> props[] = {
        {"anchorPoint", &AeLayer::anchorPoint}, {"position", &AeLayer::position},   {"scale", &AeLayer::scale},
        {"orientation", &AeLayer::orientation}, {"rotationX", &AeLayer::rotationX}, {"rotationY", &AeLayer::rotationY},
        {"rotationZ", &AeLayer::rotationZ},     {"opacity", &AeLayer::opacity},     {"zoom", &AeLayer::zoom},
        {"depthOfField", &AeLayer::depthOfField}, {"focusDistance", &AeLayer::focusDistance},
        {"aperture", &AeLayer::aperture},       {"blurLevel", &AeLayer::blurLevel}, {"intensity", &AeLayer::intensity},
        {"color", &AeLayer::color},             {"coneAngle", &AeLayer::coneAngle},
        {"coneFeather", &AeLayer::coneFeather}, {"castsShadows", &AeLayer::castsShadows},
    };
    for (const auto &[name, member] : props)
        d << compareProperty(QString::fromLatin1(name), n.*member, c.*member);
    return d;
}

QString layerName(const AeLayer &l)
{
    return QStringLiteral("%1 \u201c%2\u201d").arg(l.id).arg(l.name.isEmpty() ? l.sourceName : l.name);
}

} // namespace

int runAeCepSelfTest(AeLink &native, AeLink &cep)
{
    Checks checks;
    qCInfo(lcApp).noquote() << "CEP self-test: waiting for the SpatialAe plug-in and the SpatialAe panel "
                               "(Window > Extensions > SpatialAe in After Effects)";
    const bool nativeUp = waitConnected(native, 20000);
    checks.check(nativeUp, QStringLiteral("native Bridge connected"), native.detail());
    const bool cepUp = waitConnected(cep, 60000);
    checks.check(cepUp, QStringLiteral("CEP panel connected"), cep.detail());
    if (!nativeUp || !cepUp) {
        qCWarning(lcApp).noquote() << "CEP self-test:" << checks.pass() << "passed," << checks.fail() << "failed";
        return 1;
    }
    const auto m = [](std::string_view s) { return QString::fromLatin1(s.data(), static_cast<qsizetype>(s.size())); };
    checks.check(cep.supports(m(ipc::method::kProjectInfo)) && cep.supports(m(ipc::method::kReadComp)) &&
                     cep.supports(m(ipc::method::kCompState)) && cep.supports(m(ipc::method::kActiveCamera)),
                 QStringLiteral("the panel lists the read methods and ae.getActiveCamera"));
    checks.check(!cep.supports(m(ipc::method::kApplyEdits)), QStringLiteral("the panel does not list ae.applyEdits"));
    const Message write = call(cep, ipc::method::kApplyEdits, Json(Json::Object{}));
    checks.check(write.isError() && *write.errorCode == ipc::ErrorCode::UnknownMethod,
                 QStringLiteral("the panel refuses ae.applyEdits"), write.isError() ? errorText(write) : QString());

    // Project.
    const Message pn = call(native, ipc::method::kProjectInfo, Json(Json::Object{}));
    const Message pc = call(cep, ipc::method::kProjectInfo, Json(Json::Object{}));
    checks.check(!pn.isError() && !pc.isError(), QStringLiteral("both answer ae.getProjectInfo"),
                 pc.isError() ? errorText(pc) : (pn.isError() ? errorText(pn) : QString()));
    if (!pn.isError() && !pc.isError()) {
        for (const char *key : {"open", "name", "path", "itemCount", "compCount"})
            checks.check(pn.result[key] == pc.result[key], QStringLiteral("project %1 matches").arg(QLatin1String(key)),
                         QString::fromStdString(pn.result[key].dump() + " / " + pc.result[key].dump()));
        const Json &an = pn.result["activeItem"];
        const Json &ac = pc.result["activeItem"];
        checks.check(an["id"] == ac["id"] && an["type"] == ac["type"] && an["name"] == ac["name"] &&
                         an["layerCount"] == ac["layerCount"],
                     QStringLiteral("active item matches"),
                     QString::fromStdString(pn.result["activeItem"].dump() + " / " + pc.result["activeItem"].dump()));
    }

    // The active comp, read in full through both.
    const Read rn = readComp(native, 0);
    const Read rc = readComp(cep, 0);
    checks.check(rn.snapshot.has_value(), QStringLiteral("native read"), rn.error);
    checks.check(rc.snapshot.has_value(), QStringLiteral("CEP read parses"), rc.error);
    if (rn.snapshot && rc.snapshot) {
        const AeCompSnapshot &n = *rn.snapshot;
        const AeCompSnapshot &c = *rc.snapshot;
        qCInfo(lcApp).noquote() << QStringLiteral("comp \u201c%1\u201d: %2 layers; After Effects time: native %3 ms, "
                                                  "CEP %4 ms")
                                       .arg(n.comp.name)
                                       .arg(n.layers.size())
                                       .arg(rn.data.value(QStringLiteral("readMs")).toDouble(), 0, 'f', 1)
                                       .arg(rc.data.value(QStringLiteral("readMs")).toDouble(), 0, 'f', 1);
        checks.check(c.comp.record.value(QStringLiteral("adapter")).toString() == QLatin1String("cep"),
                     QStringLiteral("CEP read is marked adapter \"cep\""));
        checks.check(n.comp.id == c.comp.id && n.comp.name == c.comp.name && n.comp.width == c.comp.width &&
                         n.comp.height == c.comp.height && near(n.comp.pixelAspect, c.comp.pixelAspect) &&
                         near(n.comp.frameRate, c.comp.frameRate) && near(n.comp.duration, c.comp.duration) &&
                         near(n.comp.currentTime, c.comp.currentTime) &&
                         near(n.comp.displayStartTime, c.comp.displayStartTime) && n.comp.layerCount == c.comp.layerCount,
                     QStringLiteral("comp settings match"));
        checks.check(sync::sameProject(sync::projectOf(n.comp), sync::projectOf(c.comp)),
                     QStringLiteral("project identity matches"));
        checks.check(n.layers.size() == c.layers.size(), QStringLiteral("layer count matches"));
        int identical = 0;
        for (qsizetype i = 0; i < std::min(n.layers.size(), c.layers.size()); ++i) {
            if (n.layers[i].id != c.layers[i].id) {
                checks.check(false, QStringLiteral("layer %1 id").arg(i),
                             QStringLiteral("%1 / %2").arg(n.layers[i].id).arg(c.layers[i].id));
                continue;
            }
            const QStringList d = compareLayer(n.layers[i], c.layers[i]);
            if (d.isEmpty())
                ++identical;
            else
                checks.check(false, QStringLiteral("layer %1").arg(layerName(n.layers[i])), d.join(QStringLiteral("; ")));
        }
        checks.check(identical == n.layers.size(), QStringLiteral("every layer matches"),
                     QStringLiteral("%1 of %2").arg(identical).arg(n.layers.size()));
        Checks::note(QStringLiteral("CEP reads have no toWorld matrix, no exact keyframe times (seconds only), no "
                                    "defaultCameraDistance and no film size; SpatialAe does not edit them"));

        // The scene SpatialAe builds from each must agree.
        const sync::AeImportResult in = sync::importAeComp(n);
        const sync::AeImportResult ic = sync::importAeComp(c);
        checks.check(in.ok() && ic.ok(), QStringLiteral("both reads import"), in.error + ic.error);

        // AE's active camera: only the panel can ask.
        Json params(Json::Object{});
        params.set("compId", static_cast<std::int64_t>(n.comp.id));
        const Message ac = call(cep, ipc::method::kActiveCamera, params);
        const auto layer = ac.isError() ? std::nullopt : ac.result["layerId"].asInteger(0, std::int64_t{1} << 53);
        for (const AeLayer &l : n.layers)
            qCInfo(lcApp).noquote() << QStringLiteral("layer %1: %2, %3, flags %4")
                                           .arg(l.id)
                                           .arg(layerName(l), l.objectType, l.flags.join(QLatin1Char(',')));
        checks.check(layer.has_value(), QStringLiteral("ae.getActiveCamera answers"),
                     ac.isError() ? errorText(ac) : QString::fromStdString(ac.result.dump()));
        if (layer && in.ok()) {
            qint64 derived = 0;
            for (auto it = in.objectForLayer.cbegin(); it != in.objectForLayer.cend(); ++it)
                if (it.value() == in.activeCamera)
                    derived = it.key();
            const bool isCamera = *layer == 0 || std::any_of(n.layers.cbegin(), n.layers.cend(), [&](const AeLayer &l) {
                                      return l.id == *layer && l.isCamera();
                                  });
            checks.check(isCamera, QStringLiteral("the active camera is a camera layer of the comp (or none)"));
            if (ac.result.contains("notCamera"))
                qCInfo(lcApp).noquote() << "MEASURED CompItem.activeCamera returned a camera that is not a camera layer of the comp:"
                                        << QString::fromStdString(ac.result["notCamera"].dump());
            qCInfo(lcApp).noquote() << QStringLiteral("MEASURED active camera at %1 s: AE (CEP) says layer %2, SpatialAe's "
                                                      "rule picks layer %3%4")
                                           .arg(n.comp.currentTime)
                                           .arg(*layer)
                                           .arg(derived)
                                           .arg(*layer == derived ? QStringLiteral(" (same)") : QStringLiteral(" (DIFFERENT)"));
        }
    }

    // Change detection: same comp, project and layer order through both.
    const Message sn = call(native, ipc::method::kCompState, Json(Json::Object{}));
    const Message sc = call(cep, ipc::method::kCompState, Json(Json::Object{}));
    const auto stn = sn.isError() ? sync::AeCompStateParse{} : sync::parseAeCompState(ae::toQJsonValue(sn.result).toObject());
    const auto stc = sc.isError() ? sync::AeCompStateParse{} : sync::parseAeCompState(ae::toQJsonValue(sc.result).toObject());
    checks.check(stn.state.has_value() && stc.state.has_value(), QStringLiteral("both answer ae.compState"),
                 sc.isError() ? errorText(sc) : stc.error + stn.error);
    if (stn.state && stc.state) {
        checks.check(stn.state->activeCompId == stc.state->activeCompId && stn.state->compId == stc.state->compId &&
                         stn.state->project == stc.state->project && stn.state->layerIds == stc.state->layerIds,
                     QStringLiteral("compState matches (comp, project, layer order)"));
        qCInfo(lcApp).noquote() << QStringLiteral("compState After Effects time: native %1 ms, CEP %2 ms")
                                       .arg(stn.state->readMs, 0, 'f', 1)
                                       .arg(stc.state->readMs, 0, 'f', 1);
        if (rc.snapshot) {
            // The panel's fingerprints must match its own read, or every
            // poll would look like a change.
            const sync::AeSyncPlan plan = sync::planSync(*rc.snapshot, *stc.state);
            checks.check(plan.action == sync::AeSyncAction::None || (plan.action == sync::AeSyncAction::ReadLayers &&
                                                                     plan.layerIds.isEmpty()),
                         QStringLiteral("CEP compState agrees with the CEP read (no spurious changes)"), plan.reason);
        }
    }

    const bool ok = checks.fail() == 0;
    if (ok)
        qCInfo(lcApp).noquote() << "CEP self-test:" << checks.pass() << "passed, 0 failed";
    else
        qCWarning(lcApp).noquote() << "CEP self-test:" << checks.pass() << "passed," << checks.fail() << "failed";
    return ok ? 0 : 1;
}

} // namespace spatialae::app

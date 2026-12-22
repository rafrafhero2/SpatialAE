#include "Application/AeWriteSelfTest.h"

#include "AeCompReader.h"
#include "AeCompWriter.h"
#include "AeLink.h"
#include "AeRouter.h"
#include "Diagnostics/Logging.h"
#include "Sync/AeCompSnapshot.h"
#include "Sync/AeEdits.h"

#include <QtCore/QEventLoop>
#include <QtCore/QJsonArray>
#include <QtCore/QJsonDocument>
#include <QtCore/QTimer>

#include <cmath>
#include <optional>

namespace spatialae::app {

using ae::AeLink;
using namespace spatialae::sync;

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
    [[nodiscard]] int pass() const { return m_pass; }
    [[nodiscard]] int fail() const { return m_fail; }

private:
    int m_pass = 0;
    int m_fail = 0;
};

void measured(const QString &what)
{
    qCInfo(lcApp).noquote() << "MEASURED" << what;
}

bool waitForConnection(AeLink &link, int timeoutMs)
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

struct ReadResult
{
    std::optional<AeCompSnapshot> snapshot;
    QString error;
};

ReadResult readComp(AeLink &link, qint64 compId)
{
    ae::AeRouter router(&link, nullptr);
    ae::AeCompReader reader(&router);
    QEventLoop loop;
    ReadResult r;
    QObject::connect(&reader, &ae::AeCompReader::finished, &loop, [&](const QJsonObject &data) {
        AeParseResult parsed = parseAeComp(data);
        if (parsed.snapshot)
            r.snapshot = std::move(*parsed.snapshot);
        else
            r.error = parsed.error;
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

struct WriteResult
{
    bool ok = false;
    QJsonObject result;
    QString code, message;
};

WriteResult apply(AeLink &link, const QJsonObject &params)
{
    ae::AeRouter router(&link, nullptr);
    ae::AeCompWriter writer(&router);
    QEventLoop loop;
    WriteResult w;
    QObject::connect(&writer, &ae::AeCompWriter::finished, &loop, [&](const QJsonObject &result) {
        w.ok = true;
        w.result = result;
        loop.quit();
    });
    QObject::connect(&writer, &ae::AeCompWriter::failed, &loop, [&](const QString &code, const QString &message) {
        w.code = code;
        w.message = message;
        loop.quit();
    });
    if (!writer.apply(params)) {
        w.code = QStringLiteral("not_sent");
        return w;
    }
    loop.exec();
    return w;
}

const AeLayer *byName(const AeCompSnapshot &s, const QString &name)
{
    for (const AeLayer &l : s.layers)
        if (l.displayName() == name) // AE sends no name when the layer shows its source name
            return &l;
    return nullptr;
}

QString numbers(const QList<double> &v)
{
    QStringList parts;
    for (const double x : v)
        parts << QString::number(x, 'g', 10);
    return QStringLiteral("[%1]").arg(parts.join(QStringLiteral(", ")));
}

QString keyText(const AeKeyframe &k)
{
    QStringList ease;
    for (const AeEase &e : k.inEase)
        ease << QStringLiteral("in %1/%2%").arg(e.speed).arg(e.influence);
    for (const AeEase &e : k.outEase)
        ease << QStringLiteral("out %1/%2%").arg(e.speed).arg(e.influence);
    return QStringLiteral("t=%1/%2 value %3 %4/%5 (%6) flags [%7]")
        .arg(k.t.value)
        .arg(k.t.scale)
        .arg(numbers(k.value), k.in, k.out, ease.join(QStringLiteral(", ")), k.flags.join(QStringLiteral(", ")));
}

double matrixDifference(const math::Mat4 &a, const math::Mat4 &b)
{
    double d = 0.0;
    for (int i = 0; i < 16; ++i)
        d = std::max(d, std::fabs(a.m[i] - b.m[i]));
    return d;
}

QJsonObject rawRequest(qint64 compId, const QJsonArray &ops)
{
    return {{QStringLiteral("compId"), static_cast<double>(compId)},
            {QStringLiteral("label"), QStringLiteral("SpatialAe write test (should be refused)")},
            {QStringLiteral("ops"), ops}};
}

QJsonObject rawSetValue(qint64 layerId, const char *property, const QJsonValue &value)
{
    return {{QStringLiteral("op"), QStringLiteral("setValue")},
            {QStringLiteral("layerId"), static_cast<double>(layerId)},
            {QStringLiteral("property"), QString::fromLatin1(property)},
            {QStringLiteral("value"), value}};
}

class WriteTest
{
public:
    WriteTest(AeLink &link, Checks &checks) : m_link(link), m_checks(checks) {}

    bool start()
    {
        ReadResult r = readComp(m_link, 0);
        if (!r.snapshot) {
            m_checks.check(false, QStringLiteral("read the active comp"), r.error);
            return false;
        }
        if (r.snapshot->comp.name != QLatin1String(kWriteTestCompName)) {
            m_checks.check(false, QStringLiteral("the active comp is \"%1\"").arg(QLatin1String(kWriteTestCompName)),
                           QStringLiteral("it is \"%1\": open the comp built by build-write-test.jsx; nothing was "
                                          "changed")
                               .arg(r.snapshot->comp.name));
            return false;
        }
        if (!r.snapshot->comp.frameDurationExact || !r.snapshot->comp.currentTimeExact) {
            m_checks.check(false, QStringLiteral("exact comp times"),
                           QStringLiteral("the Bridge sent none: install the current SpatialAe Bridge"));
            return false;
        }
        for (const char *name : {"W Static", "W Keyed", "W Separated", "W Parent", "W Child", "W Locked",
                                 "W Expression", "W Flat"}) {
            if (!byName(*r.snapshot, QString::fromLatin1(name))) {
                m_checks.check(false, QStringLiteral("layer \"%1\" exists").arg(QLatin1String(name)),
                               QStringLiteral("run build-write-test.jsx again"));
                return false;
            }
        }
        // The steps below assume the comp as the script builds it: refuse a
        // comp an earlier run already changed (nothing is written).
        const AeCompSnapshot &c = *r.snapshot;
        const AeProperty &sep = byName(c, QStringLiteral("W Separated"))->position;
        const bool fresh = byName(c, QStringLiteral("W Child"))->parentId == 0 &&
                           byName(c, QStringLiteral("W Static"))->parentId == 0 &&
                           byName(c, QStringLiteral("W Static"))->position.value == QList<double>{960, 540, 0} &&
                           byName(c, QStringLiteral("W Keyed"))->position.keyframes.size() == 2 &&
                           byName(c, QStringLiteral("W Keyed"))->rotationZ.keyframes.isEmpty() &&
                           !sep.dimensions.isEmpty() && sep.dimensions[0].keyframes.size() == 2;
        if (!fresh) {
            m_checks.check(false, QStringLiteral("the comp is as build-write-test.jsx builds it"),
                           QStringLiteral("an earlier run changed it: run build-write-test.jsx again (delete the old "
                                          "folder first); nothing was changed"));
            return false;
        }
        m_compId = r.snapshot->comp.id;
        m_first = *r.snapshot;
        m_now = std::move(*r.snapshot);
        return true;
    }

    [[nodiscard]] const AeCompSnapshot &now() const { return m_now; }
    [[nodiscard]] const AeCompSnapshot &first() const { return m_first; }
    [[nodiscard]] qint64 compId() const { return m_compId; }
    [[nodiscard]] qint64 id(const char *name) const { return byName(m_now, QString::fromLatin1(name))->id; }
    [[nodiscard]] const AeLayer &layer(const char *name) const { return *byName(m_now, QString::fromLatin1(name)); }

    // Plans the session's edits, commits them, reads the comp back and
    // verifies. Returns whether all of it worked.
    bool commit(AeEditSession &session, const QString &what)
    {
        const int count = session.editCount();
        const AeCommitPlan plan = session.plan(QStringLiteral("SpatialAe write test: %1").arg(what).left(63));
        const WriteResult w = apply(m_link, plan.params);
        m_checks.check(w.ok, what + QStringLiteral(": ae.applyEdits"),
                       w.ok ? QStringLiteral("%1 edits as %2 ops, %3 applied, %4 ms")
                                  .arg(count)
                                  .arg(plan.opCount)
                                  .arg(w.result.value(QStringLiteral("applied")).toInt())
                                  .arg(w.result.value(QStringLiteral("writeMs")).toDouble(), 0, 'f', 1)
                            : w.code + QStringLiteral(": ") + w.message);
        if (!w.ok)
            return false;
        m_checks.check(w.result.value(QStringLiteral("verified")).toBool(), what + QStringLiteral(": Bridge read-back"),
                       w.result.value(QStringLiteral("verified")).toBool()
                           ? QString()
                           : QString::fromUtf8(QJsonDocument(w.result.value(QStringLiteral("results")).toArray())
                                                   .toJson(QJsonDocument::Compact))
                                 .left(2000));
        ReadResult r = readComp(m_link, m_compId);
        if (!r.snapshot) {
            m_checks.check(false, what + QStringLiteral(": read back"), r.error);
            return false;
        }
        const AeVerification v = session.verify(*r.snapshot);
        QStringList lines = v.notApplied;
        for (const QString &u : v.unexpected)
            lines << QStringLiteral("also changed: ") + u;
        m_checks.check(v.ok, what + QStringLiteral(": a new read matches (%1 checked)").arg(v.checked),
                       lines.join(QStringLiteral(" | ")));
        m_previous = m_now;
        m_now = std::move(*r.snapshot);
        return v.ok;
    }

    [[nodiscard]] const AeCompSnapshot &previous() const { return m_previous; }

    // A request that must be refused with `code`, leaving the comp unchanged.
    void expectRefused(const QString &what, const QJsonObject &params, const QString &code)
    {
        const WriteResult w = apply(m_link, params);
        m_checks.check(!w.ok && w.code == code, what + QStringLiteral(": refused as %1").arg(code),
                       w.ok ? QStringLiteral("it was applied") : w.code + QStringLiteral(": ") + w.message);
        ReadResult r = readComp(m_link, m_compId);
        if (!r.snapshot) {
            m_checks.check(false, what + QStringLiteral(": read back"), r.error);
            return;
        }
        // Nothing may have changed: an empty session verifies "unrelated".
        AeEditSession none;
        none.setBase(m_now);
        const AeVerification v = none.verify(*r.snapshot);
        m_checks.check(v.unexpected.isEmpty(), what + QStringLiteral(": the comp is unchanged"),
                       v.unexpected.join(QStringLiteral(" | ")));
        m_now = std::move(*r.snapshot);
    }

private:
    AeLink &m_link;
    Checks &m_checks;
    qint64 m_compId = 0;
    AeCompSnapshot m_first, m_now, m_previous;
};

} // namespace

int runAeWriteSelfTest(AeLink &link, int connectTimeoutMs)
{
    Checks checks;
    qCInfo(lcApp) << "Write self-test: waiting for After Effects";
    if (!waitForConnection(link, connectTimeoutMs)) {
        checks.check(false, QStringLiteral("connect to After Effects"));
        return 1;
    }
    WriteTest t(link, checks);
    if (!t.start())
        return 1;
    qCInfo(lcApp).noquote() << "Write self-test on comp" << t.compId() << "with" << t.now().layers.size() << "layers";
    const AeTime second{1, 1}, twoSeconds{2, 1};

    // --- 1. Static values ------------------------------------------------------
    {
        AeEditSession s;
        s.setBase(t.now());
        QStringList refused;
        refused << s.setValue({t.id("W Static"), AeEditProperty::Position}, {1000, 500, 50});
        refused << s.setValue({t.id("W Static"), AeEditProperty::Scale}, {120, 80, 100});
        refused << s.setValue({t.id("W Static"), AeEditProperty::Orientation}, {10, 380, 0}); // AE stores 20
        refused << s.setValue({t.id("W Static"), AeEditProperty::RotationX}, {-30});
        refused << s.setValue({t.id("W Static"), AeEditProperty::RotationZ}, {405});
        refused << s.setValue({t.id("W Static"), AeEditProperty::AnchorPoint}, {50, 60, 0});
        refused << s.setValue({t.id("W Flat"), AeEditProperty::Position}, {300, 200, 0});
        refused << s.setValue({t.id("W Flat"), AeEditProperty::RotationZ}, {10});
        refused.removeAll(QString());
        checks.check(refused.isEmpty(), QStringLiteral("static edits accepted"), refused.join(QStringLiteral(" | ")));
        t.commit(s, QStringLiteral("static values"));
        measured(QStringLiteral("Orientation [10, 380, 0] reads back as %1; Z Rotation 405 as %2")
                     .arg(numbers(t.layer("W Static").orientation.value), numbers(t.layer("W Static").rotationZ.value)));
    }

    // --- 2. Keyframes: insert, change, interpolation --------------------------
    {
        AeEditSession s;
        s.setBase(t.now());
        const AeTarget keyed{t.id("W Keyed"), AeEditProperty::Position};
        QStringList refused;
        refused << s.setKey(keyed, second, {900, 300, 0});                 // new key
        refused << s.setValue(keyed, {400, 540, 100});                      // the key at the current time (0)
        AeKeyInterpolation interp;
        interp.in = QStringLiteral("bezier");
        interp.out = QStringLiteral("hold");
        interp.inEase = {{0.0, 75.0}};
        interp.outEase = {{0.0, 33.0}};
        refused << s.setInterpolation(keyed, twoSeconds, interp);
        const AeTarget rot{t.id("W Keyed"), AeEditProperty::RotationZ};
        refused << s.setKey(rot, AeTime{0, 1}, {0});                         // first key on a static property
        refused << s.setKey(rot, twoSeconds, {90});
        AeKeyInterpolation linear;
        linear.in = linear.out = QStringLiteral("linear");
        refused << s.setInterpolation(rot, twoSeconds, linear);
        refused.removeAll(QString());
        checks.check(refused.isEmpty(), QStringLiteral("keyframe edits accepted"), refused.join(QStringLiteral(" | ")));
        // The new key's interpolation is AE's choice: compare without it.
        t.commit(s, QStringLiteral("keyframes"));
        for (const AeKeyframe &k : t.layer("W Keyed").position.keyframes)
            measured(QStringLiteral("W Keyed Position key %1").arg(keyText(k)));
        for (const AeKeyframe &k : t.layer("W Keyed").rotationZ.keyframes)
            measured(QStringLiteral("W Keyed Z Rotation key %1").arg(keyText(k)));
    }

    // --- 3. Keyframes: delete, down to none -----------------------------------
    {
        AeEditSession s;
        s.setBase(t.now());
        QStringList refused;
        refused << s.deleteKey({t.id("W Keyed"), AeEditProperty::Position}, second);
        const AeTarget x{t.id("W Separated"), AeEditProperty::Position, 0};
        for (const AeKeyframe &k : s.keyframes(x))
            refused << s.deleteKey(x, k.t);
        refused.removeAll(QString());
        checks.check(refused.isEmpty(), QStringLiteral("key deletions accepted"), refused.join(QStringLiteral(" | ")));
        const QList<double> before = t.layer("W Separated").position.value;
        t.commit(s, QStringLiteral("delete keys"));
        const AeProperty &p = t.layer("W Separated").position;
        measured(QStringLiteral("W Separated X Position after deleting every key: %1 keys, value %2 (at the current "
                                "time before: %3)")
                     .arg(p.dimensions.isEmpty() ? -1 : p.dimensions[0].keys)
                     .arg(p.dimensions.isEmpty() ? qQNaN() : p.dimensions[0].value.value(0))
                     .arg(before.value(0)));
    }

    // --- 4. Parent, keep values -------------------------------------------------
    {
        AeEditSession s;
        s.setBase(t.now());
        const AeLayer child = t.layer("W Child");
        checks.check(s.setParent(child.id, t.id("W Parent"), AeParentMode::KeepValues).isEmpty(),
                     QStringLiteral("parent (keep values) accepted"));
        if (t.commit(s, QStringLiteral("parent keep values"))) {
            const AeLayer &after = t.layer("W Child");
            checks.check(after.position.value == child.position.value,
                         QStringLiteral("keep values: Position unchanged"),
                         numbers(child.position.value) + QStringLiteral(" -> ") + numbers(after.position.value));
            checks.check(child.toWorld && after.toWorld && matrixDifference(*child.toWorld, *after.toWorld) > 1.0,
                         QStringLiteral("keep values: the layer moved with its parent"));
        }
    }

    // --- 5. Parent, keep position -------------------------------------------------
    for (const auto &[name, parent] : {std::pair{"W Child", ""}, std::pair{"W Static", "W Parent"}}) {
        AeEditSession s;
        s.setBase(t.now());
        const AeLayer before = t.layer(name);
        const qint64 parentId = parent[0] ? t.id(parent) : 0;
        const QString why = s.setParent(before.id, parentId, AeParentMode::KeepPosition);
        const QString what = QStringLiteral("parent %1 to %2 (keep position)")
                                 .arg(QLatin1String(name), parent[0] ? QLatin1String(parent) : QLatin1String("none"));
        checks.check(why.isEmpty(), what + QStringLiteral(" accepted"), why);
        if (!why.isEmpty() || !t.commit(s, what))
            continue;
        const AeLayer &after = t.layer(name);
        const double diff = before.toWorld && after.toWorld ? matrixDifference(*before.toWorld, *after.toWorld) : 1e9;
        // AE's own matrix before and after: SpatialAe's values keep the layer
        // where it was (within float noise of AE's matrices).
        checks.check(diff < 1e-3, what + QStringLiteral(": AE's world matrix is unchanged"),
                     QStringLiteral("max difference %1").arg(diff, 0, 'g', 3));
    }

    // --- 6. Conflict: AE changed since the read -------------------------------
    {
        AeEditSession stale;
        stale.setBase(t.first()); // read before step 1 changed W Static
        checks.check(stale.setValue({t.id("W Static"), AeEditProperty::Position}, {1, 2, 3}).isEmpty(),
                     QStringLiteral("stale edit accepted locally"));
        t.expectRefused(QStringLiteral("edit of a value AE changed since the read"),
                        stale.plan(QStringLiteral("SpatialAe write test conflict")).params, QStringLiteral("conflict"));
    }

    // --- 7. Refused targets and atomicity -------------------------------------
    t.expectRefused(QStringLiteral("locked layer"),
                    rawRequest(t.compId(), {rawSetValue(t.id("W Locked"), "position", QJsonArray{1, 2, 3})}),
                    QStringLiteral("rejected"));
    t.expectRefused(QStringLiteral("expression"),
                    rawRequest(t.compId(), {rawSetValue(t.id("W Expression"), "position", QJsonArray{1, 2, 3})}),
                    QStringLiteral("rejected"));
    t.expectRefused(QStringLiteral("orientation of a 2D layer"),
                    rawRequest(t.compId(), {rawSetValue(t.id("W Flat"), "orientation", QJsonArray{0, 45, 0})}),
                    QStringLiteral("rejected"));
    t.expectRefused(QStringLiteral("a valid op followed by a refused one (nothing written)"),
                    rawRequest(t.compId(), {rawSetValue(t.id("W Static"), "rotationY", 5),
                                            rawSetValue(t.id("W Locked"), "position", QJsonArray{1, 2, 3})}),
                    QStringLiteral("rejected"));
    {
        QJsonObject bad = rawRequest(t.compId(), {rawSetValue(t.id("W Static"), "rotationY", 5)});
        bad.insert(QStringLiteral("label"), QStringLiteral("not \u00e4scii"));
        t.expectRefused(QStringLiteral("invalid label"), bad, QStringLiteral("invalid_params"));
        t.expectRefused(QStringLiteral("unknown property"),
                        rawRequest(t.compId(), {rawSetValue(t.id("W Static"), "material", 50)}),
                        QStringLiteral("invalid_params"));
        t.expectRefused(QStringLiteral("opacity out of range"),
                        rawRequest(t.compId(), {rawSetValue(t.id("W Static"), "opacity", 150)}),
                        QStringLiteral("invalid_params"));
        t.expectRefused(QStringLiteral("camera option on a solid"),
                        rawRequest(t.compId(), {rawSetValue(t.id("W Static"), "zoom", 1000)}),
                        QStringLiteral("rejected"));
        QJsonObject rename{{QStringLiteral("op"), QStringLiteral("setName")},
                           {QStringLiteral("layerId"), static_cast<double>(t.id("W Locked"))},
                           {QStringLiteral("name"), QStringLiteral("X")}};
        t.expectRefused(QStringLiteral("rename of a locked layer"), rawRequest(t.compId(), {rename}),
                        QStringLiteral("rejected"));
    }

    // --- 8. Layer settings: name, video, lock ----------------------------------
    {
        AeEditSession s;
        s.setBase(t.now());
        const qint64 flat = t.id("W Flat"), child = t.id("W Child"), statik = t.id("W Static");
        const QString renamed = QStringLiteral("W Flat \u00e9\u4e2d\u2014renamed");
        QStringList refused;
        refused << s.setName(flat, renamed);
        refused << s.setSwitch(statik, AeLayerSwitch::Video, false);
        refused << s.setSwitch(child, AeLayerSwitch::Locked, true);
        refused << s.setValue({statik, AeEditProperty::Opacity}, {40});
        refused.removeAll(QString());
        checks.check(refused.isEmpty(), QStringLiteral("rename, video, lock and opacity accepted"),
                     refused.join(QStringLiteral(" | ")));
        if (t.commit(s, QStringLiteral("layer settings"))) {
            AeEditSession back;
            back.setBase(t.now());
            QStringList r2;
            r2 << back.setName(flat, QStringLiteral("W Flat"));
            r2 << back.setSwitch(statik, AeLayerSwitch::Video, true);
            r2 << back.setSwitch(child, AeLayerSwitch::Locked, false);
            r2.removeAll(QString());
            checks.check(r2.isEmpty(), QStringLiteral("settings back accepted"), r2.join(QStringLiteral(" | ")));
            t.commit(back, QStringLiteral("layer settings back"));
        }
    }

    // --- 9. A locked layer: unlock, edit, lock again in one commit ------------
    {
        AeEditSession s;
        s.setBase(t.now());
        const qint64 locked = t.id("W Locked");
        QStringList refused;
        refused << s.setSwitch(locked, AeLayerSwitch::Locked, false);
        refused << s.setValue({locked, AeEditProperty::Position}, {1600, 800, 0});
        refused << s.setSwitch(locked, AeLayerSwitch::Locked, true);
        refused.removeAll(QString());
        checks.check(refused.isEmpty(), QStringLiteral("edit of a locked layer accepted"),
                     refused.join(QStringLiteral(" | ")));
        if (t.commit(s, QStringLiteral("locked layer edit")))
            checks.check(t.layer("W Locked").locked && t.layer("W Locked").position.value.value(0) == 1600.0,
                         QStringLiteral("locked layer edit: moved and locked again"));
    }

    // --- 10. Layer order ---------------------------------------------------------
    {
        AeEditSession s;
        s.setBase(t.now());
        const QList<qint64> before = s.orderAfterEdits();
        QStringList refused;
        refused << s.moveLayers({t.id("W Flat")}, 0);                                // bottom to top
        refused << s.moveLayers({t.id("W Static")}, static_cast<int>(before.size())); // past the locked layer
        refused.removeAll(QString());
        checks.check(refused.isEmpty(), QStringLiteral("reorder accepted"), refused.join(QStringLiteral(" | ")));
        measured(QStringLiteral("order before %1").arg(numbers(QList<double>(before.begin(), before.end()))));
        if (t.commit(s, QStringLiteral("layer order"))) {
            AeEditSession back;
            back.setBase(t.now());
            checks.check(back.setOrder(before).isEmpty(), QStringLiteral("order back accepted"));
            t.commit(back, QStringLiteral("layer order back"));
        }
    }

    // --- 11. Camera and light options -------------------------------------------
    if (byName(t.now(), QStringLiteral("W Camera")) && byName(t.now(), QStringLiteral("W Light"))) {
        AeEditSession s;
        s.setBase(t.now());
        const qint64 cam = t.id("W Camera"), light = t.id("W Light");
        QStringList refused;
        refused << s.setValue({cam, AeEditProperty::Zoom}, {1800});
        refused << s.setValue({cam, AeEditProperty::DepthOfField}, {1});
        refused << s.setValue({cam, AeEditProperty::FocusDistance}, {1500});
        refused << s.setValue({cam, AeEditProperty::Aperture}, {40});
        refused << s.setValue({cam, AeEditProperty::BlurLevel}, {150});
        refused << s.setValue({light, AeEditProperty::Intensity}, {150});
        refused << s.setValue({light, AeEditProperty::Color}, {1.0, 0.5, 0.25, 1.0});
        refused << s.setValue({light, AeEditProperty::ConeAngle}, {60});
        refused << s.setValue({light, AeEditProperty::ConeFeather}, {25});
        refused << s.setValue({light, AeEditProperty::CastsShadows}, {1});
        refused << s.setValue({light, AeEditProperty::ShadowDarkness}, {70});
        refused << s.setValue({light, AeEditProperty::ShadowDiffusion}, {12});
        refused.removeAll(QString());
        checks.check(refused.isEmpty(), QStringLiteral("camera and light edits accepted"),
                     refused.join(QStringLiteral(" | ")));
        t.commit(s, QStringLiteral("camera and light"));
    } else {
        checks.check(false, QStringLiteral("\"W Camera\" and \"W Light\" exist"),
                     QStringLiteral("the comp is from an older build-write-test.jsx: build it again"));
    }

    qCInfo(lcApp).noquote() << QStringLiteral("Write self-test %1: %2 passed, %3 failed. Each commit is one step in "
                                              "After Effects' Edit > Undo history (\"SpatialAe write test: ...\").")
                                   .arg(checks.fail() == 0 ? QStringLiteral("PASSED") : QStringLiteral("FAILED"))
                                   .arg(checks.pass())
                                   .arg(checks.fail());
    return checks.fail() == 0 ? 0 : 1;
}

} // namespace spatialae::app

// Committing unified camera rigs, end to end through the real pipe: the
// view-model on one side, a stand-in for the SpatialAe Bridge on the other. The
// stand-in holds a comp as JSON (a capture of a real one) and applies the
// ops docs/ipc-protocol.md defines the way After Effects was seen to; it is
// not After Effects, and proves nothing about it.

// This suite writes a lot of JSON: plain literals are readable there.
#undef QT_NO_CAST_FROM_ASCII

#include "AeLink.h"
#include "AeRouter.h"
#include "PipeServer.h"
#include "Sync/AeTimeSampling.h"
#include "Sync/NativeRigs.h"
#include "Sync/NativeStore.h"
#include "ViewModels/CameraRigs.h"
#include "ViewModels/ImageSolids.h"
#include "ViewModels/KeyframeEditor.h"
#include "ViewModels/RigPresets.h"
#include "ViewModels/SceneViewModel.h"
#include "ViewModels/ViewportController.h"

#include <QtCore/QFile>
#include <QtCore/QJsonArray>
#include <QtCore/QJsonDocument>
#include <QtCore/QTemporaryDir>
#include <QtGui/QImage>
#include <QtTest/QtTest>

#include <condition_variable>
#include <mutex>
#include <thread>

using namespace spatialae;
using namespace spatialae::ipc::win;
using ui::SceneViewModel;

namespace {

QJsonObject toQt(const ipc::Json &j)
{
    return QJsonDocument::fromJson(QByteArray::fromStdString(j.dump())).object();
}

ipc::Json fromQt(const QJsonObject &o)
{
    return ipc::parseJson(QJsonDocument(o).toJson(QJsonDocument::Compact).toStdString()).value.value();
}

QJsonObject keyRecord(const QJsonArray &t, const QJsonValue &v)
{
    const QJsonArray ease{QJsonObject{{"speed", 0.0}, {"influence", 100.0 / 6.0}}};
    return {{"t", t}, {"time", t[0].toDouble() / t[1].toDouble()}, {"value", v}, {"in", "linear"}, {"out", "linear"},
            {"inEase", ease}, {"outEase", ease}, {"flags", QJsonArray{}}};
}

class FakeAe
{
public:
    // edits: the ops this Bridge says it has besides the first ones.
    explicit FakeAe(const QStringList &edits = {"setKeys", "setWiggle"})
    {
        QFile file(QString::fromUtf8(SPATIALAE_AE_COMPS_DIR) + QStringLiteral("/live-ae26.3-read-test-hd.json"));
        if (!file.open(QIODevice::ReadOnly))
            qFatal("cannot open the HD capture");
        const QJsonObject json = QJsonDocument::fromJson(file.readAll()).object();
        m_comp = json.value("comp").toObject();
        m_comp.insert("frameDurationExact", QJsonArray{1, 25});
        m_comp.insert("currentTimeExact", QJsonArray{0, 25});
        // A saved project: SpatialAe finds its stored data by this path.
        m_comp.insert("project", QJsonObject{{"name", "Shots.aep"}, {"path", "C:/Work/Shots.aep"}});
        for (const QJsonValue &v : json.value("layers").toArray()) {
            const QJsonObject l = v.toObject();
            if (l.value("id").toInt() == 41)
                m_camera = l;
            if (l.value("id").toInt() == 32)
                m_null = l;
            // The keyed layers of this older capture list no keyframes.
            if (l.value("id").toInt() == 41 || l.value("id").toInt() == 32 || l.value("id").toInt() == 40) {
                QJsonObject kept = l;
                kept.insert("parentId", 0);
                m_layers << kept;
            }
        }
        reindex();
        PipeServerConfig c;
        static int n = 0;
        pipeName = (QStringLiteral("\\\\.\\pipe\\spatialae-test-rigcommit-%1-%2").arg(QCoreApplication::applicationPid()).arg(++n))
                       .toStdWString();
        c.pipeName = pipeName;
        ipc::Json server(ipc::Json::Object{});
        server.set("name", ipc::kServerName);
        server.set("version", "test");
        server.set("pid", static_cast<std::int64_t>(QCoreApplication::applicationPid()));
        ipc::Json::Array list;
        for (const QString &e : edits)
            list.emplace_back(e.toStdString());
        server.set("edits", ipc::Json(std::move(list)));
        c.session.serverInfo = server;
        ipc::Json host(ipc::Json::Object{});
        host.set("application", "Stand-in");
        host.set("version", "1.0");
        c.session.hostInfo = host;
        c.session.applicationMethods = {std::string(ipc::method::kReadComp), std::string(ipc::method::kApplyEdits)};
        c.wakeHost = [this] {
            { std::lock_guard lock(m_mutex); m_woken = true; }
            m_cv.notify_one();
        };
        m_server = std::make_unique<PipeServer>(c);
        m_thread = std::thread([this] { run(); });
        std::string error;
        if (!m_server->start(error))
            qFatal("%s", error.c_str());
    }
    ~FakeAe()
    {
        { std::lock_guard lock(m_mutex); m_quit = true; }
        m_cv.notify_one();
        m_thread.join();
        m_server->stop("test over");
    }

    QList<QJsonObject> layers()
    {
        std::lock_guard lock(m_data);
        return m_layers;
    }
    void setLayers(const QList<QJsonObject> &layers)
    {
        std::lock_guard lock(m_data);
        m_layers = layers;
        reindex();
    }
    QStringList names()
    {
        QStringList out;
        for (const QJsonObject &l : layers())
            out << l.value("name").toString();
        return out;
    }
    QJsonObject layerNamed(const QString &name)
    {
        for (const QJsonObject &l : layers())
            if (l.value("name").toString() == name)
                return l;
        return {};
    }
    // An image layer, on top; its number. The null's record, with a file.
    qint64 addImage(const QString &file, QSize size, const QJsonArray &position)
    {
        std::lock_guard lock(m_data);
        QJsonObject l = m_null;
        const qint64 id = m_nextId++;
        l.insert("id", id);
        l.insert("name", QFileInfo(file).fileName());
        l.insert("parentId", 0);
        l.insert("flags", QJsonArray{"videoActive"});
        l.insert("source", QJsonObject{{"id", 900}, {"kind", "footage"}, {"name", QFileInfo(file).fileName()}, {"path", file},
                                       {"missing", false}, {"width", size.width()}, {"height", size.height()}});
        QJsonObject t = l.value("transform").toObject();
        const auto put = [&](const char *p, const QJsonValue &v) {
            QJsonObject o = t.value(p).toObject();
            o.insert("value", v);
            t.insert(p, o);
        };
        put("position", position);
        put("anchorPoint", QJsonArray{size.width() / 2.0, size.height() / 2.0, 0});
        put("scale", QJsonArray{50, 50, 100});
        for (const char *p : {"rotationX", "rotationY", "rotationZ"})
            put(p, 0);
        l.insert("transform", t);
        m_layers.prepend(l);
        reindex();
        return id;
    }
    QJsonObject lastShape; // of the last new shape layer
    std::atomic<int> transactions{0};
    std::wstring pipeName;

private:
    void reindex()
    {
        for (qsizetype i = 0; i < m_layers.size(); ++i)
            m_layers[i].insert("index", static_cast<int>(i));
        m_comp.insert("layerCount", static_cast<int>(m_layers.size()));
    }
    QJsonObject *layer(qint64 id)
    {
        for (QJsonObject &l : m_layers)
            if (l.value("id").toInteger() == id)
                return &l;
        return nullptr;
    }
    static QString group(const QString &property)
    {
        static const QStringList camera{"zoom", "focusDistance", "aperture", "blurLevel", "depthOfField"};
        return camera.contains(property) ? QStringLiteral("camera") : QStringLiteral("transform");
    }

    QJsonObject apply(const QJsonObject &params)
    {
        ++transactions;
        QJsonArray created;
        QHash<qint64, qint64> ids;
        const auto real = [&](const QJsonValue &v) { return ids.value(v.toInteger(), v.toInteger()); };
        int applied = 0;
        for (const QJsonValue &v : params.value("ops").toArray()) {
            const QJsonObject op = v.toObject();
            const QString name = op.value("op").toString();
            ++applied;
            if (name == "createLayer") {
                const bool camera = op.value("kind").toString() == "camera";
                QJsonObject l = camera ? m_camera : m_null;
                const qint64 id = m_nextId++;
                ids.insert(op.value("tempId").toInteger(), id);
                created << QJsonObject{{"tempId", op.value("tempId")}, {"layerId", id}};
                l.insert("id", id);
                l.insert("name", op.value("name"));
                l.insert("parentId", 0);
                QJsonObject t = l.value("transform").toObject();
                const auto reset = [&](const char *p, const QJsonValue &value) {
                    QJsonObject o = t.value(p).toObject();
                    o.insert("value", value);
                    t.insert(p, o);
                };
                reset("position", camera ? QJsonArray{960, 540, m_comp.value("defaultCameraDistance").toDouble() * -1}
                                         : QJsonArray{960, 540, 0});
                reset("orientation", QJsonArray{0, 0, 0});
                for (const char *p : {"rotationX", "rotationY", "rotationZ"})
                    reset(p, 0);
                reset("scale", QJsonArray{100, 100, 100});
                if (op.value("separatePosition").toBool()) {
                    QJsonObject o = t.value("position").toObject();
                    const QJsonArray at = o.value("value").toArray();
                    QJsonArray dims;
                    for (int d = 0; d < 3; ++d)
                        dims << QJsonObject{{"value", at[d]}, {"keys", 0}, {"keyframes", QJsonArray{}}};
                    o.insert("separated", true);
                    o.insert("dimensions", dims);
                    t.insert("position", o);
                }
                if (op.value("kind").toString() == "extrusion") {
                    // As the Bridge's script leaves it: driven by its sliders.
                    lastShape = op.value("shape").toObject();
                    l.remove("source");
                    l.insert("flags", QJsonArray{"videoActive", "is3D"});
                    const auto drive = [&](QJsonObject o, const QJsonValue &value, const char *expression) {
                        o.insert("value", value);
                        o.insert("preExpressionValue", o.value("value"));
                        o.insert("expression", QJsonObject{{"text", expression}, {"enabled", true}});
                        return o;
                    };
                    const double depth = lastShape.value("depth").toDouble();
                    l.insert("geometry", QJsonObject{{"extrusionDepth", drive(t.value("rotationX").toObject(), depth,
                                                                              "Math.max(1, effect(\"Extrusion Depth\")(\"Slider\"));")}});
                    t.insert("anchorPoint", drive(t.value("anchorPoint").toObject(), QJsonArray{0, 0, depth / 2},
                                                  "[0, 0, Math.max(1, effect(\"Extrusion Depth\")(\"Slider\")) / 2];"));
                    t.insert("rotationY", drive(t.value("rotationY").toObject(), 0,
                                                lastShape.value("ownRotationY").toBool()
                                                    ? "value + time * effect(\"Spin Speed (deg/sec)\")(\"Slider\");"
                                                    : "time * effect(\"Spin Speed (deg/sec)\")(\"Slider\");"));
                    l.insert("transform", t);
                    qsizetype at = 0;
                    while (at < m_layers.size() && m_layers[at].value("id").toInteger() != op.value("aboveLayer").toInteger())
                        ++at;
                    m_layers.insert(at < m_layers.size() ? at : 0, l);
                    continue;
                }
                l.insert("transform", t);
                if (camera && op.value("twoNode").toBool(true))
                    l.insert("flags", QJsonArray{"videoActive", "is3D", "lookAtPointOfInterest"});
                if (op.contains("inPoint")) {
                    const auto seconds = [](const QJsonValue &time) {
                        return time.toArray()[0].toDouble() / time.toArray()[1].toDouble();
                    };
                    l.insert("inPoint", seconds(op.value("inPoint")));
                    l.insert("duration", seconds(op.value("duration")));
                }
                m_layers.prepend(l);
                continue;
            }
            const qint64 id = real(op.value("layerId"));
            QJsonObject *l = layer(id);
            if (!l)
                return {{"error", name + QStringLiteral(": no layer")}};
            if (name == "deleteLayer") {
                for (const QJsonObject &other : m_layers)
                    if (other.value("parentId").toInteger() == id)
                        return {{"error", QStringLiteral("deleteLayer: a layer is still parented to it")}};
                m_layers.removeIf([&](const QJsonObject &o) { return o.value("id").toInteger() == id; });
            } else if (name == "setParent") {
                l->insert("parentId", real(op.value("parentId")));
            } else if (name == "setSwitch") {
                const QString flag = op.value("switch").toString() == "video" ? "videoActive" : "locked";
                QJsonArray flags;
                for (const QJsonValue &f : l->value("flags").toArray())
                    if (f.toString() != flag)
                        flags << f;
                if (op.value("value").toBool())
                    flags << flag;
                l->insert("flags", flags);
            } else if (name == "setName") {
                l->insert("name", op.value("name"));
            } else {
                const QString property = op.value("property").toString();
                const QString g = group(property);
                QJsonObject props = l->value(g).toObject();
                const QJsonObject whole = props.value(property).toObject();
                const int dimension = op.value("dimension").toInt(-1);
                QJsonObject p = dimension < 0 ? whole : whole.value("dimensions").toArray()[dimension].toObject();
                if (const QJsonObject e = p.value("expression").toObject();
                    e.value("enabled").toBool() && !e.value("text").toString().startsWith("value + "))
                    return {{"error", property + QStringLiteral(": it is driven by an enabled expression")}};
                if (name == "setWiggle") {
                    p.insert("expression",
                             QJsonObject{{"text", QStringLiteral("wiggle(%1, %2)").arg(op.value("frequency").toDouble())
                                                      .arg(op.value("amplitude").toDouble())},
                                         {"enabled", true}});
                    p.insert("preExpressionValue", p.value("value"));
                } else if (name == "setKeys") {
                    const QJsonArray start = op.value("start").toArray(), step = op.value("step").toArray();
                    const QJsonArray values = op.value("values").toArray();
                    const bool spatial = property == "position" || property == "anchorPoint";
                    QJsonArray keys;
                    for (qsizetype i = 0; i < values.size(); ++i) {
                        QJsonObject k = keyRecord({start[0].toInteger() + i * step[0].toInteger(), start[1]}, values[i]);
                        if (spatial)
                            for (const char *f : {"inTangent", "outTangent"})
                                k.insert(QLatin1String(f), QJsonArray{0, 0, 0});
                        keys << k;
                    }
                    p.insert("keys", keys.size());
                    p.insert("varying", true);
                    p.insert("value", values.first());
                    while (keys.size() > 1000) // as many as a read lists
                        keys.removeLast();
                    p.insert("keyframes", keys);
                    p.insert("keyframesTruncated", values.size() > 1000);
                } else if (name == "setValue") {
                    p.insert("value", op.value("value"));
                    if (p.contains("preExpressionValue"))
                        p.insert("preExpressionValue", op.value("value"));
                } else {
                    QJsonArray keys = p.value("keyframes").toArray();
                    const QJsonArray time = op.value("time").toArray();
                    const double s = time[0].toDouble() / time[1].toDouble();
                    qsizetype at = 0;
                    while (at < keys.size() && keys[at].toObject().value("time").toDouble() < s - 1e-9)
                        ++at;
                    const bool exists = at < keys.size() && std::abs(keys[at].toObject().value("time").toDouble() - s) < 1e-9;
                    if (name == "setKey") {
                        QJsonObject k = exists ? keys[at].toObject() : keyRecord(time, op.value("value"));
                        k.insert("value", op.value("value"));
                        exists ? keys.replace(at, k) : keys.insert(at, k);
                    } else if (name == "setInterpolation" && exists) {
                        QJsonObject k = keys[at].toObject();
                        for (const char *f : {"in", "out", "inEase", "outEase", "inTangent", "outTangent"})
                            if (op.contains(QLatin1String(f)))
                                k.insert(QLatin1String(f), op.value(QLatin1String(f)));
                        QJsonArray flags;
                        for (const auto &[from, to] : {std::pair("continuous", "temporalContinuous"),
                                                       std::pair("autoBezier", "temporalAutoBezier"),
                                                       std::pair("spatialContinuous", "spatialContinuous"),
                                                       std::pair("spatialAutoBezier", "spatialAutoBezier")})
                            if (op.value(QLatin1String(from)).toBool())
                                flags << QLatin1String(to);
                        k.insert("flags", flags);
                        keys.replace(at, k);
                    }
                    p.insert("keyframes", keys);
                    p.insert("keys", keys.size());
                    p.insert("varying", keys.size() > 1);
                    if (!keys.isEmpty()) // the value at the comp's time, 0
                        p.insert("value", keys.first().toObject().value("value"));
                }
                if (dimension >= 0) {
                    QJsonArray dims = whole.value("dimensions").toArray();
                    dims[dimension] = p;
                    QJsonArray value;
                    int keys = 0;
                    for (const QJsonValue &d : std::as_const(dims)) {
                        value << d.toObject().value("value");
                        keys += d.toObject().value("keys").toInt();
                    }
                    p = whole;
                    p.insert("dimensions", dims);
                    p.insert("value", value);
                    p.insert("keys", keys);
                    p.insert("varying", keys > 0);
                }
                props.insert(property, p);
                l->insert(g, props);
            }
        }
        reindex();
        return {{"applied", applied}, {"verified", true}, {"writeMs", 1.0}, {"created", created}};
    }

    void run()
    {
        std::unique_lock lock(m_mutex);
        while (!m_quit) {
            m_cv.wait_for(lock, std::chrono::milliseconds(50), [this] { return m_woken || m_quit; });
            m_woken = false;
            lock.unlock();
            for (const HostRequest &r : m_server->takeHostRequests()) {
                std::lock_guard data(m_data);
                if (r.method == ipc::method::kReadComp) {
                    QJsonArray layers;
                    for (const QJsonObject &l : std::as_const(m_layers))
                        layers << l;
                    m_server->respond(r, fromQt({{"comp", m_comp}, {"layers", layers}, {"startIndex", 0}, {"readMs", 1.0}}));
                } else {
                    const QJsonObject result = apply(toQt(r.params));
                    if (result.contains("error"))
                        m_server->respondError(r, ipc::ErrorCode::HostError, result.value("error").toString().toStdString());
                    else
                        m_server->respond(r, fromQt(result));
                }
            }
            lock.lock();
        }
    }

    QJsonObject m_comp, m_camera, m_null;
    QList<QJsonObject> m_layers; // top first
    qint64 m_nextId = 500;
    std::unique_ptr<PipeServer> m_server;
    std::thread m_thread;
    std::mutex m_mutex, m_data;
    std::condition_variable m_cv;
    bool m_woken = false, m_quit = false;
};

struct Session
{
    FakeAe ae;
    QTemporaryDir dir;
    ae::AeLink link;
    ae::AeRouter router;
    SceneViewModel model;

    explicit Session(const QStringList &edits = {"setKeys", "setWiggle"})
        : ae(edits), link({.pipeName = ae.pipeName, .requireAfterEffects = false, .clientVersion = "test"}), router(&link, nullptr),
          model(&router)
    {
        model.setNativeStore(dir.filePath(QStringLiteral("native")));
        model.view()->setCameraStorage(dir.filePath(QStringLiteral("cameras.json")));
        link.start();
    }
    bool read()
    {
        if (!QTest::qWaitFor([&] { return router.canRequest(QString::fromLatin1(ipc::method::kReadComp)); }, 10000))
            return false;
        model.readActiveComp();
        return QTest::qWaitFor([&] { return !model.reading() && model.hasScene(); }, 10000);
    }
    bool commit()
    {
        if (!model.canCommit())
            return false;
        model.commitEdits();
        const bool done = QTest::qWaitFor([&] { return !model.committing() && !model.reading(); }, 10000);
        if (!model.commitReportOk())
            qWarning().noquote() << model.commitReport().join(QLatin1Char('\n'));
        return done && model.commitReportOk();
    }
    ui::CameraRigs &rigs() { return *model.view()->rigs(); }
    bool committed(const QString &id) { return rigs().rig(id).value(QStringLiteral("committedToAe")).toBool(); }
    int visibleTracks() { return static_cast<int>(model.timeline().value(QStringLiteral("tracks")).toList().size()); }
};

} // namespace

class TestRigCommit : public QObject
{
    Q_OBJECT

private slots:
    void init() { QLoggingCategory::setFilterRules(QStringLiteral("spatialae.*.info=false\nspatialae.*.debug=false")); }

    void shakeIsCommittedAndTheRigStaysClean()
    {
        Session s;
        QVERIFY(s.read());
        const QString id = s.model.view()->newRig(QStringLiteral("orbit"));
        QCOMPARE(s.rigs().renameRig(id, QStringLiteral("Hand")), QString());
        s.model.setTime(0.0);
        QCOMPARE(s.rigs().setRigAnimated(id, QStringLiteral("azimuth"), true), QString());
        s.model.setTime(3.0);
        QCOMPARE(s.rigs().setRigValue(id, QStringLiteral("azimuth"), 90.0), QString());
        const auto keys = s.rigs().rigKeys(id, QStringLiteral("azimuth"));
        const auto clean = s.rigs().shownPose(*s.rigs().find(id));

        // What is seen moves; the rig and its keys do not.
        QCOMPARE(s.rigs().setShakeValue(id, QStringLiteral("enabled"), true), QString());
        for (const double v : {5.0, 10.0, 20.0}) // a slider dragged: one undo step
            QCOMPARE(s.rigs().setShakeValue(id, QStringLiteral("amplitude"), v), QString());
        QVERIFY((s.rigs().shownPose(*s.rigs().find(id)).position - clean.position).length() > 0.0);
        QCOMPARE(s.rigs().pose(*s.rigs().find(id)).position, clean.position);
        QCOMPARE(s.rigs().rigKeys(id, QStringLiteral("azimuth")), keys);
        s.model.undoEdit();
        QCOMPARE(s.rigs().find(id)->shake.amplitude, camera::CameraShake{}.amplitude);
        s.model.redoEdit();
        QCOMPARE(s.rigs().find(id)->shake.amplitude, 20.0);

        QVERIFY(s.commit());
        QVERIFY(s.committed(id));
        const QJsonObject cam = s.ae.layerNamed(QStringLiteral("Hand"));
        const QJsonObject t = cam.value("transform").toObject();
        QVERIFY(t.value("position").toObject().value("keys").toInt() > 100);
        QVERIFY(t.value("rotationX").toObject().value("keys").toInt() > 100);
        QCOMPARE(s.ae.layerNamed(QStringLiteral("Hand Azimuth")).value("transform").toObject().value("rotationY").toObject()
                     .value("keyframes").toArray().size(), 2);
        QCOMPARE(s.rigs().rigKeys(id, QStringLiteral("azimuth")), keys);

        // As wiggle(): a change to commit again; it replaces the baked layers.
        QCOMPARE(s.rigs().setShakeValue(id, QStringLiteral("commit"), QStringLiteral("wiggle")), QString());
        QVERIFY(!s.committed(id));
        QVERIFY(s.commit());
        const QJsonObject again = s.ae.layerNamed(QStringLiteral("Hand")).value("transform").toObject();
        QVERIFY(again.value("position").toObject().value("expression").toObject().value("text").toString().startsWith(QStringLiteral("wiggle(")));
        QCOMPARE(again.value("position").toObject().value("keys").toInt(), 0);
        QCOMPARE(s.ae.names().count(QStringLiteral("Hand")), 1);

        // Off: exactly the motion from before.
        QCOMPARE(s.rigs().setShakeValue(id, QStringLiteral("enabled"), false), QString());
        QCOMPARE(s.rigs().shownPose(*s.rigs().find(id)).position, clean.position);
        QCOMPARE(s.rigs().shownPose(*s.rigs().find(id)).rotation, clean.rotation);
        QVERIFY(!s.rigs().setShakeValue(id, QStringLiteral("frequency"), QStringLiteral("fast")).isEmpty());
    }

    // Yellow in a dark border, on a clear ground.
    static QString drawing(const QTemporaryDir &dir, const QString &name = QStringLiteral("logo.png"))
    {
        QImage image(200, 100, QImage::Format_RGBA8888);
        image.fill(Qt::transparent);
        for (int y = 10; y < 90; ++y)
            for (int x = 10; x < 190; ++x)
                image.setPixelColor(x, y, x < 20 || x >= 180 || y < 20 || y >= 80 ? QColor(20, 20, 30) : QColor(250, 200, 40));
        const QString path = QDir::toNativeSeparators(dir.filePath(name));
        return image.save(path) ? path : QString();
    }

    void imageMade3D()
    {
        Session s({"setKeys", "setWiggle", "extrusion"});
        const QString file = drawing(s.dir);
        const qint64 image = s.ae.addImage(file, {200, 100}, {700, 300, 0});
        QVERIFY(s.read());
        ui::ImageSolids &solids = *s.model.solids();
        const auto objectOf = [&](qint64 layer) { return static_cast<qint64>(s.model.objectForLayer(layer).value); };
        s.model.selectLayers({41}); // a camera
        QVERIFY(!solids.canConvert());
        QVERIFY(!solids.convertSelection().isEmpty());
        s.model.selectLayers({image});
        QVERIFY(solids.canConvert());

        QCOMPARE(solids.convertSelection(), QString());
        QCOMPARE(solids.count(), 1);
        const qint64 solid = s.model.selectedId();
        QCOMPARE(s.model.layerOfObject(solid)->name, QStringLiteral("logo_3D"));
        QVERIFY(!s.model.layerOfObject(objectOf(image))->videoActive);
        QVariantMap v = solids.settings(solid);
        QCOMPARE(v.value("depth").toDouble(), 30.0);
        QVERIFY(v.value("hasLines").toBool() && v.value("editable").toBool());
        QCOMPARE(v.value("problem").toString(), QString());
        const auto first = solids.shown(solid);
        QVERIFY(first.solid && !first.solid->fill.isEmpty() && !first.solid->lines.isEmpty() && first.solid->stroke.isEmpty());
        QVERIFY(!solids.canConvert()); // it is 3D already

        // One undo step, and back.
        s.model.undoEdit();
        QCOMPARE(solids.count(), 0);
        QVERIFY(s.model.layerOfObject(objectOf(image))->videoActive);
        s.model.redoEdit();
        QCOMPARE(solids.count(), 1);

        // A drag: only the solid is made again; one undo step at its end.
        s.model.selectLayers({s.model.layerOfObject(solid)->id});
        QSignalSpy scene(&s.model, &SceneViewModel::sceneChanged);
        for (const double d : {40.0, 50.0, 60.0})
            QCOMPARE(solids.setValue(s.model.selectedId(), QStringLiteral("depth"), d, true), QString());
        QCOMPARE(scene.count(), 0);
        QCOMPARE(solids.shown(s.model.selectedId()).depth, 60.0);
        QCOMPARE(solids.setValue(s.model.selectedId(), QStringLiteral("depth"), 60.0), QString());
        QCOMPARE(solids.settings(s.model.selectedId()).value("depth").toDouble(), 60.0);
        s.model.undoEdit();
        QCOMPARE(solids.settings(s.model.selectedId()).value("depth").toDouble(), 30.0);
        s.model.redoEdit();
        QCOMPARE(solids.setValue(s.model.selectedId(), QStringLiteral("depth"), 9999.0), QString());
        QCOMPARE(solids.settings(s.model.selectedId()).value("depth").toDouble(), 150.0); // the range's end
        s.model.undoEdit();
        QVERIFY(!solids.setValue(s.model.selectedId(), QStringLiteral("depth"), QStringLiteral("deep")).isEmpty());
        QVERIFY(!solids.setValue(s.model.selectedId(), QStringLiteral("colour"), 1).isEmpty());

        // The spin turns what is drawn, never the layer.
        QCOMPARE(solids.setValue(s.model.selectedId(), QStringLiteral("spin"), 45.0), QString());
        const scene::ObjectId id = s.model.objectForLayer(s.model.layerOfObject(s.model.selectedId())->id);
        s.model.setTime(0.0);
        QVERIFY(!solids.spunWorld(id));
        const auto still = s.model.scene().worldMatrix(id);
        s.model.setTime(2.0);
        const auto turned = solids.spunWorld(id);
        QVERIFY(turned && still);
        const math::Vec3 x = turned->mapDirection({1, 0, 0});
        QVERIFY2(std::abs(x.x) < 1e-6 && std::abs(std::abs(x.z) - 0.5) < 1e-6, qPrintable(QStringLiteral("%1 %2 %3, time %4").arg(x.x).arg(x.y).arg(x.z).arg(s.model.time()))); // a quarter turn, scaled by 50 %
        QVERIFY((s.model.scene().worldMatrix(id)->mapPoint({5, 5, 5}) - still->mapPoint({5, 5, 5})).length() < 1e-9);
        s.model.setTime(0.0);

        QVERIFY(s.model.editSummary().join(QLatin1Char(' ')).contains(QStringLiteral("Advanced 3D")));
        QVERIFY(s.commit());
        const QStringList names = s.ae.names();
        QCOMPARE(names.indexOf(QStringLiteral("logo_3D")) + 1, names.indexOf(QStringLiteral("logo.png"))); // right above it
        QVERIFY(!s.ae.layerNamed(QStringLiteral("logo.png")).value("flags").toArray().contains("videoActive"));
        const QJsonObject made = s.ae.layerNamed(QStringLiteral("logo_3D"));
        const QJsonObject t = made.value("transform").toObject();
        QCOMPARE(t.value("position").toObject().value("value").toArray(), (QJsonArray{700, 300, 0}));
        QCOMPARE(t.value("scale").toObject().value("value").toArray(), (QJsonArray{50, 50, 50}));
        QVERIFY(t.value("rotationY").toObject().value("expression").toObject().value("text").toString().startsWith("time *"));
        QCOMPARE(s.ae.lastShape.value("depth").toDouble(), 60.0);
        QCOMPARE(s.ae.lastShape.value("spin").toDouble(), 45.0);
        QCOMPARE(s.ae.lastShape.value("groups").toArray().size(), 2);

        // Now it is After Effects' layer: still drawn, no longer edited here.
        QCOMPARE(solids.count(), 1);
        const qint64 now = objectOf(made.value("id").toInteger());
        v = solids.settings(now);
        QVERIFY(v.value("available").toBool() && !v.value("editable").toBool());
        QCOMPARE(v.value("depth").toDouble(), 60.0);
        QVERIFY(!solids.setValue(now, QStringLiteral("depth"), 20.0).isEmpty());
        QVERIFY(!s.model.canCommit()); // nothing left over
    }

    void imageMade3DKeepsItsTurn()
    {
        // A 3D image turned around Y, a parent, and half see-through: Y
        // Rotation has the spin's expression, and still takes its own value.
        Session s({"setKeys", "setWiggle", "extrusion"});
        const QString file = drawing(s.dir);
        const qint64 image = s.ae.addImage(file, {200, 100}, {700, 300, 40});
        QList<QJsonObject> layers = s.ae.layers();
        QJsonObject t = layers[0].value("transform").toObject();
        for (const auto &[p, v] : {std::pair<const char *, QJsonValue>{"rotationY", 30.0}, {"rotationX", 10.0},
                                   {"anchorPoint", QJsonArray{0, 0, 0}}, {"opacity", 50.0}}) {
            QJsonObject o = t.value(QLatin1String(p)).toObject();
            o.insert("value", v);
            t.insert(QLatin1String(p), o);
        }
        layers[0].insert("transform", t);
        layers[0].insert("flags", QJsonArray{"videoActive", "is3D"});
        layers[0].insert("parentId", 32);
        s.ae.setLayers(layers);
        QVERIFY(s.read());
        // Where the image's middle is, and the solid's.
        const auto middle = [&](qint64 layer, const math::Vec3 &p) {
            return s.model.scene().worldMatrix(s.model.objectForLayer(layer))->mapPoint(p);
        };
        const sync::AeLayer *from = s.model.layerOfObject(static_cast<qint64>(s.model.objectForLayer(image).value));
        QVERIFY(from && from->is3D);
        s.model.selectLayers({image});
        QCOMPARE(s.model.solids()->convertSelection(), QString());
        const qint64 solid = s.model.layerOfObject(s.model.selectedId())->id;
        const math::Vec3 a = middle(image, {100, -50, 0}), b = middle(solid, {0, 0, 0}); // SpatialAe's Y is up
        QVERIFY2((a - b).length() < 1e-6, qPrintable(QStringLiteral("%1 %2 %3 / %4 %5 %6").arg(a.x).arg(a.y).arg(a.z).arg(b.x).arg(b.y).arg(b.z)));
        QVERIFY(s.commit());
        QVERIFY(s.ae.lastShape.value("ownRotationY").toBool());
        const QJsonObject made = s.ae.layerNamed(QStringLiteral("logo_3D"));
        QCOMPARE(made.value("parentId").toInt(), 32);
        QCOMPARE(made.value("transform").toObject().value("rotationY").toObject().value("value").toDouble(), 30.0);
        QCOMPARE(made.value("transform").toObject().value("opacity").toObject().value("value").toDouble(), 50.0);
        QVERIFY((middle(made.value("id").toInteger(), {0, 0, 0}) - b).length() < 20.0); // AE's origin: its back or front face
    }

    void imageMade3DIsDeletedOrRefused()
    {
        Session s; // a Bridge from before
        const QString file = drawing(s.dir);
        const qint64 image = s.ae.addImage(file, {200, 100}, {700, 300, 0});
        QVERIFY(s.read());
        ui::ImageSolids &solids = *s.model.solids();
        const auto shown = [&] {
            return s.model.layerOfObject(static_cast<qint64>(s.model.objectForLayer(image).value))->videoActive;
        };
        s.model.selectLayers({image});
        QCOMPARE(solids.convertSelection(), QString());
        const int before = s.ae.transactions;
        s.model.commitEdits();
        QVERIFY(!s.model.commitReportOk());
        QVERIFY2(s.model.commitReport().join(QLatin1Char(' ')).contains(QStringLiteral("Bridge")),
                 qPrintable(s.model.commitReport().join(QLatin1Char(' '))));
        QCOMPARE(s.ae.transactions.load(), before);
        QCOMPARE(solids.count(), 1); // kept

        // Deleted: the image is seen again, in the same undo step.
        QVERIFY(!shown());
        s.model.deleteSelected();
        QCOMPARE(solids.count(), 0);
        QVERIFY(shown());
        s.model.undoEdit();
        QCOMPARE(solids.count(), 1);
        QVERIFY(!shown());
        s.model.undoEdit();

        // A file from the disk, and ones that are not images.
        const QString broken = s.dir.filePath(QStringLiteral("broken.png"));
        { QFile f(broken); QVERIFY(f.open(QIODevice::WriteOnly)); f.write("not a picture"); }
        QVERIFY(!solids.importImages({QUrl::fromLocalFile(broken)}).isEmpty());
        QVERIFY(!solids.importImages({QUrl::fromLocalFile(s.dir.filePath(QStringLiteral("gone.png")))}).isEmpty());
        QCOMPARE(solids.count(), 0);
        QCOMPARE(solids.importImages({QUrl::fromLocalFile(file)}), QString());
        QCOMPARE(solids.count(), 1);
        QVERIFY(shown()); // nothing was hidden for it
        QVERIFY(solids.shown(s.model.selectedId()).solid != nullptr);
        QVERIFY(QFile::remove(file)); // said, not hidden, and never committed half
        QVERIFY(solids.settings(s.model.selectedId()).value("problem").toString().contains(QStringLiteral("missing")));
        s.model.commitEdits();
        QVERIFY(!s.model.commitReportOk());
        QCOMPARE(s.ae.transactions.load(), before);
    }

    void rigPresets()
    {
        Session s;
        QVERIFY(s.read());
        ui::RigPresets &presets = *s.model.view()->rigPresets();
        presets.setFolder(s.dir.filePath(QStringLiteral("library")));
        const QString id = s.model.view()->newRig(QStringLiteral("orbit"));
        QCOMPARE(s.rigs().renameRig(id, QStringLiteral("Swing: 1/2?")), QString()); // not a file name
        s.model.setTime(1.0);
        QCOMPARE(s.rigs().setRigAnimated(id, QStringLiteral("azimuth"), true), QString());
        s.model.setTime(2.0);
        QCOMPARE(s.rigs().setRigValue(id, QStringLiteral("azimuth"), 800.0), QString());
        const QString layer = s.rigs().addMotionLayer(id, QStringLiteral("elevation"));
        QCOMPARE(s.rigs().setTrackValue(id, layer, 0, 12.0), QString());
        QCOMPARE(s.rigs().setShakeValue(id, QStringLiteral("enabled"), true), QString());

        const QVariantMap saved = presets.save(id, presets.libraryFile(QStringLiteral("Swing: 1/2?")),
                                               QStringLiteral("Swing: 1/2?"), QStringLiteral("Someone"));
        QVERIFY2(saved.value("ok").toBool(), qPrintable(saved.value("message").toString()));
        QCOMPARE(presets.presets().size(), 1);
        const QVariantMap listed = presets.presets().first().toMap();
        QCOMPARE(listed.value("name").toString(), QStringLiteral("Swing: 1/2?"));
        QCOMPARE(listed.value("author").toString(), QStringLiteral("Someone"));
        QCOMPARE(listed.value("duration").toDouble(), 1.0);
        QCOMPARE(listed.value("aspect").toString(), QStringLiteral("16:9"));
        // The next of the same name does not replace it.
        QVERIFY(presets.libraryFile(QStringLiteral("Swing: 1/2?")) != listed.value("file").toUrl());

        // At the playhead, as one undo step.
        s.model.setTime(3.0);
        const qsizetype rigs = s.rigs().setup().rigs.size();
        const QVariantMap loaded = presets.load(listed.value("file").toUrl(), true);
        QVERIFY2(loaded.value("ok").toBool(), qPrintable(loaded.value("message").toString()));
        const QString copy = loaded.value("rigId").toString();
        QVERIFY(copy != id && !copy.isEmpty());
        QCOMPARE(s.rigs().selectedRig(), copy);
        const auto from = s.rigs().rigKeys(id, QStringLiteral("azimuth")), to = s.rigs().rigKeys(copy, QStringLiteral("azimuth"));
        QCOMPARE(to.size(), 2);
        QCOMPARE(to[0].time, 3.0);
        QCOMPARE(to[1].time, 4.0);
        QCOMPARE(to[1].value, from[1].value); // 800 degrees, not 80
        QCOMPARE(s.rigs().find(copy)->motionLayers.size(), 1);
        QCOMPARE(s.rigs().find(copy)->shake, s.rigs().find(id)->shake);
        s.model.undoEdit();
        QCOMPARE(s.rigs().setup().rigs.size(), rigs);
        s.model.redoEdit();
        QCOMPARE(s.rigs().setup().rigs.size(), rigs + 1);
        // From the comp's start.
        const QString early = presets.load(listed.value("file").toUrl(), false).value("rigId").toString();
        QCOMPARE(s.rigs().rigKeys(early, QStringLiteral("azimuth")).first().time, 0.0);

        // A damaged file is listed with what is wrong, and adds nothing.
        const QString bad = s.dir.filePath(QStringLiteral("library/broken.spae"));
        QFile file(bad);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("{\"format\": \"spatialae.rig-preset\", \"version\": 1, \"rig\": {\"mode\": 12");
        file.close();
        presets.refresh();
        QCOMPARE(presets.presets().size(), 2);
        const qsizetype before = s.rigs().setup().rigs.size();
        QVERIFY(!presets.load(QUrl::fromLocalFile(bad), true).value("ok").toBool());
        QVERIFY(!presets.load(QUrl::fromLocalFile(s.dir.filePath("none.spae")), true).value("ok").toBool());
        QCOMPARE(s.rigs().setup().rigs.size(), before);
    }

    void shakeWithAnOlderBridge()
    {
        Session s{QStringList{}};
        QVERIFY(s.read());
        const QString id = s.model.view()->newRig(QStringLiteral("orbit"));
        QCOMPARE(s.rigs().setShakeValue(id, QStringLiteral("enabled"), true), QString());
        QCOMPARE(s.rigs().setShakeValue(id, QStringLiteral("commit"), QStringLiteral("wiggle")), QString());
        s.model.commitEdits(); // refused before anything is sent, and said why
        QVERIFY(!s.model.committing());
        QVERIFY(!s.model.commitReportOk());
        QVERIFY(s.model.commitReport().join(u' ').contains(QStringLiteral("too old")));
        QCOMPARE(s.ae.transactions.load(), 0);
        // A short bake still goes, one op per key.
        QCOMPARE(s.rigs().setShakeValue(id, QStringLiteral("commit"), QStringLiteral("bake")), QString());
        s.rigs().setRigSpan(id, 0.0, 1.0);
        QVERIFY(s.commit());
    }

    void commitReplaceUndoAndDelete()
    {
        Session s;
        QVERIFY(s.read());
        const QStringList before = s.ae.names();
        const int tracks = s.visibleTracks();
        const QString id = s.model.view()->newRig(QStringLiteral("orbit"));
        QVERIFY(!id.isEmpty());
        QCOMPARE(s.rigs().renameRig(id, QStringLiteral("Hero")), QString());
        s.model.setTime(1.0);
        QCOMPARE(s.rigs().setRigAnimated(id, QStringLiteral("azimuth"), true), QString());
        s.model.setTime(3.0);
        QCOMPARE(s.rigs().setRigValue(id, QStringLiteral("azimuth"), 765.0), QString()); // 2x 45
        s.rigs().setRigSpan(id, 1.0, 4.0);
        QCOMPARE(s.ae.names(), before); // nothing sent before a commit
        QCOMPARE(s.model.commitCount(), 1);

        // Commit: null hierarchy and camera in AE, trimmed, keys whole.
        QVERIFY(s.commit());
        QCOMPARE(s.ae.transactions.load(), 1);
        QVERIFY(s.ae.names().contains(QStringLiteral("Hero")));
        const QJsonObject azimuth = s.ae.layerNamed(QStringLiteral("Hero Azimuth"));
        QVERIFY(!azimuth.isEmpty());
        const QJsonArray keys = azimuth.value("transform").toObject().value("rotationY").toObject().value("keyframes").toArray();
        QCOMPARE(keys.size(), 2);
        QCOMPARE(std::abs(keys[1].toObject().value("value").toDouble() - keys[0].toObject().value("value").toDouble()) > 360.0, true);
        QCOMPARE(azimuth.value("inPoint").toDouble(), 1.0);
        QCOMPARE(azimuth.value("duration").toDouble(), 3.0);
        // SpatialAe: one rig, its keys, and only the other layers.
        QVERIFY(s.committed(id));
        QCOMPARE(s.model.commitCount(), 0);
        QCOMPARE(s.visibleTracks(), tracks);
        QCOMPARE(s.rigs().rigKeys(id, QStringLiteral("azimuth")).size(), 2);
        QVERIFY(!s.rigs().isNative(id));
        const qsizetype layersAfterOne = s.ae.layers().size();
        const auto firstLayers = s.ae.layers();

        // Undoing to before the change that was committed: pending again,
        // redo: as committed.
        s.model.undoEdit();
        QVERIFY(!s.committed(id));
        s.model.redoEdit();
        QVERIFY(s.committed(id));

        // A camera the user names like the rig's is theirs: never hidden.
        QList<QJsonObject> withOwn = s.ae.layers();
        QJsonObject own = s.ae.layerNamed(QStringLiteral("Hero"));
        own.insert("id", 9000);
        own.insert("parentId", 0);
        withOwn.prepend(own);
        s.ae.setLayers(withOwn);
        QVERIFY(s.read());
        QCOMPARE(s.visibleTracks(), tracks + 1);
        s.ae.setLayers(firstLayers);
        QVERIFY(s.read());

        // Again, changed: the old layers are replaced, not added to.
        QCOMPARE(s.rigs().setRigValue(id, QStringLiteral("distance"), 1234.0), QString());
        QCOMPARE(s.model.commitCount(), 1);
        QVERIFY(s.commit());
        QCOMPARE(s.ae.transactions.load(), 2);
        QCOMPARE(s.ae.layers().size(), layersAfterOne);
        QVERIFY(s.ae.layerNamed(QStringLiteral("Hero")).value("id") != firstLayers[0].value("id"));
        QVERIFY(s.committed(id));
        QCOMPARE(s.visibleTracks(), tracks);

        // Undo in After Effects brings the first version back: still hidden,
        // and the rig is pending, for AE does not hold it as it is now.
        const auto secondLayers = s.ae.layers();
        s.ae.setLayers(firstLayers);
        QVERIFY(s.read());
        QVERIFY(!s.committed(id));
        QCOMPARE(s.visibleTracks(), tracks);
        QVERIFY(s.commit());
        QCOMPARE(s.ae.layers().size(), secondLayers.size());

        // Deleting the rig: its layers go with the next commit.
        s.rigs().setSelectedRig(id);
        QCOMPARE(s.model.deleteSelected(), QString());
        QCOMPARE(s.model.commitCount(), 1);
        QCOMPARE(s.visibleTracks(), tracks); // not shown as loose layers meanwhile
        s.model.undoEdit();
        QCOMPARE(s.model.commitCount(), 0);
        QVERIFY(s.committed(id));
        s.model.redoEdit();
        QVERIFY(s.commit());
        QCOMPARE(s.ae.names(), before);
        QCOMPARE(s.model.commitCount(), 0);
    }

    void motionLayersCommitAsHiddenNulls()
    {
        Session s;
        QVERIFY(s.read());
        const QStringList before = s.ae.names();
        const int tracks = s.visibleTracks();
        const QString id = s.model.view()->newRig(QStringLiteral("orbit"));
        QCOMPARE(s.rigs().renameRig(id, QStringLiteral("Hero")), QString());
        // Three layers, the last turned off.
        QStringList layers;
        for (int i = 0; i < 3; ++i) {
            const QString t = s.rigs().addMotionLayer(id, QStringLiteral("elevation"));
            s.model.setTime(1.0);
            QCOMPARE(s.rigs().setRigAnimated(id, t, true), QString());
            s.model.setTime(2.0 + i);
            QCOMPARE(s.rigs().setTrackValue(id, t, 0, 10.0 * (i + 1)), QString());
            layers << t;
        }
        QCOMPARE(s.rigs().setMotionLayerEnabled(id, layers[2], false), QString());
        QCOMPARE(s.model.commitCount(), 1);
        QVERIFY(s.commit());
        QCOMPARE(s.ae.transactions.load(), 1);
        // Root, Azimuth, Elevation, the camera and one null per layer.
        QCOMPARE(s.ae.names().size(), before.size() + 4 + 2);
        const QJsonObject one = s.ae.layerNamed(QStringLiteral("Hero Elevation Layer 1"));
        const QJsonObject two = s.ae.layerNamed(QStringLiteral("Hero Elevation Layer 2"));
        const QJsonObject own = s.ae.layerNamed(QStringLiteral("Hero Elevation"));
        QVERIFY(!one.isEmpty() && !two.isEmpty() && !own.isEmpty());
        QVERIFY(s.ae.layerNamed(QStringLiteral("Hero Elevation Layer 3")).isEmpty());
        QCOMPARE(two.value("parentId").toInteger(), one.value("id").toInteger());
        QCOMPARE(own.value("parentId").toInteger(), two.value("id").toInteger());
        const auto keysOf = [](const QJsonObject &l) {
            return l.value("transform").toObject().value("rotationX").toObject().value("keyframes").toArray();
        };
        QCOMPARE(keysOf(one).size(), 2);
        QCOMPARE(keysOf(two).size(), 2);
        QCOMPARE(keysOf(own).size(), 0);
        QCOMPARE(keysOf(two)[1].toObject().value("value").toDouble(), -20.0);
        // Hidden in SpatialAe, and the rig still has its layers.
        QVERIFY(s.committed(id));
        QCOMPARE(s.visibleTracks(), tracks);
        QCOMPARE(s.rigs().find(id)->motionLayers.size(), 3);
        QCOMPARE(s.rigs().rigKeys(id, layers[0]).size(), 2);
        // One more: the nulls are replaced, not added to.
        s.rigs().addMotionLayer(id, QStringLiteral("distance"));
        QCOMPARE(s.model.commitCount(), 1);
        QVERIFY(s.commit());
        QCOMPARE(s.ae.names().size(), before.size() + 4 + 3);
        QCOMPARE(s.visibleTracks(), tracks);
        // Deleting the rig takes all of them.
        s.rigs().setSelectedRig(id);
        QCOMPARE(s.model.deleteSelected(), QString());
        QVERIFY(s.commit());
        QCOMPARE(s.ae.names(), before);
    }

    void everyKindOfRig()
    {
        Session s;
        QVERIFY(s.read());
        const int tracks = s.visibleTracks();
        const qsizetype layers = s.ae.layers().size();
        QStringList ids;
        for (const char *mode : {"free", "orbit", "advanced"})
            ids << s.model.view()->newRig(QLatin1String(mode));
        QVERIFY(s.commit());
        for (const QString &id : ids)
            QVERIFY(s.committed(id));
        QVERIFY(s.ae.layers().size() > layers + 3);
        QCOMPARE(s.visibleTracks(), tracks);
        QCOMPARE(s.model.keys()->rigTracks().size(), 3);
    }

    // Rigs older versions kept as SpatialAe's own null and camera layers.
    void olderRigsBecomeSingleRigs()
    {
        camera::CameraRig orbit;
        orbit.id = camera::newCameraId();
        orbit.name = QStringLiteral("Old Orbit");
        orbit.mode = camera::RigMode::Orbit;
        orbit.target.point = {100.0, 50.0, -200.0};
        orbit.azimuth = 30.0;
        orbit.elevation = 20.0;
        orbit.distance = 1500.0;
        orbit.zoom = 1800.0;
        anim::Keyframe k0, k1;
        k0.time = 0.0;
        k0.value = anim::Value::scalar(30.0);
        k1.time = 2.0;
        k1.value = anim::Value::scalar(450.0);
        QCOMPARE(camera::setRigKeys(orbit, u"azimuth", {k0, k1}), QString());
        camera::CameraRig held = orbit; // something of the comp's hangs on this one
        held.id = camera::newCameraId();
        held.name = QStringLiteral("Held");
        const auto createOld = [&](Session &s, const QString &store) {
            sync::AeEditSession session = s.model.editSession();
            const math::CompFrame comp = s.rigs().compFrame();
            sync::NativeCompData data;
            data.uuid = sync::NativeStore::newUuid();
            data.fingerprint = sync::NativeCompFingerprint::of(session.base().comp);
            sync::NativeRigWrite write{sync::AeTime{1, 25}, sync::AeTime{0, 25}, &data.nextId, nullptr};
            QString why = sync::createNativeRig(session, orbit, orbit.target.point, comp, write);
            if (why.isEmpty())
                why = sync::createNativeRig(session, held, held.target.point, comp, write);
            if (why.isEmpty()) {
                // A null of SpatialAe's own under the Held rig's root.
                const qint64 id = data.nextId--;
                why = session.createNativeLayer(sync::AeNewLayerKind::Null, QStringLiteral("Prop"), id, false, {}, false);
                for (const sync::NativeRig &r : sync::nativeRigs(session.preview()))
                    if (why.isEmpty() && r.id == held.id)
                        why = session.setParent(id, r.layerIds().first(), sync::AeParentMode::KeepValues);
            }
            data.layers = session.nativeLayers();
            if (why.isEmpty())
                why = sync::NativeStore(store).save(data);
            return why;
        };
        Session first;
        QVERIFY(first.read());
        Session s;
        // The same comp in both: its older data is there before it is read.
        QCOMPARE(createOld(first, s.dir.filePath(QStringLiteral("native"))), QString());
        QVERIFY(s.read());
        ui::CameraRigs &rigs = s.rigs();
        QCOMPARE(rigs.setup().rigs.size(), 2);
        // One single rig now, looking the same, its keys whole.
        QVERIFY(!rigs.isNative(orbit.id));
        const camera::CameraRig *now = rigs.find(orbit.id);
        QVERIFY(now);
        QCOMPARE(now->name, orbit.name);
        const QList<anim::Keyframe> keys = rigs.rigKeys(orbit.id, QStringLiteral("azimuth"));
        QCOMPARE(keys.size(), 2);
        QVERIFY(std::abs(keys[1].value.v[0] - 450.0) < 1e-6);
        for (const double t : {0.0, 1.0, 2.0}) {
            const camera::RigPose was = camera::rigPoseAt(orbit, orbit.target.point, t, rigs.pathContext());
            const camera::RigPose is = camera::rigPoseAt(*now, now->target.point, t, rigs.pathContext());
            QVERIFY((was.position - is.position).length() < 1e-3);
        }
        // The one another layer hangs on stays as it was: that layer would move.
        QVERIFY(rigs.isNative(held.id));
        // Saved: the same after a restart, with nothing converted twice.
        rigs.flush();
        s.model.flushNative();
        QVERIFY(QFile::exists(s.dir.filePath(QStringLiteral("cameras.json"))));
        s.model.view()->setCameraStorage(s.dir.filePath(QStringLiteral("cameras.json")));
        QVERIFY(s.read());
        QCOMPARE(rigs.setup().rigs.size(), 2);
        QCOMPARE(rigs.rigKeys(orbit.id, QStringLiteral("azimuth")).size(), 2);
        QVERIFY(s.commit());
        QVERIFY(s.committed(orbit.id));
    }

    void mixedSelection()
    {
        Session s;
        QVERIFY(s.read());
        const QString a = s.model.view()->newRig(QStringLiteral("orbit"));
        const QString b = s.model.view()->newRig(QStringLiteral("free"));
        QStringList order;
        for (const QVariant &t : s.model.timeline().value(QStringLiteral("tracks")).toList())
            order << QStringLiteral("obj:") + t.toMap().value(QStringLiteral("objectId")).toString();
        order << QStringLiteral("rig:") + a << QStringLiteral("rig:") + b;
        QCOMPARE(order.size(), 5);

        // Shift: everything between, layers and rigs; from the same anchor.
        s.model.clickItem(order[1], QStringLiteral("replace"), {});
        s.model.clickItem(order[4], QStringLiteral("range"), order);
        QCOMPARE(s.model.selectedItems().size(), 4);
        QCOMPARE(s.rigs().selectedRigs(), (QStringList{a, b}));
        QCOMPARE(s.model.selectionCount(), 2);
        QVERIFY(s.model.showsRig());
        s.model.clickItem(order[3], QStringLiteral("range"), order);
        QCOMPARE(s.model.selectedItems().size(), 3);
        s.model.clickItem(order[0], QStringLiteral("range"), order);
        QCOMPARE(s.model.selectedItems().size(), 2);
        QVERIFY(s.rigs().selectedRigs().isEmpty());
        QVERIFY(!s.model.showsRig());
        // Ctrl toggles one.
        s.model.clickItem(order[4], QStringLiteral("toggle"), {});
        s.model.clickItem(order[0], QStringLiteral("toggle"), {});
        QCOMPARE(s.model.selectedItems(), (QStringList{order[1], order[4]}));

        // Delete takes both, Ctrl+Z brings both back, in one step.
        QCOMPARE(s.model.deleteSelected(), QString());
        QCOMPARE(s.rigs().setup().rigs.size(), 1);
        QCOMPARE(s.visibleTracks(), 2);
        s.model.undoEdit();
        QCOMPARE(s.rigs().setup().rigs.size(), 2);
        QCOMPARE(s.visibleTracks(), 3);
        s.model.redoEdit();
        QCOMPARE(s.rigs().setup().rigs.size(), 1);
        QCOMPARE(s.visibleTracks(), 2);
        s.model.undoEdit();

        s.model.clickItem(order[3], QStringLiteral("replace"), {});
        s.model.clearSelection();
        QVERIFY(!s.model.anySelection());

        // U: nothing selected, every track with keys; again, closes them.
        QCOMPARE(s.rigs().setRigAnimated(a, QStringLiteral("azimuth"), true), QString());
        QCOMPARE(s.rigs().setRigAnimated(b, QStringLiteral("roll"), true), QString());
        QVariantMap u = s.model.keys()->animatedTracksToggle({});
        const QStringList all = u.value(QStringLiteral("tracks")).toStringList();
        QCOMPARE(all.size(), 2);
        QVERIFY(u.value(QStringLiteral("open")).toBool());
        QVERIFY(!s.model.keys()->animatedTracksToggle(all).value(QStringLiteral("open")).toBool());
        QVERIFY(s.model.keys()->animatedTracksToggle({all[0]}).value(QStringLiteral("open")).toBool());
        s.model.clickItem(order[4], QStringLiteral("replace"), {});
        QCOMPARE(s.model.keys()->animatedTracksToggle({}).value(QStringLiteral("tracks")).toStringList(),
                 QStringList{QStringLiteral("R|") + b});
        s.model.clickItem(order[0], QStringLiteral("replace"), {});
        QVERIFY(s.model.keys()->animatedTracksToggle({}).value(QStringLiteral("tracks")).toStringList().isEmpty());
    }

    void pathKeysInTheTimeline()
    {
        Session s;
        QVERIFY(s.read());
        ui::KeyframeEditor &keys = *s.model.keys();
        camera::CameraPath flight;
        for (int i = 0; i < 3; ++i) {
            camera::PathPoint p;
            p.position = {200.0 * i, 540.0 - 100.0 * i, -2000.0 + 300.0 * i};
            p.time = i;
            flight.points << p;
        }
        flight.duration = 2.0;
        const QString path = s.rigs().addPath(flight);
        const QString orbit = s.model.view()->newRig(QStringLiteral("orbit"));
        s.model.setTime(0.0);
        QCOMPARE(s.rigs().setRigAnimated(orbit, QStringLiteral("azimuth"), true), QString());
        s.model.setTime(2.0);
        QCOMPARE(s.rigs().setRigValue(orbit, QStringLiteral("azimuth"), 90.0), QString());

        const QString channel = QStringLiteral("R|%1|path").arg(path);
        const auto times = [&] {
            QList<double> out;
            for (const QVariant &k : keys.trackKeys(QStringLiteral("R|") + path))
                out << k.toMap().value(QStringLiteral("time")).toDouble();
            return out;
        };
        const QList<double> t0 = times();
        QCOMPARE(t0.size(), 3);

        // Moved like any key.
        keys.selectAt(channel, t0[2], QStringLiteral("replace"));
        QCOMPARE(keys.selectionCount(), 1);
        QCOMPARE(keys.moveSelected(0.4), QString());
        QVERIFY(std::abs(times()[2] - t0[2] - 0.4) < 1e-6);
        s.model.undoEdit();
        QVERIFY(std::abs(times()[2] - t0[2]) < 1e-6);

        // An ease copied from a rotation, pasted onto the path's key.
        const QString azimuth = QStringLiteral("R|%1|azimuth").arg(orbit);
        keys.selectAt(azimuth, 2.0, QStringLiteral("replace"));
        QCOMPARE(keys.applyEase(QStringLiteral("easyEase")), QString());
        QCOMPARE(keys.copyEase(), QString());
        keys.selectAt(channel, t0[1], QStringLiteral("replace"));
        QCOMPARE(keys.pasteEase(), QString());
        const auto &eased = s.rigs().setup().path(path)->points[1].ease;
        QVERIFY(eased.has_value());
        QCOMPARE(eased->in, anim::Interpolation::Bezier);
        QVERIFY(std::abs(eased->inSpeed) < 1e-6);

        // Deleted: the point goes.
        keys.selectAt(channel, times()[1], QStringLiteral("replace"));
        QCOMPARE(keys.deleteSelected(), QString());
        QCOMPARE(times().size(), 2);
        QVERIFY(s.commit()); // and the path reaches AE as a camera
        QVERIFY(s.committed(path));
    }
};

QTEST_GUILESS_MAIN(TestRigCommit)
#include "tst_rigcommit.moc"

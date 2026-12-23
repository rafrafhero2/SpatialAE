// The textured view without a renderer or After Effects: the Bridge's PNG
// writer, the snapshot cache, model files and layers, what the import takes
// over, and where the planes and models are drawn (docs/textured-view.md).
#include "AeLink.h"
#include "AeRouter.h"
#include "Assets/ModelAssets.h"
#include "Assets/ModelScale.h"
#include "Assets/TextureCache.h"
#include "Math/AeCoordinates.h"
#include "PipeServer.h"
#include "PngWriter.h"
#include "Scene/SceneDrawing.h"
#include "SceneViewModel.h"
#include "Serialization/SceneSerializer.h"
#include "ViewportAssets.h"
#include "../Viewport/SceneLights.h"
#include "../Viewport/TexturedQuadGeometry.h"

#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QJsonArray>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtCore/QTemporaryDir>
#include <QtGui/QImage>
#include <QtTest/QSignalSpy>
#include <QtTest/QTest>

#include <cstring>
#include <atomic>
#include <functional>
#include <mutex>
#include <thread>

#include <qt_windows.h>

using namespace spatialae;
using assets::TextureCache;
using spatialae::ui::SceneViewModel;
using scene::LayerTexture;

namespace {

constexpr qint64 kCardA = 36;        // 500 x 300 solid, 3D
constexpr qint64 kBackground2D = 16; // full-frame 2D solid

QJsonObject capture()
{
    QFile file(QString::fromUtf8(SPATIALAE_AE_COMPS_DIR) + QStringLiteral("/live-ae26.3-read-test-hd.json"));
    if (!file.open(QIODevice::ReadOnly))
        qFatal("cannot open the HD capture");
    return QJsonDocument::fromJson(file.readAll()).object();
}

// The capture with one layer's JSON changed.
QJsonObject captureWith(qint64 layerId, const std::function<void(QJsonObject &)> &change)
{
    QJsonObject json = capture();
    QJsonArray layers = json.value(QStringLiteral("layers")).toArray();
    for (qsizetype i = 0; i < layers.size(); ++i) {
        QJsonObject l = layers[i].toObject();
        if (l.value(QStringLiteral("id")).toInteger() == layerId) {
            change(l);
            layers[i] = l;
        }
    }
    json.insert(QStringLiteral("layers"), layers);
    return json;
}

QString modelFile(const char *name)
{
    return QDir(QString::fromUtf8(SPATIALAE_MODELS_DIR)).filePath(QString::fromLatin1(name));
}

const scene::SceneObject *objectOfLayer(const SceneViewModel &m, qint64 layer)
{
    return m.scene().object(m.objectForLayer(layer));
}

ui::AssetItemModel::Item itemOf(const SceneViewModel &m, qint64 layer)
{
    for (const ui::AssetItemModel::Item &i : m.assets()->layerItems()->items()) {
        if (i.layerId == layer)
            return i;
    }
    return {};
}

LayerTexture storeImage(TextureCache &cache, const QString &comp, qint64 layer, int w = 8, int h = 4)
{
    LayerTexture t;
    t.file = cache.newFilePath(comp, layer);
    QImage image(w, h, QImage::Format_RGBA8888);
    image.fill(Qt::red);
    if (!image.save(t.file, "PNG"))
        qFatal("cannot write the test image");
    t.right = 500;
    t.bottom = 300;
    t.pixelWidth = w;
    t.pixelHeight = h;
    t.takenAt = QStringLiteral("2026-12-22T10:00:00");
    return t;
}

// Answers ae.renderLayerFrame like the Bridge does, one layer at a time:
// PNG files in %TEMP%/SpatialAe/snapshots. kWiggler fails; kCardB names a file
// outside that folder, which SpatialAe must neither show nor delete.
class FakeBridge
{
public:
    explicit FakeBridge(const std::wstring &pipe, const QString &outside) : m_outside(outside), m_server(config(pipe))
    {
        std::string error;
        if (!m_server.start(error))
            qFatal("fake Bridge: %s", error.c_str());
        m_thread = std::thread([this] {
            while (!m_quit) {
                for (const auto &r : m_server.takeHostRequests())
                    answer(r);
                std::this_thread::sleep_for(std::chrono::milliseconds(2));
            }
        });
    }
    ~FakeBridge()
    {
        m_quit = true;
        m_thread.join();
    }
    QList<qint64> asked()
    {
        std::lock_guard lock(m_mutex);
        return m_asked;
    }

private:
    static ipc::win::PipeServerConfig config(const std::wstring &pipe)
    {
        ipc::win::PipeServerConfig c;
        c.pipeName = pipe;
        ipc::Json server(ipc::Json::Object{});
        server.set("name", ipc::kServerName);
        server.set("version", "test");
        server.set("pid", static_cast<std::int64_t>(GetCurrentProcessId()));
        c.session.serverInfo = server;
        ipc::Json host(ipc::Json::Object{});
        host.set("application", "Fake Host");
        host.set("version", "1.0");
        c.session.hostInfo = host;
        c.session.applicationMethods = {std::string(ipc::method::kRenderLayerFrame)};
        return c;
    }
    void answer(const ipc::win::HostRequest &r)
    {
        const qint64 layer = static_cast<qint64>(r.params["layerId"].asNumber());
        {
            std::lock_guard lock(m_mutex);
            m_asked << layer;
        }
        if (layer == 30)
            return m_server.respondError(r, ipc::ErrorCode::HostError, "render failed");
        bridge::png::Image image{16, 8, std::vector<std::uint8_t>(16 * 8 * 4, 200)};
        const auto png = bridge::png::encode(image);
        const QDir dir(QDir(QDir::tempPath()).filePath(QStringLiteral("SpatialAe/snapshots")));
        QDir().mkpath(dir.path());
        const QString path = layer == 34 ? m_outside
                                         : dir.filePath(QStringLiteral("test-%1-%2.png").arg(GetCurrentProcessId()).arg(layer));
        QFile f(path);
        if (f.open(QIODevice::WriteOnly))
            f.write(reinterpret_cast<const char *>(png.data()), static_cast<qint64>(png.size()));
        f.close();
        ipc::Json result(ipc::Json::Object{});
        result.set("path", path.toStdString());
        result.set("width", static_cast<std::int64_t>(16));
        result.set("height", static_cast<std::int64_t>(8));
        ipc::Json::Array rect;
        for (const double v : {0.0, 0.0, 500.0, 300.0})
            rect.push_back(ipc::Json(v));
        result.set("rect", ipc::Json(rect));
        m_server.respond(r, result);
    }

    QString m_outside;
    std::mutex m_mutex;
    QList<qint64> m_asked;
    std::atomic<bool> m_quit{false};
    ipc::win::PipeServer m_server;
    std::thread m_thread;
};

} // namespace

class TestTexturedView : public QObject
{
    Q_OBJECT

private slots:
    // --- The Bridge's PNG writer ----------------------------------------------

    void pngIsReadBackExactly()
    {
        bridge::png::Image image;
        image.width = 200; // more than one stored block (65535 bytes)
        image.height = 131;
        for (int y = 0; y < image.height; ++y)
            for (int x = 0; x < image.width; ++x)
                for (const int v : {x, y, x ^ y, (x * 7 + y) & 255})
                    image.rgba.push_back(static_cast<std::uint8_t>(v));
        const auto bytes = bridge::png::encode(image);
        const QImage read = QImage::fromData(bytes.data(), static_cast<int>(bytes.size()), "PNG")
                                .convertToFormat(QImage::Format_RGBA8888);
        QCOMPARE(read.size(), QSize(200, 131));
        for (int y = 0; y < image.height; ++y)
            QVERIFY(std::memcmp(read.constScanLine(y), image.rgba.data() + y * 800, 800) == 0);
        QVERIFY(bridge::png::encode({3, 3, {1, 2, 3}}).empty()); // wrong pixel count
    }

    void pngChecksumsMatchTheStandard()
    {
        const auto *s = reinterpret_cast<const std::uint8_t *>("123456789");
        QCOMPARE(bridge::png::crc32(s, 9), 0xCBF43926u);
        QCOMPARE(bridge::png::adler32(s, 9), 0x091E01DEu);
    }

    void fitKeepsAspectAndEdgeColors()
    {
        // Left half opaque red, right half transparent green: averaging must
        // not bleed green into the edge.
        bridge::png::Image image;
        image.width = 400;
        image.height = 100;
        for (int y = 0; y < 100; ++y)
            for (int x = 0; x < 400; ++x) {
                const bool left = x < 197;
                for (const int v : {left ? 255 : 0, left ? 0 : 255, 0, left ? 255 : 0})
                    image.rgba.push_back(static_cast<std::uint8_t>(v));
            }
        const auto small = bridge::png::fit(image, 64);
        QCOMPARE(small.width, 64);
        QCOMPARE(small.height, 16);
        for (std::size_t i = 0; i < small.rgba.size(); i += 4) {
            if (small.rgba[i + 3] > 0) {
                QCOMPARE(int(small.rgba[i]), 255);
                QCOMPARE(int(small.rgba[i + 1]), 0);
            }
        }
        QCOMPARE(bridge::png::fit(image, 400).width, 400); // never enlarged
    }

    // --- The snapshot cache ---------------------------------------------------

    void cacheSurvivesARestartAndReplacesFiles()
    {
        QTemporaryDir dir;
        const QString comp = TextureCache::compKey(QStringLiteral("C:/Work/Shots.aep"), 7);
        QCOMPARE(comp, TextureCache::compKey(QStringLiteral("c:/work/./shots.aep"), 7));
        QVERIFY(comp != TextureCache::compKey(QStringLiteral("C:/Work/Shots.aep"), 8));
        QString first;
        {
            TextureCache cache;
            QVERIFY(cache.open(dir.filePath(QStringLiteral("t"))));
            const LayerTexture a = storeImage(cache, comp, 5);
            QVERIFY(cache.put(comp, 5, a));
            first = a.file;
            const LayerTexture b = storeImage(cache, comp, 5, 16, 8);
            QVERIFY(cache.put(comp, 5, b));
            QVERIFY(!QFile::exists(first)); // the replaced image is deleted
            QVERIFY(cache.save());
        }
        TextureCache again;
        QString why;
        QVERIFY(again.open(dir.filePath(QStringLiteral("t")), &why));
        QVERIFY2(why.isEmpty(), qPrintable(why));
        QCOMPARE(again.entryCount(comp), 1);
        QCOMPARE(again.entry(comp, 5)->pixelWidth, 16);
        QCOMPARE(again.entry(comp, 5)->right, 500.0);
        QVERIFY(!again.entry(comp, 6));

        // A deleted image is dropped, not shown broken.
        QVERIFY(QFile::remove(again.entry(comp, 5)->file));
        QVERIFY(again.open(dir.filePath(QStringLiteral("t")), &why));
        QVERIFY(!again.hasComp(comp));
        QVERIFY(!why.isEmpty());
    }

    // Over the limit the comps not refreshed for longest go, never the shown one.
    void cacheStaysUnderItsLimit()
    {
        QTemporaryDir dir;
        TextureCache cache;
        QVERIFY(cache.open(dir.path()));
        QStringList comps;
        for (int i = 0; i < 4; ++i) { // the first is the oldest
            const QString comp = TextureCache::compKey(QStringLiteral("C:/Work/Shots.aep"), i + 1);
            comps << comp;
            scene::LayerTexture t;
            t.file = cache.newFilePath(comp, 5);
            t.right = t.bottom = 10;
            t.pixelWidth = t.pixelHeight = 10;
            QFile f(t.file);
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write(QByteArray(1000, 'x'));
            f.flush();
            QVERIFY(f.setFileTime(QDateTime::currentDateTime().addDays(i - 10), QFileDevice::FileModificationTime));
            f.close();
            QVERIFY(cache.put(comp, 5, t));
        }
        QCOMPARE(cache.trim(4000, comps[0]), 0);
        QCOMPARE(cache.trim(2500, comps[0]), 2);
        QVERIFY(cache.hasComp(comps[0]) && cache.hasComp(comps[3]));
        QVERIFY(!cache.hasComp(comps[1]) && !cache.hasComp(comps[2]));
        QVERIFY(!QDir(dir.filePath(comps[1])).exists());
        QCOMPARE(cache.trim(0, comps[0]), 1); // the kept one stays, whatever its size
        QVERIFY(cache.hasComp(comps[0]));
    }

    void cacheOnlyTouchesItsOwnFolder()
    {
        QTemporaryDir dir;
        const QString outside = dir.filePath(QStringLiteral("keep.png"));
        QImage(4, 4, QImage::Format_RGB32).save(outside);
        const QString root = dir.filePath(QStringLiteral("t"));
        TextureCache cache;
        QVERIFY(cache.open(root));
        const QString comp = TextureCache::compKey({}, 1);
        LayerTexture t = storeImage(cache, comp, 1);
        t.file = outside;
        QVERIFY(!cache.put(comp, 1, t));
        t.file = root + QStringLiteral("/../keep.png");
        QVERIFY(!cache.put(comp, 1, t));
        QVERIFY(cache.newFilePath(QStringLiteral("../x"), 1).isEmpty());

        // An index that names a file outside is not believed.
        QFile index(QDir(root).filePath(QStringLiteral("index.json")));
        QVERIFY(index.open(QIODevice::WriteOnly));
        index.write(QJsonDocument(QJsonObject{
                        {QStringLiteral("version"), 1},
                        {QStringLiteral("comps"),
                         QJsonObject{{comp, QJsonObject{{QStringLiteral("1"),
                                                         QJsonObject{{QStringLiteral("file"), QStringLiteral("../keep.png")},
                                                                     {QStringLiteral("rect"), QJsonArray{0, 0, 4, 4}},
                                                                     {QStringLiteral("pixelWidth"), 4},
                                                                     {QStringLiteral("pixelHeight"), 4}}}}}}}})
                        .toJson());
        index.close();
        QVERIFY(cache.open(root));
        QVERIFY(!cache.hasComp(comp));
        cache.clearAll();
        QVERIFY(QFile::exists(outside));
    }

    // --- Models ---------------------------------------------------------------

    void modelFilesAreRecognized()
    {
        for (const char *ok : {"a.glb", "a.GLTF", "C:/x y/a.obj", "a.fbx"})
            QVERIFY2(assets::isSupportedModelFile(QString::fromLatin1(ok)), ok);
        for (const char *no : {"a.blend", "a.png", "glb", ""})
            QVERIFY2(!assets::isSupportedModelFile(QString::fromLatin1(no)), no);
        QCOMPARE(assets::modelPathFromTags({QStringLiteral("native"), QStringLiteral("spatialae:model=C:\\m\\a=b.glb")}),
                 QStringLiteral("C:\\m\\a=b.glb"));
        QVERIFY(assets::modelPathFromTags({QStringLiteral("null")}).isEmpty());
    }

    void gltfSizeMatchesAfterEffects_data()
    {
        // Bounds of real glTF files, and the bounds After Effects saved for
        // the same files (Object Scale 1), as x, -y, -z: its axes.
        QTest::addColumn<QList<double>>("file");
        QTest::addColumn<QList<double>>("ae");
        QTest::newRow("tv") << QList<double>{-0.8611, -0.9494, -0.5461, 0.8683, 0.9504, 0.5356}
                            << QList<double>{-440.878, -486.596, -274.226, 444.571, 486.112, 279.596};
        // After Effects saved this one before its root node's turn (x, z, y).
        QTest::newRow("room") << QList<double>{-4.9340, 0.0, -5.4086, 5.0244, 3.8539, 4.5498}
                              << QList<double>{-2526.183, -1973.203, -2329.485, 2572.512, 0.0, 2769.211};
    }
    void gltfSizeMatchesAfterEffects()
    {
        QFETCH(QList<double>, file);
        QFETCH(QList<double>, ae);
        const assets::ModelBox box{{file[0], file[1], file[2]}, {file[3], file[4], file[5]}};
        const assets::ModelBox px = assets::modelFit(QStringLiteral("m.glb"), box).apply(box);
        // The file bounds are rounded to 1e-4 units: 0.05 px.
        const auto same = [](double a, double b) { return std::abs(a - b) < 0.06; };
        QVERIFY(same(px.min.x, ae[0]) && same(px.max.x, ae[3]));
        QVERIFY(same(-px.max.y, ae[1]) && same(-px.min.y, ae[4]));
        QVERIFY(same(-px.max.z, ae[2]) && same(-px.min.z, ae[5]));
    }

    void gltfBoundsAreReadFromTheFile()
    {
        for (const char *name : {"textured.glb", "metal.gltf"}) {
            QString error;
            const auto box = assets::readGltfBounds(modelFile(name), &error);
            QVERIFY2(box, qPrintable(error));
            QVERIFY(box->isValid() && box->size().x > 0.0);
            const assets::ModelBox local = assets::modelLocalBox(modelFile(name));
            QVERIFY(math::fuzzyEqual(local.size(), box->size() * 512.0, 1e-9));
        }
        QString error;
        QVERIFY(!assets::readGltfBounds(modelFile("broken.glb"), &error));
        QVERIFY(!error.isEmpty());
        QVERIFY(!assets::readGltfBounds(modelFile("missing.glb")));
        // Not known: the default box. Not measured (OBJ): fitted into it.
        QCOMPARE(assets::modelLocalBox(modelFile("broken.glb")), assets::ModelBox{});
        QCOMPARE(assets::modelLocalBox(modelFile("box.obj")), assets::ModelBox{});
        const assets::ModelBox obj{{1, 0, 0}, {3, 1, 1}};
        const assets::ModelBox fitted = assets::modelFit(QStringLiteral("a.obj"), obj).apply(obj);
        QVERIFY(math::fuzzyEqual(fitted.min, math::Vec3{-100, -50, -50}, 1e-9));
        QVERIFY(math::fuzzyEqual(fitted.max, math::Vec3{100, 50, 50}, 1e-9));

        // Node transforms count (scale under a quarter turn and an offset),
        // normalized integers are unpacked, and a loop of nodes ends.
        QTemporaryDir dir;
        QFile f(dir.filePath(QStringLiteral("nodes.gltf")));
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write(R"({"asset":{"version":"2.0"},"scene":0,"scenes":[{"nodes":[0]}],
            "nodes":[{"translation":[10,0,0],"rotation":[0,0,0.70710678118654757,0.70710678118654757],"children":[1]},
                     {"scale":[2,2,2],"mesh":0,"children":[0]}],
            "meshes":[{"primitives":[{"attributes":{"POSITION":0}}]}],
            "accessors":[{"componentType":5122,"normalized":true,"count":8,"type":"VEC3",
                          "min":[0,0,0],"max":[32767,0,0]}]})");
        f.close();
        // Without the loop's further turns the first pass gives x 10, y 0..2.
        const auto nodes = assets::readGltfBounds(f.fileName(), &error);
        QVERIFY2(nodes, qPrintable(error));
        QVERIFY(nodes->max.y >= 2.0 - 1e-9 && nodes->min.x <= 10.0 + 1e-9);
    }

    // The reported case: a jacket 1.9021 units tall, 742.2 px from a camera
    // with Zoom 2666.7 in a 1920 x 1080 comp.
    void modelFillsTheFrameAsInAfterEffects()
    {
        const assets::ModelBox file{{-0.76532, -0.95127, -0.21207}, {0.76334, 0.95086, 0.22019}};
        const math::Vec3 size = assets::modelFit(QStringLiteral("jacket.glb"), file).apply(file).size();
        QVERIFY(std::abs(size.y - 973.89) < 0.01);
        const double onScreen = size.y * 2666.7 / 742.2;
        QVERIFY(std::abs(onScreen - 3499.2) < 0.5); // 3.2 comp heights; a 200 px cube gave 719 px
    }

    void importedModelStaysOutOfTheCommit()
    {
        SceneViewModel m(nullptr);
        QVERIFY(m.loadAeComp(capture()));
        QVERIFY(!m.importModel(QUrl::fromLocalFile(modelFile("missing.glb"))).isEmpty());
        QVERIFY(!m.importModel(QUrl::fromLocalFile(modelFile("make_models.py"))).isEmpty());
        const int commits = m.commitCount();
        const int objects = m.objectCount();

        QCOMPARE(m.importModel(QUrl::fromLocalFile(modelFile("textured.glb"))), QString());
        QCOMPARE(m.objectCount(), objects + 1);
        const scene::SceneObject *o = m.scene().object(scene::ObjectId{static_cast<quint64>(m.selectedId())});
        QVERIFY(o);
        QCOMPARE(o->type, scene::ObjectType::Model);
        QCOMPARE(o->name, QStringLiteral("textured"));
        QCOMPARE(QDir::fromNativeSeparators(std::get<scene::ModelData>(o->data).assetPath).toLower(),
                 QDir::cleanPath(modelFile("textured.glb")).toLower());
        QCOMPARE(m.commitCount(), commits); // nothing for After Effects
        QCOMPARE(std::get<scene::ModelData>(o->data).box, assets::modelLocalBox(modelFile("textured.glb")));

        // It moves, and undo removes the move, then the model.
        QCOMPARE(m.setComponent(m.selectedId(), QStringLiteral("position"), -1, 0, 100.0), QString());
        QCOMPARE(m.commitCount(), commits);
        m.undoEdit();
        m.undoEdit();
        QCOMPARE(m.objectCount(), objects);
    }

    void modelIsPlacedAtItsObject()
    {
        scene::SceneData s;
        const scene::ObjectId id = s.createObject(scene::ObjectType::Model, QStringLiteral("M")).id;
        math::Transform t;
        t.position = {10, 20, -30};
        t.scale = {2, 2, 2};
        s.setLocalTransform(id, t);
        const auto p = viewport::modelPlacement(s, *s.object(id));
        QVERIFY(p.ok && p.exact);
        QVERIFY(math::fuzzyEqual(p.position, math::Vec3{10, 20, -30}, 1e-9));
        QVERIFY(math::fuzzyEqual(p.scale, math::Vec3{2, 2, 2}, 1e-9));

        // Its box disappears only when the file is shown and it is not selected.
        viewport::DrawOptions options;
        options.parentLinks = false;
        const auto lines = [&] { return viewport::drawScene(s, options).lines.vertexCount(); };
        const auto box = lines();
        options.shownModels.insert(id);
        QVERIFY(lines() < box);
        options.selected.insert(id);
        QVERIFY(lines() >= box);
    }

    // --- Layers ---------------------------------------------------------------

    void extrusionAndFootagePathAreKept()
    {
        const QJsonObject json = captureWith(kCardA, [](QJsonObject &l) {
            l.insert(QStringLiteral("geometry"),
                     QJsonObject{{QStringLiteral("extrusionDepth"),
                                  QJsonObject{{QStringLiteral("value"), 25.0}, {QStringLiteral("keys"), 0},
                                              {QStringLiteral("streamType"), QStringLiteral("1d")}}}});
        });
        SceneViewModel m(nullptr);
        QVERIFY(m.loadAeComp(json));
        QCOMPARE(std::get<scene::LayerData>(objectOfLayer(m, kCardA)->data).extrusionDepth, 25.0);
        QCOMPARE(m.assets()->layerInfo(static_cast<qint64>(m.objectForLayer(kCardA).value))
                     .value(QStringLiteral("extrusion")).toDouble(), 25.0);
    }

    void snapshotsShowOnlyInTexturedModeAndStayWhileScrubbing()
    {
        QTemporaryDir dir;
        SceneViewModel m(nullptr);
        QVERIFY(m.loadAeComp(capture()));
        const QString comp = m.assets()->compKey();
        QVERIFY(!comp.isEmpty());
        {
            TextureCache cache;
            QVERIFY(cache.open(dir.path()));
            QVERIFY(cache.put(comp, kCardA, storeImage(cache, comp, kCardA)));
            QVERIFY(cache.put(comp, kBackground2D, storeImage(cache, comp, kBackground2D)));
            QVERIFY(cache.save());
        }
        m.setTextureCache(dir.path());

        QVERIFY(!m.assets()->textured());
        QVERIFY(m.assets()->layerItems()->items().isEmpty());
        const auto cards = m.drawing().fills.vertexCount();

        m.assets()->setTextured(true);
        QCOMPARE(m.assets()->layerItems()->rowCount(), 2);
        QVERIFY(m.drawing().fills.vertexCount() < cards); // the snapshot replaces the card
        // The 2D background, last in the stack, goes behind the 3D layers.
        QVERIFY(!objectOfLayer(m, kBackground2D)->is3D);
        QCOMPARE(itemOf(m, kBackground2D).placement, QStringLiteral("behind"));
        QVERIFY(!m.assets()->pictureInFront());
        QVERIFY(itemOf(m, kCardA).placement.isEmpty());
        // Hidden with the other 2D layers, in both modes; the panels keep it.
        const qsizetype rows = m.timeline().value(QStringLiteral("tracks")).toList().size();
        m.setShow2DLayers(false);
        QCOMPARE(m.assets()->layerItems()->rowCount(), 1);
        QVERIFY(m.drawOptions().hidden.contains(m.objectForLayer(kBackground2D)));
        QVERIFY(!m.drawOptions().hidden.contains(m.objectForLayer(kCardA)));
        QCOMPARE(m.timeline().value(QStringLiteral("tracks")).toList().size(), rows);
        m.assets()->setTextured(false);
        QVERIFY(m.drawing().fills.vertexCount() < cards);
        m.setShow2DLayers(true);
        QCOMPARE(m.drawing().fills.vertexCount(), cards);
        m.assets()->setTextured(true);
        QCOMPARE(m.assets()->layerItems()->rowCount(), 2);
        QSignalSpy added(m.assets()->layerItems(), &QAbstractItemModel::rowsInserted);
        QSignalSpy removed(m.assets()->layerItems(), &QAbstractItemModel::rowsRemoved);

        // An edit rebuilds the scene; the same planes stay (not reloaded).
        QCOMPARE(m.setComponent(static_cast<qint64>(m.objectForLayer(kCardA).value), QStringLiteral("position"), -1, 0,
                                10.0), QString());
        // Neither does another layer that renumbers the scene's objects.
        QCOMPARE(m.importModel(QUrl::fromLocalFile(modelFile("box.obj"))), QString());
        QCOMPARE(m.assets()->modelItems()->rowCount(), 1);
        QCOMPARE(itemOf(m, kCardA).objectId, static_cast<qint64>(m.objectForLayer(kCardA).value));

        // No After Effects: refreshing says why, and changes nothing.
        QVERIFY(!m.assets()->canRefresh());
        QVERIFY(!m.assets()->refreshTextures().isEmpty());
        QCOMPARE(m.assets()->layerItems()->rowCount(), 2);
        QCOMPARE(added.count() + removed.count(), 0);

        // A file that cannot be shown leaves the list; its box is drawn.
        m.assets()->modelFinished(m.assets()->modelItems()->items()[0].file, false, QStringLiteral("bad"));
        QTRY_COMPARE(m.assets()->modelItems()->rowCount(), 0);
        m.undoEdit();

        m.assets()->setTextured(false);
        QVERIFY(m.assets()->layerItems()->items().isEmpty());
        QCOMPARE(m.drawing().fills.vertexCount(), cards);

        m.assets()->setTextured(true);
        m.assets()->clearCache();
        QVERIFY(m.assets()->layerItems()->items().isEmpty());
        QCOMPARE(m.drawing().fills.vertexCount(), cards);
    }

    // 2D pictures go where After Effects composites them: by the layer stack.
    void flatLayersFollowTheStack()
    {
        // Layers from the top: 2D, 3D, 2D, 3D, 2D, 2D (of another time).
        QJsonObject json = capture();
        const QJsonArray all = json.value(QStringLiteral("layers")).toArray();
        QJsonObject card;
        for (const QJsonValue &l : all) {
            if (l.toObject().value(QStringLiteral("id")).toInteger() == kCardA)
                card = l.toObject();
        }
        QJsonArray layers;
        for (int i = 0; i < 6; ++i) {
            QJsonObject l = card;
            l.insert(QStringLiteral("index"), i);
            l.insert(QStringLiteral("id"), 100 + i);
            l.insert(QStringLiteral("parentId"), 0);
            if (i != 1 && i != 3) {
                QJsonArray flags;
                for (const QJsonValue &f : l.value(QStringLiteral("flags")).toArray()) {
                    if (f.toString() != QLatin1String("is3D"))
                        flags << f;
                }
                l.insert(QStringLiteral("flags"), flags);
            }
            if (i == 5) {
                l.insert(QStringLiteral("inPoint"), 1000.0);
                l.insert(QStringLiteral("duration"), 5.0);
            }
            layers << l;
        }
        json.insert(QStringLiteral("layers"), layers);
        QJsonObject comp = json.value(QStringLiteral("comp")).toObject();
        if (comp.contains(QStringLiteral("layerCount")))
            comp.insert(QStringLiteral("layerCount"), 6);
        json.insert(QStringLiteral("comp"), comp);

        QTemporaryDir dir;
        SceneViewModel m(nullptr);
        QVERIFY(m.loadAeComp(json));
        {
            TextureCache cache;
            QVERIFY(cache.open(dir.path()));
            const QString key = m.assets()->compKey();
            for (int i = 0; i < 6; ++i)
                QVERIFY(cache.put(key, 100 + i, storeImage(cache, key, 100 + i)));
            QVERIFY(cache.save());
        }
        m.setTextureCache(dir.path());
        m.assets()->setTextured(true);
        const char *const want[] = {"front", "", "plane", "", "behind", "behind"};
        for (int i = 0; i < 6; ++i)
            QCOMPARE(itemOf(m, 100 + i).placement, QString::fromLatin1(want[i]));
        QCOMPARE(itemOf(m, 104).order, 5);
        QVERIFY(m.assets()->pictureInFront());
        // Only those between their in and out points are shown.
        ui::TexturedQuadGeometry quad;
        quad.setSceneModel(&m);
        quad.setObjectId(itemOf(m, 104).objectId);
        QVERIFY(quad.valid());
        quad.setObjectId(itemOf(m, 105).objectId);
        QVERIFY(!quad.valid());

        // Moving the top layer to the bottom changes its place, not its plane.
        QSignalSpy removed(m.assets()->layerItems(), &QAbstractItemModel::rowsRemoved);
        m.select(static_cast<qint64>(m.objectForLayer(100).value));
        QCOMPARE(m.arrangeSelection(QStringLiteral("back")), QString());
        QCOMPARE(itemOf(m, 100).placement, QStringLiteral("behind"));
        QCOMPARE(removed.count(), 0);
        QVERIFY(!m.assets()->pictureInFront());
    }

    // The textured view's light nodes: values, and no work when not used.
    void aeLightsFollowTheScene()
    {
        SceneViewModel m(nullptr);
        QVERIFY(m.loadAeComp(capture()));
        ui::SceneLights lights;
        lights.setSceneModel(&m);
        QSignalSpy changed(&lights, &ui::SceneLights::changed);
        m.setTime(0.5);
        QCOMPARE(lights.count(), 0); // idle until it is used
        QCOMPARE(changed.count(), 0);
        lights.setActive(true);
        QCOMPARE(lights.count(), 2);
        QCOMPARE(lights.spotCount(), 1);
        QCOMPARE(lights.pointCount(), 1);
        QCOMPARE(lights.point()[0].toMap().value(QStringLiteral("brightness")).toDouble(), 0.4);
        // Scrubbing still lights notifies nothing.
        const int before = static_cast<int>(changed.count());
        m.setTime(1.0);
        m.setTime(1.5);
        QCOMPARE(changed.count(), before);
        // An edit does, without making new nodes.
        QSignalSpy counts(&lights, &ui::SceneLights::countsChanged);
        qint64 point = 0;
        for (const auto id : m.scene().depthFirstOrder()) {
            const auto *l = m.scene().object(id)->light();
            if (l && l->type == scene::LightType::Point)
                point = static_cast<qint64>(id.value);
        }
        QCOMPARE(m.setComponent(point, QStringLiteral("intensity"), -1, 0, 90.0), QString());
        QCOMPARE(lights.point()[0].toMap().value(QStringLiteral("brightness")).toDouble(), 0.9);
        QCOMPARE(counts.count(), 0);
        lights.setActive(false);
        QCOMPARE(lights.count(), 0);
        QCOMPARE(lights.pointCount(), 0);
    }

    void refreshRendersEachLayerOnceWhenAsked()
    {
        QTemporaryDir dir;
        const QString outside = dir.filePath(QStringLiteral("private.png"));
        const std::wstring pipe = L"\\\\.\\pipe\\spatialae-test-tex-" + std::to_wstring(GetCurrentProcessId());
        FakeBridge bridge(pipe, outside);
        ae::AeLink::Options options;
        options.pipeName = pipe;
        options.requireAfterEffects = false;
        options.clientVersion = "test";
        ae::AeLink link(options);
        ae::AeRouter router(&link, nullptr);
        SceneViewModel m(&router);
        m.setTextureCache(dir.filePath(QStringLiteral("cache")));
        QVERIFY(m.loadAeComp(capture()));
        link.start();
        QTRY_VERIFY(m.assets()->canRefresh());

        // Cards mode asks for nothing, not even while scrubbing or editing.
        m.setComponent(static_cast<qint64>(m.objectForLayer(kCardA).value), QStringLiteral("position"), -1, 0, 5.0);
        QTest::qWait(60);
        QVERIFY(bridge.asked().isEmpty());

        // The first switch fetches every shown layer with pixels, once.
        m.setShow2DLayers(false);
        m.assets()->setTextured(true);
        QVERIFY(m.assets()->refreshing());
        QTRY_VERIFY(!m.assets()->refreshing());
        QList<qint64> asked = bridge.asked();
        QCOMPARE(QSet<qint64>(asked.cbegin(), asked.cend()).size(), asked.size());
        QVERIFY(asked.contains(kCardA) && asked.contains(30) && asked.contains(34));
        for (const qint64 no : {kBackground2D, qint64(32), qint64(41), qint64(40)}) // hidden 2D, null, camera, light
            QVERIFY(!asked.contains(no));

        // The good ones are cached and shown; the failed keep their cards.
        QVERIFY(m.assets()->textureFor(kCardA));
        QCOMPARE(m.assets()->textureFor(kCardA)->pixelWidth, 16);
        QVERIFY(m.assets()->cache().isInside(m.assets()->textureFor(kCardA)->file));
        QVERIFY(!m.assets()->textureFor(30));
        QVERIFY(!m.assets()->textureFor(34));
        QVERIFY(QFile::exists(outside)); // refused, and not deleted
        QVERIFY2(m.assets()->status().contains(QStringLiteral("2 failed")), qPrintable(m.assets()->status()));

        // Edits and switching back and forth do not render again.
        m.setComponent(static_cast<qint64>(m.objectForLayer(kCardA).value), QStringLiteral("position"), -1, 0, 9.0);
        m.assets()->setTextured(false);
        m.assets()->setTextured(true);
        QTest::qWait(60);
        QCOMPARE(bridge.asked().size(), asked.size());

        // Showing the 2D layers fetches those that have none, and only them.
        m.setShow2DLayers(true);
        QTRY_VERIFY(!m.assets()->refreshing());
        QVERIFY(m.assets()->textureFor(kBackground2D));
        for (const qint64 again : bridge.asked().mid(asked.size()))
            QVERIFY(again != kCardA);
        asked = bridge.asked();

        // Refresh Textures does; Cancel stops it.
        QCOMPARE(m.assets()->refreshTextures(), QString());
        m.assets()->cancelRefresh();
        QVERIFY(!m.assets()->refreshing());
        QTest::qWait(100);
        QVERIFY(bridge.asked().size() <= asked.size() + 1);
        QVERIFY(m.assets()->textureFor(kCardA)); // the old snapshot stays
        link.stop(QStringLiteral("test done"));
    }

    void quadCoversTheLayer()
    {
        scene::SceneData s;
        const scene::ObjectId id = s.createObject(scene::ObjectType::Layer, QStringLiteral("L")).id;
        scene::LayerData d{.left = 0, .top = 0, .width = 200, .height = 100};
        s.setData(id, d);
        QVERIFY(!viewport::textureQuad(s, *s.object(id)));
        d.texture.file = QStringLiteral("x.png");
        d.texture.right = 200;
        d.texture.bottom = 100;
        s.setData(id, d);
        const auto q = viewport::textureQuad(s, *s.object(id));
        QVERIFY(q);
        // Left-top first: image left -> -X side, image top -> +Y side.
        QVERIFY((*q)[1].x - (*q)[0].x > 199.999 && (*q)[1].x - (*q)[0].x < 200.001);
        QVERIFY((*q)[0].y - (*q)[3].y > 99.999 && (*q)[0].y - (*q)[3].y < 100.001);
    }

    void serializerKeepsTexturesExtrusionAndModelFiles()
    {
        scene::SceneData s;
        const scene::ObjectId layer = s.createObject(scene::ObjectType::Layer, QStringLiteral("L")).id;
        scene::LayerData d{.left = 0, .top = 0, .width = 200, .height = 100};
        d.extrusionDepth = 12.5;
        d.texture = LayerTexture{QStringLiteral("C:/c/a.png"), -10, -5, 210, 105, 220, 110,
                                 QStringLiteral("2026-12-22T10:00:00")};
        s.setData(layer, d);
        const scene::ObjectId model = s.createObject(scene::ObjectType::Model, QStringLiteral("M")).id;
        scene::ModelData md = std::get<scene::ModelData>(s.object(model)->data);
        md.assetPath = QStringLiteral("C:/m/a.glb");
        md.box = {{-1, -2, -3}, {4, 5, 6}};
        s.setData(model, md);

        scene::SceneData loaded;
        QString error;
        QVERIFY2(scene::SceneSerializer::fromBytes(scene::SceneSerializer::toBytes(s), &loaded, &error), qPrintable(error));
        const auto &l = std::get<scene::LayerData>(loaded.object(layer)->data);
        QCOMPARE(l.extrusionDepth, 12.5);
        QVERIFY(l.texture == d.texture);
        QCOMPARE(std::get<scene::ModelData>(loaded.object(model)->data).assetPath, QStringLiteral("C:/m/a.glb"));
        QCOMPARE(std::get<scene::ModelData>(loaded.object(model)->data).box, md.box);
    }
};

QTEST_GUILESS_MAIN(TestTexturedView)
#include "tst_texturedview.moc"

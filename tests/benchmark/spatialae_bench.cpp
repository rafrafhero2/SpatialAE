// Performance benchmark (docs/performance.md): how long the editor's common
// operations take for comps of several sizes, without a window. The window's
// own share is measured by SpatialAe.exe --smoke-test --smoke-profile.
//
//   spatialae_bench [--layers 50,200,1000] [--out results.json]
//               [--check]              exit 1 when an operation is over its budget
//   spatialae_bench --write-comp file.json [--layers 500]   a comp for --ae-comp

#include "FocusTools.h"
#include "SceneViewModel.h"
#include "Scene/SceneDrawing.h"
#include "Selection/ScenePicking.h"
#include "SyntheticComp.h"
#include "Sync/AeSceneImport.h"
#include "Sync/AeTimeSampling.h"
#include "ViewportController.h"

#include <QtCore/QCoreApplication>
#include <QtCore/QElapsedTimer>
#include <QtCore/QLoggingCategory>

#include <algorithm>
#include <cstdio>
#include <functional>

using namespace spatialae;

namespace {

struct Result
{
    int layers;
    const char *name;
    double median, worst;
    double budget; // ms at 1000 layers and below; 0: not checked
};

class Bench
{
public:
    QList<Result> results;
    int layers = 0;

    void measure(const char *name, double budget, int runs, const std::function<void(int)> &action)
    {
        QList<double> ms;
        QElapsedTimer total;
        total.start();
        for (int i = 0; i < runs && (i < 3 || total.elapsed() < 2500); ++i) {
            QElapsedTimer clock;
            clock.start();
            action(i);
            ms << static_cast<double>(clock.nsecsElapsed()) / 1e6;
            QCoreApplication::processEvents(); // timers, not measured
        }
        std::sort(ms.begin(), ms.end());
        const Result r{layers, name, ms[ms.size() / 2], ms.back(), budget};
        std::printf("%6d  %-34s median %9.3f ms   worst %9.3f ms%s\n", layers, name, r.median, r.worst,
                    budget > 0 && r.median > budget ? "   OVER BUDGET" : "");
        std::fflush(stdout);
        results << r;
    }
};

} // namespace

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    QLoggingCategory::setFilterRules(QStringLiteral("spatialae.*.info=false\n*.debug=false"));
    const QStringList args = app.arguments();
    const auto option = [&](const char *name) {
        const qsizetype i = args.indexOf(QLatin1String(name));
        return i > 0 && i + 1 < args.size() ? args[i + 1] : QString();
    };
    const QString comps = QStringLiteral(SPATIALAE_AE_COMPS_DIR);
    QList<int> sizes;
    for (const QString &n : (option("--layers").isEmpty() ? QStringLiteral("50,200,1000") : option("--layers")).split(u','))
        sizes << std::clamp(n.toInt(), 10, 5000);

    if (const QString path = option("--write-comp"); !path.isEmpty()) {
        testing::SyntheticOptions o;
        o.layers = sizes.first();
        QFile f(path);
        if (!f.open(QIODevice::WriteOnly) || f.write(QJsonDocument(testing::syntheticComp(comps, o)).toJson()) < 0) {
            std::fprintf(stderr, "cannot write %s\n", qPrintable(path));
            return 2;
        }
        return 0;
    }

    Bench b;
    for (const int n : sizes) {
        b.layers = n;
        testing::SyntheticOptions o;
        o.layers = n;
        const QJsonObject json = testing::syntheticComp(comps, o);
        const sync::AeParseResult parsed = sync::parseAeComp(json);
        if (!parsed.snapshot) {
            std::fprintf(stderr, "synthetic comp rejected: %s\n", qPrintable(parsed.error));
            return 2;
        }
        // The steps every rebuild is made of.
        b.measure("core: parse a read", 0, 20, [&](int) { (void)sync::parseAeComp(json); });
        b.measure("core: sample every key", 0, 40, [&](int i) { (void)sync::aeSnapshotAtTime(*parsed.snapshot, 0.04 * i); });
        b.measure("core: import into SceneData", 0, 40, [&](int) { (void)sync::importAeComp(*parsed.snapshot); });
        const sync::AeImportResult imported = sync::importAeComp(*parsed.snapshot);
        b.measure("core: draw the scene", 0, 40, [&](int) { (void)viewport::drawScene(imported.scene, {}); });

        ui::SceneViewModel m(nullptr);
        if (!m.loadAeComp(json)) {
            std::fprintf(stderr, "comp not shown\n");
            return 2;
        }
        const auto object = [&](int i) { return static_cast<qint64>(m.objectForLayer(1000 + i).value); };
        const int last = n - 1;
        const auto oneChanged = [&](int i) {
            QJsonObject changed = json;
            QJsonArray layers = changed.value(QStringLiteral("layers")).toArray();
            layers[last] = testing::withValue(layers[last].toObject(), QStringLiteral("transform"),
                                              QStringLiteral("scale"), QJsonArray{100 + i, 100, 100});
            changed.insert(QStringLiteral("layers"), layers);
            return changed;
        };
        QList<QJsonObject> updates;
        for (int i = 0; i < 12; ++i)
            updates << oneChanged(i);

        b.measure("open the comp", 1000, 8, [&](int) {
            ui::SceneViewModel fresh(nullptr);
            fresh.loadAeComp(json);
        });
        b.measure("read it again, nothing changed", 250, 8, [&](int) { m.loadAeComp(json); });
        b.measure("sync: one layer changed in AE", 250, 12, [&](int i) { m.loadAeComp(updates[i]); });
        b.measure("select a layer", 16, 40, [&](int i) { m.select(object(i * 7 % n)); });
        b.measure("select everything", 50, 10, [&](int) { m.clearSelection(); m.selectAll(); });
        m.select(object(last));
        b.measure("scrub the time by a frame", 50, 60, [&](int i) { m.setTime(0.04 * (i + 1)); });
        m.goToReadTime();
        b.measure("orbit the view", 4, 200, [&](int) { m.view()->orbit(3, 1); });
        m.focus()->setPlaneShown(true);
        b.measure("orbit the view, focus plane on", 4, 200, [&](int) { m.view()->orbit(3, 1); });
        m.focus()->setPlaneShown(false);
        b.measure("pick in the viewport", 16, 60, [&](int i) { m.view()->pickAt(200 + i * 10, 150 + i * 4, 0); });
        m.select(object(last));
        b.measure("edit a value", 100, 30, [&](int i) {
            (void)m.setComponent(object(last), QStringLiteral("opacity"), -1, 0, 20.0 + i);
        });
        b.measure("drag a value, one step", 50, 30, [&, started = false](int i) mutable {
            if (!started) {
                started = true;
                (void)m.beginScrub({object(last)}, QStringLiteral("position"), -1, 0);
            }
            m.scrubBy(i + 1.0);
            if (i == 29)
                (void)m.endScrub(30.0);
        });
        if (m.scrubbing())
            (void)m.endScrub(30.0);
        QVariantList cards;
        for (int i = o.cameras; i < n; ++i)
            cards << object(i);
        b.measure("edit a value on every layer", 250, 6, [&](int i) {
            (void)m.setComponents(cards, QStringLiteral("scale"), -1, 0, 50.0 + i);
        });
        b.measure("undo", 100, 10, [&](int) { m.undoEdit(); });
    }

    if (const QString path = option("--out"); !path.isEmpty()) {
        QJsonArray list;
        for (const Result &r : b.results)
            list << QJsonObject{{QStringLiteral("layers"), r.layers}, {QStringLiteral("name"), QLatin1String(r.name)},
                                {QStringLiteral("medianMs"), r.median}, {QStringLiteral("worstMs"), r.worst}};
        QFile f(path);
        if (f.open(QIODevice::WriteOnly))
            f.write(QJsonDocument(list).toJson());
    }
    if (!args.contains(QStringLiteral("--check")))
        return 0;
    return std::any_of(b.results.cbegin(), b.results.cend(),
                       [](const Result &r) { return r.budget > 0 && r.median > r.budget; });
}

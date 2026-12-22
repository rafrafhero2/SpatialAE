// SpatialAe viewport feasibility prototype.
//
//   SpatialAe_ViewportPrototype.exe [--smoke-test] [--benchmark <report.md>]
//                               [--vsync-off] [--backend d3d11|d3d12|vulkan|opengl]
//                               [--log-stderr]

#include "Diagnostics/Logging.h"
#include "PerfProbe.h"

#include <QtCore/QCommandLineParser>
#include <QtGui/QGuiApplication>
#include <QtGui/QSurfaceFormat>
#include <QtQml/QQmlApplicationEngine>
#include <QtQuick/QQuickWindow>
#include <QtQuick3D/QQuick3D>
#include <QtQuickControls2/QQuickStyle>

using spatialae::diagnostics::Logging;
using spatialae::diagnostics::LoggingOptions;

int main(int argc, char *argv[])
{
    QCoreApplication::setOrganizationName(QStringLiteral("SpatialAe"));
    QCoreApplication::setApplicationName(QStringLiteral("SpatialAe Viewport Prototype"));

    // Parse before QGuiApplication: surface format and graphics API must be
    // chosen before the first window exists.
    QStringList args;
    for (int i = 0; i < argc; ++i)
        args << QString::fromLocal8Bit(argv[i]);

    QCommandLineParser parser;
    const QCommandLineOption smokeOpt(QStringLiteral("smoke-test"), QStringLiteral("Run checks and exit."));
    const QCommandLineOption benchOpt(QStringLiteral("benchmark"), QStringLiteral("Run benchmark, write report."),
                                      QStringLiteral("file"));
    const QCommandLineOption vsyncOpt(QStringLiteral("vsync-off"), QStringLiteral("Disable vsync."));
    const QCommandLineOption backendOpt(QStringLiteral("backend"), QStringLiteral("Graphics API."),
                                        QStringLiteral("api"));
    const QCommandLineOption stderrOpt(QStringLiteral("log-stderr"), QStringLiteral("Log to stderr."));
    parser.addOptions({smokeOpt, benchOpt, vsyncOpt, backendOpt, stderrOpt});
    parser.parse(args);

    LoggingOptions logging;
    logging.echoToStderr = parser.isSet(stderrOpt);
    Logging::initialize(logging); // no log file: console/debugger only

    const QString benchmarkOutput = parser.value(benchOpt);
    const bool vsyncOff = parser.isSet(vsyncOpt) || !benchmarkOutput.isEmpty();

    // Qt Quick 3D's recommended default format (depth/stencil sizes), plus
    // optional vsync-off so benchmarks measure real frame cost, not 60 Hz.
    QSurfaceFormat format = QQuick3D::idealSurfaceFormat();
    if (vsyncOff)
        format.setSwapInterval(0);
    QSurfaceFormat::setDefaultFormat(format);

    const QString backend = parser.value(backendOpt).toLower();
    if (backend == QLatin1String("d3d12"))
        QQuickWindow::setGraphicsApi(QSGRendererInterface::Direct3D12);
    else if (backend == QLatin1String("vulkan"))
        QQuickWindow::setGraphicsApi(QSGRendererInterface::Vulkan);
    else if (backend == QLatin1String("opengl"))
        QQuickWindow::setGraphicsApi(QSGRendererInterface::OpenGL);
    else
        QQuickWindow::setGraphicsApi(QSGRendererInterface::Direct3D11);

    // GPU timestamps feed View3D.renderStats.lastCompletedGpuTime; they are off by default.
    if (!benchmarkOutput.isEmpty() && !qEnvironmentVariableIsSet("QSG_RHI_PROFILE"))
        qputenv("QSG_RHI_PROFILE", "1");

    spatialae::proto::PerfProbe::configure(benchmarkOutput, parser.isSet(smokeOpt), vsyncOff);

    QQuickStyle::setStyle(QStringLiteral("Fusion"));
    QGuiApplication app(argc, argv);

    QQmlApplicationEngine engine;
    int qmlWarnings = 0;
    QObject::connect(&engine, &QQmlEngine::warnings, &engine,
                     [&qmlWarnings](const QList<QQmlError> &warnings) {
                         for (const QQmlError &w : warnings) {
                             ++qmlWarnings;
                             qCWarning(lcQml).noquote() << w.toString();
                         }
                     });
    engine.setOutputWarningsToStandardError(false);
    QObject::connect(&engine, &QQmlApplicationEngine::objectCreationFailed, &app,
                     [] { QCoreApplication::exit(1); }, Qt::QueuedConnection);
    engine.loadFromModule("SpatialAe.ViewportPrototype", "Main");
    if (engine.rootObjects().isEmpty())
        return 1;

    const int code = app.exec();
    if (parser.isSet(smokeOpt) && qmlWarnings > 0) {
        qCCritical(lcApp) << "Smoke test saw" << qmlWarnings << "QML warnings";
        return code == 0 ? 3 : code;
    }
    return code;
}

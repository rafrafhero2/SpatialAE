#include "Application/Application.h"

#include "AeLink.h"
#include "AeRouter.h"
#include "Application/AeCepSelfTest.h"
#include "Application/AeLinkSelfTest.h"
#include "Application/AeWriteSelfTest.h"
#include "Application/CrashHandler.h"
#include "Application/FatalError.h"
#include "Application/OpenFiles.h"
#include "Diagnostics/ErrorReporter.h"
#include "Diagnostics/Logging.h"
#include "Serialization/LegacyData.h"
#include "ViewModels/AppSettings.h"
#include "ViewModels/AppViewModel.h"
#include "ViewModels/Feedback.h"
#include "ViewModels/ShortcutRegistry.h"
#include "ViewModels/SceneViewModel.h"
#include "ViewModels/Updater.h"
#include "ViewModels/ViewportAssets.h"
#include "ViewModels/ViewportController.h"
#include "spatialae/BuildInfo.h"

#include <QtCore/QDir>
#include <QtCore/QElapsedTimer>
#include <QtCore/QEventLoop>
#include <QtCore/QFile>
#include <QtCore/QFileInfo>
#include <QtCore/QJsonArray>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtCore/QProcess>
#include <QtCore/QSaveFile>
#include <QtCore/QStandardPaths>
#include <QtCore/QSysInfo>
#include <QtCore/QTimer>
#include <QtGui/QGuiApplication>
#include <QtGui/QIcon>
#include <QtGui/QKeyEvent>
#include <QtGui/QWindow>
#include <QtGui/qpa/qwindowsysteminterface.h>
#include <rhi/qrhi.h>
#include <QtGui/QImage>
#include <QtQml/QQmlApplicationEngine>
#include <QtQuick/QQuickItem>
#include <QtQuick/QQuickWindow>
#include <QtQuickControls2/QQuickStyle>

#include <cstdio>
#include <exception>

#include <qt_windows.h>

namespace spatialae::app {

using diagnostics::ErrorReporter;
using diagnostics::Logging;
using diagnostics::Severity;

namespace {

// Shortcuts by the key's place, whatever the keyboard layout.
//
// With a layout whose letters are not Latin (Hebrew, for one), Qt 6.10 on
// Windows matches shortcuts only against the layout's letter: Ctrl+Z
// arrives as key Z, but the shortcut map is offered only Ctrl + the Hebrew
// letter on that key, so Ctrl+Z, V, F... never fire. A key press that reaches the app unmatched is
// offered to the shortcut map once more as the US layout's key at the same
// place. The focused item still gets the ShortcutOverride first, so a text
// field keeps its own keys (typing, its Ctrl+Z).
class LayoutIndependentShortcuts : public QObject
{
public:
    using QObject::QObject;

    bool eventFilter(QObject *, QEvent *e) override
    {
        if (e->type() != QEvent::KeyPress)
            return false;
        auto *k = static_cast<QKeyEvent *>(e);
        // A key press goes up the items one by one: decide once.
        if (k == m_last && k->timestamp() == m_lastTime)
            return false;
        m_last = k;
        m_lastTime = k->timestamp();
        const int latin = ui::ShortcutRegistry::latinKeyForVirtualKey(k->nativeVirtualKey());
        QWindow *window = QGuiApplication::focusWindow();
        if (latin == 0 || !window)
            return false;
        // Native codes left out: the shortcut map then matches the key given.
        return QWindowSystemInterface::handleShortcutEvent(window, k->timestamp(), latin, k->modifiers(), 0, 0, 0,
                                                           k->text(), k->isAutoRepeat(), k->count());
    }

private:
    const QKeyEvent *m_last = nullptr;
    quint64 m_lastTime = 0;
};

constexpr int kSmokeTestFrameTimeoutMs = 15000;

// Writes to the console the app was started from. SpatialAe.exe is a GUI
// (WIN32 subsystem) executable, so it has no console of its own.
void printToConsole(const QString &text)
{
    HANDLE out = GetStdHandle(STD_OUTPUT_HANDLE);
    if (out == nullptr || out == INVALID_HANDLE_VALUE) {
        if (AttachConsole(ATTACH_PARENT_PROCESS))
            out = GetStdHandle(STD_OUTPUT_HANDLE);
    }
    if (out == nullptr || out == INVALID_HANDLE_VALUE) {
        MessageBoxW(nullptr, reinterpret_cast<const wchar_t *>(text.utf16()), L"SpatialAe",
                    MB_OK | MB_ICONINFORMATION);
        return;
    }

    const QString line = text.endsWith(QLatin1Char('\n')) ? text : text + QLatin1Char('\n');
    DWORD written = 0;
    if (GetFileType(out) == FILE_TYPE_CHAR) {
        WriteConsoleW(out, line.utf16(), static_cast<DWORD>(line.size()), &written, nullptr);
    } else {
        const QByteArray utf8 = line.toUtf8();
        WriteFile(out, utf8.constData(), static_cast<DWORD>(utf8.size()), &written, nullptr);
    }
}

void ensureStderrAvailable()
{
    const HANDLE err = GetStdHandle(STD_ERROR_HANDLE);
    if (err != nullptr && err != INVALID_HANDLE_VALUE)
        return; // Redirected (pipe/file) or already attached.
    if (AttachConsole(ATTACH_PARENT_PROCESS)) {
        FILE *stream = nullptr;
        freopen_s(&stream, "CONOUT$", "w", stderr);
    }
}

QString dataRoot()
{
    // %LOCALAPPDATA%\SpatialAe
    return QDir(QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation))
        .filePath(QStringLiteral("SpatialAe"));
}

// Notes where this SpatialAe.exe is, for the After Effects panel's Launch button
// (integration/cep/js/launcher.js).
void rememberExecutable()
{
    const QString path = QDir(dataRoot()).filePath(QStringLiteral("app.json"));
    const QByteArray json =
        QJsonDocument(QJsonObject{{QStringLiteral("executable"),
                                   QDir::toNativeSeparators(QCoreApplication::applicationFilePath())}})
            .toJson();
    QFile old(path);
    if (old.open(QIODevice::ReadOnly) && old.readAll() == json)
        return;
    old.close();
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly) || file.write(json) < 0 || !file.commit())
        qCWarning(lcApp).noquote() << "Could not note SpatialAe's path in" << path << ":" << file.errorString();
}

QString roamingRoot()
{
    // %APPDATA%\SpatialAe: small choices that follow the user (shortcuts).
    const QString appData = qEnvironmentVariable("APPDATA");
    return appData.isEmpty() ? dataRoot() : QDir(QDir::fromNativeSeparators(appData)).filePath(QStringLiteral("SpatialAe"));
}

} // namespace

int Application::run(int argc, char *argv[])
{
    QCoreApplication::setOrganizationName(QStringLiteral("SpatialAe"));
    QCoreApplication::setApplicationName(QString::fromUtf8(build::kProductName));
    QCoreApplication::setApplicationVersion(QString::fromUtf8(build::kVersion));

    // Parsed before Qt starts so logging can capture Qt's own startup.
    const CommandLineResult commandLine = parseCommandLine(processArguments());

    try {
        Application application(commandLine);
        return application.exec(argc, argv);
    } catch (const std::exception &e) {
        showFatalError(QStringLiteral("SpatialAe"),
                       QStringLiteral("An unexpected error stopped SpatialAe:\n%1")
                           .arg(QString::fromLocal8Bit(e.what())));
    } catch (...) {
        showFatalError(QStringLiteral("SpatialAe"),
                       QStringLiteral("An unexpected error stopped SpatialAe."));
    }
    Logging::shutdown();
    return EXIT_FAILURE;
}

Application::Application(const CommandLineResult &commandLine)
    : m_commandLine(commandLine)
{
    initializeDiagnostics();
}

Application::~Application()
{
    // Explicit teardown order (see header).
    m_engine.reset();
    m_sceneViewModel.reset();
    m_updater.reset();
    m_feedback.reset();
    m_appViewModel.reset();
    // Says goodbye to After Effects and joins the links' I/O threads.
    m_aeRouter.reset();
    m_cepLink.reset();
    m_aeLink.reset();
    m_errorReporter.reset();
    m_qtApp.reset();
    qCInfo(lcApp) << "Shut down cleanly.";
    Logging::shutdown();
}

void Application::initializeDiagnostics()
{
    const CommandLineOptions &options = m_commandLine.options;

    setFatalErrorDialogsEnabled(!options.smokeTest);
    if (options.logToStderr)
        ensureStderrAvailable();

    const QString root = dataRoot();

    diagnostics::LoggingOptions logging;
    logging.logDirectory = options.logDirectory.isEmpty()
                               ? QDir(root).filePath(QStringLiteral("logs"))
                               : options.logDirectory;
    logging.verbose = options.verbose;
    logging.echoToStderr = options.logToStderr;
    // Failure is logged by Logging itself; the app keeps running without a file.
    Logging::initialize(logging);

    // Runs with a log folder of their own (tests) keep their crashes there,
    // out of the user's crash notices.
    m_crashDirectory = options.logDirectory.isEmpty() ? QDir(root).filePath(QStringLiteral("crashes"))
                                                      : QDir(options.logDirectory).filePath(QStringLiteral("crashes"));
    CrashHandlerOptions crash;
    crash.directory = m_crashDirectory;
    crash.logFile = Logging::currentLogFilePath();
    crash.version = QStringLiteral("%1 (%2)").arg(QString::fromUtf8(build::kVersion), QString::fromUtf8(build::kConfiguration));
    installCrashHandler(crash);

    qCInfo(lcApp).noquote() << QStringLiteral("%1 %2 (%3) starting")
                                   .arg(QString::fromUtf8(build::kProductName),
                                        QString::fromUtf8(build::kVersion),
                                        QString::fromUtf8(build::kConfiguration));
    qCInfo(lcApp).noquote() << "Qt runtime" << qVersion() << "| built with Qt" << QT_VERSION_STR
                            << "|" << QSysInfo::prettyProductName()
                            << QSysInfo::currentCpuArchitecture();
    qCInfo(lcApp).noquote() << "Log file:" << Logging::currentLogFilePath();
}

int Application::exec(int &argc, char **argv)
{
    // Fusion respects the application palette fully, which the dark theme
    // relies on. Must be set before the first QML engine is created.
    QQuickStyle::setStyle(QStringLiteral("Fusion"));

    m_qtApp = std::make_unique<QGuiApplication>(argc, argv);
    m_qtApp->setWindowIcon(QIcon(QStringLiteral(":/spatialae.ico")));
    m_qtApp->installEventFilter(new LayoutIndependentShortcuts(m_qtApp.get()));

    if (!m_commandLine.errorText.isEmpty()) {
        printToConsole(m_commandLine.errorText + QStringLiteral("\n\n") + commandLineHelpText());
        return 2;
    }
    if (m_commandLine.helpRequested) {
        printToConsole(commandLineHelpText());
        return EXIT_SUCCESS;
    }
    if (m_commandLine.versionRequested) {
        printToConsole(QCoreApplication::applicationName() + QLatin1Char(' ') +
                       QCoreApplication::applicationVersion());
        return EXIT_SUCCESS;
    }

    // After Effects talks to one SpatialAe: a running one takes the files.
    const CommandLineOptions &start = m_commandLine.options;
    if (!start.files.isEmpty() && !start.smokeTest && !start.noAeLink && OpenFiles::sendToRunning(start.files)) {
        qCInfo(lcApp) << "Files given to the SpatialAe that runs.";
        return EXIT_SUCCESS;
    }

    m_errorReporter = std::make_unique<ErrorReporter>();

    ae::AeLink::Options linkOptions;
    linkOptions.clientVersion = build::kVersion;
    m_aeLink = std::make_unique<ae::AeLink>(linkOptions);
    ae::AeLink::Options cepOptions;
    cepOptions.clientVersion = build::kVersion;
    cepOptions.cepPanel = true;
    m_cepLink = std::make_unique<ae::AeLink>(cepOptions);
    m_aeRouter = std::make_unique<ae::AeRouter>(m_aeLink.get(), m_cepLink.get());

    if (m_commandLine.options.aeLinkTest) {
        m_aeLink->start();
        AeLinkSelfTestOptions test;
        test.soakSeconds = m_commandLine.options.aeLinkSoakSeconds;
        const int result = runAeLinkSelfTest(*m_aeLink, test);
        m_aeLink->stop(QStringLiteral("self-test finished"));
        return result;
    }
    if (m_commandLine.options.aeCepTest) {
        m_aeLink->start();
        m_cepLink->start();
        const int result = runAeCepSelfTest(*m_aeLink, *m_cepLink);
        m_cepLink->stop(QStringLiteral("CEP self-test finished"));
        m_aeLink->stop(QStringLiteral("CEP self-test finished"));
        return result;
    }
    if (m_commandLine.options.aeWriteTest) {
        m_aeLink->start();
        const int result = runAeWriteSelfTest(*m_aeLink);
        m_aeLink->stop(QStringLiteral("write self-test finished"));
        return result;
    }
    // The smoke test stays independent of a running After Effects.
    const bool liveLink = !m_commandLine.options.noAeLink && !m_commandLine.options.smokeTest;
    if (liveLink) {
        m_aeLink->start();
        m_cepLink->start();
    }

    const bool isReleaseBuild = qstrcmp(build::kConfiguration, "Release") == 0;
    m_appViewModel = std::make_unique<ui::AppViewModel>(
        *m_errorReporter, m_aeLink.get(), m_cepLink.get(), Logging::currentLogFilePath(),
        /*diagnosticsEnabled=*/!isReleaseBuild || m_commandLine.options.verbose);
    m_feedback = std::make_unique<ui::Feedback>(ui::Feedback::Environment{
        QStringLiteral("%1 (%2)").arg(m_appViewModel->version(), m_appViewModel->buildConfiguration()),
        Logging::currentLogFilePath(), [this] {
            if (!m_appViewModel->hostConnected())
                return QStringLiteral("Not connected");
            return m_appViewModel->hostState() == QLatin1String("connected")
                       ? m_appViewModel->hostName()
                       : QStringLiteral("connected through the CEP panel (version not known)");
        }});
    m_appViewModel->checkForCrash(m_crashDirectory);
    if (const auto &crash = m_appViewModel->lastCrash())
        m_feedback->setLastCrash(crash->summary(), crash->logFile);
    m_sceneViewModel = std::make_unique<ui::SceneViewModel>(
        m_aeRouter.get(), [this](const QString &status) { m_appViewModel->setStatusMessage(status); });
    // Preferences (Edit > Preferences). The smoke test and other test runs
    // use the defaults and save nothing.
    const bool testRun = m_commandLine.options.smokeTest || m_commandLine.options.noAeLink;
    const QString settingsFile = testRun ? QString() : QDir(dataRoot()).filePath(QStringLiteral("settings.ini"));
    if (!settingsFile.isEmpty()) {
        QDir().mkpath(dataRoot());
        if (m_commandLine.options.dataDirectory.isEmpty()) {
            // What a version under the earlier name saved, once.
            for (const QString &folder : {dataRoot(), roamingRoot()}) {
                QString error;
                if (const int files = importLegacyData(legacyFolderFor(folder), folder, &error); files > 0)
                    qCInfo(lcApp).noquote() << "Took over" << files << "files of an earlier version into" << folder;
                else if (!error.isEmpty())
                    qCWarning(lcApp).noquote() << "An earlier version's files were not taken over:" << error;
            }
            rememberExecutable();
        }
    }
    m_settings = std::make_unique<ui::AppSettings>(settingsFile);
    // Updates from GitHub Releases. Test runs never go online.
    m_updater = std::make_unique<ui::Updater>(
        m_appViewModel->version(), testRun ? QString() : QDir(dataRoot()).filePath(QStringLiteral("updates")));
    // Camera rigs and bookmarks are SpatialAe's own, kept per comp beside the
    // settings (never in the AE project). Test runs keep none.
    // SpatialAe's own layers (native camera rigs) are kept per comp in
    // native/, one file each (docs/decisions/0002, D7).
    const QString keep = !m_commandLine.options.dataDirectory.isEmpty()
                             ? QDir(m_commandLine.options.dataDirectory).absolutePath()
                             : (testRun ? QString() : dataRoot());
    // Shortcut presets: %APPDATA%\SpatialAe\shortcuts, or in a test's own folder.
    m_shortcuts = std::make_unique<ui::ShortcutRegistry>(
        keep.isEmpty()                                      ? QString()
        : m_commandLine.options.dataDirectory.isEmpty() ? roamingRoot() + QStringLiteral("/shortcuts")
                                                        : QDir(keep).filePath(QStringLiteral("shortcuts")),
        settingsFile);
    m_sceneViewModel->setNativeStore(keep.isEmpty() ? QString() : QDir(keep).filePath(QStringLiteral("native")));
    // Layer snapshots of the textured view (docs/textured-view.md).
    m_sceneViewModel->setTextureCache(keep.isEmpty() ? QString() : QDir(keep).filePath(QStringLiteral("textures")));
    // Camera rig presets (.spae) the preset browser lists.
    m_sceneViewModel->view()->rigPresets()->setFolder(
        keep.isEmpty() ? QString() : QDir(keep).filePath(QStringLiteral("rig-presets")));
    m_sceneViewModel->view()->setCameraStorage(keep.isEmpty() ? QString()
                                                              : QDir(keep).filePath(QStringLiteral("cameras.json")));
    {
        ui::AppSettings *settings = m_settings.get();
        ui::SceneViewModel *scene = m_sceneViewModel.get();
        auto apply = [settings, scene] {
            scene->setParentLinks(settings->showParentLinks());
            scene->setShow2DLayers(settings->show2DLayers());
            scene->setOffsetNulls(settings->offsetNulls());
            scene->view()->setSnapSteps(settings->snapMove(), settings->snapRotate(), settings->snapScale());
        };
        apply();
        scene->view()->setLocalSpace(settings->localAxes());
        if (liveLink)
            scene->setLiveSync(settings->liveSync());
        QObject::connect(settings, &ui::AppSettings::changed, scene, apply);
        // The menus change these directly: remember the choice.
        QObject::connect(scene, &ui::SceneViewModel::parentLinksChanged, settings,
                         [settings, scene] { settings->setShowParentLinks(scene->parentLinks()); });
        QObject::connect(scene, &ui::SceneViewModel::syncChanged, settings, [settings, scene, liveLink] {
            if (liveLink)
                settings->setLiveSync(scene->liveSync());
        });
        QObject::connect(scene->view(), &ui::ViewportController::toolChanged, settings,
                         [settings, scene] { settings->setLocalAxes(scene->view()->localSpace()); });
    }
    // Pending edits survive a closed or crashed SpatialAe (docs/sync.md).
    if (liveLink && m_commandLine.options.aeCompFile.isEmpty())
        m_sceneViewModel->setRecoveryFile(QDir(dataRoot()).filePath(QStringLiteral("recovery/pending-edits.json")));
    if (!m_commandLine.options.saveAeCompFile.isEmpty()) {
        const QString path = m_commandLine.options.saveAeCompFile;
        m_sceneViewModel->setRawCompSink([this, path](const QJsonObject &data) {
            // A folder: one file per comp, named after it.
            QString target = path;
            if (QFileInfo(path).isDir()) {
                QString name = data.value(QStringLiteral("comp")).toObject().value(QStringLiteral("name")).toString();
                for (QChar &ch : name) {
                    if (!ch.isLetterOrNumber() && ch != QLatin1Char('-') && ch != QLatin1Char('_'))
                        ch = QLatin1Char('-');
                }
                target = QDir(path).filePath((name.isEmpty() ? QStringLiteral("comp") : name) + QStringLiteral(".json"));
            }
            QSaveFile file(target);
            if (!file.open(QIODevice::WriteOnly) ||
                file.write(QJsonDocument(data).toJson(QJsonDocument::Indented)) < 0 || !file.commit()) {
                m_errorReporter->report(Severity::Warning, QStringLiteral("Scene"),
                                        QStringLiteral("Could not save the composition to %1").arg(target),
                                        file.errorString());
            } else {
                qCInfo(lcApp).noquote() << "Saved the composition read from After Effects to" << target;
            }
        });
    }
    if (!m_commandLine.options.aeCompFile.isEmpty() && !loadAeCompFile(m_commandLine.options.aeCompFile) &&
        m_commandLine.options.smokeTest)
        return EXIT_FAILURE;

    if (!loadUserInterface())
        return EXIT_FAILURE;

    if (m_commandLine.options.smokeTest)
        return runSmokeTest();

    if (!m_commandLine.options.files.isEmpty())
        openFiles(m_commandLine.options.files);
    if (!testRun) {
        m_openFiles = std::make_unique<OpenFiles>();
        QObject::connect(m_openFiles.get(), &OpenFiles::received, m_openFiles.get(),
                         [this](const QStringList &files) { openFiles(files); });
        m_openFiles->listen();
    }

    // Once the window is up; a failure at start stays quiet.
    if (!testRun && m_settings->checkForUpdates())
        QTimer::singleShot(3000, m_updater.get(), [this] { m_updater->check(/*quiet=*/true); });
    if (!testRun && m_commandLine.options.checkForUpdates)
        QTimer::singleShot(0, m_engine->rootObjects().constFirst(),
                           [this] { QMetaObject::invokeMethod(m_engine->rootObjects().constFirst(), "checkForUpdates"); });

    const int exitCode = m_qtApp->exec();
    if (const QString installer = m_updater->installerPath(); !installer.isEmpty()) {
        // It waits for this process to end, updates and starts SpatialAe again.
        qCInfo(lcApp).noquote() << "Starting the update:" << installer;
        if (!QProcess::startDetached(installer, {QStringLiteral("/update"),
                                                 QString::number(QCoreApplication::applicationPid())}))
            showFatalError(QStringLiteral("SpatialAe"),
                           QStringLiteral("The update could not be started. You can run it yourself:\n%1")
                               .arg(QDir::toNativeSeparators(installer)));
    }
    qCInfo(lcApp) << "Event loop finished with exit code" << exitCode;
    return exitCode;
}

void Application::openFiles(const QStringList &files)
{
    auto *window = qobject_cast<QQuickWindow *>(m_engine->rootObjects().constFirst());
    if (!window)
        return;
    QVariantList urls;
    for (const QString &file : files)
        urls << QUrl::fromLocalFile(file);
    if (window->windowStates().testFlag(Qt::WindowMinimized))
        window->setWindowStates(window->windowStates() & ~Qt::WindowMinimized);
    window->raise();
    window->requestActivate();
    QMetaObject::invokeMethod(window, "openFiles", Q_ARG(QVariant, urls));
}

bool Application::loadUserInterface()
{
    QElapsedTimer timer;
    timer.start();

    m_engine = std::make_unique<QQmlApplicationEngine>();

    // Route QML warnings through the error reporter (which also logs them)
    // instead of letting the engine print them a second time.
    m_engine->setOutputWarningsToStandardError(false);
    QObject::connect(m_engine.get(), &QQmlEngine::warnings, m_engine.get(),
                     [this](const QList<QQmlError> &warnings) {
                         for (const QQmlError &warning : warnings) {
                             ++m_qmlWarningCount;
                             m_errorReporter->report(Severity::Warning, QStringLiteral("QML"),
                                                     warning.description(), warning.toString());
                         }
                     });

    bool creationFailed = false;
    QObject::connect(m_engine.get(), &QQmlApplicationEngine::objectCreationFailed,
                     m_engine.get(), [&creationFailed](const QUrl &url) {
                         creationFailed = true;
                         qCCritical(lcUi).noquote() << "Failed to create root object from"
                                                    << url.toString();
                     });

    // The C++ -> QML contract: Main.qml declares `required property AppViewModel appModel`.
    m_engine->setInitialProperties({{QStringLiteral("appModel"), QVariant::fromValue(m_appViewModel.get())},
                                    {QStringLiteral("sceneModel"), QVariant::fromValue(m_sceneViewModel.get())},
                                    {QStringLiteral("settings"), QVariant::fromValue(m_settings.get())},
                                    {QStringLiteral("shortcuts"), QVariant::fromValue(m_shortcuts.get())},
                                    {QStringLiteral("feedback"), QVariant::fromValue(m_feedback.get())},
                                    {QStringLiteral("updater"), QVariant::fromValue(m_updater.get())}});
    m_engine->loadFromModule("SpatialAe.UI", "Main");

    if (creationFailed || m_engine->rootObjects().isEmpty()) {
        showFatalError(QStringLiteral("SpatialAe"),
                       QStringLiteral("The SpatialAe user interface could not be loaded."));
        return false;
    }

    // The graphics device's name, for the feedback dialog's diagnostic info.
    if (auto *window = qobject_cast<QQuickWindow *>(m_engine->rootObjects().constFirst())) {
        const auto read = [this, window] {
            const QRhi *rhi = window->rhi();
            if (!rhi)
                return;
            const QString name = QStringLiteral("%1 (%2)").arg(QString::fromUtf8(rhi->driverInfo().deviceName).trimmed(),
                                                               QString::fromLatin1(rhi->backendName()));
            QMetaObject::invokeMethod(m_feedback.get(), [this, name] { m_feedback->setGraphics(name); },
                                      Qt::QueuedConnection);
        };
        // Emitted on the render thread, where the device may be asked.
        QObject::connect(window, &QQuickWindow::sceneGraphInitialized, m_feedback.get(), read, Qt::DirectConnection);
        if (window->isSceneGraphInitialized())
            read();
    }

    qCInfo(lcUi) << "User interface loaded in" << timer.elapsed() << "ms";
    return true;
}

bool Application::loadAeCompFile(const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        m_errorReporter->report(Severity::Error, QStringLiteral("Scene"),
                                QStringLiteral("Could not open the composition file %1").arg(path), file.errorString());
        return false;
    }
    QJsonParseError error{};
    const QJsonDocument doc = QJsonDocument::fromJson(file.readAll(), &error);
    if (!doc.isObject()) {
        m_errorReporter->report(Severity::Error, QStringLiteral("Scene"),
                                QStringLiteral("%1 is not a saved composition").arg(path), error.errorString());
        return false;
    }
    if (m_commandLine.options.smokeProfile)
        m_profileComp = doc.object();
    if (!m_sceneViewModel->loadAeComp(doc.object())) {
        m_errorReporter->report(Severity::Error, QStringLiteral("Scene"),
                                QStringLiteral("Could not show the composition in %1").arg(path),
                                m_sceneViewModel->readStatus());
        return false;
    }
    qCInfo(lcApp).noquote() << "Showing the composition saved in" << path;
    return true;
}

// How long common interactions block the UI thread: the change itself with
// every binding it updates, then the events and layout it queued (not the
// rendering, which runs on its own thread). Milliseconds, median and worst.
void Application::profileInteractions(QQuickWindow *window)
{
    ui::SceneViewModel &scene = *m_sceneViewModel;
    ui::CameraRigs &rigs = *scene.view()->rigs();
    ui::KeyframeEditor &keys = *scene.keys();
    const auto measure = [&](const char *what, int count, const std::function<void(int)> &action) {
        QList<double> ms, direct;
        for (int i = 0; i < count; ++i) {
            QElapsedTimer clock;
            clock.start();
            action(i);
            direct << double(clock.nsecsElapsed()) / 1e6;
            QCoreApplication::sendPostedEvents();
            QCoreApplication::processEvents(QEventLoop::AllEvents);
            ms << double(clock.nsecsElapsed()) / 1e6;
        }
        std::sort(ms.begin(), ms.end());
        std::sort(direct.begin(), direct.end());
        qCInfo(lcApp).noquote() << QStringLiteral("profile: %1 median %2 ms, worst %3 ms (%4 ms before queued work)")
                                       .arg(QLatin1String(what), -28)
                                       .arg(ms[ms.size() / 2], 0, 'f', 2)
                                       .arg(ms.back(), 0, 'f', 2)
                                       .arg(direct[direct.size() / 2], 0, 'f', 2);
    };

    // Whole frames: the change, bindings, layout, scene graph sync and the
    // present, one frame per step (vsync included, so 60 Hz shows 16.7 ms).
    // "over budget" counts frames that took longer than 1.5 screen refreshes.
    const auto frames = [&](const char *what, int count, const std::function<void(int)> &action) {
        const double refresh = 1000.0 / std::max(30.0, window->screen() ? window->screen()->refreshRate() : 60.0);
        QList<double> interval, blocked;
        QEventLoop loop;
        const auto connection = QObject::connect(window, &QQuickWindow::frameSwapped, &loop, &QEventLoop::quit,
                                                 Qt::QueuedConnection);
        QElapsedTimer clock;
        clock.start();
        for (int i = 0; i < count; ++i) {
            QElapsedTimer direct;
            direct.start();
            action(i);
            blocked << double(direct.nsecsElapsed()) / 1e6;
            window->update();
            QTimer::singleShot(2000, &loop, &QEventLoop::quit);
            loop.exec();
            interval << double(clock.nsecsElapsed()) / 1e6;
            clock.restart();
        }
        QObject::disconnect(connection);
        const qsizetype late = std::count_if(interval.cbegin(), interval.cend(), [&](double v) { return v > refresh * 1.5; });
        std::sort(interval.begin(), interval.end());
        std::sort(blocked.begin(), blocked.end());
        qCInfo(lcApp).noquote() << QStringLiteral("profile: %1 frame median %2 ms, 95 % %3 ms, worst %4 ms, late %5 of %6 (change %7 ms)")
                                       .arg(QLatin1String(what), -28)
                                       .arg(interval[interval.size() / 2], 0, 'f', 1)
                                       .arg(interval[interval.size() * 95 / 100], 0, 'f', 1)
                                       .arg(interval.back(), 0, 'f', 1)
                                       .arg(late)
                                       .arg(count)
                                       .arg(blocked[blocked.size() / 2], 0, 'f', 2);
    };
    frames("idle", 30, [](int) {});
    frames("orbit", 90, [&](int) { scene.view()->orbit(4, 1); });
    frames("pan and zoom", 60, [&](int i) {
        scene.view()->pan(3, 2);
        scene.view()->dolly(i % 20 < 10 ? 0.2 : -0.2);
    });
    frames("scrub", 60, [&](int i) { scene.setTime(scene.scene().settings().duration * i / 60.0); });
    scene.goToReadTime();
    if (const auto ids = scene.scene().depthFirstOrder(); !ids.isEmpty()) {
        const qint64 last = static_cast<qint64>(ids.last().value);
        const qint64 layer = scene.scene().object(ids.last())->sync.hostLayerId;
        scene.select(last);
        const auto object = [&] { return static_cast<qint64>(scene.objectForLayer(layer).value); };
        measure("edit a value", 10, [&](int i) {
            scene.setComponent(object(), QStringLiteral("opacity"), -1, 0, 20.0 + i);
        });
        measure("undo", 10, [&](int) { scene.undoEdit(); });
        scene.beginScrub({object()}, QStringLiteral("position"), -1, 0);
        frames("drag a value", 40, [&](int i) { scene.scrubBy(i * 3.0); });
        scene.endScrub(0.0);
        scene.discardEdits();
    }
    measure("select all", 5, [&](int) { scene.clearSelection(); scene.selectAll(); });
    scene.clearSelection();
    if (!m_profileComp.isEmpty()) {
        // What a change in After Effects costs: one layer differs each time.
        QList<QJsonObject> reads;
        for (int i = 0; i < 6; ++i) {
            QJsonObject read = m_profileComp;
            QJsonArray layers = read.value(QStringLiteral("layers")).toArray();
            QJsonObject l = layers.last().toObject();
            l.insert(QStringLiteral("name"), QStringLiteral("Changed %1").arg(i));
            layers.replace(layers.size() - 1, l);
            read.insert(QStringLiteral("layers"), layers);
            reads << read;
        }
        measure("sync: one layer changed", 6, [&](int i) { scene.loadAeComp(reads[i]); });
        scene.loadAeComp(m_profileComp);
    }

    const QString rig = scene.view()->newRig(QStringLiteral("orbit"));
    const QString other = scene.view()->newRig(QStringLiteral("free"));
    const double duration = scene.scene().settings().duration;
    for (const char *param : {"azimuth", "elevation", "roll"}) {
        scene.setTime(0.0);
        rigs.setRigAnimated(rig, QLatin1String(param), true);
        for (int i = 1; i <= 8; ++i) {
            scene.setTime(duration * i / 10.0);
            rigs.setRigValue(rig, QLatin1String(param), i * 45.0);
        }
    }
    QStringList items;
    QStringList tracks;
    for (const QVariant &t : scene.timeline().value(QStringLiteral("tracks")).toList()) {
        items << QStringLiteral("obj:") + t.toMap().value(QStringLiteral("objectId")).toString();
        tracks << QStringLiteral("L|") + t.toMap().value(QStringLiteral("layerId")).toString();
    }
    items << QStringLiteral("rig:") + rig << QStringLiteral("rig:") + other;
    tracks << QStringLiteral("R|") + rig;
    const qsizetype n = items.size();

    measure("select a layer", 40, [&](int i) { scene.clickItem(items[(i * 7) % n], QStringLiteral("replace"), {}); });
    measure("Ctrl+click", 20, [&](int i) { scene.clickItem(items[(i * 3) % n], QStringLiteral("toggle"), {}); });
    measure("Shift+click, half the comp", 10, [&](int i) {
        scene.clickItem(items[0], QStringLiteral("replace"), {});
        scene.clickItem(items[(n / 2 + i % 5) % n], QStringLiteral("range"), items);
    });
    measure("pick in the viewport", 20, [&](int i) {
        scene.view()->pickAt(300 + i * 20, 200 + i * 5, ui::SceneViewModel::Replace);
    });
    measure("switch between rigs", 10, [&](int i) { rigs.setSelectedRig(i % 2 ? rig : other); });
    scene.clearSelection();
    measure("scrub, one frame", 60, [&](int i) { scene.setTime(duration * i / 60.0); });
    for (QQuickItem *item : window->findChildren<QQuickItem *>())
        if (item->metaObject()->indexOfMethod("revealAnimated()") >= 0) {
            QElapsedTimer clock;
            clock.start();
            QMetaObject::invokeMethod(item, "revealAnimated");
            QCoreApplication::processEvents();
            qCInfo(lcApp) << "profile: U, twirl everything open:" << double(clock.nsecsElapsed()) / 1e6 << "ms";
        }
    measure("scrub, twirled open", 60, [&](int i) { scene.setTime(duration * i / 60.0); });
    measure("select a layer, twirled open", 20, [&](int i) { scene.clickItem(items[(i * 7) % n], QStringLiteral("replace"), {}); });
    measure("marquee over every key", 20, [&](int i) {
        keys.selectBetween(tracks, 0.0, duration * (i + 1) / 20.0, QStringLiteral("replace"));
    });
    rigs.setSelectedRig(rig);
    QStringList rigKeys;
    for (const char *param : {"azimuth", "elevation", "roll"})
        keys.selectBetween({QStringLiteral("R|%1|%2").arg(rig, QLatin1String(param))}, 0.0, duration,
                           rigKeys.isEmpty() && qstrcmp(param, "azimuth") == 0 ? QStringLiteral("replace") : QStringLiteral("add"));
    keys.applyEase(QStringLiteral("easyEase"));
    QVariantList handles;
    for (const QString &id : keys.selection())
        handles << QVariantMap{{QStringLiteral("keyId"), id}, {QStringLiteral("side"), QStringLiteral("out")},
                               {QStringLiteral("dimension"), 0}};
    const QString anchor = keys.selection().isEmpty() ? QString() : keys.selection().first();
    if (keys.beginMultiHandleDrag(handles, anchor, QStringLiteral("out"), 0, QStringLiteral("value"))) {
        measure("drag 27 ease handles", 40, [&](int i) {
            keys.dragHandles(anchor, QStringLiteral("out"), 0, QStringLiteral("value"), 0.2 + i * 0.01, 5.0 + i,
                             QStringLiteral("none"), false, 0.0);
        });
        keys.endHandleDrag();
    }
    measure("move the selected keys", 20, [&](int i) { keys.moveSelected(i % 2 ? 0.04 : -0.04); });
    measure("rig value drag", 40, [&](int i) {
        rigs.setRigValue(rig, QStringLiteral("distance"), 1500.0 + i * 5);
    });
    for (int i = 0; i < 4; ++i) {
        measure("open the rig panel", 1, [&](int) { rigs.setSelectedRig(i % 2 ? rig : other); });
        measure("delete a rig", 1, [&](int) { scene.deleteSelected(); });
        measure("undo deleting it", 1, [&](int) { scene.undoEdit(); });
        measure("leave the rig", 1, [&](int) { scene.clearSelection(); });
    }
}

// --smoke-image: images made 3D and changed as from the Inspector, in the
// real renderer; reports them for CTest to check.
void Application::smokeTestImageSolids(QQuickWindow *window)
{
    ui::SceneViewModel &scene = *m_sceneViewModel;
    ui::ImageSolids &solids = *scene.solids();
    int refused = 0;
    qsizetype vertices = 0;
    for (const QString &file : m_commandLine.options.smokeImages) {
        const QUrl url = QUrl::fromLocalFile(QFileInfo(file).absoluteFilePath());
        if (const QString why = solids.importImages({url}); !why.isEmpty()) {
            ++refused;
            qCInfo(lcApp).noquote() << "Smoke test image" << QFileInfo(file).fileName() << "not made 3D:" << why;
            continue;
        }
        const qint64 id = scene.selectedId();
        scene.setComponent(id, QStringLiteral("position"), -1, 0, 960.0 + 520.0 * (solids.count() - 1));
        solids.setValue(scene.selectedId(), QStringLiteral("depth"), 60.0);
        solids.setValue(scene.selectedId(), QStringLiteral("bevel"), 4.0);
        solids.setValue(scene.selectedId(), QStringLiteral("stroke"), solids.count() % 2 == 0);
        if (const auto shown = solids.shown(scene.selectedId()); shown.solid)
            vertices += static_cast<qsizetype>(shown.solid->fill.vertices.size() + shown.solid->lines.vertices.size() +
                                               shown.solid->stroke.vertices.size());
    }
    // For --smoke-screenshot: a closer view, from the side.
    scene.select(0);
    for (const ui::AssetItemModel::Item &i : solids.items()->items())
        scene.selectObject(i.objectId, ui::SceneViewModel::Add);
    scene.view()->resetToComp();
    scene.view()->orbit(-110, 60);
    scene.view()->frameSelection();
    scene.select(0);
    QEventLoop loop;
    QTimer::singleShot(400, &loop, &QEventLoop::quit);
    window->update();
    loop.exec();
    qCInfo(lcApp).nospace() << "Smoke test images: solids=" << solids.count() << " refused=" << refused
                            << " drawn=" << (vertices > 0);
}

// The textured view in the real renderer: nothing in Cards mode, then each
// --smoke-model file imported (side by side) and loaded; reports what the
// models did, for CTest to check.
void Application::smokeTestTexturedView(QQuickWindow *window)
{
    ui::SceneViewModel &scene = *m_sceneViewModel;
    ui::ViewportAssets &assets = *scene.assets();
    const QStringList files = m_commandLine.options.smokeModels;
    int x = 0;
    for (const QString &file : files) {
        if (const QString why = scene.importModel(QUrl::fromLocalFile(QFileInfo(file).absoluteFilePath())); !why.isEmpty()) {
            qCInfo(lcApp).noquote() << "Smoke test model" << QFileInfo(file).fileName() << "not imported:" << why;
            continue;
        }
        scene.setComponent(scene.selectedId(), QStringLiteral("position"), -1, 0, 300.0 + 330.0 * x++);
    }
    const bool cardsEmpty = assets.modelItems()->rowCount() == 0 && assets.layerItems()->rowCount() == 0;

    QHash<QString, bool> shown;
    QEventLoop loop;
    const auto connection = QObject::connect(&assets, &ui::ViewportAssets::modelReported, &loop,
                                             [&](const QString &file, bool ok, const QString &error) {
                                                 shown.insert(file, ok);
                                                 qCInfo(lcApp).noquote() << "Smoke test model" << QFileInfo(file).fileName()
                                                                         << (ok ? "shown" : "failed:") << error;
                                                 if (shown.size() >= files.size())
                                                     loop.quit();
                                             });
    m_settings->setTexturedView(true);
    QTimer::singleShot(20000, &loop, &QEventLoop::quit);
    loop.exec();
    QObject::disconnect(connection);
    // For --smoke-screenshot: a closer view of the snapshots and models.
    scene.select(0);
    for (const auto *items : {assets.layerItems(), assets.modelItems()}) {
        for (const ui::AssetItemModel::Item &i : items->items())
            scene.selectObject(i.objectId, ui::SceneViewModel::Add);
    }
    scene.view()->resetToComp();
    scene.view()->orbit(-60, 40);
    scene.view()->frameSelection();
    scene.select(0);
    // A few frames more: mesh bounds arrive with the first ones (the fit).
    QTimer::singleShot(600, &loop, &QEventLoop::quit);
    window->update();
    loop.exec();
    const auto *lights = window->findChild<QObject *>(QStringLiteral("aeLights"));
    qCInfo(lcApp).nospace() << "Smoke test textured: cardsEmpty=" << cardsEmpty << " snapshots="
                            << assets.layerItems()->rowCount() << " models=" << shown.values().count(true) << " failed="
                            << shown.values().count(false) << " boxesShown="
                            << files.size() - assets.modelItems()->rowCount() << " aeLights="
                            << (lights ? lights->property("count").toInt() : -1) << " spot=" << (lights ? lights->property("spotCount").toInt() : -1)
                            << " point=" << (lights ? lights->property("pointCount").toInt() : -1);
}

int Application::runSmokeTest()
{
    auto *window = qobject_cast<QQuickWindow *>(m_engine->rootObjects().constFirst());
    if (!window) {
        qCCritical(lcApp) << "Smoke test: root object is not a QQuickWindow.";
        return EXIT_FAILURE;
    }

    // Wait until the scene graph has actually rendered a frame.
    bool frameRendered = false;
    QEventLoop loop;
    QObject::connect(window, &QQuickWindow::frameSwapped, &loop, [&] {
        frameRendered = true;
        loop.quit();
    });
    QTimer::singleShot(kSmokeTestFrameTimeoutMs, &loop, &QEventLoop::quit);
    if (!window->isVisible())
        window->show();
    loop.exec();

    // With a composition loaded (--ae-comp): select every object, pick at
    // the view centre, frame, look through the camera, and render again.
    bool viewportOk = true;
    if (frameRendered && m_sceneViewModel->hasScene()) {
        ui::SceneViewModel &scene = *m_sceneViewModel;
        ui::ViewportController &view = *scene.view();
        for (const scene::ObjectId id : scene.scene().depthFirstOrder()) {
            scene.select(static_cast<qint64>(id.value));
            view.frameSelection();
        }
        view.resetToComp();
        const QVector3D eye = view.position();
        scene.pick(eye, eye + view.rotation().rotatedVector(QVector3D(0, 0, -1)));
        const bool lookedThrough = view.lookThroughCamera();
        // Edits (pending only: there is no After Effects here): move a
        // layer, key its Z Rotation, reparent it keeping its place, undo the
        // reparent. The edited layer stays selected for the screenshot.
        const QList<scene::ObjectId> order = scene.scene().depthFirstOrder();
        qint64 edited = 0;
        for (const scene::ObjectId id : order) {
            // An edit rebuilds the scene: take what is needed first.
            const scene::SceneObject *o = scene.scene().object(id);
            const qint64 layer = o ? o->sync.hostLayerId : 0;
            const qint64 want = m_commandLine.options.smokeLayerId;
            if (layer == 0 || (want != 0 && layer != want))
                continue;
            // Separated Position is edited per dimension.
            if (scene.setComponent(static_cast<qint64>(id.value), QStringLiteral("position"), -1, 0, 123.0).isEmpty() ||
                scene.setComponent(static_cast<qint64>(id.value), QStringLiteral("position"), 0, 0, 123.0).isEmpty()) {
                edited = layer;
                break;
            }
        }
        QStringList editNotes;
        if (edited != 0) {
            auto objectOf = [&](qint64 layer) {
                for (const scene::ObjectId id : scene.scene().depthFirstOrder())
                    if (scene.scene().object(id)->sync.hostLayerId == layer)
                        return static_cast<qint64>(id.value);
                return qint64(0);
            };
            editNotes << scene.toggleKeyAtCurrentTime(objectOf(edited), QStringLiteral("rotationZ"), -1);
            editNotes << scene.setParent(objectOf(edited), 0, true);
            const int before = scene.editCount();
            scene.undoEdit();
            editNotes << QStringLiteral("undo %1 -> %2").arg(before).arg(scene.editCount());
            scene.select(objectOf(edited));
        }
        qCInfo(lcApp).noquote() << "Smoke test edits: layer" << edited << "pending" << scene.editCount()
                                << editNotes.join(QStringLiteral(" | ")) << "::"
                                << scene.editSummary().join(QStringLiteral(" | "));

        // The gizmo end to end through the controller: drag the edited
        // layer's X arrow 40 px, then undo the drag in one step.
        bool gizmoOk = true;
        if (edited != 0) {
            view.resetToComp();
            view.setTool(QStringLiteral("move"));
            QPointF from;
            for (const QVariant &v : view.gizmo()) {
                const QVariantMap stroke = v.toMap();
                const QVariantList points = stroke.value(QStringLiteral("points")).toList();
                if (stroke.value(QStringLiteral("part")) == QLatin1String("x") && !stroke.value(QStringLiteral("filled")).toBool() &&
                    points.size() == 2)
                    from = (points[0].toPointF() + points[1].toPointF()) / 2.0;
            }
            const QStringList before = scene.editSummary();
            const bool began = !from.isNull() && view.beginGizmoDrag(from.x(), from.y());
            view.dragGizmo(from.x() + 40.0, from.y(), false);
            view.endGizmoDrag();
            const QStringList dragged = scene.editSummary();
            scene.undoEdit();
            gizmoOk = began && dragged != before && scene.editSummary() == before;
            qCInfo(lcApp).noquote() << "Smoke test gizmo: began" << began << "changed" << (dragged != before)
                                    << "undone" << (scene.editSummary() == before);
        }

        // Qt Quick 3D's cameras and the ViewportController's projection
        // (used for picking and the gizmo) put points on the same pixels.
        double worstPixels = -1.0;
        if (QObject *view3d = window->findChild<QObject *>(QStringLiteral("viewport3d"))) {
            for (const bool ortho : {false, true}) {
                view.resetToComp();
                view.orbit(-70, -30);
                view.setOrthographic(ortho);
                frameRendered = false;
                QObject::connect(window, &QQuickWindow::frameSwapped, &loop, [&] {
                    frameRendered = true;
                    loop.quit();
                }, Qt::SingleShotConnection);
                QTimer::singleShot(kSmokeTestFrameTimeoutMs, &loop, &QEventLoop::quit);
                window->update();
                loop.exec();
                const viewport::ViewProjection projection = view.projection();
                for (const math::Vec3 &p : {math::Vec3{0, 0, 0}, math::Vec3{500, 200, -300}, math::Vec3{-400, -150, 600}}) {
                    QVector3D onScreen;
                    QMetaObject::invokeMethod(view3d, "mapFrom3DScene", Q_RETURN_ARG(QVector3D, onScreen),
                                              Q_ARG(QVector3D, QVector3D(float(p.x), float(p.y), float(p.z))));
                    const auto mine = projection.project(p);
                    if (mine)
                        worstPixels = std::max(worstPixels, std::hypot(onScreen.x() - mine->x, onScreen.y() - mine->y));
                }
            }
            view.setOrthographic(false);
        }
        const bool projectionOk = worstPixels >= 0.0 && worstPixels < 1.0;
        qCInfo(lcApp).noquote() << "Smoke test projection: largest difference" << worstPixels << "px";
        if (!gizmoOk || !projectionOk)
            qCWarning(lcApp).noquote() << "Smoke test: viewport check failed (gizmo" << gizmoOk << "projection"
                                       << projectionOk << ")";
        viewportOk = gizmoOk && projectionOk;

        // Final state, for --smoke-screenshot: an angled view of the whole
        // comp with the edited (else the first) layer selected.
        const qint64 keep = scene.selectedId();
        scene.select(0);
        view.resetToComp();
        view.orbit(-100, -40);
        view.frameSelection();
        scene.select(keep != 0 ? keep : (order.isEmpty() ? 0 : static_cast<qint64>(order.first().value)));
        if (!m_commandLine.options.smokeImages.isEmpty())
            smokeTestImageSolids(window);
        if (!m_commandLine.options.smokeModels.isEmpty())
            smokeTestTexturedView(window);
        if (m_commandLine.options.smokeProfile)
            profileInteractions(window);
        frameRendered = false;
        QObject::connect(window, &QQuickWindow::frameSwapped, &loop, [&] {
            frameRendered = true;
            loop.quit();
        });
        QTimer::singleShot(kSmokeTestFrameTimeoutMs, &loop, &QEventLoop::quit);
        window->update();
        loop.exec();
        qCInfo(lcApp).nospace() << "Smoke test scene: objects=" << scene.objectCount()
                                << " warnings=" << scene.warningCount() << " lookedThrough=" << lookedThrough;
    }

    if (frameRendered && !m_commandLine.options.smokeScreenshot.isEmpty()) {
        const QImage image = window->grabWindow();
        if (image.isNull() || !image.save(m_commandLine.options.smokeScreenshot))
            qCWarning(lcApp).noquote() << "Smoke test: could not save the screenshot to"
                                       << m_commandLine.options.smokeScreenshot;
    }

    // Let queued error reports reach the view model.
    QCoreApplication::processEvents();

    const int problems = m_errorReporter->countAtLeast(Severity::Warning);
    const bool passed = frameRendered && window->isVisible() && problems == 0 && viewportOk;

    qCInfo(lcApp).nospace() << "Smoke test " << (passed ? "PASSED" : "FAILED")
                            << ": frameRendered=" << frameRendered
                            << " visible=" << window->isVisible()
                            << " qmlWarnings=" << m_qmlWarningCount
                            << " reportedProblems=" << problems
                            << " graphicsApi=" << window->rendererInterface()->graphicsApi();

    window->close();
    return passed ? EXIT_SUCCESS : EXIT_FAILURE;
}

} // namespace spatialae::app

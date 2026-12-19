#include "Application/Application.h"

#include "AeLink.h"
#include "Application/AeLinkSelfTest.h"
#include "Application/CrashHandler.h"
#include "Application/FatalError.h"
#include "Diagnostics/ErrorReporter.h"
#include "Diagnostics/Logging.h"
#include "ViewModels/AppViewModel.h"
#include "raf3d/BuildInfo.h"

#include <QtCore/QDir>
#include <QtCore/QElapsedTimer>
#include <QtCore/QEventLoop>
#include <QtCore/QStandardPaths>
#include <QtCore/QSysInfo>
#include <QtCore/QTimer>
#include <QtGui/QGuiApplication>
#include <QtQml/QQmlApplicationEngine>
#include <QtQuick/QQuickWindow>
#include <QtQuickControls2/QQuickStyle>

#include <cstdio>
#include <exception>

#include <qt_windows.h>

namespace raf3d::app {

using diagnostics::ErrorReporter;
using diagnostics::Logging;
using diagnostics::Severity;

namespace {

constexpr int kSmokeTestFrameTimeoutMs = 15000;

// Writes to the console the app was started from. RAF3D.exe is a GUI
// (WIN32 subsystem) executable, so it has no console of its own.
void printToConsole(const QString &text)
{
    HANDLE out = GetStdHandle(STD_OUTPUT_HANDLE);
    if (out == nullptr || out == INVALID_HANDLE_VALUE) {
        if (AttachConsole(ATTACH_PARENT_PROCESS))
            out = GetStdHandle(STD_OUTPUT_HANDLE);
    }
    if (out == nullptr || out == INVALID_HANDLE_VALUE) {
        MessageBoxW(nullptr, reinterpret_cast<const wchar_t *>(text.utf16()), L"RAF 3D",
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
    // %LOCALAPPDATA%\RAF3D
    return QDir(QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation))
        .filePath(QStringLiteral("RAF3D"));
}

} // namespace

int Application::run(int argc, char *argv[])
{
    QCoreApplication::setOrganizationName(QStringLiteral("RAF3D"));
    QCoreApplication::setApplicationName(QString::fromUtf8(build::kProductName));
    QCoreApplication::setApplicationVersion(QString::fromUtf8(build::kVersion));

    // Parsed before Qt starts so logging can capture Qt's own startup.
    const CommandLineResult commandLine = parseCommandLine(processArguments());

    try {
        Application application(commandLine);
        return application.exec(argc, argv);
    } catch (const std::exception &e) {
        showFatalError(QStringLiteral("RAF 3D"),
                       QStringLiteral("An unexpected error stopped RAF 3D:\n%1")
                           .arg(QString::fromLocal8Bit(e.what())));
    } catch (...) {
        showFatalError(QStringLiteral("RAF 3D"),
                       QStringLiteral("An unexpected error stopped RAF 3D."));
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
    m_appViewModel.reset();
    // Says goodbye to After Effects and joins the link's I/O thread.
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

    installCrashHandler(QDir(root).filePath(QStringLiteral("crashes")));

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

    m_errorReporter = std::make_unique<ErrorReporter>();

    ae::AeLink::Options linkOptions;
    linkOptions.clientVersion = build::kVersion;
    m_aeLink = std::make_unique<ae::AeLink>(linkOptions);

    if (m_commandLine.options.aeLinkTest) {
        m_aeLink->start();
        AeLinkSelfTestOptions test;
        test.soakSeconds = m_commandLine.options.aeLinkSoakSeconds;
        const int result = runAeLinkSelfTest(*m_aeLink, test);
        m_aeLink->stop(QStringLiteral("self-test finished"));
        return result;
    }
    // The smoke test stays independent of a running After Effects.
    if (!m_commandLine.options.noAeLink && !m_commandLine.options.smokeTest)
        m_aeLink->start();

    const bool isReleaseBuild = qstrcmp(build::kConfiguration, "Release") == 0;
    m_appViewModel = std::make_unique<ui::AppViewModel>(
        *m_errorReporter, m_aeLink.get(), Logging::currentLogFilePath(),
        /*diagnosticsEnabled=*/!isReleaseBuild || m_commandLine.options.verbose);

    if (!loadUserInterface())
        return EXIT_FAILURE;

    if (m_commandLine.options.smokeTest)
        return runSmokeTest();

    const int exitCode = m_qtApp->exec();
    qCInfo(lcApp) << "Event loop finished with exit code" << exitCode;
    return exitCode;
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
    m_engine->setInitialProperties(
        {{QStringLiteral("appModel"), QVariant::fromValue(m_appViewModel.get())}});
    m_engine->loadFromModule("RAF3D.UI", "Main");

    if (creationFailed || m_engine->rootObjects().isEmpty()) {
        showFatalError(QStringLiteral("RAF 3D"),
                       QStringLiteral("The RAF 3D user interface could not be loaded."));
        return false;
    }

    qCInfo(lcUi) << "User interface loaded in" << timer.elapsed() << "ms";
    return true;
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

    // Let queued error reports reach the view model.
    QCoreApplication::processEvents();

    const int problems = m_errorReporter->countAtLeast(Severity::Warning);
    const bool passed = frameRendered && window->isVisible() && problems == 0;

    qCInfo(lcApp).nospace() << "Smoke test " << (passed ? "PASSED" : "FAILED")
                            << ": frameRendered=" << frameRendered
                            << " visible=" << window->isVisible()
                            << " qmlWarnings=" << m_qmlWarningCount
                            << " reportedProblems=" << problems
                            << " graphicsApi=" << window->rendererInterface()->graphicsApi();

    window->close();
    return passed ? EXIT_SUCCESS : EXIT_FAILURE;
}

} // namespace raf3d::app

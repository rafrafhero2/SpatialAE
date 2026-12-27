#pragma once

#include "Application/CommandLine.h"

#include <QtCore/QJsonObject>

#include <memory>

class QGuiApplication;
class QQmlApplicationEngine;
class QQuickWindow;

namespace spatialae::diagnostics {
class ErrorReporter;
}
namespace spatialae::ui {
class AppSettings;
class AppViewModel;
class Feedback;
class Updater;
class ShortcutRegistry;
class SceneViewModel;
}
namespace spatialae::ae {
class AeLink;
class AeRouter;
}

namespace spatialae::app {

class OpenFiles;

// Owns the process lifetime: logging, crash handling, the Qt application
// object, the error reporter, view models and the QML engine.
//
// Member order defines destruction order: the QML engine is destroyed before
// the view models it references, those before the error reporter, and the
// Qt application object last.
class Application
{
public:
    // Entry point used by main(). Returns the process exit code.
    static int run(int argc, char *argv[]);

    Application(const Application &) = delete;
    Application &operator=(const Application &) = delete;
    ~Application();

private:
    explicit Application(const CommandLineResult &commandLine);

    int exec(int &argc, char **argv);
    void initializeDiagnostics();
    bool loadUserInterface();
    bool loadAeCompFile(const QString &path);
    int runSmokeTest();
    void openFiles(const QStringList &files);
    void smokeTestImageSolids(QQuickWindow *window);
    void smokeTestTexturedView(QQuickWindow *window);
    void profileInteractions(QQuickWindow *window);

    CommandLineResult m_commandLine;
    QString m_crashDirectory;
    std::unique_ptr<QGuiApplication> m_qtApp;
    std::unique_ptr<diagnostics::ErrorReporter> m_errorReporter;
    std::unique_ptr<ae::AeLink> m_aeLink;  // the native AEGP Bridge (primary)
    std::unique_ptr<ae::AeLink> m_cepLink; // the CEP panel (fallback)
    std::unique_ptr<ae::AeRouter> m_aeRouter;
    std::unique_ptr<ui::AppViewModel> m_appViewModel;
    std::unique_ptr<ui::Feedback> m_feedback;
    std::unique_ptr<ui::Updater> m_updater;
    std::unique_ptr<ui::SceneViewModel> m_sceneViewModel;
    std::unique_ptr<ui::AppSettings> m_settings;
    std::unique_ptr<ui::ShortcutRegistry> m_shortcuts;
    std::unique_ptr<QQmlApplicationEngine> m_engine;
    std::unique_ptr<OpenFiles> m_openFiles;
    QJsonObject m_profileComp; // --smoke-profile: the comp read again to time a sync
    int m_qmlWarningCount = 0;
};

} // namespace spatialae::app

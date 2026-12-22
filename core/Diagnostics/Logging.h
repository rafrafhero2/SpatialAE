#pragma once

#include <QtCore/QLoggingCategory>
#include <QtCore/QString>

// Logging categories used across SpatialAe.
//
// Category names follow "spatialae.<area>". Enable debug output at runtime with
// `--verbose`, or with the standard Qt environment variable, for example:
//   set QT_LOGGING_RULES=spatialae.*.debug=true
Q_DECLARE_LOGGING_CATEGORY(lcApp)   // Application lifecycle
Q_DECLARE_LOGGING_CATEGORY(lcCore)  // Core / scene logic
Q_DECLARE_LOGGING_CATEGORY(lcUi)    // C++ side of the UI layer
Q_DECLARE_LOGGING_CATEGORY(lcQml)   // Messages coming from QML code
Q_DECLARE_LOGGING_CATEGORY(lcError) // Reports from ErrorReporter

namespace spatialae::diagnostics {

struct LoggingOptions
{
    // Directory that receives the log files. Created if missing.
    QString logDirectory;
    // Number of log files to keep, including the new one. Older files are deleted.
    int maxLogFiles = 10;
    // Size of one log file. A session that writes more moves the file to
    // "<name>-earlier.log" (replacing the one before) and starts it again:
    // no session keeps more than twice this.
    qint64 maxFileBytes = 8 * 1024 * 1024;
    // Enable spatialae.* debug messages.
    bool verbose = false;
    // Mirror messages to stderr (useful for console runs and tests).
    bool echoToStderr = false;
    // Mirror messages to an attached debugger (OutputDebugString on Windows).
    bool echoToDebugger = true;
};

// Process-wide logging setup. Installs a Qt message handler that writes every
// qDebug/qInfo/qWarning/qCritical/qFatal message to a timestamped log file.
//
// The same message many times in a row (a binding that fails every frame) is
// written three times, then counted.
//
// Thread safe: messages may be emitted from any thread.
class Logging
{
public:
    // Returns false (and fills errorMessage) if the log file could not be
    // opened. In that case messages still reach stderr and the debugger.
    static bool initialize(const LoggingOptions &options, QString *errorMessage = nullptr);

    // Flushes and closes the log file and restores the previous handler.
    static void shutdown();

    // Absolute path of the active log file, or an empty string if none.
    static QString currentLogFilePath();

    // Called with the message of a fatal error (qFatal, failed assertion),
    // after it was logged and before Qt ends the process.
    static void setFatalHandler(void (*handler)(const char *message));

    // Formats one log line. Exposed for testing.
    static QString formatMessage(QtMsgType type, const QMessageLogContext &context,
                                 const QString &message);

    Logging() = delete;
};

} // namespace spatialae::diagnostics

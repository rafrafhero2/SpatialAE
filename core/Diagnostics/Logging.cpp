#include "Diagnostics/Logging.h"

#include <QtCore/QDateTime>
#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QFileInfo>
#include <QtCore/QMutex>
#include <QtCore/QMutexLocker>
#include <QtCore/QThread>

#include <cstdio>
#include <memory>

#ifdef Q_OS_WIN
#include <qt_windows.h>
#endif

Q_LOGGING_CATEGORY(lcApp, "spatialae.app")
Q_LOGGING_CATEGORY(lcCore, "spatialae.core")
Q_LOGGING_CATEGORY(lcUi, "spatialae.ui")
Q_LOGGING_CATEGORY(lcQml, "spatialae.qml")
Q_LOGGING_CATEGORY(lcError, "spatialae.error")

namespace spatialae::diagnostics {

namespace {

constexpr auto kLogFilePrefix = "spatialae-";
constexpr auto kLogFileSuffix = ".log";
constexpr auto kEarlierSuffix = "-earlier.log";
constexpr int kRepeatsWritten = 3;

struct LoggingState
{
    QMutex mutex;
    std::unique_ptr<QFile> file;
    LoggingOptions options;
    QtMessageHandler previousHandler = nullptr;
    bool installed = false;
    void (*fatalHandler)(const char *) = nullptr;
    // Repeated messages: the last one, and how often it came in a row.
    QString lastMessage;
    QByteArray lastCategory;
    int repeats = 0;
};

LoggingState &state()
{
    static LoggingState instance;
    return instance;
}

const char *typeTag(QtMsgType type)
{
    switch (type) {
    case QtDebugMsg:
        return "D";
    case QtInfoMsg:
        return "I";
    case QtWarningMsg:
        return "W";
    case QtCriticalMsg:
        return "E";
    case QtFatalMsg:
        return "F";
    }
    return "?";
}

// The file reached its size: keep it as the earlier part and start again
// under the same name (others hold that path).
void startOver(LoggingState &s)
{
    const QString path = s.file->fileName();
    s.file->close();
    QString earlier = path;
    earlier.chop(qstrlen(kLogFileSuffix));
    earlier += QLatin1String(kEarlierSuffix);
    QFile::remove(earlier);
    // When it cannot be moved it is emptied: a full disk helps nobody.
    const bool moved = QFile::rename(path, earlier);
    if (!s.file->open(QIODevice::WriteOnly | (moved ? QIODevice::Append : QIODevice::Truncate) | QIODevice::Text))
        s.file.reset();
}

void writeToSinks(LoggingState &s, QtMsgType type, const QString &line)
{
    const QByteArray utf8 = line.toUtf8() + '\n';

    if (s.file && s.file->isOpen()) {
        if (s.options.maxFileBytes > 0 && s.file->size() + utf8.size() > s.options.maxFileBytes)
            startOver(s);
    }
    if (s.file && s.file->isOpen()) {
        s.file->write(utf8);
        // Flush everything but debug lines at once: the log must be
        // readable while SpatialAe runs (diagnosing a live session) and survive
        // a crash. Info lines are rare (no per-frame or per-poll logging).
        if (type != QtDebugMsg)
            s.file->flush();
    }

    if (s.options.echoToStderr) {
        std::fwrite(utf8.constData(), 1, static_cast<size_t>(utf8.size()), stderr);
        std::fflush(stderr);
    }

#ifdef Q_OS_WIN
    if (s.options.echoToDebugger) {
        const QString withNewline = line + QLatin1Char('\n');
        OutputDebugStringW(reinterpret_cast<const wchar_t *>(withNewline.utf16()));
    }
#endif
}

// How often the last message came again after it stopped being written.
void writeRepeats(LoggingState &s)
{
    if (s.repeats >= kRepeatsWritten) {
        static const QMessageLogContext here(nullptr, 0, nullptr, "spatialae.app");
        writeToSinks(s, QtInfoMsg,
                     Logging::formatMessage(QtInfoMsg, here,
                                            QStringLiteral("The last message came %1 more times")
                                                .arg(s.repeats - kRepeatsWritten + 1)));
    }
    s.repeats = 0;
}

void messageHandler(QtMsgType type, const QMessageLogContext &context, const QString &message)
{
    const QString line = Logging::formatMessage(type, context, message);

    LoggingState &s = state();
    {
        QMutexLocker lock(&s.mutex);
        const char *category = context.category ? context.category : "default";
        if (message == s.lastMessage && s.lastCategory == category && type != QtFatalMsg) {
            if (++s.repeats >= kRepeatsWritten)
                return;
        } else {
            writeRepeats(s);
            s.lastMessage = message;
            s.lastCategory = category;
        }
        writeToSinks(s, type, line);
        if (type == QtFatalMsg && s.file)
            s.file->flush();
    }
    if (type == QtFatalMsg && s.fatalHandler)
        s.fatalHandler(message.toUtf8().constData());
    // For QtFatalMsg, Qt aborts the process after the handler returns.
}

void removeOldLogFiles(QDir dir, int keep)
{
    if (keep < 1)
        keep = 1;

    // File names embed a sortable timestamp, so name order is age order.
    const QStringList files = dir.entryList(
        {QLatin1String(kLogFilePrefix) + QLatin1Char('*') + QLatin1String(kLogFileSuffix)},
        QDir::Files, QDir::Name);

    // Keep (keep - 1) old files to make room for the new one.
    const qsizetype excess = files.size() - (keep - 1);
    for (qsizetype i = 0; i < excess; ++i)
        dir.remove(files.at(i));
}

void applyFilterRules(bool verbose)
{
    // Qt-internal debug output is noisy; spatialae debug output is opt-in.
    // QT_LOGGING_RULES in the environment still takes precedence.
    QString rules = QStringLiteral("*.debug=false\n");
    if (verbose)
        rules += QStringLiteral("spatialae.*.debug=true\n");
    QLoggingCategory::setFilterRules(rules);
}

} // namespace

QString Logging::formatMessage(QtMsgType type, const QMessageLogContext &context,
                               const QString &message)
{
    QString line = QDateTime::currentDateTime().toString(Qt::ISODateWithMs);
    line += QLatin1String(" [") + QLatin1String(typeTag(type)) + QLatin1String("] ");

    line += QLatin1String(context.category ? context.category : "default");
    line += QLatin1String(" (") +
            QString::number(reinterpret_cast<quintptr>(QThread::currentThreadId()), 16) +
            QLatin1String(") ");
    line += message;

    // Source location is only useful for problems; keep debug lines short.
    if (type != QtDebugMsg && type != QtInfoMsg && context.file) {
        line += QLatin1String(" [") + QFileInfo(QString::fromUtf8(context.file)).fileName() +
                QLatin1Char(':') + QString::number(context.line) + QLatin1Char(']');
    }
    return line;
}

bool Logging::initialize(const LoggingOptions &options, QString *errorMessage)
{
    LoggingState &s = state();
    QString error;

    {
        QMutexLocker lock(&s.mutex);
        s.options = options;
        s.file.reset();

        if (!options.logDirectory.isEmpty()) {
            QDir dir(options.logDirectory);
            if (!dir.mkpath(QStringLiteral("."))) {
                error = QStringLiteral("Cannot create log directory: %1").arg(options.logDirectory);
            } else {
                removeOldLogFiles(dir, options.maxLogFiles);

                const QString fileName =
                    QLatin1String(kLogFilePrefix) +
                    QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd-HHmmss-zzz")) +
                    QLatin1String(kLogFileSuffix);

                auto file = std::make_unique<QFile>(dir.absoluteFilePath(fileName));
                if (file->open(QIODevice::WriteOnly | QIODevice::Append | QIODevice::Text)) {
                    s.file = std::move(file);
                } else {
                    error = QStringLiteral("Cannot open log file %1: %2")
                                .arg(file->fileName(), file->errorString());
                }
            }
        }

        if (!s.installed) {
            s.previousHandler = qInstallMessageHandler(messageHandler);
            s.installed = true;
        }
    }

    applyFilterRules(options.verbose);

    if (!error.isEmpty()) {
        qCWarning(lcApp).noquote() << error;
        if (errorMessage)
            *errorMessage = error;
        return false;
    }
    return true;
}

void Logging::shutdown()
{
    LoggingState &s = state();
    QMutexLocker lock(&s.mutex);
    if (s.installed) {
        qInstallMessageHandler(s.previousHandler);
        s.previousHandler = nullptr;
        s.installed = false;
    }
    writeRepeats(s);
    s.lastMessage.clear();
    if (s.file) {
        s.file->flush();
        s.file.reset();
    }
}

void Logging::setFatalHandler(void (*handler)(const char *))
{
    LoggingState &s = state();
    QMutexLocker lock(&s.mutex);
    s.fatalHandler = handler;
}

QString Logging::currentLogFilePath()
{
    LoggingState &s = state();
    QMutexLocker lock(&s.mutex);
    return s.file ? QFileInfo(*s.file).absoluteFilePath() : QString();
}

} // namespace spatialae::diagnostics

#pragma once

#include <QtCore/QDateTime>
#include <QtCore/QList>
#include <QtCore/QMetaType>
#include <QtCore/QMutex>
#include <QtCore/QObject>
#include <QtCore/QString>

namespace spatialae::diagnostics {

Q_NAMESPACE

enum class Severity {
    Info,
    Warning,
    Error,
    Critical,
};
Q_ENUM_NS(Severity)

// One reported problem. Value type, safe to copy across threads.
struct ErrorReport
{
    Q_GADGET
    Q_PROPERTY(spatialae::diagnostics::Severity severity MEMBER severity)
    Q_PROPERTY(QString source MEMBER source)
    Q_PROPERTY(QString message MEMBER message)
    Q_PROPERTY(QString details MEMBER details)
    Q_PROPERTY(QDateTime timestamp MEMBER timestamp)

public:
    Severity severity = Severity::Error;
    // Subsystem that raised the report, for example "QML" or "Startup".
    QString source;
    // Short, user-presentable description.
    QString message;
    // Optional technical details for the log and diagnostics.
    QString details;
    QDateTime timestamp;
};

// Central sink for problems that the user or a developer should know about.
//
// Every report is written to the log. Reports are also kept in a bounded
// in-memory history and broadcast through `reported`, so the UI can present
// them without the reporting code knowing about the UI.
//
// `report` is thread safe. `reported` is emitted on the thread that called
// `report`; connect with a queued connection when crossing threads.
class ErrorReporter final : public QObject
{
    Q_OBJECT

public:
    static constexpr qsizetype kMaxHistory = 200;

    explicit ErrorReporter(QObject *parent = nullptr);

    void report(Severity severity, const QString &source, const QString &message,
                const QString &details = {});

    [[nodiscard]] QList<ErrorReport> history() const;
    [[nodiscard]] int countAtLeast(Severity minimum) const;
    void clearHistory();

    static QString severityName(Severity severity);

signals:
    void reported(const spatialae::diagnostics::ErrorReport &report);

private:
    mutable QMutex m_mutex;
    QList<ErrorReport> m_history;
};

} // namespace spatialae::diagnostics

#include "Diagnostics/ErrorReporter.h"

#include "Diagnostics/Logging.h"

#include <QtCore/QMutexLocker>

#include <algorithm>

namespace spatialae::diagnostics {

ErrorReporter::ErrorReporter(QObject *parent)
    : QObject(parent)
{
}

void ErrorReporter::report(Severity severity, const QString &source, const QString &message,
                           const QString &details)
{
    ErrorReport entry;
    entry.severity = severity;
    entry.source = source;
    entry.message = message;
    entry.details = details;
    entry.timestamp = QDateTime::currentDateTime();

    const QString detailSuffix = details.isEmpty() ? QString() : QStringLiteral("| ") + details;
    switch (severity) {
    case Severity::Info:
        qCInfo(lcError).noquote() << source << "-" << message << detailSuffix;
        break;
    case Severity::Warning:
        qCWarning(lcError).noquote() << source << "-" << message << detailSuffix;
        break;
    case Severity::Error:
    case Severity::Critical:
        qCCritical(lcError).noquote() << severityName(severity) << source << "-" << message
                                      << detailSuffix;
        break;
    }

    {
        QMutexLocker lock(&m_mutex);
        m_history.append(entry);
        if (m_history.size() > kMaxHistory)
            m_history.remove(0, m_history.size() - kMaxHistory);
    }

    emit reported(entry);
}

QList<ErrorReport> ErrorReporter::history() const
{
    QMutexLocker lock(&m_mutex);
    return m_history;
}

int ErrorReporter::countAtLeast(Severity minimum) const
{
    QMutexLocker lock(&m_mutex);
    return static_cast<int>(std::count_if(m_history.cbegin(), m_history.cend(),
                                          [minimum](const ErrorReport &r) {
                                              return r.severity >= minimum;
                                          }));
}

void ErrorReporter::clearHistory()
{
    QMutexLocker lock(&m_mutex);
    m_history.clear();
}

QString ErrorReporter::severityName(Severity severity)
{
    switch (severity) {
    case Severity::Info:
        return QStringLiteral("Info");
    case Severity::Warning:
        return QStringLiteral("Warning");
    case Severity::Error:
        return QStringLiteral("Error");
    case Severity::Critical:
        return QStringLiteral("Critical");
    }
    return QStringLiteral("Unknown");
}

} // namespace spatialae::diagnostics

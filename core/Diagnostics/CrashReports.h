#pragma once

#include <QtCore/QString>

#include <optional>

namespace spatialae::diagnostics {

struct CrashReport
{
    QString name; // "spatialae-crash-20261222-150628", without a suffix
    QString version, time, reason, where, logFile;

    // One line for a bug report: reason, place, version and time.
    [[nodiscard]] QString summary() const;
};

// The crash reports of earlier sessions: a folder with one
// spatialae-crash-<time>.txt and .dmp per crash, written by the crash handler.
// Everything stays on this computer.
class CrashReports
{
public:
    explicit CrashReports(QString directory);

    // The latest crash the user has not been told about yet.
    [[nodiscard]] std::optional<CrashReport> unseen() const;
    // The user was told about it (and about every earlier one).
    void markSeen(const CrashReport &report) const;
    // Deletes all but the newest `keep` crashes.
    void prune(int keep) const;

private:
    QString m_directory;
};

} // namespace spatialae::diagnostics

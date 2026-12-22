#pragma once

#include <QtCore/QString>

namespace spatialae::app {

struct CrashHandlerOptions
{
    QString directory; // receives spatialae-crash-<time>.dmp and .txt
    QString logFile;   // gets one line about the crash
    QString version;   // "0.1.0 (Release)"
    int keep = 10;     // crashes to keep, older ones are deleted at start
};

// Records how the process dies (docs/reliability.md): unhandled exceptions,
// stack overflows, std::terminate, abort, pure virtual calls, invalid C
// runtime parameters and fatal Qt messages. Each writes a small minidump and
// a readable report (diagnostics::CrashReports reads it at the next start).
//
// Everything is prepared here: the crash path uses Windows calls and memory
// set aside in advance, on a thread that already exists, because the heap,
// Qt's log or the crashed thread's stack may be what broke. Call it on the
// main thread.
void installCrashHandler(const CrashHandlerOptions &options);

} // namespace spatialae::app

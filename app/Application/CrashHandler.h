#pragma once

#include <QtCore/QString>

namespace raf3d::app {

// Installs process-wide handlers for unhandled SEH exceptions and
// std::terminate. On a crash a minidump is written to `dumpDirectory`
// (raf3d-crash-<timestamp>.dmp) and the event is logged.
void installCrashHandler(const QString &dumpDirectory);

} // namespace raf3d::app

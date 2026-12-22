#pragma once

#include <QtCore/QString>

namespace spatialae::app {

// Logs a fatal startup/runtime error and, when interactive, shows a native
// message box. Uses Win32 directly so it works even when QML failed to load.
void showFatalError(const QString &title, const QString &message);

// Disables message boxes (for smoke tests and automation).
void setFatalErrorDialogsEnabled(bool enabled);

} // namespace spatialae::app

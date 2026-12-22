#include "Application/FatalError.h"

#include "Diagnostics/Logging.h"

#include <atomic>

#include <qt_windows.h>

namespace spatialae::app {

namespace {
std::atomic_bool g_dialogsEnabled{true};
}

void setFatalErrorDialogsEnabled(bool enabled)
{
    g_dialogsEnabled = enabled;
}

void showFatalError(const QString &title, const QString &message)
{
    qCCritical(lcApp).noquote() << "Fatal:" << title << "-" << message;

    if (!g_dialogsEnabled)
        return;

    const QString logPath = diagnostics::Logging::currentLogFilePath();
    QString text = message;
    if (!logPath.isEmpty())
        text += QStringLiteral("\n\nDetails were written to:\n") + logPath;

    MessageBoxW(nullptr, reinterpret_cast<const wchar_t *>(text.utf16()),
                reinterpret_cast<const wchar_t *>(title.utf16()),
                MB_OK | MB_ICONERROR | MB_TASKMODAL);
}

} // namespace spatialae::app

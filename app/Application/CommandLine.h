#pragma once

#include <QtCore/QString>
#include <QtCore/QStringList>

namespace raf3d::app {

struct CommandLineOptions
{
    // Enable raf3d.* debug logging.
    bool verbose = false;
    // Mirror log output to stderr.
    bool logToStderr = false;
    // Load the UI, verify it, then exit. Exit code 0 means success.
    bool smokeTest = false;
    // Override the log directory. Empty means the default location.
    QString logDirectory;
};

struct CommandLineResult
{
    CommandLineOptions options;
    bool helpRequested = false;
    bool versionRequested = false;
    // Non-empty when the arguments could not be parsed.
    QString errorText;
};

// Parses RAF 3D's command line. Safe to call before QCoreApplication exists,
// so logging can be configured before Qt starts up.
CommandLineResult parseCommandLine(const QStringList &arguments);

// Full --help text. Requires an existing QCoreApplication.
QString commandLineHelpText();

// The process arguments as UTF-16, read from the Windows command line.
QStringList processArguments();

} // namespace raf3d::app

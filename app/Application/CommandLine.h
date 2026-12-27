#pragma once

#include <QtCore/QString>
#include <QtCore/QStringList>

namespace spatialae::app {

struct CommandLineOptions
{
    // Files to open (absolute paths): a double-clicked .spae.
    QStringList files;
    // Enable spatialae.* debug logging.
    bool verbose = false;
    // Mirror log output to stderr.
    bool logToStderr = false;
    // Load the UI, verify it, then exit. Exit code 0 means success.
    bool smokeTest = false;
    // Override the log directory. Empty means the default location.
    QString logDirectory;
    // Do not connect to After Effects.
    bool noAeLink = false;
    // Look for an update at once and show the result (the installer window's
    // Update button).
    bool checkForUpdates = false;
    // Connect to a running After Effects, exchange test messages, report and
    // exit (0 = all checks passed). No user interface.
    bool aeLinkTest = false;
    bool aeCepTest = false;
    // Connect to After Effects, commit test edits to the comp named "SpatialAe
    // Write Test" (only that comp), verify each by reading back, report and
    // exit (0 = all checks passed). No user interface.
    bool aeWriteTest = false;
    // With aeLinkTest: keep sending for this many seconds afterwards.
    int aeLinkSoakSeconds = 0;
    // Show this saved composition (ae.readComp data as JSON) at startup:
    // offline inspection and UI tests without After Effects.
    QString aeCompFile;
    // Save every composition read from After Effects to this file (to
    // capture test fixtures from real projects).
    QString saveAeCompFile;
    // Where camera rigs and SpatialAe's own layers are kept instead of the
    // user's data folder; set, they are kept also in test runs.
    QString dataDirectory;
    // With smokeTest: save the rendered window to this PNG before exiting.
    QString smokeScreenshot;
    // With smokeTest and a composition: the AE layer id to edit (pending,
    // never committed) and leave selected; 0 = the first editable layer.
    qint64 smokeLayerId = 0;
    // With smokeTest and a composition: show the textured view, with these
    // model files imported side by side.
    QStringList smokeModels;
    // With smokeTest and a composition: these images made 3D, side by side
    // (with smokeModels in the textured view, else in the default one).
    QStringList smokeImages;
    // With smokeTest and a composition: log how long common interactions
    // block the UI thread.
    bool smokeProfile = false;
};

struct CommandLineResult
{
    CommandLineOptions options;
    bool helpRequested = false;
    bool versionRequested = false;
    // Non-empty when the arguments could not be parsed.
    QString errorText;
};

// Parses SpatialAe's command line. Safe to call before QCoreApplication exists,
// so logging can be configured before Qt starts up.
CommandLineResult parseCommandLine(const QStringList &arguments);

// Full --help text. Requires an existing QCoreApplication.
QString commandLineHelpText();

// The process arguments as UTF-16, read from the Windows command line.
QStringList processArguments();

} // namespace spatialae::app

#include "Application/CommandLine.h"

#include <QtCore/QCommandLineParser>
#include <QtCore/QDir>
#include <QtCore/QFileInfo>

#include <qt_windows.h>
// shellapi.h must come after windows.h.
#include <shellapi.h>

namespace spatialae::app {

namespace {

struct ParserOptions
{
    QCommandLineOption verbose{QStringList{QStringLiteral("verbose")},
                               QStringLiteral("Enable verbose (debug) logging.")};
    QCommandLineOption logStderr{QStringList{QStringLiteral("log-stderr")},
                                 QStringLiteral("Also write log messages to stderr.")};
    QCommandLineOption smokeTest{QStringList{QStringLiteral("smoke-test")},
                                 QStringLiteral("Load the user interface, verify it, and exit.")};
    QCommandLineOption logDir{QStringList{QStringLiteral("log-dir")},
                              QStringLiteral("Write log files to <directory>."),
                              QStringLiteral("directory")};
    QCommandLineOption noAeLink{QStringList{QStringLiteral("no-ae-link")},
                                QStringLiteral("Do not connect to After Effects.")};
    QCommandLineOption checkForUpdates{QStringList{QStringLiteral("check-for-updates")},
                                       QStringLiteral("Look for a newer version at once and show the result.")};
    QCommandLineOption aeLinkTest{
        QStringList{QStringLiteral("ae-link-test")},
        QStringLiteral("Exchange test messages with a running After Effects, report and exit.")};
    QCommandLineOption aeLinkSoak{
        QStringList{QStringLiteral("ae-link-soak")},
        QStringLiteral("With --ae-link-test: keep sending for <seconds> (to test reconnection)."),
        QStringLiteral("seconds")};
    QCommandLineOption aeCepTest{
        QStringList{QStringLiteral("ae-cep-test")},
        QStringLiteral("Read the active After Effects comp through the native Bridge and through the SpatialAe CEP "
                       "panel, compare, report and exit.")};
    QCommandLineOption aeWriteTest{
        QStringList{QStringLiteral("ae-write-test")},
        QStringLiteral("Commit test edits to the open After Effects comp \"SpatialAe Write Test\" (built by "
                       "build-write-test.jsx; no other comp), verify them, report and exit.")};
    QCommandLineOption aeComp{QStringList{QStringLiteral("ae-comp")},
                              QStringLiteral("Show a composition saved with --save-ae-comp."),
                              QStringLiteral("file")};
    QCommandLineOption dataDir{QStringList{QStringLiteral("data-dir")},
                               QStringLiteral("Keep camera rigs and SpatialAe's own layers in <directory> (also in test "
                                              "runs, which otherwise keep none)."),
                               QStringLiteral("directory")};
    QCommandLineOption saveAeComp{QStringList{QStringLiteral("save-ae-comp")},
                                  QStringLiteral("Save each composition read from After Effects to <file> (or, for a folder, to <name>.json in it)."),
                                  QStringLiteral("file")};
    QCommandLineOption smokeScreenshot{QStringList{QStringLiteral("smoke-screenshot")},
                                       QStringLiteral("With --smoke-test: save the rendered window to <png>."),
                                       QStringLiteral("png")};
    QCommandLineOption smokeLayer{QStringList{QStringLiteral("smoke-layer")},
                                  QStringLiteral("With --smoke-test and --ae-comp: the AE layer id to edit (pending only) and select."),
                                  QStringLiteral("id")};
    QCommandLineOption smokeModel{QStringList{QStringLiteral("smoke-model")},
                                  QStringLiteral("With --smoke-test and --ae-comp: show the textured view with this model "
                                                 "file (repeat for more)."),
                                  QStringLiteral("file")};
    QCommandLineOption smokeImage{QStringList{QStringLiteral("smoke-image")},
                                  QStringLiteral("With --smoke-test and --ae-comp: show this image made 3D "
                                                 "(repeat for more)."),
                                  QStringLiteral("file")};
    QCommandLineOption smokeProfile{QStringList{QStringLiteral("smoke-profile")},
                                    QStringLiteral("With --smoke-test and --ae-comp: log how long selecting, scrubbing and "
                                                   "keyframe drags take in this window.")};
};

void configure(QCommandLineParser &parser, const ParserOptions &o)
{
    parser.setApplicationDescription(
        QStringLiteral("SpatialAe - native 3D editor for After Effects workflows"));
    parser.addOptions({o.verbose, o.logStderr, o.smokeTest, o.logDir, o.noAeLink, o.aeLinkTest, o.aeLinkSoak,
                       o.aeWriteTest, o.aeCepTest, o.aeComp, o.saveAeComp, o.smokeScreenshot, o.smokeLayer, o.smokeModel, o.smokeImage, o.smokeProfile,
                       o.dataDir, o.checkForUpdates});
    parser.addPositionalArgument(QStringLiteral("files"), QStringLiteral("Camera rig presets (.spae) to open."), QStringLiteral("[files...]"));
}

} // namespace

CommandLineResult parseCommandLine(const QStringList &arguments)
{
    QCommandLineParser parser;
    const ParserOptions o;
    configure(parser, o);
    // Help/version are declared manually: QCommandLineParser's built-in
    // handling needs a QCoreApplication instance.
    const QCommandLineOption help(QStringList{QStringLiteral("h"), QStringLiteral("help")},
                                  QStringLiteral("Show help."));
    const QCommandLineOption version(QStringList{QStringLiteral("v"), QStringLiteral("version")},
                                     QStringLiteral("Show version."));
    parser.addOptions({help, version});

    CommandLineResult result;
    if (!parser.parse(arguments)) {
        result.errorText = parser.errorText();
        return result;
    }
    result.helpRequested = parser.isSet(help);
    result.versionRequested = parser.isSet(version);
    for (const QString &file : parser.positionalArguments())
        result.options.files << QFileInfo(QDir::fromNativeSeparators(file)).absoluteFilePath();
    result.options.verbose = parser.isSet(o.verbose);
    result.options.logToStderr = parser.isSet(o.logStderr);
    result.options.smokeTest = parser.isSet(o.smokeTest);
    result.options.logDirectory = parser.value(o.logDir);
    result.options.noAeLink = parser.isSet(o.noAeLink);
    result.options.checkForUpdates = parser.isSet(o.checkForUpdates);
    result.options.aeLinkTest = parser.isSet(o.aeLinkTest);
    result.options.aeWriteTest = parser.isSet(o.aeWriteTest);
    result.options.aeCepTest = parser.isSet(o.aeCepTest);
    result.options.aeCompFile = parser.value(o.aeComp);
    result.options.saveAeCompFile = parser.value(o.saveAeComp);
    result.options.dataDirectory = parser.value(o.dataDir);
    result.options.smokeScreenshot = parser.value(o.smokeScreenshot);
    result.options.smokeModels = parser.values(o.smokeModel);
    result.options.smokeImages = parser.values(o.smokeImage);
    result.options.smokeProfile = parser.isSet(o.smokeProfile);
    if (parser.isSet(o.smokeLayer)) {
        bool ok = false;
        result.options.smokeLayerId = parser.value(o.smokeLayer).toLongLong(&ok);
        if (!ok || result.options.smokeLayerId <= 0)
            result.errorText = QStringLiteral("--smoke-layer needs an After Effects layer id.");
    }
    if (parser.isSet(o.aeLinkSoak)) {
        bool ok = false;
        result.options.aeLinkSoakSeconds = parser.value(o.aeLinkSoak).toInt(&ok);
        if (!ok || result.options.aeLinkSoakSeconds < 0 || result.options.aeLinkSoakSeconds > 24 * 3600)
            result.errorText = QStringLiteral("--ae-link-soak needs a number of seconds (0-86400).");
    }
    return result;
}

QString commandLineHelpText()
{
    QCommandLineParser parser;
    const ParserOptions o;
    configure(parser, o);
    parser.addHelpOption();
    parser.addVersionOption();
    return parser.helpText();
}

QStringList processArguments()
{
    QStringList result;
    int count = 0;
    LPWSTR *argv = CommandLineToArgvW(GetCommandLineW(), &count);
    if (!argv)
        return result;
    result.reserve(count);
    for (int i = 0; i < count; ++i)
        result.append(QString::fromWCharArray(argv[i]));
    LocalFree(argv);
    return result;
}

} // namespace spatialae::app

#include "Application/CommandLine.h"

#include <QtCore/QCommandLineParser>

#include <qt_windows.h>
// shellapi.h must come after windows.h.
#include <shellapi.h>

namespace raf3d::app {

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
};

void configure(QCommandLineParser &parser, const ParserOptions &o)
{
    parser.setApplicationDescription(
        QStringLiteral("RAF 3D - native 3D editor for After Effects workflows"));
    parser.addOptions({o.verbose, o.logStderr, o.smokeTest, o.logDir});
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
    result.options.verbose = parser.isSet(o.verbose);
    result.options.logToStderr = parser.isSet(o.logStderr);
    result.options.smokeTest = parser.isSet(o.smokeTest);
    result.options.logDirectory = parser.value(o.logDir);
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

} // namespace raf3d::app

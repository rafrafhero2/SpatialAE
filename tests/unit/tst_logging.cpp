#include "Diagnostics/Logging.h"

#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QTemporaryDir>
#include <QtTest/QTest>

using raf3d::diagnostics::Logging;
using raf3d::diagnostics::LoggingOptions;

class TestLogging : public QObject
{
    Q_OBJECT

private slots:
    void cleanup() { Logging::shutdown(); }

    void writesMessagesToLogFile()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());

        LoggingOptions options;
        options.logDirectory = dir.path();
        options.echoToDebugger = false;
        QVERIFY(Logging::initialize(options));

        const QString path = Logging::currentLogFilePath();
        QVERIFY(!path.isEmpty());
        QVERIFY(path.startsWith(QDir(dir.path()).absolutePath()));

        qCWarning(lcApp) << "warning-marker";
        qCInfo(lcCore) << "info-marker";
        Logging::shutdown();

        QFile file(path);
        QVERIFY(file.open(QIODevice::ReadOnly | QIODevice::Text));
        const QString contents = QString::fromUtf8(file.readAll());
        QVERIFY2(contents.contains(QStringLiteral("[W] raf3d.app")), qPrintable(contents));
        QVERIFY(contents.contains(QStringLiteral("warning-marker")));
        QVERIFY(contents.contains(QStringLiteral("[I] raf3d.core")));
        QVERIFY(contents.contains(QStringLiteral("info-marker")));
    }

    void debugMessagesRequireVerbose()
    {
        QTemporaryDir dir;
        LoggingOptions options;
        options.logDirectory = dir.path();
        options.echoToDebugger = false;

        QVERIFY(Logging::initialize(options));
        QVERIFY(!lcApp().isDebugEnabled());
        Logging::shutdown();

        options.verbose = true;
        QVERIFY(Logging::initialize(options));
        QVERIFY(lcApp().isDebugEnabled());
    }

    void oldLogFilesAreRotated()
    {
        QTemporaryDir dir;
        QDir logDir(dir.path());
        for (int i = 0; i < 5; ++i) {
            QFile old(logDir.filePath(QStringLiteral("raf3d-2000010%1-000000-000.log").arg(i)));
            QVERIFY(old.open(QIODevice::WriteOnly));
        }

        LoggingOptions options;
        options.logDirectory = dir.path();
        options.maxLogFiles = 3;
        options.echoToDebugger = false;
        QVERIFY(Logging::initialize(options));
        Logging::shutdown();

        const QStringList remaining =
            logDir.entryList({QStringLiteral("raf3d-*.log")}, QDir::Files, QDir::Name);
        QCOMPARE(remaining.size(), 3);
        // The two newest old files survive alongside the new one.
        QVERIFY(remaining.contains(QStringLiteral("raf3d-20000103-000000-000.log")));
        QVERIFY(remaining.contains(QStringLiteral("raf3d-20000104-000000-000.log")));
        QVERIFY(!remaining.contains(QStringLiteral("raf3d-20000100-000000-000.log")));
    }

    void formatIncludesSourceLocationForWarnings()
    {
        const QMessageLogContext context("C:/src/Example.cpp", 42, "func", "raf3d.test");
        const QString warning = Logging::formatMessage(QtWarningMsg, context, QStringLiteral("msg"));
        QVERIFY2(warning.contains(QStringLiteral("[Example.cpp:42]")), qPrintable(warning));

        const QString debug = Logging::formatMessage(QtDebugMsg, context, QStringLiteral("msg"));
        QVERIFY(!debug.contains(QStringLiteral("Example.cpp")));
        QVERIFY(debug.contains(QStringLiteral("[D] raf3d.test")));
    }

    void unwritableDirectoryFailsGracefully()
    {
        LoggingOptions options;
        // Invalid characters make the path impossible to create on Windows.
        options.logDirectory = QStringLiteral("Z:/<invalid>|path");
        options.echoToDebugger = false;
        QString error;
        QVERIFY(!Logging::initialize(options, &error));
        QVERIFY(!error.isEmpty());
        QVERIFY(Logging::currentLogFilePath().isEmpty());
    }
};

QTEST_GUILESS_MAIN(TestLogging)
#include "tst_logging.moc"

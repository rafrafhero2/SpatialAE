#include "Diagnostics/Logging.h"

#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QTemporaryDir>
#include <QtTest/QTest>

using spatialae::diagnostics::Logging;
using spatialae::diagnostics::LoggingOptions;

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
        QVERIFY2(contents.contains(QStringLiteral("[W] spatialae.app")), qPrintable(contents));
        QVERIFY(contents.contains(QStringLiteral("warning-marker")));
        QVERIFY(contents.contains(QStringLiteral("[I] spatialae.core")));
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
            QFile old(logDir.filePath(QStringLiteral("spatialae-2000010%1-000000-000.log").arg(i)));
            QVERIFY(old.open(QIODevice::WriteOnly));
        }

        LoggingOptions options;
        options.logDirectory = dir.path();
        options.maxLogFiles = 3;
        options.echoToDebugger = false;
        QVERIFY(Logging::initialize(options));
        Logging::shutdown();

        const QStringList remaining =
            logDir.entryList({QStringLiteral("spatialae-*.log")}, QDir::Files, QDir::Name);
        QCOMPARE(remaining.size(), 3);
        // The two newest old files survive alongside the new one.
        QVERIFY(remaining.contains(QStringLiteral("spatialae-20000103-000000-000.log")));
        QVERIFY(remaining.contains(QStringLiteral("spatialae-20000104-000000-000.log")));
        QVERIFY(!remaining.contains(QStringLiteral("spatialae-20000100-000000-000.log")));
    }

    // A long session cannot fill the disk: the file starts again at its limit
    // and the part before it is kept once.
    void longSessionsStayBounded()
    {
        QTemporaryDir dir;
        LoggingOptions options;
        options.logDirectory = dir.path();
        options.echoToDebugger = false;
        options.maxFileBytes = 20 * 1024;
        QVERIFY(Logging::initialize(options));
        const QString path = Logging::currentLogFilePath();
        for (int i = 0; i < 2000; ++i)
            qCInfo(lcCore) << "entry" << i;
        QCOMPARE(Logging::currentLogFilePath(), path);
        Logging::shutdown();

        const QStringList files = QDir(dir.path()).entryList(QDir::Files);
        QCOMPARE(files.size(), 2);
        qint64 total = 0;
        QByteArray all;
        for (const QString &name : files) { // "-earlier" sorts before ".log"
            QFile f(dir.filePath(name));
            QVERIFY(f.open(QIODevice::ReadOnly));
            total += f.size();
            all += f.readAll();
        }
        QVERIFY2(total <= 2 * options.maxFileBytes, qPrintable(QString::number(total)));
        QVERIFY(all.contains("entry 1999")); // nothing recent is missing
        QVERIFY(all.contains("entry 1800"));
        QVERIFY(!all.contains("entry 10\r") && !all.contains("entry 10\n"));
    }

    void repeatedMessagesAreCounted()
    {
        QTemporaryDir dir;
        LoggingOptions options;
        options.logDirectory = dir.path();
        options.echoToDebugger = false;
        QVERIFY(Logging::initialize(options));
        const QString path = Logging::currentLogFilePath();
        for (int i = 0; i < 100; ++i)
            qCWarning(lcCore) << "same thing";
        qCWarning(lcCore) << "another thing";
        Logging::shutdown();
        QFile f(path);
        QVERIFY(f.open(QIODevice::ReadOnly));
        const QByteArray text = f.readAll();
        QCOMPARE(text.count("same thing"), 3);
        QVERIFY(text.contains("The last message came 97 more times"));
        QVERIFY(text.contains("another thing"));
    }

    void formatIncludesSourceLocationForWarnings()
    {
        const QMessageLogContext context("C:/src/Example.cpp", 42, "func", "spatialae.test");
        const QString warning = Logging::formatMessage(QtWarningMsg, context, QStringLiteral("msg"));
        QVERIFY2(warning.contains(QStringLiteral("[Example.cpp:42]")), qPrintable(warning));

        const QString debug = Logging::formatMessage(QtDebugMsg, context, QStringLiteral("msg"));
        QVERIFY(!debug.contains(QStringLiteral("Example.cpp")));
        QVERIFY(debug.contains(QStringLiteral("[D] spatialae.test")));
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

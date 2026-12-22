#include "Diagnostics/ErrorReporter.h"

#include <QtCore/QThread>
#include <QtTest/QSignalSpy>
#include <QtTest/QTest>

using spatialae::diagnostics::ErrorReport;
using spatialae::diagnostics::ErrorReporter;
using spatialae::diagnostics::Severity;

class TestErrorReporter : public QObject
{
    Q_OBJECT

private slots:
    void reportStoresAndEmits()
    {
        ErrorReporter reporter;
        QSignalSpy spy(&reporter, &ErrorReporter::reported);

        reporter.report(Severity::Error, QStringLiteral("Test"), QStringLiteral("Something broke"),
                        QStringLiteral("details"));

        QCOMPARE(spy.count(), 1);
        const auto emitted = spy.takeFirst().at(0).value<ErrorReport>();
        QCOMPARE(emitted.severity, Severity::Error);
        QCOMPARE(emitted.source, QStringLiteral("Test"));
        QCOMPARE(emitted.message, QStringLiteral("Something broke"));
        QCOMPARE(emitted.details, QStringLiteral("details"));
        QVERIFY(emitted.timestamp.isValid());

        const QList<ErrorReport> history = reporter.history();
        QCOMPARE(history.size(), 1);
        QCOMPARE(history.first().message, QStringLiteral("Something broke"));
    }

    void countAtLeastFiltersBySeverity()
    {
        ErrorReporter reporter;
        reporter.report(Severity::Info, QStringLiteral("T"), QStringLiteral("info"));
        reporter.report(Severity::Warning, QStringLiteral("T"), QStringLiteral("warning"));
        reporter.report(Severity::Error, QStringLiteral("T"), QStringLiteral("error"));
        reporter.report(Severity::Critical, QStringLiteral("T"), QStringLiteral("critical"));

        QCOMPARE(reporter.countAtLeast(Severity::Info), 4);
        QCOMPARE(reporter.countAtLeast(Severity::Warning), 3);
        QCOMPARE(reporter.countAtLeast(Severity::Error), 2);
        QCOMPARE(reporter.countAtLeast(Severity::Critical), 1);

        reporter.clearHistory();
        QCOMPARE(reporter.countAtLeast(Severity::Info), 0);
    }

    void historyIsBounded()
    {
        ErrorReporter reporter;
        const qsizetype total = ErrorReporter::kMaxHistory + 25;
        for (qsizetype i = 0; i < total; ++i)
            reporter.report(Severity::Info, QStringLiteral("T"), QString::number(i));

        const QList<ErrorReport> history = reporter.history();
        QCOMPARE(history.size(), ErrorReporter::kMaxHistory);
        // Oldest entries are dropped first.
        QCOMPARE(history.first().message, QString::number(total - ErrorReporter::kMaxHistory));
        QCOMPARE(history.last().message, QString::number(total - 1));
    }

    void reportFromWorkerThreadIsDeliveredQueued()
    {
        ErrorReporter reporter;
        QObject receiver;
        QThread *receiverThread = QThread::currentThread();
        QThread *deliveredOn = nullptr;
        connect(&reporter, &ErrorReporter::reported, &receiver,
                [&deliveredOn](const ErrorReport &) { deliveredOn = QThread::currentThread(); },
                Qt::QueuedConnection);

        QThread *worker = QThread::create([&reporter] {
            reporter.report(Severity::Warning, QStringLiteral("Worker"), QStringLiteral("from thread"));
        });
        worker->start();
        QVERIFY(worker->wait(5000));
        delete worker;

        QTRY_VERIFY(deliveredOn != nullptr);
        QCOMPARE(deliveredOn, receiverThread);
        QCOMPARE(reporter.countAtLeast(Severity::Warning), 1);
    }

    void severityNames()
    {
        QCOMPARE(ErrorReporter::severityName(Severity::Info), QStringLiteral("Info"));
        QCOMPARE(ErrorReporter::severityName(Severity::Warning), QStringLiteral("Warning"));
        QCOMPARE(ErrorReporter::severityName(Severity::Error), QStringLiteral("Error"));
        QCOMPARE(ErrorReporter::severityName(Severity::Critical), QStringLiteral("Critical"));
    }
};

QTEST_GUILESS_MAIN(TestErrorReporter)
#include "tst_errorreporter.moc"

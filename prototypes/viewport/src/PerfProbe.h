#pragma once

#include <QtCore/QElapsedTimer>
#include <QtCore/QObject>
#include <QtCore/QPointer>
#include <QtCore/QVariant>
#include <QtQml/qqmlregistration.h>

#include <mutex>
#include <vector>

#include <QtQuick/QQuickWindow>

namespace spatialae::proto {

// Measurement helpers for the prototype: high-resolution timing, frame
// interval capture (frameSwapped), process memory and GPU identification.
class PerfProbe : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON

    Q_PROPERTY(QString benchmarkOutput READ benchmarkOutput CONSTANT)
    Q_PROPERTY(bool smokeTest READ smokeTest CONSTANT)
    Q_PROPERTY(bool vsyncDisabled READ vsyncDisabled CONSTANT)

public:
    explicit PerfProbe(QObject *parent = nullptr);

    // Set from main() before the QML engine is created.
    static void configure(const QString &benchmarkOutput, bool smokeTest, bool vsyncDisabled);

    QString benchmarkOutput() const;
    bool smokeTest() const;
    bool vsyncDisabled() const;

    Q_INVOKABLE double nowMs() const;
    Q_INVOKABLE double workingSetMB() const;
    Q_INVOKABLE QVariantMap environmentInfo(QQuickWindow *window) const;

    // Records the interval between consecutive frameSwapped signals.
    Q_INVOKABLE void startFrameCapture(QQuickWindow *window);
    // {frames, avgMs, p50Ms, p95Ms, p99Ms, maxMs, fps}
    Q_INVOKABLE QVariantMap stopFrameCapture();

    // Statistics over a list of numbers: {count, avg, p50, p95, max}.
    Q_INVOKABLE QVariantMap summarize(const QVariantList &values) const;

    Q_INVOKABLE bool writeTextFile(const QString &path, const QString &text) const;
    Q_INVOKABLE void log(const QString &text) const;
    Q_INVOKABLE QString env(const QString &name) const;
    Q_INVOKABLE void exitApp(int code) const;

private:
    QElapsedTimer m_clock;
    QPointer<QQuickWindow> m_window;
    QMetaObject::Connection m_frameConnection;
    std::mutex m_frameMutex; // frameSwapped arrives on the render thread
    std::vector<double> m_frameIntervals;
    double m_lastFrameMs = -1.0;
};

} // namespace spatialae::proto

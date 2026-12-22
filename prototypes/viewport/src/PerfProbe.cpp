#include "PerfProbe.h"

#include "Diagnostics/Logging.h"
#include "spatialae/BuildInfo.h"

#include <QtCore/QCoreApplication>
#include <QtCore/QFile>
#include <QtCore/QSysInfo>
#include <QtCore/QThread>
#include <QtQuick/QQuickWindow>
#include <QtQuick/QSGRendererInterface>

#include <algorithm>
#include <numeric>

#include <qt_windows.h>
// After windows.h:
#include <dxgi.h>
#include <psapi.h>

namespace spatialae::proto {

namespace {

struct Config
{
    QString benchmarkOutput;
    bool smokeTest = false;
    bool vsyncDisabled = false;
};

Config &config()
{
    static Config c;
    return c;
}

double percentile(std::vector<double> sorted, double p)
{
    if (sorted.empty())
        return 0.0;
    const double rank = p * static_cast<double>(sorted.size() - 1);
    const auto lo = static_cast<size_t>(rank);
    const auto hi = std::min(lo + 1, sorted.size() - 1);
    const double frac = rank - static_cast<double>(lo);
    return sorted[lo] * (1.0 - frac) + sorted[hi] * frac;
}

QVariantMap statsOf(std::vector<double> values)
{
    if (values.empty())
        return {{QStringLiteral("count"), 0}};
    std::sort(values.begin(), values.end());
    const double sum = std::accumulate(values.begin(), values.end(), 0.0);
    return {{QStringLiteral("count"), static_cast<int>(values.size())},
            {QStringLiteral("avg"), sum / static_cast<double>(values.size())},
            {QStringLiteral("p50"), percentile(values, 0.50)},
            {QStringLiteral("p95"), percentile(values, 0.95)},
            {QStringLiteral("p99"), percentile(values, 0.99)},
            {QStringLiteral("max"), values.back()}};
}

QStringList gpuAdapters()
{
    QStringList result;
    IDXGIFactory1 *factory = nullptr;
    if (FAILED(CreateDXGIFactory1(__uuidof(IDXGIFactory1), reinterpret_cast<void **>(&factory))))
        return result;
    IDXGIAdapter1 *adapter = nullptr;
    for (UINT i = 0; factory->EnumAdapters1(i, &adapter) != DXGI_ERROR_NOT_FOUND; ++i) {
        DXGI_ADAPTER_DESC1 desc{};
        if (SUCCEEDED(adapter->GetDesc1(&desc)) && !(desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE)) {
            result.append(QStringLiteral("%1 (%2 MB VRAM)")
                              .arg(QString::fromWCharArray(desc.Description))
                              .arg(desc.DedicatedVideoMemory / (1024 * 1024)));
        }
        adapter->Release();
    }
    factory->Release();
    return result;
}

} // namespace

PerfProbe::PerfProbe(QObject *parent)
    : QObject(parent)
{
    m_clock.start();
}

void PerfProbe::configure(const QString &benchmarkOutput, bool smokeTest, bool vsyncDisabled)
{
    config() = {benchmarkOutput, smokeTest, vsyncDisabled};
}

QString PerfProbe::benchmarkOutput() const
{
    return config().benchmarkOutput;
}

bool PerfProbe::smokeTest() const
{
    return config().smokeTest;
}

bool PerfProbe::vsyncDisabled() const
{
    return config().vsyncDisabled;
}

double PerfProbe::nowMs() const
{
    return static_cast<double>(m_clock.nsecsElapsed()) / 1.0e6;
}

double PerfProbe::workingSetMB() const
{
    PROCESS_MEMORY_COUNTERS counters{};
    if (GetProcessMemoryInfo(GetCurrentProcess(), &counters, sizeof(counters)))
        return static_cast<double>(counters.WorkingSetSize) / (1024.0 * 1024.0);
    return 0.0;
}

QVariantMap PerfProbe::environmentInfo(QQuickWindow *window) const
{
    QString api = QStringLiteral("unknown");
    if (window && window->rendererInterface()) {
        switch (window->rendererInterface()->graphicsApi()) {
        case QSGRendererInterface::Direct3D11:
            api = QStringLiteral("Direct3D 11");
            break;
        case QSGRendererInterface::Direct3D12:
            api = QStringLiteral("Direct3D 12");
            break;
        case QSGRendererInterface::Vulkan:
            api = QStringLiteral("Vulkan");
            break;
        case QSGRendererInterface::OpenGL:
            api = QStringLiteral("OpenGL");
            break;
        default:
            break;
        }
    }
    return {{QStringLiteral("graphicsApi"), api},
            {QStringLiteral("gpus"), gpuAdapters().join(QStringLiteral("; "))},
            {QStringLiteral("cpu"), QSysInfo::currentCpuArchitecture()},
            {QStringLiteral("cpuCores"), QThread::idealThreadCount()},
            {QStringLiteral("os"), QSysInfo::prettyProductName()},
            {QStringLiteral("qt"), QString::fromUtf8(qVersion())},
            {QStringLiteral("build"), QString::fromUtf8(build::kConfiguration)},
            {QStringLiteral("vsync"), config().vsyncDisabled ? QStringLiteral("off")
                                                             : QStringLiteral("on")},
            {QStringLiteral("dpr"), window ? window->devicePixelRatio() : 1.0},
            {QStringLiteral("windowSize"),
             window ? QStringLiteral("%1x%2").arg(window->width()).arg(window->height())
                    : QString()}};
}

void PerfProbe::startFrameCapture(QQuickWindow *window)
{
    stopFrameCapture();
    m_window = window;
    m_frameIntervals.clear();
    m_frameIntervals.reserve(2048);
    m_lastFrameMs = -1.0;
    if (!window)
        return;
    // frameSwapped is emitted on the render thread; DirectConnection keeps the
    // timestamp accurate. The vector is only read after disconnecting.
    m_frameConnection = connect(
        window, &QQuickWindow::frameSwapped, this,
        [this] {
            const double now = nowMs();
            std::lock_guard lock(m_frameMutex);
            if (m_lastFrameMs >= 0.0)
                m_frameIntervals.push_back(now - m_lastFrameMs);
            m_lastFrameMs = now;
        },
        Qt::DirectConnection);
}

QVariantMap PerfProbe::stopFrameCapture()
{
    if (m_frameConnection)
        disconnect(m_frameConnection);
    m_frameConnection = {};
    std::vector<double> intervals;
    {
        std::lock_guard lock(m_frameMutex);
        intervals = m_frameIntervals;
    }
    QVariantMap s = statsOf(std::move(intervals));
    const double avg = s.value(QStringLiteral("avg")).toDouble();
    s.insert(QStringLiteral("fps"), avg > 0.0 ? 1000.0 / avg : 0.0);
    return s;
}

QVariantMap PerfProbe::summarize(const QVariantList &values) const
{
    std::vector<double> v;
    v.reserve(static_cast<size_t>(values.size()));
    for (const QVariant &x : values)
        v.push_back(x.toDouble());
    return statsOf(std::move(v));
}

bool PerfProbe::writeTextFile(const QString &path, const QString &text) const
{
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate | QIODevice::Text)) {
        qCWarning(lcApp).noquote() << "Cannot write" << path << file.errorString();
        return false;
    }
    file.write(text.toUtf8());
    return true;
}

void PerfProbe::log(const QString &text) const
{
    qCInfo(lcApp).noquote() << text;
}

QString PerfProbe::env(const QString &name) const
{
    return qEnvironmentVariable(name.toLocal8Bit().constData());
}

void PerfProbe::exitApp(int code) const
{
    QCoreApplication::exit(code);
}

} // namespace spatialae::proto

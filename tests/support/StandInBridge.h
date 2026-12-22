#pragma once

// A stand-in for the SpatialAe Bridge on the real pipe, for stability tests: it
// holds a comp as JSON, answers ae.readComp (paged, or by layer ids),
// ae.compState (fingerprints) and ae.applyEdits (setValue only), and can go
// silent, disappear or be restarted. It is not After Effects and proves
// nothing about it.

#include "AeCompReader.h"
#include "PipeServer.h"
#include "Protocol.h"

#include <QtCore/QCoreApplication>
#include <QtCore/QJsonArray>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtCore/QSet>

#include <atomic>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <thread>

namespace spatialae::testing {

class StandInBridge
{
public:
    // What happens to requests that need the "main thread".
    enum class Host {
        Answers,
        Silent,           // taken and never answered: a hung After Effects
        AppliesThenQuits, // the next ae.applyEdits is applied but never answered
    };
    static constexpr int kPageLayers = 100;

    StandInBridge(std::wstring pipeName, const QJsonObject &comp) : m_pipeName(std::move(pipeName))
    {
        m_comp = comp.value(QStringLiteral("comp")).toObject();
        m_layers = comp.value(QStringLiteral("layers")).toArray();
        start();
    }
    ~StandInBridge() { quit(); }

    // After Effects starting and closing.
    void start()
    {
        ipc::win::PipeServerConfig c;
        c.pipeName = m_pipeName;
        ipc::Json server(ipc::Json::Object{});
        server.set("name", ipc::kServerName);
        server.set("version", "test");
        server.set("pid", static_cast<std::int64_t>(QCoreApplication::applicationPid()));
        c.session.serverInfo = server;
        ipc::Json host(ipc::Json::Object{});
        host.set("application", "Stand-in");
        host.set("version", "1.0");
        c.session.hostInfo = host;
        c.session.applicationMethods = {std::string(ipc::method::kReadComp), std::string(ipc::method::kCompState),
                                        std::string(ipc::method::kApplyEdits)};
        c.wakeHost = [this] {
            { std::lock_guard lock(m_wakeMutex); m_woken = true; }
            m_wake.notify_one();
        };
        m_quit = false;
        m_server = std::make_unique<ipc::win::PipeServer>(c);
        m_thread = std::thread([this] { run(); });
        std::string error;
        // The previous instance's pipe can take a moment to disappear.
        for (int i = 0; !m_server->start(error); ++i) {
            if (i == 50)
                qFatal("stand-in Bridge: %s", error.c_str());
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
        }
    }
    void quit()
    {
        if (!m_server)
            return;
        { std::lock_guard lock(m_wakeMutex); m_quit = true; }
        m_wake.notify_one();
        m_thread.join();
        m_server->stop("After Effects is closing");
        m_server.reset();
    }

    void setHost(Host h) { m_host = h; }
    [[nodiscard]] int taken() const { return m_taken; }
    [[nodiscard]] int partialReads() const { return m_partialReads; }
    [[nodiscard]] int fullPages() const { return m_fullPages; }
    [[nodiscard]] int transactions() const { return m_transactions; }

    // The user changing something in After Effects.
    void setValue(qint64 layerId, const QString &property, const QJsonValue &value)
    {
        std::lock_guard lock(m_data);
        change(layerId, property, value);
    }
    QJsonValue value(qint64 layerId, const QString &property)
    {
        std::lock_guard lock(m_data);
        for (const QJsonValue &l : std::as_const(m_layers))
            if (l[QStringLiteral("id")].toInteger() == layerId)
                return l[QStringLiteral("transform")][property][QStringLiteral("value")];
        return {};
    }

private:
    void change(qint64 layerId, const QString &property, const QJsonValue &value)
    {
        for (qsizetype i = 0; i < m_layers.size(); ++i) {
            QJsonObject l = m_layers[i].toObject();
            if (l.value(QStringLiteral("id")).toInteger() != layerId)
                continue;
            QJsonObject t = l.value(QStringLiteral("transform")).toObject();
            QJsonObject p = t.value(property).toObject();
            p.insert(QStringLiteral("value"), value);
            t.insert(property, p);
            l.insert(QStringLiteral("transform"), t);
            l.insert(QStringLiteral("fp"), QStringLiteral("%1:%2").arg(layerId).arg(++m_version));
            m_layers.replace(i, l);
        }
    }
    static ipc::Json toIpc(const QJsonObject &o)
    {
        return ipc::parseJson(QJsonDocument(o).toJson(QJsonDocument::Compact).toStdString()).value.value();
    }

    void answer(const ipc::win::HostRequest &r)
    {
        std::lock_guard lock(m_data);
        const QJsonObject params = ae::toQJsonValue(r.params).toObject();
        if (r.method == ipc::method::kCompState) {
            QJsonArray layers;
            for (const QJsonValue &l : std::as_const(m_layers))
                layers << QJsonObject{{QStringLiteral("id"), l[QStringLiteral("id")]}, {QStringLiteral("fp"), l[QStringLiteral("fp")]}};
            const QJsonObject comp{{QStringLiteral("id"), m_comp.value(QStringLiteral("id"))},
                                   {QStringLiteral("name"), m_comp.value(QStringLiteral("name"))},
                                   {QStringLiteral("fp"), m_comp.value(QStringLiteral("fp"))},
                                   {QStringLiteral("layerCount"), layers.size()}};
            m_server->respond(r, toIpc({{QStringLiteral("project"), m_comp.value(QStringLiteral("project"))},
                                        {QStringLiteral("activeCompId"), m_comp.value(QStringLiteral("id"))},
                                        {QStringLiteral("comp"), comp},
                                        {QStringLiteral("layers"), layers},
                                        {QStringLiteral("readMs"), 0.5}}));
        } else if (r.method == ipc::method::kReadComp && params.contains(QStringLiteral("layerIds"))) {
            ++m_partialReads;
            QSet<qint64> ids;
            for (const QJsonValue &id : params.value(QStringLiteral("layerIds")).toArray())
                ids.insert(id.toInteger());
            QJsonArray layers;
            for (const QJsonValue &l : std::as_const(m_layers))
                if (ids.contains(l[QStringLiteral("id")].toInteger()))
                    layers << l;
            m_server->respond(r, toIpc({{QStringLiteral("comp"), m_comp}, {QStringLiteral("layers"), layers},
                                        {QStringLiteral("missingIds"), QJsonArray{}},
                                        {QStringLiteral("nextIndex"), QJsonValue::Null}, {QStringLiteral("readMs"), 0.5}}));
        } else if (r.method == ipc::method::kReadComp) {
            ++m_fullPages;
            const qsizetype start = params.value(QStringLiteral("startIndex")).toInt();
            QJsonArray layers;
            for (qsizetype i = start; i < std::min(start + kPageLayers, m_layers.size()); ++i)
                layers << m_layers[i];
            const qsizetype next = start + layers.size();
            m_server->respond(r, toIpc({{QStringLiteral("comp"), m_comp}, {QStringLiteral("layers"), layers},
                                        {QStringLiteral("startIndex"), start},
                                        {QStringLiteral("nextIndex"), next < m_layers.size() ? QJsonValue(next) : QJsonValue()},
                                        {QStringLiteral("readMs"), 0.5}}));
        } else {
            ++m_transactions;
            int applied = 0;
            for (const QJsonValue &op : params.value(QStringLiteral("ops")).toArray()) {
                if (op[QStringLiteral("op")].toString() != QLatin1String("setValue"))
                    return m_server->respondError(r, ipc::ErrorCode::InvalidParams, "the stand-in only does setValue");
                change(op[QStringLiteral("layerId")].toInteger(), op[QStringLiteral("property")].toString(), op[QStringLiteral("value")]);
                ++applied;
            }
            if (m_host == Host::AppliesThenQuits)
                return; // After Effects went away before it could answer
            m_server->respond(r, toIpc({{QStringLiteral("applied"), applied}, {QStringLiteral("verified"), true},
                                        {QStringLiteral("writeMs"), 0.5}, {QStringLiteral("created"), QJsonArray{}}}));
        }
    }

    void run()
    {
        std::unique_lock lock(m_wakeMutex);
        while (!m_quit) {
            m_wake.wait_for(lock, std::chrono::milliseconds(50), [this] { return m_woken || m_quit; });
            m_woken = false;
            if (m_quit)
                return;
            lock.unlock();
            for (const ipc::win::HostRequest &r : m_server->takeHostRequests()) {
                ++m_taken;
                if (m_host != Host::Silent)
                    answer(r);
            }
            lock.lock();
        }
    }

    std::wstring m_pipeName;
    std::mutex m_data; // guards the comp
    QJsonObject m_comp;
    QJsonArray m_layers;
    int m_version = 0;
    std::atomic<Host> m_host{Host::Answers};
    std::atomic<int> m_taken{0}, m_partialReads{0}, m_fullPages{0}, m_transactions{0};
    std::unique_ptr<ipc::win::PipeServer> m_server;
    std::thread m_thread;
    std::mutex m_wakeMutex;
    std::condition_variable m_wake;
    bool m_woken = false, m_quit = false;
};

} // namespace spatialae::testing

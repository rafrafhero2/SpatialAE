#include "AeCompReader.h"

#include "AeLink.h"
#include "AeRouter.h"
#include "Json.h"
#include "Protocol.h"

#include <QtCore/QLoggingCategory>

namespace spatialae::ae {

QJsonValue toQJsonValue(const ipc::Json &value)
{
    switch (value.type()) {
    case ipc::Json::Type::Null: return QJsonValue(QJsonValue::Null);
    case ipc::Json::Type::Bool: return value.asBool();
    case ipc::Json::Type::Number: return value.asNumber();
    case ipc::Json::Type::String: return QString::fromStdString(value.asString());
    case ipc::Json::Type::Array: {
        QJsonArray a;
        for (const ipc::Json &e : value.asArray())
            a.append(toQJsonValue(e));
        return a;
    }
    case ipc::Json::Type::Object: {
        QJsonObject o;
        for (const auto &[key, member] : value.asObject())
            o.insert(QString::fromStdString(key), toQJsonValue(member));
        return o;
    }
    }
    return {};
}

AeCompReader::AeCompReader(AeRouter *router, QObject *parent) : QObject(parent), m_router(router) {}

void AeCompReader::read(qint64 compId)
{
    cancel();
    m_busy = true;
    m_requestedComp = compId;
    m_compId = 0;
    m_attempt = 1;
    m_clock.start();
    restart({});
}

void AeCompReader::cancel()
{
    ++m_generation; // responses for older generations are ignored
    m_busy = false;
}

void AeCompReader::restart(const QString &why)
{
    if (!why.isEmpty()) {
        if (++m_attempt > kMaxAttempts) {
            fail(QStringLiteral("inconsistent"),
                 QStringLiteral("the composition kept changing while it was read (%1); try again").arg(why));
            return;
        }
        qCInfo(lcAeLink, "comp read restarts (attempt %d): %s", m_attempt, qUtf8Printable(why));
    }
    m_comp = {};
    m_layers = {};
    m_pages = 0;
    m_readMs = 0.0;
    requestPage(0);
}

void AeCompReader::requestPage(int startIndex)
{
    if (!m_router || !m_router->canRequest(QString::fromLatin1(ipc::method::kReadComp.data()))) {
        fail(QStringLiteral("disconnected"), QStringLiteral("not connected to After Effects"));
        return;
    }
    ipc::Json params(ipc::Json::Object{});
    // The first page of the first attempt may follow the active comp; the
    // rest stay on the comp that page returned.
    const qint64 comp = m_compId != 0 ? m_compId : m_requestedComp;
    if (comp != 0)
        params.set("compId", static_cast<std::int64_t>(comp));
    params.set("startIndex", startIndex);
    const quint64 generation = m_generation;
    m_router->request(
        QString::fromLatin1(ipc::method::kReadComp.data()), std::move(params), this,
        [this, generation](const ipc::Message &response, qint64) { onPage(generation, response); }, kPageTimeoutMs);
}

void AeCompReader::onPage(quint64 generation, const ipc::Message &response)
{
    if (generation != m_generation || !m_busy)
        return;
    if (response.isError()) {
        fail(QString::fromLatin1(ipc::errorCodeName(*response.errorCode)),
             QString::fromStdString(response.errorMessage));
        return;
    }
    const QJsonValue result = toQJsonValue(response.result);
    const QJsonObject page = result.toObject();
    const QJsonObject comp = page.value(QStringLiteral("comp")).toObject();
    const QJsonValue layers = page.value(QStringLiteral("layers"));
    const qint64 compId = static_cast<qint64>(comp.value(QStringLiteral("id")).toDouble());
    const int layerCount = comp.value(QStringLiteral("layerCount")).toInt(-1);
    const int startIndex = page.value(QStringLiteral("startIndex")).toInt(-1);
    if (compId <= 0 || layerCount < 0 || !layers.isArray() || startIndex != m_layers.size()) {
        fail(QStringLiteral("invalid_message"), QStringLiteral("After Effects sent a comp page SpatialAe cannot use"));
        return;
    }
    if (m_pages == 0) {
        m_comp = comp;
        m_compId = compId;
    } else if (compId != m_compId) {
        fail(QStringLiteral("invalid_message"), QStringLiteral("After Effects answered for another composition"));
        return;
    } else if (layerCount != m_comp.value(QStringLiteral("layerCount")).toInt()) {
        restart(QStringLiteral("its layer count changed from %1 to %2")
                    .arg(m_comp.value(QStringLiteral("layerCount")).toInt())
                    .arg(layerCount));
        return;
    }
    ++m_pages;
    m_readMs += page.value(QStringLiteral("readMs")).toDouble();
    for (const QJsonValue &layer : layers.toArray())
        m_layers.append(layer);

    const QJsonValue next = page.value(QStringLiteral("nextIndex"));
    if (next.isNull() || next.isUndefined()) {
        m_busy = false;
        QJsonObject data{{QStringLiteral("comp"), m_comp},
                         {QStringLiteral("layers"), m_layers},
                         {QStringLiteral("pages"), m_pages},
                         {QStringLiteral("readMs"), m_readMs},
                         {QStringLiteral("elapsedMs"), static_cast<double>(m_clock.elapsed())}};
        m_comp = {};
        m_layers = {};
        emit finished(data);
        return;
    }
    if (!next.isDouble() || next.toInt() != m_layers.size() || m_pages >= kMaxPages) {
        fail(QStringLiteral("invalid_message"), QStringLiteral("After Effects sent an unusable next page index"));
        return;
    }
    requestPage(next.toInt());
}

void AeCompReader::fail(const QString &code, const QString &message)
{
    m_busy = false;
    ++m_generation;
    m_comp = {};
    m_layers = {};
    qCWarning(lcAeLink, "comp read failed (%s): %s", qUtf8Printable(code), qUtf8Printable(message));
    emit failed(code, message);
}

} // namespace spatialae::ae

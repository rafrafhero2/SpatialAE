#include "AeCompWriter.h"

#include "AeCompReader.h"
#include "AeLink.h"
#include "AeRouter.h"
#include "Json.h"
#include "Protocol.h"

#include <QtCore/QJsonArray>
#include <QtCore/QLoggingCategory>

namespace spatialae::ae {

ipc::Json fromQJsonValue(const QJsonValue &value)
{
    switch (value.type()) {
    case QJsonValue::Bool: return ipc::Json(value.toBool());
    case QJsonValue::Double: return ipc::Json(value.toDouble());
    case QJsonValue::String: return ipc::Json(value.toString().toStdString());
    case QJsonValue::Array: {
        ipc::Json::Array a;
        for (const QJsonValue &e : value.toArray())
            a.push_back(fromQJsonValue(e));
        return ipc::Json(std::move(a));
    }
    case QJsonValue::Object: {
        ipc::Json::Object o;
        const QJsonObject obj = value.toObject();
        for (auto it = obj.begin(); it != obj.end(); ++it)
            o.emplace(it.key().toStdString(), fromQJsonValue(it.value()));
        return ipc::Json(std::move(o));
    }
    default: return ipc::Json();
    }
}

AeCompWriter::AeCompWriter(AeRouter *router, QObject *parent) : QObject(parent), m_router(router) {}

bool AeCompWriter::apply(const QJsonObject &params)
{
    if (m_busy || !m_router || !m_router->canRequest(QString::fromLatin1(ipc::method::kApplyEdits)))
        return false;
    m_busy = true;
    const quint64 generation = ++m_generation;
    qCInfo(lcAeLink, "sending ae.applyEdits: %d ops, \"%s\"",
           static_cast<int>(params.value(QStringLiteral("ops")).toArray().size()),
           qUtf8Printable(params.value(QStringLiteral("label")).toString()));
    m_router->request(
        QString::fromLatin1(ipc::method::kApplyEdits), fromQJsonValue(params), this,
        [this, generation](const ipc::Message &response, qint64) { onResponse(generation, response); }, kTimeoutMs);
    return true;
}

void AeCompWriter::onResponse(quint64 generation, const ipc::Message &response)
{
    if (generation != m_generation || !m_busy)
        return;
    m_busy = false;
    if (response.isError()) {
        const QString code = QString::fromLatin1(ipc::errorCodeName(*response.errorCode));
        const QString message = QString::fromStdString(response.errorMessage);
        qCWarning(lcAeLink, "ae.applyEdits failed (%s): %s", qUtf8Printable(code), qUtf8Printable(message));
        emit failed(code, message);
        return;
    }
    const QJsonObject result = toQJsonValue(response.result).toObject();
    qCInfo(lcAeLink, "ae.applyEdits: %d applied, Bridge read-back %s, %.1f ms in After Effects",
           result.value(QStringLiteral("applied")).toInt(),
           result.value(QStringLiteral("verified")).toBool() ? "matches" : "DIFFERS",
           result.value(QStringLiteral("writeMs")).toDouble());
    emit finished(result);
}

} // namespace spatialae::ae

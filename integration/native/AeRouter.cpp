#include "AeRouter.h"

#include <QtCore/QTimer>

namespace spatialae::ae {

AeRouter::AeRouter(AeLink *native, AeLink *cep, QObject *parent) : QObject(parent), m_native(native), m_cep(cep)
{
    for (AeLink *link : {native, cep})
        if (link)
            connect(link, &AeLink::stateChanged, this, &AeRouter::onLinkChanged);
    onLinkChanged();
}

AeLink *AeRouter::linkFor(const QString &method) const
{
    // Fingerprints are comparable only with reads from the same adapter:
    // change detection goes to the adapter that answers reads, or nowhere.
    if (method == QLatin1String(ipc::method::kCompState.data())) {
        AeLink *reads = linkFor(QString::fromLatin1(ipc::method::kReadComp.data()));
        return reads && reads->supports(method) ? reads : nullptr;
    }
    if (m_native && m_native->supports(method))
        return m_native.data();
    if (m_cep && m_cep->supports(method))
        return m_cep.data();
    return nullptr;
}

void AeRouter::request(const QString &method, ipc::Json params, QObject *context, AeLink::ResponseHandler handler,
                       int timeoutMs)
{
    if (AeLink *link = linkFor(method)) {
        link->request(method, std::move(params), context, std::move(handler), timeoutMs);
        return;
    }
    // Same contract as AeLink: the handler never runs inside this call.
    QPointer<QObject> guard(context);
    const bool hasContext = context != nullptr;
    QTimer::singleShot(0, this, [guard, hasContext, method, handler = std::move(handler)] {
        if (hasContext && !guard)
            return;
        handler(ipc::Message::error(0, 0, ipc::ErrorCode::Disconnected,
                                    "no After Effects adapter answers " + method.toStdString()),
                0);
    });
}

QString AeRouter::readSource() const
{
    const QString read = QString::fromLatin1(ipc::method::kReadComp.data());
    if (m_native && m_native->supports(read))
        return QStringLiteral("native");
    if (m_cep && m_cep->supports(read))
        return QStringLiteral("cep");
    return {};
}

void AeRouter::onLinkChanged()
{
    const QString source = readSource();
    const AeLink *link = source == QLatin1String("native") ? m_native.data()
                         : source == QLatin1String("cep")  ? m_cep.data()
                                                           : nullptr;
    const QString key = source + QLatin1Char(':') + QString::number(link ? link->connectionCount() : 0);
    if (key != m_epochKey) {
        m_epochKey = key;
        ++m_epoch;
    }
    emit changed();
}

} // namespace spatialae::ae

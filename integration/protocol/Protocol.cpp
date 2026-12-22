#include "Protocol.h"

#include <array>
#include <utility>

namespace spatialae::ipc {

namespace {

constexpr std::array<std::pair<ErrorCode, std::string_view>, 17> kErrorNames{{
    {ErrorCode::InvalidFrame, "invalid_frame"},
    {ErrorCode::InvalidJson, "invalid_json"},
    {ErrorCode::InvalidMessage, "invalid_message"},
    {ErrorCode::UnsupportedVersion, "unsupported_version"},
    {ErrorCode::HandshakeRequired, "handshake_required"},
    {ErrorCode::AlreadyConnected, "already_connected"},
    {ErrorCode::IdentityRejected, "identity_rejected"},
    {ErrorCode::UnknownMethod, "unknown_method"},
    {ErrorCode::InvalidParams, "invalid_params"},
    {ErrorCode::HostBusy, "host_busy"},
    {ErrorCode::HostError, "host_error"},
    {ErrorCode::NotFound, "not_found"},
    {ErrorCode::Conflict, "conflict"},
    {ErrorCode::Rejected, "rejected"},
    {ErrorCode::ShuttingDown, "shutting_down"},
    {ErrorCode::Timeout, "timeout"},
    {ErrorCode::Disconnected, "disconnected"},
}};

DecodeResult failure(ErrorCode code, std::string message, std::int64_t requestId = 0)
{
    DecodeResult r;
    r.errorCode = code;
    r.error = std::move(message);
    r.requestId = requestId;
    return r;
}

} // namespace

std::string_view errorCodeName(ErrorCode code)
{
    for (const auto &[c, name] : kErrorNames) {
        if (c == code)
            return name;
    }
    return "unknown";
}

std::optional<ErrorCode> errorCodeFromName(std::string_view name)
{
    for (const auto &[c, n] : kErrorNames) {
        if (n == name)
            return c;
    }
    return std::nullopt;
}

std::string_view messageKindName(MessageKind kind)
{
    switch (kind) {
    case MessageKind::Request: return "request";
    case MessageKind::Response: return "response";
    case MessageKind::Event: return "event";
    }
    return "request";
}

bool isValidMethodName(std::string_view name)
{
    if (name.empty() || name.size() > kMaxMethodLength)
        return false;
    for (const char c : name) {
        const bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '.' ||
                        c == '_' || c == '-';
        if (!ok)
            return false;
    }
    return true;
}

Message Message::request(std::int64_t id, std::string_view method, Json params)
{
    Message m;
    m.kind = MessageKind::Request;
    m.id = id;
    m.method = std::string(method);
    m.params = std::move(params);
    return m;
}

Message Message::event(std::int64_t id, std::string_view method, Json params)
{
    Message m = request(id, method, std::move(params));
    m.kind = MessageKind::Event;
    return m;
}

Message Message::response(std::int64_t id, std::int64_t replyTo, Json result)
{
    Message m;
    m.kind = MessageKind::Response;
    m.id = id;
    m.replyTo = replyTo;
    m.result = std::move(result);
    return m;
}

Message Message::error(std::int64_t id, std::int64_t replyTo, ErrorCode code, std::string message)
{
    Message m;
    m.kind = MessageKind::Response;
    m.id = id;
    m.replyTo = replyTo;
    m.errorCode = code;
    m.errorMessage = std::move(message);
    return m;
}

Json Message::toJson() const
{
    Json j(Json::Object{});
    j.set("v", version);
    j.set("kind", std::string(messageKindName(kind)));
    j.set("id", id);
    if (kind == MessageKind::Response) {
        j.set("replyTo", replyTo);
        if (errorCode) {
            Json e(Json::Object{});
            e.set("code", std::string(errorCodeName(*errorCode)));
            e.set("message", errorMessage);
            j.set("error", e);
        } else {
            j.set("result", result.isObject() ? result : Json(Json::Object{}));
        }
    } else {
        j.set("method", method);
        j.set("params", params.isObject() ? params : Json(Json::Object{}));
    }
    return j;
}

DecodeResult decodeMessage(std::string_view payload)
{
    JsonParseLimits limits;
    limits.maxDepth = kMaxJsonDepth;
    limits.maxStringBytes = kMaxFrameBytes;
    limits.maxElements = kMaxJsonValues;
    JsonParseResult parsed = parseJson(payload, limits);
    if (!parsed.value)
        return failure(ErrorCode::InvalidJson, "invalid JSON: " + parsed.error);
    const Json &j = *parsed.value;
    if (!j.isObject())
        return failure(ErrorCode::InvalidMessage, "a message must be a JSON object");

    // Read the id first so a malformed request can still get an error reply.
    const auto id = j["id"].asInteger(1, kMaxId);
    const std::int64_t replyId = id.value_or(0);

    const auto version = j["v"].asInteger(0, 1000000);
    if (!version)
        return failure(ErrorCode::InvalidMessage, "\"v\" must be a non-negative integer", replyId);
    if (*version < kMinProtocolVersion || *version > kProtocolVersion) {
        return failure(ErrorCode::UnsupportedVersion,
                       "protocol version " + std::to_string(*version) + " is not supported (this side speaks " +
                           std::to_string(kMinProtocolVersion) + "-" + std::to_string(kProtocolVersion) + ")",
                       replyId);
    }
    if (!id)
        return failure(ErrorCode::InvalidMessage, "\"id\" must be an integer in 1..2^53-1");

    Message m;
    m.version = static_cast<int>(*version);
    m.id = *id;
    const std::string &kind = j["kind"].asString();
    if (kind == "request" || kind == "event") {
        m.kind = kind == "request" ? MessageKind::Request : MessageKind::Event;
        const Json &method = j["method"];
        if (!method.isString() || !isValidMethodName(method.asString()))
            return failure(ErrorCode::InvalidMessage, "\"method\" must be 1-64 characters of [A-Za-z0-9._-]", replyId);
        m.method = method.asString();
        const Json &params = j["params"];
        if (params.isNull()) {
            m.params = Json(Json::Object{});
        } else if (!params.isObject()) {
            return failure(ErrorCode::InvalidMessage, "\"params\" must be an object", replyId);
        } else {
            m.params = params;
        }
    } else if (kind == "response") {
        m.kind = MessageKind::Response;
        const auto replyTo = j["replyTo"].asInteger(1, kMaxId);
        if (!replyTo)
            return failure(ErrorCode::InvalidMessage, "\"replyTo\" must be an integer in 1..2^53-1");
        m.replyTo = *replyTo;
        const bool hasResult = j.contains("result");
        const bool hasError = j.contains("error");
        if (hasResult == hasError)
            return failure(ErrorCode::InvalidMessage, "a response has exactly one of \"result\" and \"error\"");
        if (hasResult) {
            if (!j["result"].isObject())
                return failure(ErrorCode::InvalidMessage, "\"result\" must be an object");
            m.result = j["result"];
        } else {
            const Json &e = j["error"];
            const auto code = errorCodeFromName(e["code"].asString());
            if (!e.isObject() || !code || !e["message"].isString())
                return failure(ErrorCode::InvalidMessage, "\"error\" must be {\"code\": known code, \"message\": string}");
            m.errorCode = code;
            m.errorMessage = e["message"].asString();
        }
    } else {
        return failure(ErrorCode::InvalidMessage, "\"kind\" must be request, response or event", replyId);
    }
    DecodeResult r;
    r.message = std::move(m);
    return r;
}

std::string encodeFrame(const Message &message)
{
    const std::string body = message.toJson().dump();
    const auto n = static_cast<std::uint32_t>(body.size());
    std::string frame;
    frame.reserve(4 + body.size());
    frame += static_cast<char>(n & 0xFF);
    frame += static_cast<char>((n >> 8) & 0xFF);
    frame += static_cast<char>((n >> 16) & 0xFF);
    frame += static_cast<char>((n >> 24) & 0xFF);
    frame += body;
    return frame;
}

void FrameDecoder::append(const char *data, std::size_t size)
{
    if (m_failed)
        return;
    if (m_offset > 0 && m_offset == m_buffer.size()) {
        m_buffer.clear();
        m_offset = 0;
    }
    m_buffer.append(data, size);
}

std::optional<std::string> FrameDecoder::next()
{
    if (m_failed || buffered() < 4)
        return std::nullopt;
    const auto *p = reinterpret_cast<const unsigned char *>(m_buffer.data() + m_offset);
    const std::uint32_t n = static_cast<std::uint32_t>(p[0]) | (static_cast<std::uint32_t>(p[1]) << 8) |
                            (static_cast<std::uint32_t>(p[2]) << 16) | (static_cast<std::uint32_t>(p[3]) << 24);
    if (n == 0 || n > kMaxFrameBytes) {
        m_failed = true;
        return std::nullopt;
    }
    if (buffered() < 4 + static_cast<std::size_t>(n))
        return std::nullopt;
    std::string payload = m_buffer.substr(m_offset + 4, n);
    m_offset += 4 + static_cast<std::size_t>(n);
    if (m_offset > 64 * 1024 && m_offset * 2 > m_buffer.size()) {
        m_buffer.erase(0, m_offset);
        m_offset = 0;
    }
    return payload;
}

} // namespace spatialae::ipc

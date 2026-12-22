#pragma once

// SpatialAe <-> After Effects protocol, version 1. See docs/ipc-protocol.md.
//
// Standard C++ only: shared by the SpatialAe application and the AEGP plug-in.
//
// Wire format: each message is one frame, a 4-byte little-endian length
// followed by that many bytes of UTF-8 JSON (one object). Every message has
//   "v"     protocol version (integer),
//   "kind"  "request" | "response" | "event",
//   "id"    sender-unique positive integer (per connection, increasing).
// Requests and events have "method" and an object "params". Responses have
// "replyTo" (the request's id) and either an object "result" or an "error"
// object {"code", "message"}.

#include "Json.h"

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace spatialae::ipc {

inline constexpr std::string_view kProtocolName = "spatialae-ae";
inline constexpr int kProtocolVersion = 1;    // the version this build speaks
inline constexpr int kMinProtocolVersion = 1; // oldest version it accepts

// Names exchanged in the handshake; each side checks the other's.
inline constexpr char kClientName[] = "SpatialAe";
inline constexpr char kServerName[] = "SpatialAe AEGP Bridge";
inline constexpr char kCepServerName[] = "SpatialAe CEP Panel"; // the fallback adapter (integration/cep)

inline constexpr std::uint32_t kMaxFrameBytes = 1024 * 1024;
inline constexpr std::int64_t kMaxId = (std::int64_t{1} << 53) - 1; // exact in JSON
inline constexpr std::size_t kMaxMethodLength = 64;
// JSON limits inside one frame. Strings may use the whole frame; the value
// count bounds memory use (a 1 MiB frame of tiny values would otherwise
// expand to tens of MiB).
inline constexpr std::size_t kMaxJsonDepth = 32;
inline constexpr std::size_t kMaxJsonValues = 250000;

// Timing (milliseconds). The server announces its values in the handshake.
inline constexpr std::int64_t kHeartbeatIntervalMs = 2000; // client ping period
inline constexpr std::int64_t kClientSilenceTimeoutMs = 6000;  // server considered gone
inline constexpr std::int64_t kServerSilenceTimeoutMs = 8000;  // client considered gone
inline constexpr std::int64_t kHandshakeTimeoutMs = 3000;      // hello must arrive by then
inline constexpr std::int64_t kDefaultRequestTimeoutMs = 5000;
inline constexpr std::int64_t kHostDispatchTimeoutMs = 4000; // wait for AE's main thread
inline constexpr std::int64_t kWriteTimeoutMs = 2000;

// Methods.
namespace method {
inline constexpr std::string_view kHello = "hello";       // request, client -> server, first message
inline constexpr std::string_view kPing = "ping";         // request, heartbeat
inline constexpr std::string_view kEcho = "test.echo";    // request, returns params unchanged
inline constexpr std::string_view kHostEcho = "test.hostEcho";   // request, answered on AE's main thread
inline constexpr std::string_view kProjectInfo = "ae.getProjectInfo"; // request, AE main thread
inline constexpr std::string_view kReadComp = "ae.readComp";  // request, AE main thread, paged
inline constexpr std::string_view kApplyEdits = "ae.applyEdits"; // request, AE main thread, one undo group
inline constexpr std::string_view kCompState = "ae.compState"; // request, AE main thread: fingerprints only
inline constexpr std::string_view kRenderLayerFrame = "ae.renderLayerFrame"; // request, AE main thread: one layer to a PNG
inline constexpr std::string_view kActiveCamera = "ae.getActiveCamera"; // request: CEP panel only (no AEGP API)
inline constexpr std::string_view kGoodbye = "goodbye";   // event, either side, before closing
} // namespace method

enum class ErrorCode {
    InvalidFrame,       // length prefix out of range
    InvalidJson,        // frame is not one JSON object
    InvalidMessage,     // JSON does not follow the message schema
    UnsupportedVersion, // "v" or the hello version range has no common version
    HandshakeRequired,  // request before a successful hello
    AlreadyConnected,   // second hello
    IdentityRejected,   // peer is not an accepted application
    UnknownMethod,
    InvalidParams,
    HostBusy,      // After Effects' main thread did not reach the request in time (render, long script)
    HostError,     // an After Effects API call failed
    NotFound,      // the requested item (composition, layer) does not exist
    Conflict,      // After Effects changed since the client read it; nothing was written
    Rejected,      // the change is not allowed (locked layer, expression, ...); nothing was written
    ShuttingDown,  // the server is closing
    Timeout,       // local: no response in time (never sent on the wire)
    Disconnected,  // local: connection lost before the response (never sent)
};

std::string_view errorCodeName(ErrorCode code);
std::optional<ErrorCode> errorCodeFromName(std::string_view name);

enum class MessageKind { Request, Response, Event };
std::string_view messageKindName(MessageKind kind);

struct Message
{
    int version = kProtocolVersion;
    MessageKind kind = MessageKind::Request;
    std::int64_t id = 0;
    std::string method;        // request, event
    Json params;               // request, event (object)
    std::int64_t replyTo = 0;  // response
    Json result;               // response on success (object)
    std::optional<ErrorCode> errorCode; // response on failure
    std::string errorMessage;

    [[nodiscard]] bool isError() const { return errorCode.has_value(); }

    static Message request(std::int64_t id, std::string_view method, Json params = Json(Json::Object{}));
    static Message event(std::int64_t id, std::string_view method, Json params = Json(Json::Object{}));
    static Message response(std::int64_t id, std::int64_t replyTo, Json result = Json(Json::Object{}));
    static Message error(std::int64_t id, std::int64_t replyTo, ErrorCode code, std::string message);

    [[nodiscard]] Json toJson() const;
};

struct DecodeResult
{
    std::optional<Message> message;
    ErrorCode errorCode = ErrorCode::InvalidMessage; // when !message
    std::string error;
    std::int64_t requestId = 0; // id of a malformed request when it could be read (for the error reply)
};

// Validates a frame payload against the message schema.
DecodeResult decodeMessage(std::string_view payload);

// Returns the framed bytes (length prefix + JSON).
std::string encodeFrame(const Message &message);

// Splits a byte stream into frame payloads. A frame longer than
// kMaxFrameBytes or of length zero puts the decoder in a failed state: the
// stream cannot be resynchronized and the connection must be closed.
class FrameDecoder
{
public:
    void append(const char *data, std::size_t size);
    // Next complete payload, if any.
    std::optional<std::string> next();
    [[nodiscard]] bool failed() const { return m_failed; }
    [[nodiscard]] std::size_t buffered() const { return m_buffer.size() - m_offset; }

private:
    std::string m_buffer;
    std::size_t m_offset = 0;
    bool m_failed = false;
};

// Method names: 1-64 characters of [A-Za-z0-9._-].
bool isValidMethodName(std::string_view name);

} // namespace spatialae::ipc

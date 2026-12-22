#pragma once

// Windows named-pipe transport for the SpatialAe <-> After Effects protocol.
//
// Standard C++ and Win32 only (no Qt): used by the AEGP plug-in and, through
// spatialae::ae::AeLink, by the SpatialAe application. Code outside this folder
// talks to PipeServer / PipeClient and never sees a pipe handle.

#include "Protocol.h"
#include "Session.h"

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace spatialae::ipc::win {

// Executable names each side requires of the other.
inline constexpr wchar_t kClientImage[] = L"SpatialAe.exe";
inline constexpr wchar_t kServerImage[] = L"AfterFX.exe";
// After Effects runs CEP panels, and their Node.js, in this process.
inline constexpr wchar_t kCepImage[] = L"CEPHtmlEngine.exe";

// \\.\pipe\spatialae-ae-v1-s<id>, one per Windows logon session (pipe names are
// machine-wide, so two signed-in users must not share one).
std::wstring defaultPipeName();

// \\.\pipe\spatialae-cep-v1-<user>: the pipe SpatialAe creates for the CEP panel
// in After Effects (docs/ipc-protocol.md, "CEP fallback"). The panel's
// JavaScript cannot read the logon session id, so the name uses the user
// name: ASCII letters and digits lowercased, '.', '_' and '-' kept, every
// other UTF-16 unit replaced by '_'. The panel computes the same name.
std::wstring cepPipeName();
// The same rule, for tests.
std::wstring cepPipeNameFor(const std::wstring &userName);

// Creates a byte-mode, overlapped, single-instance pipe that only the
// current user can open, that remote clients cannot reach and that fails
// instead of joining a pipe someone else created. INVALID_HANDLE_VALUE
// (as nullptr) and `error` on failure.
void *createPrivatePipe(const std::wstring &name, std::string &error);

// The executable names of a process's ancestors, parent first, at most
// `depth` levels (stops at a process that has exited).
std::vector<std::wstring> ancestorImages(unsigned long pid, int depth);
// The Windows session of a process; -1 when it cannot be read.
long processSession(unsigned long pid);

// File name of a process's executable ("AfterFX.exe"), empty on failure.
std::wstring processImageName(unsigned long pid);
// The current process's executable file name.
std::wstring currentImageName();
// Case-insensitive match against a list. An empty list matches any name.
bool imageNameAllowed(const std::wstring &image, const std::vector<std::wstring> &allowed);

std::string toUtf8(const std::wstring &text);
std::wstring fromUtf8(const std::string &text);
// "message (code N)" for a Win32 error code.
std::string win32ErrorText(unsigned long code);

// Milliseconds from a monotonic clock.
std::int64_t monotonicMs();

// Thread-safe logging sink. May be empty.
using LogFunction = std::function<void(const std::string &line)>;

// Called by runConnection on its own thread.
class ConnectionHandler
{
public:
    virtual ~ConnectionHandler() = default;
    virtual SessionOutput onMessage(const Message &message, std::int64_t nowMs) = 0;
    virtual SessionOutput onDecodeError(const DecodeResult &error, std::int64_t nowMs) = 0;
    // Timers and queued work. Called after every wake-up and at least every
    // kPollIntervalMs.
    virtual SessionOutput onPoll(std::int64_t nowMs) = 0;
    // The stop event was signalled: return the goodbye to send.
    virtual SessionOutput onStop() = 0;
    // A request or event was not sent because its frame would exceed
    // kMaxFrameBytes. (Oversized responses are replaced by an error response.)
    virtual void onDropped(const Message &message, std::int64_t nowMs) = 0;
};

inline constexpr unsigned long kPollIntervalMs = 25;
inline constexpr unsigned long kPipeBufferBytes = 64 * 1024;

// Runs one connected pipe until either side closes it. Reads and writes are
// both overlapped, so a slow peer never stops this side from reading. Writes
// that make no progress for kWriteTimeoutMs close the connection.
// `pipe` must have been opened with FILE_FLAG_OVERLAPPED. `wakeEvent` (auto
// reset) makes the loop call onPoll at once. Returns the reason for closing.
std::string runConnection(void *pipe, void *stopEvent, void *wakeEvent, ConnectionHandler &handler);

// Reads and discards until the other side closes its end or timeoutMs
// passes. A server calls this before DisconnectNamedPipe, which would
// otherwise throw away a goodbye the client has not read yet.
void waitForPeerClose(void *pipe, unsigned long timeoutMs);

} // namespace spatialae::ipc::win

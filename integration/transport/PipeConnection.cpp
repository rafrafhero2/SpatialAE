#include "PipeConnection.h"

#include <chrono>
#include <deque>

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

namespace raf3d::ipc::win {

std::wstring defaultPipeName()
{
    DWORD session = 0;
    if (!ProcessIdToSessionId(GetCurrentProcessId(), &session))
        session = 0;
    return L"\\\\.\\pipe\\raf3d-ae-v1-s" + std::to_wstring(session);
}

std::wstring processImageName(unsigned long pid)
{
    HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!process)
        return {};
    wchar_t path[MAX_PATH * 2];
    DWORD size = static_cast<DWORD>(std::size(path));
    std::wstring result;
    if (QueryFullProcessImageNameW(process, 0, path, &size)) {
        result.assign(path, size);
        const auto slash = result.find_last_of(L"\\/");
        if (slash != std::wstring::npos)
            result.erase(0, slash + 1);
    }
    CloseHandle(process);
    return result;
}

std::wstring currentImageName()
{
    return processImageName(GetCurrentProcessId());
}

bool imageNameAllowed(const std::wstring &image, const std::vector<std::wstring> &allowed)
{
    if (allowed.empty())
        return true;
    for (const std::wstring &name : allowed) {
        if (name.size() == image.size() &&
            CompareStringOrdinal(name.c_str(), static_cast<int>(name.size()), image.c_str(),
                                 static_cast<int>(image.size()), TRUE) == CSTR_EQUAL)
            return true;
    }
    return false;
}

std::string toUtf8(const std::wstring &text)
{
    if (text.empty())
        return {};
    const int n = WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0, nullptr,
                                      nullptr);
    std::string out(static_cast<std::size_t>(n), '\0');
    WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), out.data(), n, nullptr, nullptr);
    return out;
}

std::wstring fromUtf8(const std::string &text)
{
    if (text.empty())
        return {};
    const int n = MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0);
    std::wstring out(static_cast<std::size_t>(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), out.data(), n);
    return out;
}

std::string win32ErrorText(unsigned long code)
{
    wchar_t *buffer = nullptr;
    const DWORD n = FormatMessageW(FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM |
                                       FORMAT_MESSAGE_IGNORE_INSERTS,
                                   nullptr, code, 0, reinterpret_cast<wchar_t *>(&buffer), 0, nullptr);
    std::wstring text = n && buffer ? std::wstring(buffer, n) : std::wstring(L"unknown error");
    if (buffer)
        LocalFree(buffer);
    while (!text.empty() && (text.back() == L'\n' || text.back() == L'\r' || text.back() == L' ' || text.back() == L'.'))
        text.pop_back();
    return toUtf8(text) + " (code " + std::to_string(code) + ")";
}

std::int64_t monotonicMs()
{
    // steady_clock is QueryPerformanceCounter on MSVC: sub-millisecond, unlike
    // GetTickCount64's ~15.6 ms steps (which made round trips read 0 or 16 ms).
    return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch())
        .count();
}

namespace {

class Event
{
public:
    Event() : m_handle(CreateEventW(nullptr, TRUE, FALSE, nullptr)) {}
    ~Event()
    {
        if (m_handle)
            CloseHandle(m_handle);
    }
    Event(const Event &) = delete;
    Event &operator=(const Event &) = delete;
    [[nodiscard]] HANDLE get() const { return m_handle; }

private:
    HANDLE m_handle;
};

} // namespace

std::string runConnection(void *pipeHandle, void *stopEvent, void *wakeEvent, ConnectionHandler &handler)
{
    const HANDLE pipe = pipeHandle;
    Event readEvent;
    Event writeEvent;
    if (!readEvent.get() || !writeEvent.get())
        return "could not create I/O events: " + win32ErrorText(GetLastError());

    OVERLAPPED readOv{};
    readOv.hEvent = readEvent.get();
    OVERLAPPED writeOv{};
    writeOv.hEvent = writeEvent.get();

    std::vector<char> readBuffer(kPipeBufferBytes);
    FrameDecoder decoder;
    std::deque<std::string> outgoing;
    std::string writing;
    bool readPending = false;
    bool writePending = false;
    std::int64_t writeStartedAt = 0;
    bool stopping = false;      // stop event seen: no more reads matter
    bool closeAfterFlush = false;
    std::int64_t flushDeadline = 0;
    std::string reason;

    // Queues a session's output. Returns false when the connection must end now.
    auto queue = [&](SessionOutput out, std::int64_t now) {
        for (const Message &m : out.send) {
            std::string frame = encodeFrame(m);
            if (frame.size() - 4 > kMaxFrameBytes) {
                // Never put an oversized frame on the wire: the peer would drop the
                // connection. Responses become an error the peer can act on.
                if (m.kind != MessageKind::Response) {
                    handler.onDropped(m, now);
                    continue;
                }
                frame = encodeFrame(Message::error(m.id, m.replyTo, ErrorCode::InvalidParams,
                                                   "response exceeds the 1 MiB frame limit"));
            }
            outgoing.push_back(std::move(frame));
        }
        if (out.close && !closeAfterFlush) {
            closeAfterFlush = true;
            flushDeadline = now + kWriteTimeoutMs;
            reason = out.closeReason;
        }
    };

    auto startWrite = [&](std::int64_t now) -> bool {
        if (writePending || outgoing.empty())
            return true;
        writing = std::move(outgoing.front());
        outgoing.pop_front();
        ResetEvent(writeEvent.get());
        if (!WriteFile(pipe, writing.data(), static_cast<DWORD>(writing.size()), nullptr, &writeOv) &&
            GetLastError() != ERROR_IO_PENDING) {
            reason = "write failed: " + win32ErrorText(GetLastError());
            return false;
        }
        writePending = true; // the event is set on synchronous completion too
        writeStartedAt = now;
        return true;
    };

    auto startRead = [&]() -> bool {
        if (readPending || stopping || closeAfterFlush)
            return true;
        ResetEvent(readEvent.get());
        if (!ReadFile(pipe, readBuffer.data(), static_cast<DWORD>(readBuffer.size()), nullptr, &readOv) &&
            GetLastError() != ERROR_IO_PENDING) {
            const DWORD err = GetLastError();
            reason = err == ERROR_BROKEN_PIPE || err == ERROR_PIPE_NOT_CONNECTED ? "the other side closed the pipe"
                                                                                  : "read failed: " + win32ErrorText(err);
            return false;
        }
        readPending = true;
        return true;
    };

    queue(handler.onPoll(monotonicMs()), monotonicMs()); // e.g. the client's hello

    for (;;) {
        std::int64_t now = monotonicMs();
        if (!startWrite(now) || !startRead())
            break;
        if (closeAfterFlush && !writePending && outgoing.empty())
            break; // everything was sent
        if (closeAfterFlush && now > flushDeadline) {
            reason += " (could not send the last messages in time)";
            break;
        }
        if (writePending && now - writeStartedAt > kWriteTimeoutMs) {
            reason = "the other side stopped reading (write made no progress for " + std::to_string(kWriteTimeoutMs) +
                     " ms)";
            break;
        }

        HANDLE handles[4];
        DWORD count = 0;
        const DWORD stopIndex = stopping ? MAXDWORD : count;
        if (!stopping)
            handles[count++] = stopEvent;
        handles[count++] = wakeEvent; // wake-up: falls through to onPoll below
        const DWORD readIndex = readPending ? count : MAXDWORD;
        if (readPending)
            handles[count++] = readEvent.get();
        const DWORD writeIndex = writePending ? count : MAXDWORD;
        if (writePending)
            handles[count++] = writeEvent.get();

        const DWORD r = WaitForMultipleObjects(count, handles, FALSE, kPollIntervalMs);
        now = monotonicMs();
        if (r == WAIT_FAILED) {
            reason = "wait failed: " + win32ErrorText(GetLastError());
            break;
        }
        const DWORD index = r - WAIT_OBJECT_0;

        if (index == stopIndex) {
            stopping = true;
            queue(handler.onStop(), now);
            continue;
        }

        if (index == writeIndex) {
            DWORD written = 0;
            const BOOL ok = GetOverlappedResult(pipe, &writeOv, &written, FALSE);
            writePending = false;
            if (!ok || written != writing.size()) {
                reason = ok ? "short write" : "write failed: " + win32ErrorText(GetLastError());
                break;
            }
            writing.clear();
            continue;
        }

        if (index == readIndex) {
            DWORD n = 0;
            const BOOL ok = GetOverlappedResult(pipe, &readOv, &n, FALSE);
            readPending = false;
            if (!ok) {
                const DWORD err = GetLastError();
                if (closeAfterFlush)
                    continue; // already closing; keep flushing
                reason = err == ERROR_BROKEN_PIPE || err == ERROR_PIPE_NOT_CONNECTED
                             ? "the other side closed the pipe"
                             : "read failed: " + win32ErrorText(err);
                break;
            }
            if (stopping || closeAfterFlush)
                continue;
            decoder.append(readBuffer.data(), n);
            while (!closeAfterFlush) {
                std::optional<std::string> payload = decoder.next();
                if (!payload)
                    break;
                DecodeResult decoded = decodeMessage(*payload);
                queue(decoded.message ? handler.onMessage(*decoded.message, now) : handler.onDecodeError(decoded, now),
                      now);
            }
            if (decoder.failed() && !closeAfterFlush) {
                DecodeResult bad;
                bad.errorCode = ErrorCode::InvalidFrame;
                bad.error = "frame length outside 1.." + std::to_string(kMaxFrameBytes);
                queue(handler.onDecodeError(bad, now), now);
                if (!closeAfterFlush) {
                    closeAfterFlush = true;
                    flushDeadline = now + kWriteTimeoutMs;
                    reason = "invalid frame";
                }
            }
        }

        // Wake-up, timeout or after I/O: timers and queued work.
        if (!stopping && !closeAfterFlush)
            queue(handler.onPoll(now), now);
    }

    // Cancel anything still outstanding and wait for the cancellation, so the
    // OVERLAPPED structures and buffers outlive the I/O that uses them.
    if (readPending || writePending) {
        CancelIoEx(pipe, nullptr);
        DWORD ignored = 0;
        if (readPending)
            GetOverlappedResult(pipe, &readOv, &ignored, TRUE);
        if (writePending)
            GetOverlappedResult(pipe, &writeOv, &ignored, TRUE);
    }
    if (reason.empty())
        reason = "connection closed";
    return reason;
}

void waitForPeerClose(void *pipeHandle, unsigned long timeoutMs)
{
    const HANDLE pipe = pipeHandle;
    Event done;
    if (!done.get())
        return;
    const std::int64_t deadline = monotonicMs() + timeoutMs;
    char sink[4096];
    for (;;) {
        OVERLAPPED ov{};
        ov.hEvent = done.get();
        ResetEvent(done.get());
        if (!ReadFile(pipe, sink, sizeof sink, nullptr, &ov) && GetLastError() != ERROR_IO_PENDING)
            return; // closed (broken pipe) or not connected
        const std::int64_t left = deadline - monotonicMs();
        DWORD n = 0;
        if (left <= 0 || WaitForSingleObject(done.get(), static_cast<DWORD>(left)) != WAIT_OBJECT_0) {
            CancelIoEx(pipe, &ov);
            GetOverlappedResult(pipe, &ov, &n, TRUE);
            return;
        }
        if (!GetOverlappedResult(pipe, &ov, &n, FALSE))
            return;
    }
}

} // namespace raf3d::ipc::win

#include "editor/collab/WebSocketClient.hpp"

#include <chrono>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <optional>
#include <utility>

#ifdef _WIN32
    #define WIN32_LEAN_AND_MEAN
    #ifndef NOMINMAX
        #define NOMINMAX
    #endif
    #include <windows.h>
    #include <winhttp.h>
#endif

namespace velvet {

#ifdef _WIN32

// WinHTTP reports results on its own threads. The callback only notes them down; Pump() reacts.
struct WebSocketClient::Impl {
    struct Signal {
        enum class Type { RequestSent, Answered, Received, Sent, CloseSent, Failed } type;
        DWORD bytes = 0;
        WINHTTP_WEB_SOCKET_BUFFER_TYPE buffer = WINHTTP_WEB_SOCKET_BINARY_MESSAGE_BUFFER_TYPE;
        DWORD error = 0;
    };

    std::mutex mutex; // Guards the next four
    std::condition_variable handlesClosed;
    int openHandles = 0;
    std::vector<Signal> signals;
    std::function<void()> wake;

    HINTERNET session = nullptr, connection = nullptr, request = nullptr, socket = nullptr;
    State state = State::Connecting;
    int httpStatus = 0;
    uint16_t closeCode = 0;
    std::string error;

    std::deque<Message> queue;
    size_t queuedBytes = 0;
    Message sending; // Must stay in memory until it was sent
    bool isSending = false, closing = false, closeStarted = false;
    uint16_t closeWith = 1000;
    std::vector<uint8_t> readBuffer = std::vector<uint8_t>(64 * 1024);
    Bytes partial;
    std::vector<Message> received;

    void Fail(const std::string& what, DWORD code) {
        if (state == State::Closed) return;
        state = State::Closed;
        error = what + " (Windows error " + std::to_string(code) + ")";
    }

    static void CALLBACK OnStatus(HINTERNET, DWORD_PTR context, DWORD status, LPVOID info, DWORD) {
        if (context == 0) return;
        auto* holder = reinterpret_cast<std::shared_ptr<Impl>*>(context);
        const std::shared_ptr<Impl> self = *holder;
        std::lock_guard lock(self->mutex);
        Signal s{};
        switch (status) {
            case WINHTTP_CALLBACK_STATUS_SENDREQUEST_COMPLETE: s.type = Signal::Type::RequestSent; break;
            case WINHTTP_CALLBACK_STATUS_HEADERS_AVAILABLE:    s.type = Signal::Type::Answered; break;
            case WINHTTP_CALLBACK_STATUS_READ_COMPLETE: {
                const auto* r = static_cast<const WINHTTP_WEB_SOCKET_STATUS*>(info);
                s.type = Signal::Type::Received;
                s.bytes = r->dwBytesTransferred;
                s.buffer = r->eBufferType;
                break;
            }
            case WINHTTP_CALLBACK_STATUS_WRITE_COMPLETE:    s.type = Signal::Type::Sent; break;
            case WINHTTP_CALLBACK_STATUS_SHUTDOWN_COMPLETE: s.type = Signal::Type::CloseSent; break;
            case WINHTTP_CALLBACK_STATUS_REQUEST_ERROR:
                s.type = Signal::Type::Failed;
                s.error = static_cast<const WINHTTP_ASYNC_RESULT*>(info)->dwError;
                break;
            case WINHTTP_CALLBACK_STATUS_HANDLE_CLOSING:
                if (--self->openHandles == 0) {
                    delete holder; // Nothing more can arrive
                    self->handlesClosed.notify_all();
                }
                return;
            default: return;
        }
        self->signals.push_back(s);
        if (self->wake) self->wake();
    }

    bool Watch(HINTERNET handle, std::shared_ptr<Impl>* holder) {
        DWORD_PTR context = reinterpret_cast<DWORD_PTR>(holder);
        if (!WinHttpSetOption(handle, WINHTTP_OPTION_CONTEXT_VALUE, &context, sizeof(context))) return false;
        { std::lock_guard lock(mutex); ++openHandles; }
        if (WinHttpSetStatusCallback(handle, &Impl::OnStatus, WINHTTP_CALLBACK_FLAG_ALL_COMPLETIONS | WINHTTP_CALLBACK_FLAG_HANDLES, 0) != WINHTTP_INVALID_STATUS_CALLBACK) return true;
        std::lock_guard lock(mutex);
        --openHandles;
        return false;
    }

    std::shared_ptr<Impl>* holder = nullptr; // Freed by the last callback

    void Start(const std::shared_ptr<Impl>& self, const std::string& url, const std::string& protocol) {
        std::string http = url;
        if (http.starts_with("wss://")) http.replace(0, 3, "https");
        else if (http.starts_with("ws://")) http.replace(0, 2, "http");
        const std::wstring wide(http.begin(), http.end()); // Always ASCII
        URL_COMPONENTS parts{};
        parts.dwStructSize = sizeof(parts);
        parts.dwHostNameLength = parts.dwUrlPathLength = parts.dwExtraInfoLength = static_cast<DWORD>(-1);
        if (!WinHttpCrackUrl(wide.c_str(), 0, 0, &parts)) return Fail("Bad server address", GetLastError());
        const std::wstring server(parts.lpszHostName, parts.dwHostNameLength);
        std::wstring path(parts.lpszUrlPath, parts.dwUrlPathLength);
        path.append(parts.lpszExtraInfo, parts.dwExtraInfoLength);

        session = WinHttpOpen(L"StudioVelvet", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, WINHTTP_FLAG_ASYNC);
        if (!session) return Fail("Could not start networking", GetLastError());
        WinHttpSetTimeouts(session, 10000, 10000, 15000, 15000);
        connection = WinHttpConnect(session, server.c_str(), parts.nPort, 0);
        if (!connection) return Fail("Could not connect", GetLastError());
        request = WinHttpOpenRequest(connection, L"GET", path.c_str(), nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES,
                                     parts.nScheme == INTERNET_SCHEME_HTTPS ? WINHTTP_FLAG_SECURE : 0);
        if (!request) return Fail("Could not connect", GetLastError());
        holder = new std::shared_ptr<Impl>(self);
        if (!Watch(request, holder)) {
            delete holder;
            holder = nullptr;
            return Fail("Could not connect", GetLastError());
        }
#pragma warning(suppress: 6387) // This option takes no value
        const std::wstring header = protocol.empty() ? std::wstring() : L"Sec-WebSocket-Protocol: " + std::wstring(protocol.begin(), protocol.end());
        if (!WinHttpSetOption(request, WINHTTP_OPTION_UPGRADE_TO_WEB_SOCKET, nullptr, 0) ||
            !WinHttpSendRequest(request, header.empty() ? WINHTTP_NO_ADDITIONAL_HEADERS : header.c_str(), static_cast<DWORD>(header.size()), WINHTTP_NO_REQUEST_DATA, 0, 0, reinterpret_cast<DWORD_PTR>(holder))) {
            Fail("Could not connect", GetLastError());
        }
    }

    void Read() {
        const DWORD result = WinHttpWebSocketReceive(socket, readBuffer.data(), static_cast<DWORD>(readBuffer.size()), nullptr, nullptr);
        if (result != NO_ERROR) Fail("The connection was lost", result);
    }

    void Upgrade() {
        DWORD status = 0, size = sizeof(status);
        if (!WinHttpQueryHeaders(request, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &status, &size, WINHTTP_NO_HEADER_INDEX)) {
            return Fail("Bad answer", GetLastError());
        }
        if (status != HTTP_STATUS_SWITCH_PROTOCOLS) {
            httpStatus = static_cast<int>(status);
            state = State::Closed;
            error = "The server answered " + std::to_string(status);
            return;
        }
        socket = WinHttpWebSocketCompleteUpgrade(request, reinterpret_cast<DWORD_PTR>(holder));
        if (!socket) return Fail("Could not connect", GetLastError());
        if (!Watch(socket, holder)) return Fail("Could not connect", GetLastError());
        DWORD noTimeout = 0; // Silence is noticed by MqttClient
        WinHttpSetOption(socket, WINHTTP_OPTION_RECEIVE_TIMEOUT, &noTimeout, sizeof(noTimeout));
        state = State::Open;
        Read();
    }

    void Received(const Signal& s) {
        if (s.buffer == WINHTTP_WEB_SOCKET_CLOSE_BUFFER_TYPE) {
            USHORT code = 0;
            DWORD length = 0;
            BYTE reason[128];
            if (WinHttpWebSocketQueryCloseStatus(socket, &code, reason, sizeof(reason), &length) == NO_ERROR) closeCode = code;
            state = State::Closed;
            error = "The server closed the connection";
            return;
        }
        partial.insert(partial.end(), readBuffer.begin(), readBuffer.begin() + s.bytes);
        const bool text = s.buffer == WINHTTP_WEB_SOCKET_UTF8_MESSAGE_BUFFER_TYPE;
        if (text || s.buffer == WINHTTP_WEB_SOCKET_BINARY_MESSAGE_BUFFER_TYPE) received.push_back({text, std::exchange(partial, {})});
        else if (partial.size() > 4 * 1024 * 1024) return Fail("Too much data", 0);
        Read();
    }

    void SendNext() {
        if (state != State::Open || isSending || closeStarted) return;
        if (queue.empty()) {
            if (!closing) return;
            closeStarted = true;
            if (const DWORD result = WinHttpWebSocketShutdown(socket, closeWith, nullptr, 0); result != NO_ERROR) Fail("Could not close", result);
            return;
        }
        sending = std::move(queue.front());
        queue.pop_front();
        queuedBytes -= sending.data.size();
        isSending = true;
        const DWORD result = WinHttpWebSocketSend(socket, sending.text ? WINHTTP_WEB_SOCKET_UTF8_MESSAGE_BUFFER_TYPE : WINHTTP_WEB_SOCKET_BINARY_MESSAGE_BUFFER_TYPE,
                                                  sending.data.data(), static_cast<DWORD>(sending.data.size()));
        if (result != NO_ERROR) Fail("The connection was lost", result);
    }

    void Pump() {
        std::vector<Signal> now;
        { std::lock_guard lock(mutex); now.swap(signals); }
        for (const Signal& s : now) {
            if (state == State::Closed) continue;
            switch (s.type) {
                case Signal::Type::RequestSent: if (!WinHttpReceiveResponse(request, nullptr)) Fail("No answer", GetLastError()); break;
                case Signal::Type::Answered:    Upgrade(); break;
                case Signal::Type::Received:    Received(s); break;
                case Signal::Type::Sent:        isSending = false; break;
                case Signal::Type::CloseSent:   break;
                case Signal::Type::Failed:      Fail(state == State::Open ? "The connection was lost" : "Could not connect", s.error); break;
            }
        }
        SendNext();
    }

    void CloseHandles() {
        std::unique_lock lock(mutex);
        wake = nullptr;
        lock.unlock();
        for (HINTERNET* h : {&socket, &request, &connection, &session}) if (*h) WinHttpCloseHandle(std::exchange(*h, nullptr));
        lock.lock();
        handlesClosed.wait_for(lock, std::chrono::seconds(2), [this] { return openHandles == 0; });
    }
};

bool WebSocketClient::IsSupported() { return true; }

WebSocketClient::WebSocketClient(const std::string& url, std::function<void()> wake, const std::string& protocol) : m_impl(std::make_shared<Impl>()) {
    m_impl->wake = std::move(wake);
    m_impl->Start(m_impl, url, protocol);
}
WebSocketClient::~WebSocketClient() { m_impl->CloseHandles(); }
void WebSocketClient::Pump() { m_impl->Pump(); }
void WebSocketClient::Close(uint16_t code) { m_impl->closing = true; m_impl->closeWith = code; m_impl->SendNext(); }

#else

struct WebSocketClient::Impl {
    State state = State::Closed;
    int httpStatus = 0;
    uint16_t closeCode = 0;
    std::string error = "Online sessions need Windows for now.";
    std::deque<Message> queue;
    size_t queuedBytes = 0;
    std::vector<Message> received;
    void SendNext() {}
};

bool WebSocketClient::IsSupported() { return false; }
WebSocketClient::WebSocketClient(const std::string&, std::function<void()>, const std::string&) : m_impl(std::make_shared<Impl>()) {}
WebSocketClient::~WebSocketClient() = default;
void WebSocketClient::Pump() {}
void WebSocketClient::Close(uint16_t) {}

#endif

WebSocketClient::State WebSocketClient::GetState() const { return m_impl->state; }
int WebSocketClient::HttpStatus() const { return m_impl->httpStatus; }
uint16_t WebSocketClient::CloseCode() const { return m_impl->closeCode; }
const std::string& WebSocketClient::Error() const { return m_impl->error; }
size_t WebSocketClient::QueuedBytes() const { return m_impl->queuedBytes; }
std::vector<WebSocketClient::Message> WebSocketClient::Take() { return std::exchange(m_impl->received, {}); }

void WebSocketClient::Send(Bytes data) {
    m_impl->queuedBytes += data.size();
    m_impl->queue.push_back({false, std::move(data)});
    m_impl->SendNext();
}
void WebSocketClient::SendText(const std::string& text) {
    m_impl->queuedBytes += text.size();
    m_impl->queue.push_back({true, Bytes(text.begin(), text.end())});
    m_impl->SendNext();
}

} // namespace velvet

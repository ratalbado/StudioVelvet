#pragma once

// A WebSocket connection (ws:// or wss://) using WinHTTP, which is part of Windows and follows its
// proxy and certificate settings. Used from one thread; `wake` is called from others when Pump()
// has something to do.

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "editor/collab/ByteStream.hpp"

namespace velvet {

class WebSocketClient {
public:
    enum class State { Connecting, Open, Closed };
    struct Message { bool text = false; Bytes data; };

    static bool IsSupported();

    WebSocketClient(const std::string& url, std::function<void()> wake, const std::string& protocol = {});
    ~WebSocketClient();
    WebSocketClient(const WebSocketClient&) = delete;
    WebSocketClient& operator=(const WebSocketClient&) = delete;

    void Pump(); // Moves everything along. Never waits.
    State GetState() const;
    int HttpStatus() const;       // The server's answer if it refused, else 0
    uint16_t CloseCode() const;   // Given by the server when it closed the connection, else 0
    const std::string& Error() const;

    void Send(Bytes data);
    void SendText(const std::string& text);
    size_t QueuedBytes() const;   // Not handed to Windows yet
    std::vector<Message> Take();
    void Close(uint16_t code);    // After everything queued was sent. Done when GetState() is Closed.

private:
    struct Impl;
    std::shared_ptr<Impl> m_impl;
};

} // namespace velvet

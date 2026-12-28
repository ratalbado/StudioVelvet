#pragma once

// A small MQTT 3.1.1 client over a secure WebSocket: just enough to leave messages for each other on
// a public server. Listens to one topic, reconnects by itself and stays below the server's limits.

#include <cstdint>
#include <deque>
#include <functional>
#include <memory>
#include <span>
#include <string>
#include <vector>

#include "editor/collab/WebSocketClient.hpp"

namespace velvet {

class MqttClient {
public:
    static constexpr size_t kMaxPayload = 64 * 1024;

    MqttClient(std::string url, std::string listenTopic, std::function<void()> wake);

    void Pump(double now); // Never waits
    bool Online() const { return m_online; }
    bool EverOnline() const { return m_everOnline; }
    int  Failures() const { return m_failures; }  // In a row
    double OnlineSince() const { return m_onlineSince; }
    const std::string& Problem() const { return m_problem; }

    void Publish(const std::string& topic, std::span<const uint8_t> payload); // Lost if the connection breaks
    bool Ready(double now) const { return m_online && m_queue.empty() && now >= m_nextPublish; }
    bool AllSent() const { return !m_online || (m_queue.empty() && m_socket->QueuedBytes() == 0); }
    std::vector<Bytes> Take();

private:
    void OnPacket(uint8_t type, std::span<const uint8_t> body, double now);
    void Disconnected(const std::string& problem, double now);
    void SendPacket(uint8_t type, const Bytes& body);

    std::string m_url, m_topic, m_problem;
    std::function<void()> m_wake;
    std::unique_ptr<WebSocketClient> m_socket;
    bool m_helloSent = false, m_online = false, m_everOnline = false;
    int m_failures = 0;
    double m_nextAttempt = 0.0, m_lastHeard = 0.0, m_nextPing = 0.0, m_nextPublish = 0.0, m_onlineSince = 0.0;
    Bytes m_input;
    std::deque<Bytes> m_queue;
    std::vector<Bytes> m_received;
};

} // namespace velvet

#include "editor/collab/MqttClient.hpp"

#include <algorithm>
#include <array>
#include <utility>

#include "editor/collab/Crypto.hpp"

namespace velvet {

namespace {

// Public servers silently drop more than about 10 messages or 64 KB per second
constexpr double kPublishGap = 0.125;
constexpr double kBytesPerSecond = 60000.0;
constexpr uint16_t kKeepAlive = 30;
constexpr double kPingEvery = 10.0, kSilence = 25.0;

enum : uint8_t { kConnect = 0x10, kConnectAnswer = 0x20, kPublish = 0x30, kSubscribe = 0x82, kSubscribeAnswer = 0x90, kPing = 0xC0 };

void AddNumber(Bytes& out, size_t value) { out.push_back(static_cast<uint8_t>(value >> 8)); out.push_back(static_cast<uint8_t>(value)); }
void AddText(Bytes& out, const std::string& text) { AddNumber(out, text.size()); out.insert(out.end(), text.begin(), text.end()); }

} // namespace

MqttClient::MqttClient(std::string url, std::string listenTopic, std::function<void()> wake)
    : m_url(std::move(url)), m_topic(std::move(listenTopic)), m_wake(std::move(wake)) {}

std::vector<Bytes> MqttClient::Take() { return std::exchange(m_received, {}); }

void MqttClient::SendPacket(uint8_t type, const Bytes& body) {
    Bytes packet{type};
    size_t rest = body.size();
    do {
        const auto digit = static_cast<uint8_t>(rest & 127);
        rest >>= 7;
        packet.push_back(static_cast<uint8_t>(digit | (rest ? 128 : 0)));
    } while (rest);
    packet.insert(packet.end(), body.begin(), body.end());
    m_socket->Send(std::move(packet));
}

void MqttClient::Publish(const std::string& topic, std::span<const uint8_t> payload) {
    if (!m_online) return;
    Bytes body;
    body.reserve(payload.size() + topic.size() + 2);
    AddText(body, topic);
    body.insert(body.end(), payload.begin(), payload.end());
    m_queue.push_back(std::move(body));
}

void MqttClient::Disconnected(const std::string& problem, double now) {
    m_problem = problem;
    m_socket.reset();
    m_online = m_helloSent = false;
    m_input.clear();
    m_queue.clear();
    ++m_failures;
    m_nextAttempt = now + std::min(15.0, 0.25 * static_cast<double>(1 << std::min(m_failures, 6)));
}

void MqttClient::OnPacket(uint8_t type, std::span<const uint8_t> body, double now) {
    switch (type & 0xF0) {
        case kConnectAnswer: {
            if (body.size() < 2 || body[1] != 0) return Disconnected("The server refused", now);
            Bytes subscribe;
            AddNumber(subscribe, 1);
            AddText(subscribe, m_topic);
            subscribe.push_back(0);
            SendPacket(kSubscribe, subscribe);
            break;
        }
        case kSubscribeAnswer:
            if (body.size() < 3 || body[2] > 2) return Disconnected("The server refused", now);
            m_online = m_everOnline = true;
            m_failures = 0;
            m_onlineSince = now;
            m_nextPing = now + kPingEvery;
            break;
        case kPublish: {
            if ((type & 0x06) != 0 || body.size() < 2) return;
            const size_t topic = static_cast<size_t>(body[0]) << 8 | body[1];
            if (body.size() < 2 + topic) return;
            const auto payload = body.subspan(2 + topic);
            m_received.emplace_back(payload.begin(), payload.end());
            break;
        }
        default: break;
    }
}

void MqttClient::Pump(double now) {
    if (!m_socket) {
        if (now < m_nextAttempt) return;
        m_lastHeard = now;
        m_socket = std::make_unique<WebSocketClient>(m_url, m_wake, "mqtt");
    }
    m_socket->Pump();
    if (m_socket->GetState() == WebSocketClient::State::Open && !std::exchange(m_helloSent, true)) {
        static constexpr char kHex[] = "0123456789abcdef";
        std::array<uint8_t, 10> random{};
        RandomBytes(random.data(), random.size());
        std::string id = "ls";
        for (uint8_t b : random) { id += kHex[b >> 4]; id += kHex[b & 15]; }
        Bytes hello;
        AddText(hello, "MQTT");
        hello.push_back(4); // Version 3.1.1
        hello.push_back(2); // Nothing is kept for us
        AddNumber(hello, kKeepAlive);
        AddText(hello, id);
        SendPacket(kConnect, hello);
    }

    for (const auto& message : m_socket->Take()) {
        m_lastHeard = now;
        m_input.insert(m_input.end(), message.data.begin(), message.data.end());
    }
    size_t at = 0;
    while (m_socket) { // OnPacket may disconnect
        size_t size = 0, digits = 0;
        bool complete = false;
        while (!complete && digits < 4 && at + 1 + digits < m_input.size()) {
            const uint8_t digit = m_input[at + 1 + digits];
            size |= static_cast<size_t>(digit & 127) << (7 * digits++);
            complete = (digit & 128) == 0;
        }
        if ((!complete && digits == 4) || size > 4 * kMaxPayload) return Disconnected("Bad answer", now);
        if (!complete || m_input.size() - at < 1 + digits + size) break;
        const Bytes body(m_input.begin() + static_cast<std::ptrdiff_t>(at + 1 + digits), m_input.begin() + static_cast<std::ptrdiff_t>(at + 1 + digits + size));
        const uint8_t type = m_input[at];
        at += 1 + digits + size;
        OnPacket(type, body, now);
    }
    if (!m_socket) return;
    m_input.erase(m_input.begin(), m_input.begin() + static_cast<std::ptrdiff_t>(at));

    if (m_socket->GetState() == WebSocketClient::State::Closed) return Disconnected(std::string(m_socket->Error()), now);
    if (now - m_lastHeard > kSilence) return Disconnected("No answer", now);
    if (!m_online) return;
    if (now >= m_nextPing) { m_nextPing = now + kPingEvery; SendPacket(kPing, {}); }
    if (!m_queue.empty() && now >= m_nextPublish) {
        m_nextPublish = now + std::max(kPublishGap, static_cast<double>(m_queue.front().size()) / kBytesPerSecond);
        SendPacket(kPublish, m_queue.front());
        m_queue.pop_front();
    }
}

} // namespace velvet

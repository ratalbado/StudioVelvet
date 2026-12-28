#pragma once

// One encrypted connection between two Studios over the internet. The internet connection
// underneath may break and come back: everything is kept until the other side confirmed it, and sent
// again after an interruption. Only does the bookkeeping, OnlineTransport moves the packets.

#include <array>
#include <cstdint>
#include <deque>
#include <optional>
#include <span>
#include <vector>

#include "editor/collab/Crypto.hpp"
#include "editor/collab/NetTransport.hpp"

namespace velvet {

class SecureLink {
public:
    static constexpr size_t kSegment = 32 * 1024;  // Big messages travel in pieces, so cameras and drags get through
    static constexpr size_t kWindow = 512 * 1024;  // Unconfirmed data on its way at once

    SecureLink(const CryptoKey& sendKey, const CryptoKey& receiveKey, double now)
        : m_send(sendKey), m_receive(receiveKey), m_lastHeard(now), m_lastProgress(now) {}

    void Send(const Bytes& message);
    void SendLive(const Bytes& message, std::vector<Bytes>& packets);
    void SendBye(NetCloseReason reason, std::vector<Bytes>& packets);
    void Resume(double now);                                                // The connection is back: send again what may be lost
    void Pump(double now, size_t room, std::vector<Bytes>& packets);        // `room` = bytes the connection can take now

    struct Incoming {
        std::vector<Bytes> messages;
        std::optional<NetCloseReason> bye;
        size_t confirmed = 0; // Bytes of our messages that arrived
    };
    void Receive(std::span<const uint8_t> packet, double now, Incoming& in); // Ignores anything not from the other Studio

    bool   AllConfirmed() const { return m_out.empty(); }
    double LastHeard() const { return m_lastHeard; }
    uint32_t PingMs() const { return m_ping; }

private:
    enum class Kind : uint8_t { Data = 1, Live, Confirm, SendAgain, Ping, Pong, Bye };
    struct Segment { Bytes data; bool last = true; };

    void Seal(ByteWriter& content, std::vector<Bytes>& packets, bool live = false);
    size_t Confirm(uint32_t next, double now); // The other side has everything before `next`

    Cipher m_send, m_receive;
    // Every packet has a number, never repeated. Live data has its own, because it may overtake the rest.
    std::array<uint64_t, 2> m_sendCount{}, m_receiveCount{};

    std::deque<Segment> m_out;      // Not confirmed yet
    uint32_t m_outFirst = 0;        // Number of m_out.front()
    size_t m_onTheWay = 0, m_onTheWayBytes = 0; // How much of m_out was sent
    uint32_t m_next = 0;            // The segment we expect
    Bytes m_partial;
    size_t m_unconfirmedIn = 0;     // Received, not told yet
    double m_confirmAt = 0.0;
    bool m_confirm = false, m_sendAgain = false;

    double m_lastHeard, m_lastProgress, m_nextPing = 0.0, m_lastSendAgain = -10.0;
    uint32_t m_ping = 0;
    std::optional<uint32_t> m_pong; // A ping to answer
};

} // namespace velvet

#pragma once

// The UDP socket for direct connections between two Studios. Finds its own address on the internet
// (STUN), exchanges small "knock" packets that open a way through both routers, and carries the data
// with ENet afterwards. Strangers are ignored: only addresses passed to Allow() get through to ENet.

#include <array>
#include <compare>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <span>
#include <string>
#include <vector>

#include "editor/collab/NetTransport.hpp"

struct _ENetEvent;
struct _ENetHost;
struct _ENetPeer;

namespace velvet {

struct UdpAddress {
    uint32_t host = 0; // Network byte order, like ENet
    uint16_t port = 0;
    auto operator<=>(const UdpAddress&) const = default;
};

class PeerSocket {
public:
    struct Events {
        std::function<void(UdpAddress, std::span<const uint8_t>)> knock;
        std::function<void(PeerId)> connected, disconnected;
        std::function<void(PeerId, std::span<const uint8_t>)> received;
    };

    PeerSocket(std::vector<std::string> stunServers, bool useLocal, Events events);
    ~PeerSocket();
    PeerSocket(const PeerSocket&) = delete;
    PeerSocket& operator=(const PeerSocket&) = delete;

    bool Ok() const { return m_host != nullptr; }
    void Service(double now, int waitMs); // Calls the events
    void LookAgain();                     // The network may have changed
    std::vector<UdpAddress> Addresses() const; // Where this PC might be reached
    bool KnowsPublicAddress() const { return m_public.port != 0; }

    void Knock(UdpAddress to, const Bytes& packet);
    void Allow(UdpAddress address, PeerId peer);
    void Connect(PeerId peer, UdpAddress address); // `connected` or `disconnected` follows
    void Disconnect(PeerId peer);                  // After everything already sent. No event.
    void Forget(PeerId peer);                      // The same, and its addresses are not allowed any more

    void Send(PeerId peer, const Bytes& data, NetChannel channel);
    size_t QueuedBytes(PeerId peer) const; // Not confirmed by the other PC yet
    bool Idle() const;                     // No connection left, not even a closing one

private:
    struct Lookup;
    struct Connection { _ENetPeer* peer = nullptr; std::shared_ptr<size_t> queued; };

    static int Intercept(_ENetHost* host, _ENetEvent* event);
    bool OnRaw(UdpAddress from, std::span<const uint8_t> data); // True: handled, not for ENet
    void AskStun(double now);

    _ENetHost* m_host = nullptr;
    Events m_events;
    std::vector<std::string> m_stunNames;
    const bool m_useLocal;
    uint16_t m_port = 0;
    std::shared_ptr<Lookup> m_lookup;
    std::vector<UdpAddress> m_stunServers, m_local;
    UdpAddress m_public;
    std::array<uint8_t, 12> m_stunId{};
    double m_nextStun = 0.0;
    std::map<UdpAddress, PeerId> m_allowed;
    std::map<PeerId, Connection> m_connections;
};

} // namespace velvet

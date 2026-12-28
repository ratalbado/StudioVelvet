#include "editor/collab/PeerSocket.hpp"

#include <algorithm>
#include <cstring>
#include <mutex>
#include <thread>
#include <utility>

#include <enet/enet.h> // Includes winsock2.h on Windows

#ifdef _WIN32
    #include <ws2tcpip.h>
#else
    #include <arpa/inet.h>
    #include <netdb.h>
    #include <sys/socket.h>
#endif

#include "editor/collab/Crypto.hpp"
#include "editor/collab/DirectTransport.hpp"

namespace velvet {

namespace {

constexpr size_t kChannels = 2;
constexpr size_t kMaxConnections = 64;
constexpr enet_uint32 kWindowSize = 256 * 1024; // See DirectTransport.cpp
constexpr enet_uint32 kPacketSize = 1200;       // Fits through every connection, VPNs included
constexpr double kStunEvery = 15.0;             // Also keeps the way through our router open
constexpr uint32_t kStunCookie = 0x2112A442;

thread_local PeerSocket* t_current = nullptr; // ENet's callback has no place for this

PeerId IdOf(const ENetPeer* peer) { return static_cast<PeerId>(reinterpret_cast<uintptr_t>(peer->data)); }
void SetId(ENetPeer* peer, PeerId id) { peer->data = reinterpret_cast<void*>(static_cast<uintptr_t>(id)); }

uint32_t Read32(const uint8_t* p) { return uint32_t(p[0]) << 24 | uint32_t(p[1]) << 16 | uint32_t(p[2]) << 8 | p[3]; }
uint16_t Read16(const uint8_t* p) { return static_cast<uint16_t>(p[0] << 8 | p[1]); }

} // namespace

// Name lookups can take seconds without internet, so they run on their own
struct PeerSocket::Lookup {
    std::mutex mutex;
    bool done = false;
    std::vector<UdpAddress> stun;
    std::vector<uint32_t> local;
};

PeerSocket::PeerSocket(std::vector<std::string> stunServers, bool useLocal, Events events)
    : m_events(std::move(events)), m_stunNames(std::move(stunServers)), m_useLocal(useLocal) {
    if (!DirectTransport::StartNetworking()) return;
    ENetAddress any{};
    any.host = ENET_HOST_ANY;
    m_host = enet_host_create(&any, kMaxConnections, kChannels, 0, 0);
    if (!m_host) return;
    ENetAddress bound{};
    if (enet_socket_get_address(m_host->socket, &bound) == 0) m_port = bound.port;
    m_host->mtu = kPacketSize;
    m_host->intercept = &PeerSocket::Intercept;
    enet_socket_set_option(m_host->socket, ENET_SOCKOPT_RCVBUF, 4 * kWindowSize);
    LookAgain();
}

PeerSocket::~PeerSocket() {
    if (!m_host) return;
    for (const auto& [id, c] : m_connections) enet_peer_disconnect_now(c.peer, 0);
    enet_host_destroy(m_host);
}

void PeerSocket::LookAgain() {
    m_nextStun = 0.0;
    if (m_lookup || !m_host) return;
    m_lookup = std::make_shared<Lookup>();
    std::thread([lookup = m_lookup, names = m_stunNames, useLocal = m_useLocal] {
        std::vector<UdpAddress> stun;
        std::vector<uint32_t> local;
        for (const std::string& name : names) {
            const size_t colon = name.rfind(':');
            if (colon == std::string::npos) continue;
            addrinfo hints{}, *list = nullptr;
            hints.ai_family = AF_INET;
            hints.ai_socktype = SOCK_DGRAM;
            if (getaddrinfo(name.substr(0, colon).c_str(), name.substr(colon + 1).c_str(), &hints, &list) != 0) continue;
            if (list) {
                const auto* a = reinterpret_cast<const sockaddr_in*>(list->ai_addr);
                stun.push_back({a->sin_addr.s_addr, ntohs(a->sin_port)});
            }
            freeaddrinfo(list);
        }
        if (useLocal) {
            for (const std::string& text : DirectTransport::LocalAddresses()) {
                in_addr address{};
                if (inet_pton(AF_INET, text.c_str(), &address) == 1) local.push_back(address.s_addr);
            }
        }
        std::lock_guard lock(lookup->mutex);
        lookup->stun = std::move(stun);
        lookup->local = std::move(local);
        lookup->done = true;
    }).detach();
}

std::vector<UdpAddress> PeerSocket::Addresses() const {
    std::vector<UdpAddress> all = m_local;
    if (m_public.port != 0 && std::find(all.begin(), all.end(), m_public) == all.end()) all.push_back(m_public);
    return all;
}

void PeerSocket::AskStun(double now) {
    m_nextStun = now + (KnowsPublicAddress() ? kStunEvery : 0.5);
    RandomBytes(m_stunId.data(), m_stunId.size());
    Bytes request{0, 1, 0, 0, 0x21, 0x12, 0xA4, 0x42};
    request.insert(request.end(), m_stunId.begin(), m_stunId.end());
    for (const UdpAddress& server : m_stunServers) Knock(server, request);
}

int PeerSocket::Intercept(_ENetHost* host, _ENetEvent*) {
    const UdpAddress from{host->receivedAddress.host, host->receivedAddress.port};
    return t_current && t_current->OnRaw(from, {host->receivedData, host->receivedDataLength}) ? 1 : 0;
}

bool PeerSocket::OnRaw(UdpAddress from, std::span<const uint8_t> data) {
    if (std::find(m_stunServers.begin(), m_stunServers.end(), from) != m_stunServers.end()) {
        if (data.size() < 20 || Read16(data.data()) != 0x0101 || Read32(&data[4]) != kStunCookie || !std::equal(m_stunId.begin(), m_stunId.end(), &data[8])) return true;
        for (size_t at = 20; at + 4 <= data.size(); ) {
            const size_t size = Read16(&data[at + 2]);
            if (at + 4 + size > data.size()) break;
            const bool hidden = Read16(&data[at]) == 0x0020; // XOR-MAPPED-ADDRESS
            if ((hidden || Read16(&data[at]) == 0x0001) && size >= 8 && data[at + 5] == 1) {
                const uint32_t host = Read32(&data[at + 8]) ^ (hidden ? kStunCookie : 0);
                m_public = {htonl(host), static_cast<uint16_t>(Read16(&data[at + 6]) ^ (hidden ? kStunCookie >> 16 : 0))};
                break;
            }
            at += 4 + ((size + 3) & ~size_t(3));
        }
        return true;
    }
    if (data.size() >= 4 && std::memcmp(data.data(), "LSP1", 4) == 0) { // ENet packets never start like this
        m_events.knock(from, data.subspan(4));
        return true;
    }
    return !m_allowed.contains(from);
}

void PeerSocket::Service(double now, int waitMs) {
    if (!m_host) return;
    if (m_lookup) {
        std::unique_lock lock(m_lookup->mutex);
        if (m_lookup->done) {
            if (!m_lookup->stun.empty()) m_stunServers = m_lookup->stun;
            m_local.clear();
            for (uint32_t host : m_lookup->local) m_local.push_back({host, m_port});
            m_nextStun = 0.0;
            lock.unlock();
            m_lookup.reset();
        }
    }
    if (!m_stunServers.empty() && now >= m_nextStun) AskStun(now);

    t_current = this;
    ENetEvent e;
    int result = enet_host_service(m_host, &e, static_cast<enet_uint32>(waitMs));
    while (result > 0) {
        const PeerId id = IdOf(e.peer);
        if (e.type == ENET_EVENT_TYPE_CONNECT) {
            const auto allowed = m_allowed.find({e.peer->address.host, e.peer->address.port});
            if (id != 0) {
                m_events.connected(id);
            } else if (allowed == m_allowed.end() || allowed->second == 0) {
                enet_peer_reset(e.peer);
            } else {
                const PeerId peer = allowed->second;
                if (const auto old = m_connections.find(peer); old != m_connections.end()) { SetId(old->second.peer, 0); enet_peer_reset(old->second.peer); }
                SetId(e.peer, peer);
                enet_peer_timeout(e.peer, 0, 4000, 8000);
                m_connections[peer] = {e.peer, std::make_shared<size_t>(0)};
                m_events.connected(peer);
            }
        } else if (e.type == ENET_EVENT_TYPE_RECEIVE) {
            if (id != 0) m_events.received(id, {e.packet->data, e.packet->dataLength});
            enet_packet_destroy(e.packet);
        } else if (e.type == ENET_EVENT_TYPE_DISCONNECT) {
            SetId(e.peer, 0);
            if (id != 0) { m_connections.erase(id); m_events.disconnected(id); }
        }
        result = enet_host_check_events(m_host, &e);
    }
    t_current = nullptr;
    for (const auto& [id, c] : m_connections) if (c.peer->state == ENET_PEER_STATE_CONNECTED) c.peer->windowSize = kWindowSize;
}

void PeerSocket::Knock(UdpAddress to, const Bytes& packet) {
    if (!m_host) return;
    ENetAddress address{};
    address.host = to.host;
    address.port = to.port;
    ENetBuffer buffer;
    buffer.data = const_cast<uint8_t*>(packet.data());
    buffer.dataLength = packet.size();
    enet_socket_send(m_host->socket, &address, &buffer, 1);
}

void PeerSocket::Allow(UdpAddress address, PeerId peer) { m_allowed[address] = peer; }

void PeerSocket::Connect(PeerId peer, UdpAddress to) {
    if (!m_host || m_connections.contains(peer)) return;
    ENetAddress address{};
    address.host = to.host;
    address.port = to.port;
    ENetPeer* p = enet_host_connect(m_host, &address, kChannels, 0);
    if (!p) return;
    Allow(to, peer);
    SetId(p, peer);
    enet_peer_timeout(p, 0, 4000, 8000);
    m_connections[peer] = {p, std::make_shared<size_t>(0)};
}

void PeerSocket::Disconnect(PeerId peer) {
    const auto it = m_connections.find(peer);
    if (it == m_connections.end()) return;
    SetId(it->second.peer, 0);
    enet_peer_disconnect_later(it->second.peer, 0);
    m_connections.erase(it);
}

void PeerSocket::Forget(PeerId peer) {
    Disconnect(peer); // Its addresses must stay allowed until ENet is done, so they go to nobody
    std::erase_if(m_allowed, [&](const auto& a) { return a.second == 0; });
    for (auto& [address, id] : m_allowed) if (id == peer) id = 0;
}

void PeerSocket::Send(PeerId peer, const Bytes& data, NetChannel channel) {
    const auto it = m_connections.find(peer);
    if (it == m_connections.end()) return;
    ENetPacket* packet = enet_packet_create(data.data(), data.size(), channel == NetChannel::Reliable ? ENET_PACKET_FLAG_RELIABLE : 0);
    if (!packet) return;
    *it->second.queued += data.size();
    packet->userData = new std::shared_ptr<size_t>(it->second.queued);
    packet->freeCallback = [](ENetPacket* p) {
        auto* queued = static_cast<std::shared_ptr<size_t>*>(p->userData);
        **queued -= p->dataLength;
        delete queued;
    };
    if (enet_peer_send(it->second.peer, static_cast<enet_uint8>(channel), packet) != 0) enet_packet_destroy(packet);
}

size_t PeerSocket::QueuedBytes(PeerId peer) const {
    const auto it = m_connections.find(peer);
    return it == m_connections.end() ? 0 : *it->second.queued;
}

bool PeerSocket::Idle() const {
    if (!m_host) return true;
    return std::all_of(m_host->peers, m_host->peers + m_host->peerCount, [](const ENetPeer& p) { return p.state == ENET_PEER_STATE_DISCONNECTED; });
}

} // namespace velvet

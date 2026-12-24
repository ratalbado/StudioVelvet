#include "editor/collab/NetTransport.hpp"

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <utility>

#include <enet/enet.h> // Includes winsock2.h on Windows

#ifdef _WIN32
    #include <ws2tcpip.h>
#else
    #include <arpa/inet.h>
    #include <ifaddrs.h>
    #include <netinet/in.h>
#endif

namespace lego {

namespace {

constexpr size_t kChannels = 2;
// Data on its way at once. ENet's 64 KB would limit files to 0.5 MB/s at a ping of 120 ms.
constexpr enet_uint32 kWindowSize = 256 * 1024;

bool InitEnet() {
    static const bool ok = [] {
        if (enet_initialize() != 0) return false;
        std::atexit(enet_deinitialize);
        return true;
    }();
    return ok;
}

} // namespace

struct NetTransport::Impl {
    ENetHost* host = nullptr;
    std::unordered_map<PeerId, ENetPeer*> peers; // Network thread only
    PeerId nextId = 1;

    ~Impl() { if (host) enet_host_destroy(host); }
};

bool NetTransport::Listen(uint16_t port, size_t maxPeers, std::string& error) {
    Stop(NetCloseReason::HostStopped);
    if (!InitEnet()) { error = "Could not start networking."; return false; }
    ENetAddress address{};
    address.host = ENET_HOST_ANY;
    address.port = port;
    m_impl = std::make_shared<Impl>();
    m_impl->host = enet_host_create(&address, maxPeers, kChannels, 0, 0);
    if (!m_impl->host) {
        m_impl.reset();
        error = "Could not open port " + std::to_string(port) + ". Another program may be using it.";
        return false;
    }
    m_stop = false;
    m_thread = std::thread(&NetTransport::Run, this, std::string(), uint16_t(0));
    return true;
}

bool NetTransport::Connect(const std::string& address, uint16_t port, std::string& error) {
    Stop(NetCloseReason::Left);
    if (!InitEnet()) { error = "Could not start networking."; return false; }
    m_impl = std::make_shared<Impl>();
    m_impl->host = enet_host_create(nullptr, 1, kChannels, 0, 0);
    if (!m_impl->host) { m_impl.reset(); error = "Could not start networking."; return false; }
    m_stop = false;
    m_thread = std::thread(&NetTransport::Run, this, address, port);
    return true;
}

void NetTransport::Stop(NetCloseReason reason) {
    if (m_thread.joinable()) {
        m_stopReason = reason;
        m_stop = true;
        m_thread.join();
    }
    m_impl.reset(); // Frees queued packets, which update m_stats
    std::lock_guard lock(m_mutex);
    m_commands.clear();
    m_events.clear();
    m_stats.clear();
}

std::shared_ptr<NetTransport::PeerStats> NetTransport::Stats(PeerId peer) const {
    std::lock_guard lock(m_mutex);
    const auto it = m_stats.find(peer);
    return it == m_stats.end() ? nullptr : it->second;
}

void NetTransport::Push(NetEvent event) {
    std::lock_guard lock(m_mutex);
    m_events.push_back(std::move(event));
}

void NetTransport::Send(PeerId peer, Bytes data, NetChannel channel) {
    if (data.empty() || data.size() > kMaxMessage) return;
    std::lock_guard lock(m_mutex);
    const auto it = m_stats.find(peer);
    if (it == m_stats.end()) return; // Already gone
    if (channel == NetChannel::Reliable) it->second->unsent += data.size();
    Command c;
    c.peer = peer;
    c.channel = channel;
    c.data = std::move(data);
    m_commands.push_back(std::move(c));
}

void NetTransport::Close(PeerId peer, NetCloseReason reason) {
    std::lock_guard lock(m_mutex);
    Command c;
    c.type = Command::Type::Close;
    c.peer = peer;
    c.reason = reason;
    m_commands.push_back(std::move(c));
}

std::vector<NetEvent> NetTransport::Poll() {
    std::lock_guard lock(m_mutex);
    return std::exchange(m_events, {});
}

size_t NetTransport::UnsentBytes(PeerId peer) const {
    const auto stats = Stats(peer);
    return stats ? stats->unsent.load() : 0;
}

uint32_t NetTransport::PingMs(PeerId peer) const {
    const auto stats = Stats(peer);
    return stats ? stats->ping.load() : 0;
}

void NetTransport::Run(std::string connectAddress, uint16_t connectPort) {
    Impl& net = *m_impl;

    auto addPeer = [&](ENetPeer* peer) {
        const PeerId id = net.nextId++;
        peer->data = reinterpret_cast<void*>(static_cast<uintptr_t>(id));
        enet_peer_timeout(peer, 0, 6000, 15000);
        net.peers[id] = peer;
        std::lock_guard lock(m_mutex);
        m_stats[id] = std::make_shared<PeerStats>();
        return id;
    };
    auto dropPeer = [&](ENetPeer* peer, NetCloseReason reason) {
        const auto id = static_cast<PeerId>(reinterpret_cast<uintptr_t>(peer->data));
        peer->data = nullptr;
        if (id == 0) return;
        net.peers.erase(id);
        std::lock_guard lock(m_mutex);
        m_stats.erase(id);
        NetEvent event;
        event.type = NetEvent::Type::Disconnected;
        event.peer = id;
        event.reason = reason;
        m_events.push_back(std::move(event));
    };

    enet_socket_set_option(net.host->socket, ENET_SOCKOPT_RCVBUF, 4 * kWindowSize);
    if (!connectAddress.empty()) {
        ENetAddress address{};
        address.port = connectPort;
        ENetPeer* peer = nullptr;
        if (enet_address_set_host(&address, connectAddress.c_str()) == 0) { // May wait for DNS
            peer = enet_host_connect(net.host, &address, kChannels, 0);
        }
        if (!peer) {
            NetEvent event;
            event.type = NetEvent::Type::Disconnected;
            event.reason = NetCloseReason::AddressNotFound;
            Push(std::move(event));
            return;
        }
        addPeer(peer);
    }

    auto handle = [&](ENetEvent& e) {
        switch (e.type) {
            case ENET_EVENT_TYPE_CONNECT: {
                NetEvent event;
                event.type = NetEvent::Type::Connected;
                event.peer = e.peer->data ? static_cast<PeerId>(reinterpret_cast<uintptr_t>(e.peer->data)) : addPeer(e.peer);
                Push(std::move(event));
                break;
            }
            case ENET_EVENT_TYPE_RECEIVE: {
                NetEvent event;
                event.peer = static_cast<PeerId>(reinterpret_cast<uintptr_t>(e.peer->data));
                event.data.assign(e.packet->data, e.packet->data + e.packet->dataLength);
                enet_packet_destroy(e.packet);
                if (event.peer != 0) Push(std::move(event));
                break;
            }
            case ENET_EVENT_TYPE_DISCONNECT:
                dropPeer(e.peer, static_cast<NetCloseReason>(e.data));
                break;
            case ENET_EVENT_TYPE_NONE:
                break;
        }
    };

    auto runCommands = [&] {
        std::vector<Command> commands;
        {
            std::lock_guard lock(m_mutex);
            commands.swap(m_commands);
        }
        for (Command& c : commands) {
            const auto it = net.peers.find(c.peer);
            if (it == net.peers.end()) continue;
            if (c.type == Command::Type::Close) {
                enet_peer_disconnect_later(it->second, static_cast<enet_uint32>(c.reason));
                continue;
            }
            const bool reliable = c.channel == NetChannel::Reliable;
            ENetPacket* packet = enet_packet_create(c.data.data(), c.data.size(), reliable ? ENET_PACKET_FLAG_RELIABLE : 0);
            if (!packet) continue;
            if (reliable) {
                packet->userData = new std::shared_ptr<PeerStats>(Stats(c.peer));
                packet->freeCallback = [](ENetPacket* p) { // Runs once the other side confirmed it
                    auto* stats = static_cast<std::shared_ptr<PeerStats>*>(p->userData);
                    if (*stats) (*stats)->unsent -= p->dataLength;
                    delete stats;
                };
            }
            if (enet_peer_send(it->second, static_cast<enet_uint8>(c.channel), packet) != 0) enet_packet_destroy(packet);
        }
    };

    ENetEvent e;
    while (!m_stop) {
        runCommands();
        int result = enet_host_service(net.host, &e, 4);
        while (result > 0) {
            handle(e);
            result = enet_host_check_events(net.host, &e);
        }
        for (const auto& [id, peer] : net.peers) {
            peer->windowSize = kWindowSize;
            if (const auto stats = Stats(id)) stats->ping = peer->roundTripTime;
        }
    }

    // Say goodbye, but never keep Studio waiting for a peer that is gone
    runCommands();
    for (const auto& [id, peer] : net.peers) enet_peer_disconnect_later(peer, static_cast<enet_uint32>(m_stopReason));
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(600);
    while (!net.peers.empty() && std::chrono::steady_clock::now() < deadline) {
        if (enet_host_service(net.host, &e, 20) > 0) handle(e);
    }
}

std::vector<std::string> NetTransport::LocalAddresses() {
    std::vector<std::string> addresses;
    auto add = [&](const sockaddr* sa) {
        char text[INET_ADDRSTRLEN] = {};
        inet_ntop(AF_INET, &reinterpret_cast<const sockaddr_in*>(sa)->sin_addr, text, sizeof(text));
        const std::string address = text;
        // 127.x is this PC only; 169.254.x means "no network"
        if (address.empty() || address.starts_with("127.") || address.starts_with("169.254.")) return;
        if (std::find(addresses.begin(), addresses.end(), address) == addresses.end()) addresses.push_back(address);
    };
    if (!InitEnet()) return addresses;
#ifdef _WIN32
    char name[256] = {};
    addrinfo hints{}, *list = nullptr;
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_DGRAM;
    if (gethostname(name, sizeof(name)) == 0 && getaddrinfo(name, nullptr, &hints, &list) == 0) {
        for (addrinfo* it = list; it; it = it->ai_next) add(it->ai_addr);
        freeaddrinfo(list);
    }
#else
    ifaddrs* list = nullptr;
    if (getifaddrs(&list) == 0) {
        for (ifaddrs* it = list; it; it = it->ifa_next) {
            if (it->ifa_addr && it->ifa_addr->sa_family == AF_INET) add(it->ifa_addr);
        }
        freeifaddrs(list);
    }
#endif
    return addresses;
}

} // namespace lego

#include "editor/collab/NetTransport.hpp"

#include <chrono>
#include <utility>

namespace velvet {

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
    m_hasWork = true;
    m_work.notify_one();
}

void NetTransport::Close(PeerId peer, NetCloseReason reason) {
    std::lock_guard lock(m_mutex);
    Command c;
    c.type = Command::Type::Close;
    c.peer = peer;
    c.reason = reason;
    m_commands.push_back(std::move(c));
    m_hasWork = true;
    m_work.notify_one();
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

std::shared_ptr<NetTransport::PeerStats> NetTransport::Stats(PeerId peer) const {
    std::lock_guard lock(m_mutex);
    const auto it = m_stats.find(peer);
    return it == m_stats.end() ? nullptr : it->second;
}

std::shared_ptr<NetTransport::PeerStats> NetTransport::AddPeer(PeerId peer, bool connected) {
    auto stats = std::make_shared<PeerStats>();
    {
        std::lock_guard lock(m_mutex);
        m_stats[peer] = stats;
    }
    if (connected) PeerConnected(peer);
    return stats;
}

void NetTransport::PeerConnected(PeerId peer) {
    NetEvent event;
    event.type = NetEvent::Type::Connected;
    event.peer = peer;
    std::lock_guard lock(m_mutex);
    m_events.push_back(std::move(event));
}

void NetTransport::PeerMessage(PeerId peer, Bytes data) {
    NetEvent event;
    event.peer = peer;
    event.data = std::move(data);
    std::lock_guard lock(m_mutex);
    m_events.push_back(std::move(event));
}

void NetTransport::PeerGone(PeerId peer, NetCloseReason reason) {
    NetEvent event;
    event.type = NetEvent::Type::Disconnected;
    event.peer = peer;
    event.reason = reason;
    std::lock_guard lock(m_mutex);
    m_stats.erase(peer);
    m_events.push_back(std::move(event));
}

std::vector<NetTransport::Command> NetTransport::TakeCommands() {
    std::lock_guard lock(m_mutex);
    return std::exchange(m_commands, {});
}

void NetTransport::Wake() {
    std::lock_guard lock(m_mutex);
    m_hasWork = true;
    m_work.notify_one();
}

void NetTransport::WaitForWork(int milliseconds) {
    std::unique_lock lock(m_mutex);
    m_work.wait_for(lock, std::chrono::milliseconds(milliseconds), [this] { return m_hasWork; });
    m_hasWork = false;
}

void NetTransport::EndThread(NetCloseReason reason) {
    if (!m_thread.joinable()) return;
    m_stopReason = reason;
    m_stop = true;
    Wake();
    m_thread.join();
}

void NetTransport::Clear() {
    std::lock_guard lock(m_mutex);
    m_commands.clear();
    m_events.clear();
    m_stats.clear();
}

} // namespace velvet

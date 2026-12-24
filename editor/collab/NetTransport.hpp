#pragma once

#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

#include "editor/collab/ByteStream.hpp"

namespace lego {

using PeerId = uint32_t; // Never reused during a session

enum class NetChannel : uint8_t {
    Reliable = 0, // Ordered, always arrives: edits, files, locks, chat
    Live     = 1  // Newest wins, may be lost: cameras and drag previews
};

// Why a connection ended. Sent to the other side.
enum class NetCloseReason : uint32_t {
    Lost = 0, Left, HostStopped, Kicked, WrongPassword, WrongVersion, RoomFull, BadData, AddressNotFound
};

struct NetEvent {
    enum class Type { Connected, Received, Disconnected };
    Type type = Type::Received;
    PeerId peer = 0;
    Bytes data;
    NetCloseReason reason = NetCloseReason::Lost;
};

// ENet (UDP) on its own thread, so the connection stays alive while Studio is busy loading,
// showing a file dialog or being dragged around by its title bar.
class NetTransport {
public:
    static constexpr size_t kMaxMessage = 32u * 1024u * 1024u; // ENet's own limit

    NetTransport() = default;
    ~NetTransport() { Stop(NetCloseReason::Left); }
    NetTransport(const NetTransport&) = delete;
    NetTransport& operator=(const NetTransport&) = delete;

    bool Listen(uint16_t port, size_t maxPeers, std::string& error);
    bool Connect(const std::string& address, uint16_t port, std::string& error); // Result arrives as an event
    void Stop(NetCloseReason reason); // Tells everyone, then closes
    bool IsRunning() const { return m_thread.joinable(); }

    void Send(PeerId peer, Bytes data, NetChannel channel = NetChannel::Reliable);
    void Close(PeerId peer, NetCloseReason reason); // After everything already sent has arrived
    std::vector<NetEvent> Poll();

    size_t   UnsentBytes(PeerId peer) const; // Reliable data the other side has not confirmed yet
    uint32_t PingMs(PeerId peer) const;

    // This PC's IPv4 addresses (LAN, Tailscale, ...)
    static std::vector<std::string> LocalAddresses();

private:
    struct Impl;
    struct PeerStats {
        std::atomic<size_t> unsent{0};
        std::atomic<uint32_t> ping{0};
    };
    struct Command {
        enum class Type { Send, Close } type = Type::Send;
        PeerId peer = 0;
        NetChannel channel = NetChannel::Reliable;
        NetCloseReason reason = NetCloseReason::Left;
        Bytes data;
    };

    void Run(std::string connectAddress, uint16_t connectPort);
    void Push(NetEvent event);
    std::shared_ptr<PeerStats> Stats(PeerId peer) const;

    std::shared_ptr<Impl> m_impl;
    std::thread m_thread;
    std::atomic<bool> m_stop{false};
    NetCloseReason m_stopReason = NetCloseReason::Left;

    mutable std::mutex m_mutex; // Guards everything below
    std::vector<Command> m_commands;
    std::vector<NetEvent> m_events;
    std::unordered_map<PeerId, std::shared_ptr<PeerStats>> m_stats;
};

} // namespace lego

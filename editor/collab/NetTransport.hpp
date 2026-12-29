#pragma once

// What Team Create needs from a connection. Two kinds exist:
//   OnlineTransport  online, with a join code. Works from anywhere.
//   DirectTransport  straight to an IP address, for PCs on the same network without internet.
// Both do their work on a thread of their own, so the connection stays alive while Studio is busy
// loading, showing a file dialog or being dragged around by its title bar.

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

#include "editor/collab/ByteStream.hpp"

namespace velvet {

using PeerId = uint32_t; // Never reused during a session

enum class NetChannel : uint8_t {
    Reliable = 0, // Ordered, always arrives: edits, files, locks, chat
    Live     = 1  // Newest wins, may be lost: cameras and drag previews
};

// Why a connection ended. Sent to the other side, so only add at the end.
enum class NetCloseReason : uint32_t {
    Lost = 0, Left, HostStopped, Kicked, WrongPassword, WrongVersion, RoomFull, BadData, AddressNotFound,
    CodeNotFound, NoInternet, HostConflict
};

struct NetEvent {
    enum class Type { Connected, Received, Disconnected };
    Type type = Type::Received;
    PeerId peer = 0;
    Bytes data;
    NetCloseReason reason = NetCloseReason::Lost;
};

class NetTransport {
public:
    static constexpr size_t kMaxMessage = 32u * 1024u * 1024u;

    enum class Status { Connecting, Online, Reconnecting, Unreachable }; // Keeps trying in all of them

    NetTransport() = default;
    virtual ~NetTransport() = default;
    NetTransport(const NetTransport&) = delete;
    NetTransport& operator=(const NetTransport&) = delete;

    virtual void Stop(NetCloseReason reason) = 0; // Tells everyone, then closes
    Status GetStatus() const { return m_status; }
    bool IsSlow() const { return m_slow; } // Someone could not be reached directly

    void Send(PeerId peer, Bytes data, NetChannel channel = NetChannel::Reliable);
    void Close(PeerId peer, NetCloseReason reason); // After everything already sent has arrived
    std::vector<NetEvent> Poll();

    size_t   UnsentBytes(PeerId peer) const; // Reliable data the other side has not confirmed yet
    uint32_t PingMs(PeerId peer) const;

protected:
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

    // For the network thread
    std::shared_ptr<PeerStats> AddPeer(PeerId peer, bool connected);
    void PeerConnected(PeerId peer);
    void PeerMessage(PeerId peer, Bytes data);
    void PeerGone(PeerId peer, NetCloseReason reason); // Peer 0: never got a connection
    std::shared_ptr<PeerStats> Stats(PeerId peer) const;
    std::vector<Command> TakeCommands();
    void Wake();
    void WaitForWork(int milliseconds); // Returns early after Send, Close or Wake

    void EndThread(NetCloseReason reason);
    void Clear();

    std::thread m_thread;
    std::atomic<bool> m_stop{false};
    std::atomic<Status> m_status{Status::Connecting};
    std::atomic<bool> m_slow{false};
    NetCloseReason m_stopReason = NetCloseReason::Left;

private:
    mutable std::mutex m_mutex; // Guards everything below
    std::condition_variable m_work;
    bool m_hasWork = false;
    std::vector<Command> m_commands;
    std::vector<NetEvent> m_events;
    std::unordered_map<PeerId, std::shared_ptr<PeerStats>> m_stats;
};

} // namespace velvet

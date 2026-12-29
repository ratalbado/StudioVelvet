#include "editor/collab/OnlineTransport.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstring>
#include <map>
#include <set>
#include <sstream>
#include <utility>

#include "editor/collab/MqttClient.hpp"
#include "editor/collab/PeerSocket.hpp"
#include "editor/collab/SecureLink.hpp"
#include "engine/core/Log.hpp"

namespace velvet {

namespace {

constexpr char kCodeLetters[] = "23456789ABCDEFGHJKLMNPQRSTUVWXYZ"; // Without 0, O, 1 and I, which look alike
constexpr size_t kCodeLength = 8;

constexpr double kGiveUp = 30.0;       // A teammate who is silent this long is gone
constexpr double kJoinTimeout = 25.0;
constexpr double kNoSuchCode = 8.0;    // The host answers within a second or two if there is one
constexpr double kKnockEvery = 0.1, kKnockFor = 4.0;
constexpr double kDirectChance = 5.0;  // How long to wait for a direct connection before using the slow way
constexpr size_t kMaxQueued = 192 * 1024;    // Handed to a direct connection at once
constexpr size_t kMaxQueuedLive = 48 * 1024; // Behind this much, an old camera position is not worth sending
constexpr size_t kSlowBatch = 40 * 1024;     // The slow way allows few messages, so packets share one
constexpr size_t kMaxLinks = 32, kMaxTargets = 16;

// What travels through the public server. To the host: the link's number, then this.
enum class Packet : uint8_t { Hello = 1, Welcome, Secure, SecureBatch, HostBeacon };
constexpr uint8_t kLinkVersion = 2;

using Nonce16 = std::array<uint8_t, 16>;

double Now() { return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); }

std::string Hex(const uint8_t* data, size_t size) {
    static constexpr char kDigits[] = "0123456789abcdef";
    std::string text;
    for (size_t i = 0; i < size; ++i) { text += kDigits[data[i] >> 4]; text += kDigits[data[i] & 15]; }
    return text;
}
std::string Hex(uint64_t link) { return Hex(reinterpret_cast<const uint8_t*>(&link), sizeof(link)); }

Bytes SealWithRandom(const Cipher& cipher, std::span<const uint8_t> content) {
    Cipher::Nonce random{};
    if (!RandomBytes(random.data(), random.size())) return {};
    Bytes out(random.begin(), random.end());
    return cipher.Seal(random, content, out) ? out : Bytes{};
}
std::optional<Bytes> OpenWithRandom(const Cipher& cipher, std::span<const uint8_t> sealed) {
    Cipher::Nonce random{};
    if (sealed.size() < random.size()) return std::nullopt;
    std::copy_n(sealed.begin(), random.size(), random.begin());
    return cipher.Open(random, sealed.subspan(random.size()));
}

} // namespace

std::string OnlineTransport::MakeCode() {
    std::array<uint8_t, kCodeLength> random{};
    if (!RandomBytes(random.data(), random.size())) return {};
    std::string code;
    for (size_t i = 0; i < kCodeLength; ++i) {
        if (i == kCodeLength / 2) code += '-';
        code += kCodeLetters[random[i] % 32];
    }
    return code;
}

std::optional<std::string> OnlineTransport::ReadCode(const std::string& text) {
    std::string code;
    for (char c : text) {
        if (c == ' ' || c == '-' || c == '\t' || c == '\r' || c == '\n') continue;
        if (c >= 'a' && c <= 'z') c = static_cast<char>(c - 'a' + 'A');
        if (c == '\0' || std::string_view(kCodeLetters).find(c) == std::string_view::npos || code.size() == kCodeLength) return std::nullopt;
        code += c;
    }
    if (code.size() != kCodeLength) return std::nullopt;
    return code.insert(kCodeLength / 2, "-");
}

// Lives on the network thread
struct OnlineTransport::Impl {
    enum class Route { None, Slow, Direct };

    struct Link {
        uint64_t id = 0;
        PeerId peer = 0;
        std::shared_ptr<PeerStats> stats;
        Nonce16 guestNonce{}, hostNonce{};
        std::unique_ptr<SecureLink> secure; // Joining: null until the host answered
        std::unique_ptr<Cipher> knock;

        Route route = Route::None;
        bool direct = false;       // The direct connection is up
        double slowFrom = 0.0;     // Until then, only the direct way is used
        double lostDirect = 0.0;
        size_t server = 0;         // The public server where the other side was heard last
        std::vector<Bytes> slowQueue;
        size_t slowBytes = 0;
        std::vector<UdpAddress> targets;
        double knockUntil = 0.0, nextKnock = 0.0;

        bool closing = false;
        NetCloseReason closeReason = NetCloseReason::Left;
        double closeAt = 0.0;
    };

    OnlineTransport& net;
    const bool host;
    OnlineOptions options{};
    Nonce16 hostId{};
    double nextBeacon = 0.0;
    std::string room; // Topic all messages of this session start with
    CryptoKey sessionKey{};
    std::unique_ptr<Cipher> hello;

    std::vector<std::unique_ptr<MqttClient>> servers;
    std::vector<bool> wasOnline;
    std::unique_ptr<PeerSocket> socket; // Null: never direct
    double nextHello = 0.0, started = Now();
    bool everConnected = false;

    std::map<uint64_t, Link> links; // Joining: only our own
    std::set<Nonce16> gone;         // Nobody can bring back a guest who left by repeating old messages
    uint64_t myLink = 0;
    PeerId nextPeer = 1;
    bool finished = false;

    Impl(OnlineTransport& n, bool isHost, OnlineOptions opts) : net(n), host(isHost), options(opts) {
        if (host && options.hostElection) RandomBytes(hostId.data(), hostId.size());
    }

    void OpenSocket(std::vector<std::string> stun, bool useLocal) {
        PeerSocket::Events events;
        events.knock = [this](UdpAddress from, std::span<const uint8_t> data) { OnKnock(from, data); };
        events.connected = [this](PeerId peer) {
            if (Link* link = Find(peer)) { link->direct = true; UpdateRoute(*link, Now()); }
        };
        events.disconnected = [this](PeerId peer) { if (Link* link = Find(peer)) LostDirect(*link); };
        events.received = [this](PeerId peer, std::span<const uint8_t> data) { if (Link* link = Find(peer)) OnSecure(link->id, data); };
        socket = std::make_unique<PeerSocket>(std::move(stun), useLocal, std::move(events));
        if (!socket->Ok()) socket.reset();
    }

    Link* Find(PeerId peer) {
        const auto it = std::find_if(links.begin(), links.end(), [&](const auto& l) { return l.second.peer == peer; });
        return it == links.end() ? nullptr : &it->second;
    }
    bool AnyServerOnline() const { return std::any_of(servers.begin(), servers.end(), [](const auto& s) { return s->Online(); }); }

    // -------------------------------------------------------------------------
    // Messages through the public servers
    // -------------------------------------------------------------------------

    void Publish(size_t server, uint64_t link, Packet type, const Bytes& body) {
        Bytes message;
        message.reserve(body.size() + 9);
        if (!host) {
            const auto* id = reinterpret_cast<const uint8_t*>(&link);
            message.insert(message.end(), id, id + sizeof(link));
        }
        message.push_back(static_cast<uint8_t>(type));
        message.insert(message.end(), body.begin(), body.end());
        servers[server]->Publish(room + (host ? "/" + Hex(link) : "/host"), message);
    }

    void PublishHostBeacon(size_t server) {
        const bool hasGuests = std::any_of(links.begin(), links.end(), [](const auto& kv) {
            return kv.second.secure != nullptr && !kv.second.closing;
        });
        ByteWriter content;
        content.Number(kLinkVersion).Raw(hostId.data(), hostId.size()).Bool(hasGuests);
        const Bytes sealed = SealWithRandom(*hello, content.Take());
        Bytes message(sizeof(uint64_t), 0); // Host OnMessage strips 8-byte link id prefix
        message.push_back(static_cast<uint8_t>(Packet::HostBeacon));
        message.insert(message.end(), sealed.begin(), sealed.end());
        servers[server]->Publish(room + "/host", message);
    }

    // Proves that the sender knows the code, and says where to reach them
    Bytes SealHello(const Nonce16& first, const Nonce16& second, uint64_t link) const {
        const std::vector<UdpAddress> addresses = socket ? socket->Addresses() : std::vector<UdpAddress>{};
        const size_t count = std::min(addresses.size(), kMaxTargets);
        ByteWriter content;
        content.Number(kLinkVersion).Raw(first.data(), first.size()).Raw(second.data(), second.size()).Number(link).Bool(host).Number(static_cast<uint8_t>(count));
        for (size_t i = 0; i < count; ++i) content.Number(addresses[addresses.size() - count + i].host).Number(addresses[addresses.size() - count + i].port);
        return SealWithRandom(*hello, content.Take());
    }
    bool OpenHello(std::span<const uint8_t> body, uint64_t link, Nonce16& first, Nonce16& second, std::vector<UdpAddress>& addresses) const {
        const auto content = OpenWithRandom(*hello, body);
        if (!content) return false;
        ByteReader in(*content);
        const bool version = in.Number<uint8_t>() == kLinkVersion;
        in.Raw(first.data(), first.size());
        in.Raw(second.data(), second.size());
        const bool sameLink = in.Number<uint64_t>() == link;
        const bool fromHost = in.Bool();
        const size_t count = in.Number<uint8_t>();
        for (size_t i = 0; i < count && in.Ok(); ++i) {
            UdpAddress a;
            a.host = in.Number<uint32_t>();
            a.port = in.Number<uint16_t>();
            if (a.host != 0 && a.port != 0 && addresses.size() < kMaxTargets) addresses.push_back(a);
        }
        return in.Ok() && version && sameLink && fromHost != host;
    }

    void MakeSecure(Link& link) {
        Bytes both(link.guestNonce.begin(), link.guestNonce.end());
        both.insert(both.end(), link.hostNonce.begin(), link.hostNonce.end());
        const CryptoKey toHost = DeriveKey(sessionKey, "to host", both), toGuest = DeriveKey(sessionKey, "to guest", both);
        link.secure = host ? std::make_unique<SecureLink>(toGuest, toHost, Now()) : std::make_unique<SecureLink>(toHost, toGuest, Now());
        link.knock = std::make_unique<Cipher>(DeriveKey(sessionKey, "knock", both));
        link.slowFrom = socket ? Now() + kDirectChance : 0.0;
        link.lostDirect = Now();
    }

    void StartKnocking(Link& link, std::vector<UdpAddress> addresses) {
        if (!socket || link.direct) return;
        link.targets = std::move(addresses);
        link.knockUntil = Now() + kKnockFor;
        link.nextKnock = 0.0;
    }

    // Joining: until we have a direct connection, keep telling the host where we are
    void SendHello(double now) {
        const Link& link = links[myLink];
        const bool early = !link.secure || now - link.lostDirect < 20.0;
        nextHello = now + (early ? 2.0 : 20.0);
        for (size_t i = 0; i < servers.size(); ++i) {
            if (servers[i]->Online()) Publish(i, myLink, Packet::Hello, SealHello(link.guestNonce, {}, myLink));
        }
    }

    void OnMessage(size_t server, std::span<const uint8_t> data) {
        uint64_t id = myLink;
        if (host) {
            if (data.size() < sizeof(id)) return;
            std::memcpy(&id, data.data(), sizeof(id));
            data = data.subspan(sizeof(id));
        }
        if (data.empty()) return;
        const auto type = static_cast<Packet>(data[0]);
        const auto body = data.subspan(1);
        const auto it = links.find(id);

        if (type == Packet::HostBeacon && host && options.hostElection) {
            const auto content = OpenWithRandom(*hello, body);
            if (!content) return;
            ByteReader in(*content);
            const uint8_t ver = in.Number<uint8_t>();
            Nonce16 otherId{};
            in.Raw(otherId.data(), otherId.size());
            const bool otherHasGuests = in.Bool();
            if (!in.Ok() || ver != kLinkVersion || otherId == hostId) return;
            const bool myHasGuests = std::any_of(links.begin(), links.end(), [](const auto& kv) {
                return kv.second.secure != nullptr && !kv.second.closing;
            });
            if ((otherHasGuests && !myHasGuests) || (otherHasGuests == myHasGuests && otherId < hostId)) {
                finished = true;
                net.PeerGone(0, NetCloseReason::HostConflict);
            }
            return;
        }
        if (type == Packet::Hello && host) {
            Nonce16 guest{}, unused{};
            std::vector<UdpAddress> addresses;
            if (!OpenHello(body, id, guest, unused, addresses) || gone.contains(guest)) return;
            if (it != links.end() && it->second.guestNonce != guest) return;
            if (it == links.end()) {
                if (links.size() >= kMaxLinks) return;
                Link link;
                link.id = id;
                link.guestNonce = guest;
                if (!RandomBytes(link.hostNonce.data(), link.hostNonce.size())) return;
                MakeSecure(link);
                link.peer = nextPeer++;
                link.stats = net.AddPeer(link.peer, true);
                links.emplace(id, std::move(link));
            }
            Link& link = links[id];
            link.server = server;
            Publish(server, id, Packet::Welcome, SealHello(link.guestNonce, link.hostNonce, id));
            StartKnocking(link, std::move(addresses));
            return;
        }
        if (it == links.end()) return;
        Link& link = it->second;

        if (type == Packet::Welcome && !host) {
            Nonce16 guest{}, theirs{};
            std::vector<UdpAddress> addresses;
            if (!OpenHello(body, id, guest, theirs, addresses) || guest != link.guestNonce) return;
            if (!link.secure) {
                link.hostNonce = theirs;
                MakeSecure(link);
                net.PeerConnected(link.peer);
            } else if (theirs != link.hostNonce) {
                return;
            }
            link.server = server;
            StartKnocking(link, std::move(addresses));
        } else if (type == Packet::Secure) {
            OnSecure(id, body);
        } else if (type == Packet::SecureBatch) {
            for (size_t at = 0; at + 4 <= body.size() && !finished; ) {
                uint32_t size = 0;
                std::memcpy(&size, &body[at], sizeof(size));
                at += sizeof(size);
                if (size > body.size() - at) return;
                OnSecure(id, body.subspan(at, size));
                at += size;
            }
        }
    }

    // -------------------------------------------------------------------------
    // The direct way
    // -------------------------------------------------------------------------

    // Knocking from both sides at once opens a way through both routers. `answer`: we heard them.
    void Knock(const Link& link, UdpAddress to, bool answer) {
        ByteWriter content;
        content.Bool(host).Bool(answer);
        Bytes packet{'L', 'S', 'P', '1'};
        const auto* id = reinterpret_cast<const uint8_t*>(&link.id);
        packet.insert(packet.end(), id, id + sizeof(link.id));
        const Bytes sealed = SealWithRandom(*link.knock, content.Take());
        packet.insert(packet.end(), sealed.begin(), sealed.end());
        socket->Knock(to, packet);
    }

    void OnKnock(UdpAddress from, std::span<const uint8_t> data) {
        uint64_t id = 0;
        if (data.size() <= sizeof(id)) return;
        std::memcpy(&id, data.data(), sizeof(id));
        const auto it = links.find(id);
        if (it == links.end() || !it->second.knock) return;
        Link& link = it->second;
        const auto content = OpenWithRandom(*link.knock, data.subspan(sizeof(id)));
        if (!content) return;
        ByteReader in(*content);
        const bool fromHost = in.Bool(), answer = in.Bool();
        if (!in.Ok() || fromHost == host) return;
        if (host) socket->Allow(from, link.peer);
        if (!answer) Knock(link, from, true);
        // Some routers show an address nobody could know before
        if (std::find(link.targets.begin(), link.targets.end(), from) == link.targets.end() && link.targets.size() < 2 * kMaxTargets) link.targets.push_back(from);
        if (!host && answer && !link.direct) socket->Connect(link.peer, from); // Works both ways. The first is the fastest.
    }

    void LostDirect(Link& link) {
        if (!std::exchange(link.direct, false)) return;
        const double now = Now();
        link.lostDirect = now;
        link.slowFrom = now + kDirectChance;
        UpdateRoute(link, now);
        socket->LookAgain();
        nextHello = 0.0;
    }

    void UpdateRoute(Link& link, double now) {
        const Route route = link.direct ? Route::Direct : servers[link.server]->Online() && now >= link.slowFrom ? Route::Slow : Route::None;
        if (route == link.route || !link.secure) return;
        link.route = route;
        link.slowQueue.clear();
        link.slowBytes = 0;
        if (route == Route::None) return;
        everConnected = true;
        link.secure->Resume(now);
    }

    // -------------------------------------------------------------------------
    // Encrypted packets, whichever way they go
    // -------------------------------------------------------------------------

    size_t Room(const Link& link) const {
        const size_t limit = link.route == Route::Direct ? kMaxQueued : link.route == Route::Slow ? kSlowBatch : 0;
        const size_t queued = link.route == Route::Direct ? socket->QueuedBytes(link.peer) : link.slowBytes;
        return queued < limit ? limit - queued : 0;
    }

    void SendPackets(Link& link, std::vector<Bytes>& packets, NetChannel channel = NetChannel::Reliable) {
        for (Bytes& p : packets) {
            if (link.route == Route::Direct) {
                socket->Send(link.peer, p, channel);
            } else if (link.route == Route::Slow) {
                link.slowBytes += p.size();
                link.slowQueue.push_back(std::move(p));
            }
        }
        packets.clear();
    }

    void FlushSlow(Link& link) {
        if (link.slowQueue.empty()) return;
        Bytes batch;
        size_t used = 0;
        for (; used < link.slowQueue.size(); ++used) {
            const Bytes& p = link.slowQueue[used];
            if (!batch.empty() && batch.size() + p.size() > kSlowBatch) break;
            const auto size = static_cast<uint32_t>(p.size());
            const auto* raw = reinterpret_cast<const uint8_t*>(&size);
            batch.insert(batch.end(), raw, raw + sizeof(size));
            batch.insert(batch.end(), p.begin(), p.end());
            link.slowBytes -= p.size();
        }
        link.slowQueue.erase(link.slowQueue.begin(), link.slowQueue.begin() + static_cast<std::ptrdiff_t>(used));
        Publish(link.server, link.id, Packet::SecureBatch, batch);
    }

    void OnSecure(uint64_t id, std::span<const uint8_t> body) {
        const auto it = links.find(id);
        if (it == links.end() || !it->second.secure || finished) return;
        Link& link = it->second;
        SecureLink::Incoming in;
        link.secure->Receive(body, Now(), in);
        link.stats->unsent -= in.confirmed;
        link.stats->ping = link.secure->PingMs();
        for (Bytes& message : in.messages) if (!link.closing && !message.empty()) net.PeerMessage(link.peer, std::move(message));
        if (in.bye) {
            if (host) Drop(it, *in.bye);
            else Finish(*in.bye);
        }
    }

    void Drop(std::map<uint64_t, Link>::iterator it, NetCloseReason reason) {
        const Link& link = it->second;
        net.PeerGone(link.peer, link.closing ? link.closeReason : reason);
        if (socket) socket->Forget(link.peer);
        gone.insert(link.guestNonce);
        links.erase(it);
    }
    void Finish(NetCloseReason reason) { // Joining only
        if (std::exchange(finished, true)) return;
        const auto it = links.find(myLink);
        net.PeerGone(it != links.end() ? it->second.peer : 0, reason);
    }

    // -------------------------------------------------------------------------
    // Every few milliseconds
    // -------------------------------------------------------------------------

    void UpdateServers(double now) {
        for (size_t i = 0; i < servers.size() && !finished; ++i) {
            MqttClient& server = *servers[i];
            server.Pump(now);
            for (const Bytes& message : server.Take()) { OnMessage(i, message); if (finished) return; }
            if (server.Online() != wasOnline[i]) {
                wasOnline[i] = server.Online();
                nextHello = 0.0;
                nextBeacon = 0.0;
                if (!server.Online()) Logger::Info("[Team Create] A public server was lost (" + server.Problem() + "). Trying again...");
            }
        }
        if (host) {
            if (options.hostElection && AnyServerOnline() && now >= nextBeacon) {
                nextBeacon = now + 4.0;
                for (size_t i = 0; i < servers.size(); ++i) {
                    if (servers[i]->Online()) PublishHostBeacon(i);
                }
            }
            return;
        }
        if (!AnyServerOnline() || now < nextHello) return;
        // The first hello should already contain our address on the internet, but don't wait long
        Link& link = links[myLink];
        if (!link.secure && socket && !socket->KnowsPublicAddress() && now - started < 3.0) return;
        if (!link.direct) SendHello(now);
    }

    void UpdateLinks(double now) {
        for (auto& [id, link] : links) {
            if (!link.direct && socket && link.knock && now < link.knockUntil && now >= link.nextKnock) {
                link.nextKnock = now + kKnockEvery;
                for (const UdpAddress& target : link.targets) Knock(link, target, false);
            }
            UpdateRoute(link, now);
        }
    }

    void UpdateStatus() {
        bool slow = false, allConnected = true;
        for (const auto& [id, link] : links) {
            slow |= link.route == Route::Slow;
            allConnected &= host ? link.route == Route::Direct : link.route != Route::None;
        }
        net.m_slow = slow;
        const bool online = host ? AnyServerOnline() || (everConnected && !links.empty() && allConnected) : everConnected && allConnected;
        if (online) { net.m_status = Status::Online; everOnline = true; }
        else if (everOnline) net.m_status = Status::Reconnecting;
        else if (std::all_of(servers.begin(), servers.end(), [](const auto& s) { return !s->Online() && s->Failures() >= 2; })) net.m_status = Status::Unreachable;
        else net.m_status = Status::Connecting;
    }
    bool everOnline = false;

    void RunCommands(double now) {
        std::vector<Bytes> packets;
        for (Command& c : net.TakeCommands()) {
            Link* link = Find(c.peer);
            if (!link || !link->secure || link->closing) continue;
            if (c.type == Command::Type::Close) {
                link->closing = true;
                link->closeReason = c.reason;
                link->closeAt = now + 3.0;
            } else if (c.channel == NetChannel::Reliable) {
                link->secure->Send(c.data);
            } else if (link->route == Route::Direct ? socket->QueuedBytes(link->peer) < kMaxQueuedLive : link->route == Route::Slow && link->slowBytes < 4096) {
                link->secure->SendLive(c.data, packets);
                SendPackets(*link, packets, NetChannel::Live);
            }
        }
    }

    void PumpLinks(double now) {
        std::vector<Bytes> packets;
        for (auto it = links.begin(); it != links.end(); ) {
            const auto current = it++;
            Link& link = current->second;
            if (!link.secure) continue;
            if (link.route != Route::None) {
                if (const size_t room = Room(link); room > 0) link.secure->Pump(now, room, packets);
                SendPackets(link, packets);
            }
            if (link.closing && (link.secure->AllConfirmed() || now >= link.closeAt)) {
                SayBye(link, link.closeReason);
                if (!host) return Finish(link.closeReason);
                Drop(current, link.closeReason);
            } else if (now - link.secure->LastHeard() > kGiveUp) {
                if (!host) return Finish(NetCloseReason::Lost);
                Drop(current, NetCloseReason::Lost);
            }
        }
        // Everyone on the slow way gets a turn
        for (size_t i = 0; i < servers.size(); ++i) {
            if (!servers[i]->Ready(now)) continue;
            Link* next = nullptr;
            for (auto& [id, link] : links) {
                if (link.server != i || link.slowQueue.empty()) continue;
                if (!next || (next->id <= lastSlow && link.id > lastSlow)) next = &link;
            }
            if (next) { lastSlow = next->id; FlushSlow(*next); servers[i]->Pump(now); }
        }
        if (host || links[myLink].secure) return;
        const double probeTimeout = options.noSuchCodeSeconds > 0.0 ? options.noSuchCodeSeconds : kNoSuchCode;
        const bool longEnough = std::any_of(servers.begin(), servers.end(), [&](const auto& s) { return s->Online() && now - s->OnlineSince() > probeTimeout; });
        if (longEnough) Finish(NetCloseReason::CodeNotFound);
        else if (now - started > std::max(kJoinTimeout, probeTimeout + 4.0)) Finish(NetCloseReason::NoInternet);
    }
    uint64_t lastSlow = 0;

    void Update(int waitMs) {
        if (socket) socket->Service(Now(), waitMs);
        if (finished) return;
        const double now = Now();
        UpdateServers(now);
        if (finished) return;
        UpdateLinks(now);
        RunCommands(now);
        PumpLinks(now);
        UpdateStatus();
    }

    // Studio's messages wait at most a few milliseconds. While somebody is connected directly, the
    // thread sleeps on the socket instead, so that nothing arriving has to wait.
    void Wait() {
        const bool direct = std::any_of(links.begin(), links.end(), [](const auto& l) { return l.second.direct; });
        net.WaitForWork(direct ? 0 : 5);
        Update(direct ? 3 : 0);
    }

    void SayBye(Link& link, NetCloseReason reason) {
        std::vector<Bytes> packets;
        link.secure->SendBye(reason, packets);
        SendPackets(link, packets);
        while (link.route == Route::Slow && !link.slowQueue.empty()) FlushSlow(link);
    }

    void SayGoodbye(NetCloseReason reason) {
        const double end = Now() + 1.5; // Never keep Studio waiting for someone who is gone
        auto allConfirmed = [&] { return std::all_of(links.begin(), links.end(), [](const auto& l) {
            return !l.second.secure || l.second.secure->AllConfirmed() || l.second.route == Route::None || Now() - l.second.secure->LastHeard() > 4.0;
        }); };
        RunCommands(Now());
        while (!allConfirmed() && Now() < end) {
            Wait();
            if (finished) return;
        }
        for (auto& [id, link] : links) if (link.secure) { SayBye(link, reason); if (socket) socket->Forget(link.peer); }
        Flush(1.0);
    }

    // Until the goodbyes are on their way
    void Flush(double seconds) {
        const double end = Now() + seconds;
        auto sent = [&] { return (!socket || socket->Idle()) && std::all_of(servers.begin(), servers.end(), [](const auto& s) { return s->AllSent(); }); };
        while (!sent() && Now() < end) {
            if (socket) socket->Service(Now(), 0);
            for (auto& s : servers) s->Pump(Now());
            net.WaitForWork(5);
        }
    }
};

bool OnlineTransport::Host(const std::string& servers, const std::string& code, std::string& error, OnlineOptions options) { return Start(servers, code, true, error, options); }
bool OnlineTransport::Join(const std::string& servers, const std::string& code, std::string& error, OnlineOptions options) { return Start(servers, code, false, error, options); }

bool OnlineTransport::Start(const std::string& servers, const std::string& code, bool host, std::string& error, OnlineOptions options) {
    Stop(NetCloseReason::Left);
    if (!WebSocketClient::IsSupported()) { error = "Online sessions need Windows for now."; return false; }
    if (servers.find("ws://") == std::string::npos && servers.find("wss://") == std::string::npos) { error = "No online server is set up. Remove \"Servers\" from collab.json."; return false; }
    const auto clean = ReadCode(code);
    if (!clean) { error = "That is not a join code. It looks like K7QF-2M9X."; return false; }
    m_stop = false;
    m_status = Status::Connecting;
    m_thread = std::thread(&OnlineTransport::Run, this, servers, *clean, host, options);
    return true;
}

void OnlineTransport::Stop(NetCloseReason reason) {
    EndThread(reason);
    m_slow = false;
    Clear();
}

void OnlineTransport::Run(std::string servers, std::string code, bool host, OnlineOptions options) {
    Impl net(*this, host, options);
    CryptoKey key{};
    Nonce16 guestNonce{};
    if (!KeyFromCode(code, key) || !RandomBytes(guestNonce.data(), guestNonce.size()) || !RandomBytes(&net.myLink, sizeof(net.myLink))) {
        PeerGone(0, NetCloseReason::Lost);
        return;
    }
    const CryptoKey room = DeriveKey(key, "room");
    net.room = "studiovelvet/" + Hex(room.data(), 16);
    net.hello = std::make_unique<Cipher>(DeriveKey(key, "hello"));
    net.sessionKey = DeriveKey(key, "session");

    std::vector<std::string> stun;
    bool direct = true, local = true;
    std::istringstream list(servers);
    for (std::string server; list >> server; ) {
        if (server.starts_with("ws")) net.servers.push_back(std::make_unique<MqttClient>(server, net.room + (host ? "/host" : "/" + Hex(net.myLink)), [this] { Wake(); }));
        else if (server.starts_with("stun:")) stun.push_back(server.substr(5));
        else if (server == "direct:off") direct = false;
        else if (server == "local:off") local = false;
    }
    net.wasOnline.resize(net.servers.size());
    if (direct) net.OpenSocket(std::move(stun), local);

    if (!host) {
        Impl::Link& link = net.links[net.myLink];
        link.id = net.myLink;
        link.guestNonce = guestNonce;
        link.peer = net.nextPeer++;
        link.stats = AddPeer(link.peer, false);
    }

    while (!m_stop && !net.finished) net.Wait();
    if (net.finished) net.Flush(0.5);
    else net.SayGoodbye(m_stopReason);
}

} // namespace velvet

#include "editor/collab/CollabSession.hpp"

#include <algorithm>
#include <cmath>
#include <random>

#include "editor/collab/DirectTransport.hpp"
#include "editor/collab/OnlineTransport.hpp"
#include "engine/core/Json.hpp"
#include "engine/core/Log.hpp"
#include "engine/core/Paths.hpp"
#include "engine/core/Uuid.hpp"
#include "engine/terrain/TerrainData.hpp"

namespace fs = std::filesystem;

namespace velvet {

namespace {

constexpr uint32_t kProtocol = 4; // Change when messages change
constexpr size_t kMaxLocks = 1000;   // Per user. A larger selection locks this many.
constexpr size_t kMaxDrags = 8;      // Shown to teammates while they move. The rest follows on release.
constexpr size_t kChunkSize = 32 * 1024;
constexpr size_t kMaxInFlight = 512 * 1024; // Small, so edits never wait long behind a big file
constexpr size_t kMaxChat = 500;
constexpr size_t kMaxSceneText = 31u * 1024u * 1024u;
constexpr double kSyncInterval = 0.05;
constexpr double kFieldInterval = 0.2; // While dragging or typing

enum class Msg : uint8_t {
    Hello, JoinRequest, Welcome, Ready, Snapshot, Users, Locks, LockWants, Ops, Repair, Live, Chat, SaveRequest, SceneSaved,
    FileOffer, FilesListed, FileRequest, FileBegin, FileData, FileGone
};

ByteWriter Message(Msg type) {
    ByteWriter w;
    w.Number(type);
    return w;
}

std::string PasswordProof(const std::string& nonce, const std::string& password) {
    const Sha256Hash hash = HashBytes(nonce + password);
    return std::string(hash.begin(), hash.end());
}

std::string CleanText(std::string text, size_t maxSize) {
    std::erase_if(text, [](char c) { return static_cast<unsigned char>(c) < 32 || c == 127; });
    if (text.size() > maxSize) {
        text.resize(maxSize);
        while (!text.empty() && (static_cast<unsigned char>(text.back()) & 0xC0) == 0x80) text.pop_back(); // Half a UTF-8 character
        if (!text.empty() && static_cast<unsigned char>(text.back()) >= 0xC0) text.pop_back();
    }
    while (!text.empty() && text.front() == ' ') text.erase(text.begin());
    while (!text.empty() && text.back() == ' ') text.pop_back();
    return text;
}

glm::vec3 ReadColor(ByteReader& in) { return glm::clamp(in.Vec3(), glm::vec3(0.0f), glm::vec3(1.0f)); }

void WriteCamera(ByteWriter& w, const SceneCamera& c) {
    w.Vec3(c.position).Number(c.yawDeg).Number(c.pitchDeg).Number(c.fovDeg);
}
SceneCamera ReadCamera(ByteReader& in) {
    SceneCamera c;
    c.position = in.Vec3();
    c.yawDeg = std::remainder(in.Float(), 360.0f);
    c.pitchDeg = glm::clamp(in.Float(), -89.0f, 89.0f);
    c.fovDeg = glm::clamp(in.Float(), 10.0f, 120.0f);
    return c;
}

void WriteInfo(ByteWriter& w, const std::string& path, const AssetInfo& info) {
    w.Text(path).Raw(info.hash.data(), info.hash.size()).Number(info.size);
}
bool ReadInfo(ByteReader& in, std::string& path, AssetInfo& info) {
    path = in.Text(1024);
    in.Raw(info.hash.data(), info.hash.size());
    info.size = in.Number<uint64_t>();
    return in.Ok() && IsSyncedPath(path) && info.size <= kMaxSyncedFile;
}

const char* Explain(NetCloseReason reason, bool wasConnected, bool online) {
    switch (reason) {
        case NetCloseReason::Left:
        case NetCloseReason::HostStopped:     return "The host ended the session.";
        case NetCloseReason::Kicked:          return "The host removed you from the session.";
        case NetCloseReason::WrongPassword:   return "Wrong room password.";
        case NetCloseReason::WrongVersion:    return "The host uses a different version of StudioVelvet. Both need the same one.";
        case NetCloseReason::RoomFull:        return "The session is full.";
        case NetCloseReason::BadData:         return "The connection was closed because of unexpected data. Use the same Studio version on both PCs.";
        case NetCloseReason::AddressNotFound: return "That address was not found. Check the IP.";
        case NetCloseReason::CodeNotFound:    return "No session has this code. Check it with the host, and that they are hosting right now. Every session gets a new code.";
        case NetCloseReason::NoInternet:      return "Could not go online. Check your internet connection.";
        case NetCloseReason::HostConflict:    return "Another teammate is already hosting this Cloud Project.";
        case NetCloseReason::Lost:            break;
    }
    if (wasConnected) return "The connection was lost.";
    return online ? "The host did not answer. They may have lost their internet connection. Try again in a moment." : "No answer. Check the IP and port, and that the host's firewall allows StudioVelvet.";
}

} // namespace

uint64_t CollabSession::FileLockId(const std::string& path) {
    uint64_t hash = 14695981039346656037ull; // FNV-1a
    for (const char c : path) hash = (hash ^ static_cast<unsigned char>(c)) * 1099511628211ull;
    return hash < kFirstRandomUuid ? hash + kFirstRandomUuid : hash;
}

// -----------------------------------------------------------------------------
// Starting and ending
// -----------------------------------------------------------------------------

bool CollabSession::Host(const CollabRoute& route, const std::string& userName, const glm::vec3& color,
                         const Project& project, const std::string& scenePath, std::string& error)
{
    Leave();
    m_lastCloseReason = NetCloseReason::Left;
    if (route.port != 0) {
        auto net = std::make_unique<DirectTransport>();
        if (!net->Listen(route.port, kMaxUsers - 1, error)) return false;
        m_net = std::move(net);
    } else {
        auto net = std::make_unique<OnlineTransport>();
        const OnlineOptions opts{route.probeTimeoutSeconds > 0.0 ? route.probeTimeoutSeconds : 8.0, route.cloudMode};
        if (!net->Host(route.servers, route.code, error, opts)) return false;
        m_net = std::move(net);
        m_code = route.code;
    }
    m_state = State::Hosting;
    m_password = route.port != 0 ? route.password : std::string();
    m_config = project.config;
    m_root = project.Root();
    m_scenePath = scenePath;
    m_myId = kHostId;
    CollabUser me;
    me.id = kHostId;
    me.name = CleanText(userName, 32);
    if (me.name.empty()) me.name = "Host";
    me.color = color;
    m_users[kHostId] = me;
    m_sync.Reset(m_world);
    m_scanner.Start(m_root);
    if (route.port != 0) AddChat(0, "Hosting on port " + std::to_string(route.port) + ".");
    return true;
}

bool CollabSession::Join(const CollabRoute& route, const std::string& userName, const glm::vec3& color, std::string& error) {
    Leave();
    m_lastCloseReason = NetCloseReason::Left;
    if (route.port != 0) {
        if (route.address.empty()) { error = "Enter the host's IP address."; return false; }
        auto net = std::make_unique<DirectTransport>();
        if (!net->Connect(route.address, route.port, error)) return false;
        m_net = std::move(net);
    } else {
        auto net = std::make_unique<OnlineTransport>();
        const OnlineOptions opts{route.probeTimeoutSeconds > 0.0 ? route.probeTimeoutSeconds : 8.0, route.cloudMode};
        if (!net->Join(route.servers, route.code, error, opts)) return false;
        m_net = std::move(net);
        m_code = route.code;
    }
    m_state = State::Connecting;
    m_password = route.port != 0 ? route.password : std::string();
    m_userName = CleanText(userName, 32);
    m_color = color;
    return true;
}

void CollabSession::Leave() {
    if (m_state == State::Offline) return;
    if (IsLive() && !m_local.playing) SendLocalChanges(true, true); // The last moments of work
    m_net->Stop(IsHost() ? NetCloseReason::HostStopped : NetCloseReason::Left);
    m_code.clear();
    m_sentLive.clear();
    m_nextFullLive = 0.0;
    m_scanner.Stop();
    m_state = State::Offline;
    m_local = CollabLocalState{};
    m_peers.clear();
    m_users.clear();
    m_myId = 0;
    m_nextUser = kHostId + 1;
    m_files.clear();
    m_hostManifest.clear();
    m_filesKnown = m_manifestReceived = m_manifestCompared = m_readySent = false;
    m_downloadTotal = m_downloadDone = 0;
    m_wants.clear();
    m_locks.clear();
    m_sentWants.clear();
    m_repair.clear();
    m_opsTick.clear();
    m_opsReceived = 0;
    m_liveOf.clear();
    m_chat.clear();
    m_wasInteracting = false;
}

void CollabSession::End(const std::string& reason) {
    Leave();
    if (m_callbacks.ended) m_callbacks.ended(reason);
}

float CollabSession::DownloadProgress() const {
    if (!m_manifestReceived || !m_filesKnown) return 0.0f;
    return m_downloadTotal == 0 ? 1.0f : std::min(1.0f, static_cast<float>(static_cast<double>(m_downloadDone) / static_cast<double>(m_downloadTotal)));
}

// -----------------------------------------------------------------------------
// Every frame
// -----------------------------------------------------------------------------

void CollabSession::Update(const CollabLocalState& local, float dt) {
    if (!IsActive()) return;
    m_now += dt;
    if (local.playing && !m_local.playing && IsLive()) SendLocalChanges(true, true); // Nothing is sent during Play
    m_local = local;
    if (local.playing) { m_local.selected = m_local.editedScript = 0; m_local.alsoSelected.clear(); m_local.interacting = false; } // Play has its own world

    for (NetEvent& event : m_net->Poll()) {
        HandleEvent(event);
        if (!IsActive()) return;
    }
    UpdateFiles();
    SendFiles();
    if (!IsActive()) return;

    for (auto it = m_peers.begin(); IsHost() && it != m_peers.end(); ++it) {
        if (it->second.stage == Stage::Greeting && m_now - it->second.since > 20.0) {
            m_net->Close(it->first, NetCloseReason::WrongVersion); // Not a StudioVelvet
            it->second.since = m_now;
        }
    }
    if (!IsLive()) return;

    const bool released = m_wasInteracting && !m_local.interacting;
    m_wasInteracting = m_local.interacting;
    if (!m_local.playing && (released || m_now >= m_nextSync)) {
        m_nextSync = m_now + kSyncInterval;
        SendLocalChanges(released);
        if (!m_repair.empty()) {
            ByteWriter w = Message(Msg::Repair);
            w.Number(static_cast<uint32_t>(m_repair.size()));
            for (const uint64_t uuid : std::exchange(m_repair, {})) w.Number(uuid);
            Broadcast(w.Take());
        }
    }

    std::vector<uint64_t> wants;
    std::unordered_set<uint64_t> wanted;
    auto want = [&](uint64_t id) {
        const entt::entity e = m_world.FindByUuid(id);
        const bool shared = e != entt::null && (e == m_world.GetDataModel() || e == m_world.GetWorkspace() || e == m_world.GetStarterGui() || e == m_world.GetReplicatedStorage() || e == m_world.GetServerStorage());
        if (id != 0 && !shared && wants.size() < kMaxLocks && wanted.insert(id).second) wants.push_back(id);
    };
    want(m_local.selected);
    want(m_local.editedScript);
    for (const uint64_t id : m_local.alsoSelected) want(id);
    if (wants != m_sentWants) {
        m_sentWants = wants;
        if (IsHost()) {
            SetWants(kHostId, wants);
        } else {
            ByteWriter w = Message(Msg::LockWants);
            w.Number(static_cast<uint32_t>(wants.size()));
            for (const uint64_t id : wants) w.Number(id);
            Broadcast(w.Take());
        }
    }

    if (m_now >= m_nextLive) { m_nextLive = std::max(m_nextLive + kSyncInterval, m_now); SendLive(); }
    if (IsHost() && m_now >= m_nextUsers) { m_nextUsers = m_now + 2.0; SendUsers(); }

    // Glide between the 20 updates per second
    const float blend = 1.0f - std::exp(-dt * 14.0f);
    for (auto& [id, user] : m_users) {
        user.camera.position = glm::mix(user.camera.position, user.cameraTarget.position, blend);
        user.camera.yawDeg += std::remainder(user.cameraTarget.yawDeg - user.camera.yawDeg, 360.0f) * blend;
        user.camera.pitchDeg = glm::mix(user.camera.pitchDeg, user.cameraTarget.pitchDeg, blend);
        user.camera.fovDeg = user.cameraTarget.fovDeg;
    }
}

void CollabSession::HandleEvent(NetEvent& event) {
    if (event.type == NetEvent::Type::Connected) {
        Peer& peer = m_peers[event.peer];
        peer.since = m_now;
        if (!IsHost()) return; // The host speaks first
        std::random_device random;
        for (int i = 0; i < 16; ++i) peer.nonce += static_cast<char>(random());
        ByteWriter w = Message(Msg::Hello);
        w.Number(kProtocol).Text(VELVET_ENGINE_VERSION).Text(peer.nonce);
        m_net->Send(event.peer, w.Take());
        return;
    }

    if (event.type == NetEvent::Type::Disconnected) {
        m_lastCloseReason = event.reason;
        if (IsHost()) {
            if (event.reason == NetCloseReason::HostConflict) {
                End(Explain(NetCloseReason::HostConflict, false, !m_code.empty()));
            } else {
                RemovePeer(event.peer, event.reason == NetCloseReason::Lost ? " lost the connection." : " left.");
            }
        } else {
            End(Explain(event.reason, m_peers.contains(event.peer), !m_code.empty()));
        }
        return;
    }

    const auto it = m_peers.find(event.peer);
    if (it == m_peers.end()) return;
    ByteReader in(event.data);
    const bool ok = IsHost() ? HandleHostMessage(event.peer, it->second, in) : HandleClientMessage(event.peer, it->second, in);
    if (ok || !IsActive()) return;
    if (IsHost()) {
        m_net->Close(event.peer, NetCloseReason::BadData);
        RemovePeer(event.peer, " was disconnected: unexpected data.");
    } else {
        End(Explain(NetCloseReason::BadData, true, !m_code.empty()));
    }
}

void CollabSession::RemovePeer(PeerId id, const std::string& what) {
    const auto it = m_peers.find(id);
    if (it == m_peers.end()) return;
    const UserId user = it->second.user;
    m_peers.erase(it);
    if (user == 0) return;
    const std::string name = m_users.contains(user) ? m_users[user].name : "Someone";
    m_users.erase(user);
    m_wants.erase(user);
    m_opsTick.erase(user);
    m_liveOf.erase(user);
    UpdateLocks();
    SendUsers();
    AddChat(0, name + what);
    Broadcast(Message(Msg::Chat).Number(UserId(0)).Text(name + what).Take());
}

void CollabSession::Broadcast(const Bytes& message, PeerId except, bool alsoDownloading) {
    for (const auto& [id, peer] : m_peers) {
        if (id == except || peer.stage == Stage::Greeting || (peer.stage == Stage::Downloading && !alsoDownloading)) continue;
        m_net->Send(id, message);
    }
}

// -----------------------------------------------------------------------------
// Messages to the host
// -----------------------------------------------------------------------------

bool CollabSession::HandleHostMessage(PeerId id, Peer& peer, ByteReader& in) {
    const auto type = in.Number<uint8_t>();

    if (peer.stage == Stage::Greeting) {
        if (type != static_cast<uint8_t>(Msg::JoinRequest) || peer.user != 0) return false;
        const auto protocol = in.Number<uint32_t>();
        const std::string version = in.Text(64);
        if (protocol != kProtocol || version != VELVET_ENGINE_VERSION) { m_net->Close(id, NetCloseReason::WrongVersion); return true; }
        const std::string proof = in.Text(64);
        CollabUser user;
        user.name = CleanText(in.Text(256), 32);
        user.color = ReadColor(in);
        if (!in.Ok()) return false;
        if (proof != PasswordProof(peer.nonce, m_password)) { m_net->Close(id, NetCloseReason::WrongPassword); return true; }
        if (m_users.size() >= kMaxUsers) { m_net->Close(id, NetCloseReason::RoomFull); return true; }

        if (user.name.empty()) user.name = "Guest";
        const std::string base = user.name;
        auto taken = [&] { return std::any_of(m_users.begin(), m_users.end(), [&](const auto& u) { return u.second.name == user.name; }); };
        for (int i = 2; taken(); ++i) user.name = base + " (" + std::to_string(i) + ")";
        user.id = peer.user = m_nextUser++;
        m_users[user.id] = user;
        peer.stage = Stage::Downloading;

        ByteWriter w = Message(Msg::Welcome);
        w.Number(user.id).Text(SerializeProjectConfig(m_config)).Bool(m_filesKnown).Number(static_cast<uint32_t>(m_files.size()));
        for (const auto& [path, info] : m_files) WriteInfo(w, path, info);
        m_net->Send(id, w.Take());
        SendUsers();
        return true;
    }

    switch (static_cast<Msg>(type)) {
        case Msg::Ready: {
            if (peer.stage != Stage::Downloading) return false;
            peer.stage = Stage::Live;
            SendLocalChanges(true, true); // So the snapshot has nothing the others do not have
            SendSnapshot(id);
            SendUsers();
            SendLocks();
            const std::string text = m_users[peer.user].name + " joined.";
            AddChat(0, text);
            Broadcast(Message(Msg::Chat).Number(UserId(0)).Text(text).Take(), id);
            return true;
        }
        case Msg::Ops: {
            const auto tick = in.Number<uint32_t>(), seen = in.Number<uint32_t>();
            SceneOps ops;
            if (peer.stage != Stage::Live || !ReadSceneOps(in, ops)) return false;
            AcceptOps(id, peer, ops, tick, seen);
            return true;
        }
        case Msg::Repair: {
            const auto count = in.Number<uint32_t>();
            SceneOps answer;
            for (uint32_t i = 0; i < count && in.Ok(); ++i) {
                SceneOp missing;
                missing.type = SceneOp::Type::Create;
                missing.uuid = in.Number<uint64_t>();
                for (SceneOp& op : Correction(missing)) answer.push_back(std::move(op));
            }
            if (!in.Ok() || peer.stage != Stage::Live) return false;
            SendOpsTo(id, peer, kHostId, m_tick, answer);
            return true;
        }
        case Msg::LockWants: {
            const auto count = in.Number<uint32_t>();
            if (count > kMaxLocks) return false;
            std::vector<uint64_t> wants;
            for (uint32_t i = 0; i < count; ++i) wants.push_back(in.Number<uint64_t>());
            if (!in.Ok()) return false;
            std::erase_if(wants, [&](uint64_t w) { return w == 0 || (w < kFirstRandomUuid && w != m_world.GetUuid(m_world.GetLighting()) && w != m_world.GetUuid(m_world.GetSoundService())); });
            SetWants(peer.user, std::move(wants));
            return true;
        }
        case Msg::Live: {
            const auto rest = in.Rest();
            if (peer.stage != Stage::Live) return true;
            ByteReader live(rest);
            const auto tick = live.Number<uint32_t>();
            const bool playing = live.Bool();
            const SceneCamera camera = ReadCamera(live);
            Drags drags;
            if (!ReadDrags(live, drags)) return false;
            std::erase_if(drags, [&](const auto& d) { return !Owns(peer.user, d.first); });
            ApplyLive(peer.user, camera, playing, tick, drags);
            ByteWriter w; // Written again, so a refused drag is not passed on
            w.Number(tick).Bool(playing);
            WriteCamera(w, camera);
            WriteDrags(w, drags);
            m_liveOf[peer.user] = w.Take();
            return true;
        }
        case Msg::Chat: {
            const std::string text = CleanText(in.Text(kMaxChat * 4), kMaxChat);
            if (!in.Ok()) return false;
            if (text.empty()) return true;
            AddChat(peer.user, text);
            Broadcast(Message(Msg::Chat).Number(peer.user).Text(text).Take());
            return true;
        }
        case Msg::SaveRequest:
            if (peer.stage == Stage::Live && m_callbacks.saveScene) {
                const std::string text = m_callbacks.saveScene() ? m_users[peer.user].name + " saved the scene."
                                                                 : "Could not save. The host has to use Save Scene As once first.";
                AddChat(0, text);
                Broadcast(Message(Msg::Chat).Number(UserId(0)).Text(text).Take());
            }
            return true;
        case Msg::FileOffer: case Msg::FileRequest: case Msg::FileBegin: case Msg::FileData: case Msg::FileGone:
            return HandleFileMessage(id, peer, type, in);
        default:
            return false;
    }
}

void CollabSession::AcceptOps(PeerId id, Peer& peer, const SceneOps& ops, uint32_t tick, uint32_t seen) {
    m_opsTick[peer.user] = std::max(m_opsTick[peer.user], tick);
    if (!m_local.playing) { // Our own newest edits come first in the order
        SceneOps mine = m_sync.TakeStructureChanges(m_world);
        for (const SceneOp& op : ops) for (SceneOp& change : m_sync.TakePropertyChanges(m_world, op.uuid, IsDragging(op.uuid))) mine.push_back(std::move(change));
        SendOps(mine);
    }

    auto lockedByOther = [&](uint64_t uuid) {
        const auto it = m_locks.find(uuid);
        return it != m_locks.end() && it->second != peer.user;
    };
    SceneOps accepted, echo, refused;
    for (const SceneOp& op : ops) {
        const entt::entity e = m_world.FindByUuid(op.uuid);
        bool allowed = !lockedByOther(op.uuid);
        if (op.type == SceneOp::Type::Create && e != entt::null) allowed = false;
        if (allowed && op.type == SceneOp::Type::Delete) {
            for (const SceneOp& child : SceneSync::DescribeSubtree(m_world, op.uuid)) allowed = allowed && !lockedByOther(child.uuid);
        }
        if (!allowed || !m_sync.Apply(m_world, op, m_callbacks.beforeDestroy)) {
            refused.push_back(op);
            continue;
        }
        accepted.push_back(op);
        // They did not know about a newer edit of the same Instance, which will replace theirs when it
        // arrives. Hearing their own edit back after it makes sure everyone ends up with the same result.
        // A delete is always confirmed: a description that is on its way would bring the Instance back.
        const auto touched = peer.touched.find(op.uuid);
        if (op.type == SceneOp::Type::Delete || (touched != peer.touched.end() && touched->second > seen)) echo.push_back(op);
    }
    m_teammateEdits += accepted.size();
    for (auto& [other, p] : m_peers) if (other != id && p.stage == Stage::Live) SendOpsTo(other, p, peer.user, tick, accepted);
    // Only now, so that it describes the scene after all of these edits
    for (const SceneOp& op : refused) for (SceneOp& fix : Correction(op)) echo.push_back(std::move(fix));
    SendOpsTo(id, peer, kHostId, m_tick, echo);
}

void CollabSession::SendOpsTo(PeerId id, Peer& peer, UserId author, uint32_t tick, const SceneOps& ops) {
    if (ops.empty()) return;
    ++peer.opsSent;
    for (const SceneOp& op : ops) peer.touched[op.uuid] = peer.opsSent;
    ByteWriter w = Message(Msg::Ops);
    w.Number(author).Number(tick);
    WriteSceneOps(w, ops);
    m_net->Send(id, w.Take());
}

// What a teammate needs to undo an edit that was refused
SceneOps CollabSession::Correction(const SceneOp& rejected) const {
    const entt::entity e = m_world.FindByUuid(rejected.uuid);
    SceneOp fix;
    fix.uuid = rejected.uuid;
    if (e == entt::null) {
        fix.type = SceneOp::Type::Delete;
        return {fix};
    }
    if (rejected.type == SceneOp::Type::SetProperties) {
        for (auto& property : SerializeInstanceProperties(m_world, e)) {
            const bool changed = std::any_of(rejected.properties.begin(), rejected.properties.end(), [&](const auto& p) { return p.first == property.first; });
            if (changed) fix.properties.push_back(std::move(property));
        }
        const auto* terrain = m_world.Registry().try_get<TerrainComponent>(e);
        for (const auto& [key, json] : rejected.properties) {
            if (key != "terrainGrid" || !terrain || !terrain->grid) continue;
            // The same rectangle as it is here. All of it if theirs has another resolution or makes no sense.
            const auto change = json.size() > 2 ? PeekTerrainText(json.substr(1, json.size() - 2)) : std::nullopt;
            const bool whole = !change || change->resolution != terrain->grid->Resolution();
            fix.properties.emplace_back(key, JsonEscape(whole ? EncodeTerrainText(*terrain->grid) : EncodeTerrainText(*terrain->grid, *change)));
        }
        return {fix};
    }
    return SceneSync::DescribeSubtree(m_world, rejected.uuid); // Creating what exists already updates it
}

// -----------------------------------------------------------------------------
// Messages from the host
// -----------------------------------------------------------------------------

bool CollabSession::HandleClientMessage(PeerId id, Peer& peer, ByteReader& in) {
    const auto type = in.Number<uint8_t>();
    switch (static_cast<Msg>(type)) {
        case Msg::Hello: {
            const auto protocol = in.Number<uint32_t>();
            const std::string version = in.Text(64);
            if (protocol != kProtocol || version != VELVET_ENGINE_VERSION) {
                End("The host uses StudioVelvet " + CleanText(version, 20) + ", this is " VELVET_ENGINE_VERSION ". Both need the same version.");
                return true;
            }
            const std::string nonce = in.Text(64);
            if (!in.Ok() || peer.stage != Stage::Greeting) return false;
            ByteWriter w = Message(Msg::JoinRequest);
            w.Number(kProtocol).Text(VELVET_ENGINE_VERSION).Text(PasswordProof(nonce, m_password)).Text(m_userName).Vec3(m_color);
            m_net->Send(id, w.Take());
            return true;
        }
        case Msg::Welcome: {
            if (peer.stage != Stage::Greeting) return false;
            m_myId = in.Number<UserId>();
            std::string error;
            ProjectConfig config;
            if (!ParseProjectConfig(in.Text(64 * 1024), config, error)) return false;
            const bool complete = in.Bool();
            const auto count = in.Number<uint32_t>();
            for (uint32_t i = 0; i < count && in.Ok(); ++i) {
                std::string path;
                AssetInfo info;
                if (!ReadInfo(in, path, info)) return false;
                m_hostManifest[path] = info;
            }
            if (!in.Ok()) return false;
            m_manifestReceived = complete; // Otherwise the host is still looking through its files and offers them next
            m_config = config;
            peer.stage = Stage::Live; // The host always counts as live to us
            m_state = State::Downloading;
            const auto root = m_callbacks.openProjectCopy(config, error);
            if (!root) { End(error.empty() ? "Could not create a local copy of the project." : error); return true; }
            m_root = *root;
            m_scanner.Start(m_root);
            return true;
        }
        case Msg::Snapshot: {
            const std::string scenePath = in.Text(1024);
            const std::string text = in.Text(kMaxSceneText);
            World loaded;
            SceneCamera camera;
            std::string error;
            if (!in.Ok() || (m_state != State::Downloading && m_state != State::Joined) || !DeserializeScene(text, loaded, camera, error)) return false;
            m_state = State::Joined;
            m_scenePath = IsSyncedPath(scenePath) ? scenePath : "";
            m_sentWants.clear();
            m_repair.clear();
            m_opsTick.clear();
            for (entt::entity e : loaded.Registry().view<InstanceComponent>()) SceneSync::DropOutsidePaths(loaded, e);
            m_callbacks.sceneLoaded(loaded, camera, m_scenePath);
            m_sync.Reset(m_world);
            return true;
        }
        case Msg::Users: {
            const auto count = in.Number<uint32_t>();
            std::map<UserId, CollabUser> users;
            for (uint32_t i = 0; i < count && in.Ok(); ++i) {
                const auto user = in.Number<UserId>();
                CollabUser u = m_users.contains(user) ? m_users[user] : CollabUser{};
                u.id = user;
                u.name = CleanText(in.Text(256), 64);
                u.color = ReadColor(in);
                u.pingMs = in.Number<uint32_t>();
                users[user] = u;
            }
            if (!in.Ok()) return false;
            m_users = std::move(users);
            return true;
        }
        case Msg::Locks: {
            const auto count = in.Number<uint32_t>();
            std::unordered_map<uint64_t, UserId> locks;
            for (uint32_t i = 0; i < count && in.Ok(); ++i) {
                const auto uuid = in.Number<uint64_t>();
                locks[uuid] = in.Number<UserId>();
            }
            if (!in.Ok()) return false;
            m_locks = std::move(locks);
            return true;
        }
        case Msg::Ops: {
            const auto author = in.Number<UserId>();
            const auto tick = in.Number<uint32_t>();
            SceneOps ops;
            if (!ReadSceneOps(in, ops)) return false;
            if (m_state == State::Joined) {
                m_opsTick[author] = std::max(m_opsTick[author], tick);
                ApplyRemote(ops);
            }
            // Counted like Peer::opsSent on the host. Only now: ApplyRemote first sends edits made without knowing these.
            ++m_opsReceived;
            return true;
        }
        case Msg::Live: {
            const auto count = in.Number<uint32_t>();
            for (uint32_t i = 0; i < count && in.Ok(); ++i) {
                const auto user = in.Number<UserId>();
                const auto tick = in.Number<uint32_t>();
                const bool playing = in.Bool();
                const SceneCamera camera = ReadCamera(in);
                Drags drags;
                if (ReadDrags(in, drags) && user != m_myId && m_state == State::Joined) ApplyLive(user, camera, playing, tick, drags);
            }
            return in.Ok();
        }
        case Msg::Chat: {
            const auto from = in.Number<UserId>();
            const std::string text = CleanText(in.Text(kMaxChat * 4), kMaxChat);
            if (!in.Ok()) return false;
            AddChat(from, text);
            return true;
        }
        case Msg::SceneSaved: {
            m_scenePath = in.Text(1024);
            if (!in.Ok() || !IsSyncedPath(m_scenePath)) return false;
            if (m_callbacks.sceneSaved) m_callbacks.sceneSaved(m_scenePath);
            return true;
        }
        case Msg::FilesListed:
            m_manifestReceived = true;
            return true;
        case Msg::FileOffer: case Msg::FileRequest: case Msg::FileBegin: case Msg::FileData: case Msg::FileGone:
            return HandleFileMessage(id, peer, type, in);
        default:
            return false;
    }
}

void CollabSession::ApplyRemote(const SceneOps& ops) {
    // Send our own unsent edits of the same things first, so the host sees both
    if (!m_local.playing) {
        SceneOps mine = m_sync.TakeStructureChanges(m_world);
        for (const SceneOp& op : ops) for (SceneOp& change : m_sync.TakePropertyChanges(m_world, op.uuid, IsDragging(op.uuid))) mine.push_back(std::move(change));
        SendOps(mine);
    }
    for (const SceneOp& op : ops) {
        const bool applied = m_sync.Apply(m_world, op, m_callbacks.beforeDestroy);
        // Does not fit, e.g. because we just deleted the group it was moved out of. By the time the
        // host reads our question it also knows about our edit, so its answer is the final state.
        if (!applied && op.type != SceneOp::Type::Delete && op.uuid >= kFirstRandomUuid) m_repair.insert(op.uuid);
    }
    m_teammateEdits += ops.size();
}

// -----------------------------------------------------------------------------
// Scene edits
// -----------------------------------------------------------------------------

void CollabSession::SendLocalChanges(bool released, bool everything) {
    if (m_local.playing) return;
    SceneOps ops = m_sync.TakeStructureChanges(m_world);
    auto add = [&](SceneOps&& more) { for (SceneOp& op : more) ops.push_back(std::move(op)); };

    // A drag is shown to others through live updates. The final position is sent on release.
    const bool dragging = m_local.interacting && !released;
    if (!dragging || m_now >= m_nextFields) {
        m_nextFields = m_now + kFieldInterval;
        for (const uint64_t id : {m_local.selected, m_local.editedScript}) add(m_sync.TakePropertyChanges(m_world, id, IsDragging(id) && dragging));
        for (const uint64_t id : m_local.alsoSelected) add(m_sync.TakePropertyChanges(m_world, id, dragging));
    }
    if (!dragging) add(m_sync.TakeNextPropertyChanges(m_world, everything ? SIZE_MAX : 64));
    SendOps(ops);
}

void CollabSession::SendOps(const SceneOps& ops) {
    if (ops.empty()) return;
    ByteWriter w = Message(Msg::Ops);
    w.Number(m_tick).Number(m_opsReceived);
    WriteSceneOps(w, ops);
    if (w.Size() > NetTransport::kMaxMessage) { // Pasting a huge model: one message per Instance
        if (ops.size() > 1) for (const SceneOp& op : ops) SendOps({op});
        else Logger::Error("An edit is too large to send to teammates.");
        return;
    }
    if (!IsHost()) return Broadcast(w.Take());
    for (auto& [id, peer] : m_peers) if (peer.stage == Stage::Live) SendOpsTo(id, peer, kHostId, m_tick, ops);
}

void CollabSession::SendSnapshot(PeerId id) {
    const std::string scene = SerializeScene(m_world, m_local.camera, true);
    if (scene.size() > kMaxSceneText) { Logger::Error("The scene is too large for Team Create."); return; }
    ByteWriter w = Message(Msg::Snapshot);
    w.Text(m_scenePath).Text(scene);
    m_net->Send(id, w.Take());
}

void CollabSession::SceneReplaced(const std::string& scenePath) {
    if (!IsHost()) return;
    m_scenePath = scenePath;
    m_sync.Reset(m_world);
    m_wants.clear();
    m_sentWants.clear();
    m_opsTick.clear();
    for (const auto& [id, peer] : m_peers) if (peer.stage == Stage::Live) SendSnapshot(id);
    UpdateLocks();
}

void CollabSession::SceneSaved(const std::string& scenePath) {
    if (!IsHost()) return;
    m_scenePath = scenePath;
    Broadcast(Message(Msg::SceneSaved).Text(scenePath).Take());
    m_scanner.ScanNow();
}

void CollabSession::RequestSave() {
    if (m_state != State::Joined) return;
    SendLocalChanges(true, true);
    Broadcast(Message(Msg::SaveRequest).Take());
}

// -----------------------------------------------------------------------------
// Cameras and drag previews
// -----------------------------------------------------------------------------

void CollabSession::SendLive() {
    ++m_tick;
    Drags drags;
    auto addDrag = [&](uint64_t uuid) {
        const entt::entity e = m_world.FindByUuid(uuid);
        if (e == entt::null || drags.size() >= kMaxDrags || m_world.IsProtectedService(e) || !Owns(m_myId, uuid)) return;
        if (const auto* c = m_world.Registry().try_get<TransformComponent>(e)) drags.emplace_back(uuid, TransformValue{c->position, c->rotation, c->size});
    };
    if (m_local.interacting) {
        addDrag(m_local.selected);
        for (const uint64_t uuid : m_local.alsoSelected) addDrag(uuid);
    }
    ByteWriter mine;
    mine.Number(m_tick).Bool(m_local.playing);
    WriteCamera(mine, m_local.camera);
    WriteDrags(mine, drags);
    const Bytes state = mine.Take();

    // Nothing moved: once a second is enough
    Bytes everything(state.begin() + sizeof(m_tick), state.end());
    if (IsHost()) for (const auto& [user, live] : m_liveOf) everything.insert(everything.end(), live.begin() + sizeof(m_tick), live.end());
    if (everything == m_sentLive && m_now < m_nextFullLive) return;
    m_sentLive = std::move(everything);
    m_nextFullLive = m_now + 1.0;

    if (!IsHost()) {
        ByteWriter w = Message(Msg::Live);
        w.Raw(state.data(), state.size());
        if (!m_peers.empty()) m_net->Send(m_peers.begin()->first, w.Take(), NetChannel::Live);
        return;
    }
    ByteWriter w = Message(Msg::Live);
    w.Number(static_cast<uint32_t>(m_liveOf.size() + 1)).Number(kHostId).Raw(state.data(), state.size());
    for (const auto& [user, live] : m_liveOf) w.Number(user).Raw(live.data(), live.size());
    const Bytes message = w.Take();
    for (const auto& [id, peer] : m_peers) if (peer.stage == Stage::Live) m_net->Send(id, message, NetChannel::Live);
}

bool CollabSession::IsDragging(uint64_t uuid) const {
    return m_local.interacting && (uuid == m_local.selected || std::find(m_local.alsoSelected.begin(), m_local.alsoSelected.end(), uuid) != m_local.alsoSelected.end());
}

void CollabSession::WriteDrags(ByteWriter& out, const Drags& drags) {
    out.Number(static_cast<uint8_t>(drags.size()));
    for (const auto& [uuid, t] : drags) out.Number(uuid).Vec3(t.position).Quat(t.rotation).Vec3(t.size);
}

bool CollabSession::ReadDrags(ByteReader& in, Drags& drags) {
    const auto count = in.Number<uint8_t>();
    for (uint8_t i = 0; i < count && in.Ok(); ++i) {
        const auto uuid = in.Number<uint64_t>();
        TransformValue t;
        t.position = in.Vec3(); t.rotation = in.Quat(); t.size = in.Vec3();
        drags.emplace_back(uuid, t);
    }
    return in.Ok() && count <= kMaxDrags;
}

void CollabSession::ApplyLive(UserId user, const SceneCamera& camera, bool playing, uint32_t tick, const Drags& drags) {
    const auto it = m_users.find(user);
    if (it == m_users.end()) return;
    CollabUser& u = it->second;
    if (!u.hasCamera) u.camera = camera;
    u.hasCamera = true;
    u.cameraTarget = camera;
    u.playing = playing;
    if (tick <= m_opsTick[user]) return;
    for (const auto& [uuid, transform] : drags) if (!Owns(m_myId, uuid)) m_sync.ApplyTransform(m_world, uuid, transform);
}

// -----------------------------------------------------------------------------
// Locks, users and chat
// -----------------------------------------------------------------------------

void CollabSession::SetWants(UserId user, std::vector<uint64_t> wants) {
    m_wants[user] = std::move(wants);
    UpdateLocks();
}

// First come, first served. Whoever has a lock keeps it until they let go.
void CollabSession::UpdateLocks() {
    if (!IsHost()) return;
    auto wanted = [&](UserId user, uint64_t id) {
        const auto it = m_wants.find(user);
        return it != m_wants.end() && std::find(it->second.begin(), it->second.end(), id) != it->second.end();
    };
    auto locks = m_locks;
    std::erase_if(locks, [&](const auto& lock) { return !wanted(lock.second, lock.first); });
    for (const auto& [user, state] : m_users) {
        const auto it = m_wants.find(user);
        if (it != m_wants.end()) for (const uint64_t id : it->second) locks.try_emplace(id, user);
    }
    if (locks == m_locks) return;
    m_locks = std::move(locks);
    SendLocks();
}

void CollabSession::SendLocks() {
    ByteWriter w = Message(Msg::Locks);
    w.Number(static_cast<uint32_t>(m_locks.size()));
    for (const auto& [id, user] : m_locks) w.Number(id).Number(user);
    Broadcast(w.Take());
}

const CollabUser* CollabSession::LockedByOther(uint64_t id) const {
    const auto it = m_locks.find(id);
    if (it == m_locks.end() || it->second == m_myId) return nullptr;
    const auto user = m_users.find(it->second);
    return user != m_users.end() ? &user->second : nullptr;
}

const CollabUser* CollabSession::SubtreeLockedByOther(uint64_t uuid) const {
    if (m_locks.empty()) return nullptr;
    if (const CollabUser* user = LockedByOther(uuid)) return user;
    const entt::entity root = m_world.FindByUuid(uuid);
    for (const auto& [id, owner] : m_locks) {
        const entt::entity e = m_world.FindByUuid(id);
        if (owner != m_myId && e != entt::null && root != entt::null && m_world.IsDescendantOf(e, root)) return LockedByOther(id);
    }
    return nullptr;
}

void CollabSession::SendUsers() {
    if (!IsHost()) return;
    ByteWriter w = Message(Msg::Users);
    for (const auto& [id, peer] : m_peers) if (peer.user != 0) m_users[peer.user].pingMs = m_net->PingMs(id);
    w.Number(static_cast<uint32_t>(m_users.size()));
    for (const auto& [id, user] : m_users) w.Number(id).Text(user.name).Vec3(user.color).Number(user.pingMs);
    Broadcast(w.Take(), 0, true);
}

void CollabSession::Kick(UserId user) {
    for (const auto& [id, peer] : m_peers) {
        if (!IsHost() || peer.user != user) continue;
        m_net->Close(id, NetCloseReason::Kicked);
        RemovePeer(id, " was removed by the host.");
        return;
    }
}

void CollabSession::SendChat(const std::string& text) {
    const std::string clean = CleanText(text, kMaxChat);
    if (clean.empty() || !IsLive()) return;
    if (IsHost()) {
        AddChat(kHostId, clean);
        Broadcast(Message(Msg::Chat).Number(kHostId).Text(clean).Take());
    } else {
        Broadcast(Message(Msg::Chat).Text(clean).Take()); // Comes back from the host, in the same order for everyone
    }
}

void CollabSession::AddChat(UserId from, const std::string& text) {
    ChatLine line;
    line.from = from;
    line.text = text;
    if (const auto it = m_users.find(from); it != m_users.end()) { line.name = it->second.name; line.color = it->second.color; }
    m_chat.push_back(std::move(line));
    if (m_chat.size() > 300) m_chat.pop_front();
}

// -----------------------------------------------------------------------------
// Files
// -----------------------------------------------------------------------------

void CollabSession::OfferFile(PeerId id, const std::string& path, const AssetInfo& info) {
    ByteWriter w = Message(Msg::FileOffer);
    WriteInfo(w, path, info);
    m_net->Send(id, w.Take());
}

void CollabSession::UpdateFiles() {
    auto scan = m_scanner.TakeResult();

    if (scan && !m_filesKnown) {
        m_files = std::move(*scan);
        m_filesKnown = true;
        if (IsHost()) {
            // Teammates who asked before we were ready
            for (auto& [id, peer] : m_peers) if (peer.stage == Stage::Downloading) {
                for (const auto& [path, info] : m_files) OfferFile(id, path, info);
                m_net->Send(id, Message(Msg::FilesListed).Take());
            }
        }
    } else if (scan) {
        // Deleted files are not deleted for others: too easy to lose work that way
        for (const auto& [path, info] : *scan) {
            const auto known = m_files.find(path);
            if (known != m_files.end() && known->second == info) continue;
            m_files[path] = info;
            if (!IsLive() || (!IsHost() && path == m_scenePath)) continue; // The host saves the open scene
            for (const auto& [id, peer] : m_peers) if (peer.stage != Stage::Greeting) OfferFile(id, path, info);
        }
    }

    if (m_state != State::Downloading || !m_filesKnown || !m_manifestReceived || m_peers.empty()) return;
    auto& [id, host] = *m_peers.begin();
    if (!m_manifestCompared) {
        m_manifestCompared = true;
        const AssetManifest theirs = std::exchange(m_hostManifest, {});
        for (auto it = m_files.begin(); it != m_files.end(); ) {
            if (theirs.contains(it->first)) { ++it; continue; }
            MoveToReplaced(m_root, it->first); // Left over from an earlier session
            it = m_files.erase(it);
        }
        for (const auto& [path, info] : theirs) {
            const auto mine = m_files.find(path);
            if (mine != m_files.end() && mine->second.hash == info.hash) continue;
            host.wanted[path] = info;
            m_downloadTotal += info.size;
            m_net->Send(id, Message(Msg::FileRequest).Text(path).Take());
        }
        m_scanner.ScanNow();
    }
    if (host.wanted.empty() && !m_readySent) {
        m_readySent = true;
        m_net->Send(id, Message(Msg::Ready).Take());
    }
}

bool CollabSession::HandleFileMessage(PeerId id, Peer& peer, uint8_t type, ByteReader& in) {
    switch (static_cast<Msg>(type)) {
        case Msg::FileOffer: {
            std::string path;
            AssetInfo info;
            if (!ReadInfo(in, path, info)) return false;
            if (!m_manifestReceived && !IsHost()) { m_hostManifest[path] = info; return true; }
            const auto mine = m_files.find(path);
            if (mine != m_files.end() && mine->second == info) { peer.wanted.erase(path); return true; }
            if (IsHost()) {
                const auto lock = m_locks.find(FileLockId(path));
                const bool locked = lock != m_locks.end() && lock->second != peer.user;
                if (locked || path == m_scenePath) { // Send ours back
                    if (mine != m_files.end()) OfferFile(id, path, mine->second);
                    return true;
                }
            }
            peer.wanted[path] = info;
            if (m_state == State::Downloading) m_downloadTotal += info.size;
            m_net->Send(id, Message(Msg::FileRequest).Text(path).Take());
            return true;
        }
        case Msg::FileRequest: {
            const std::string path = in.Text(1024);
            if (!in.Ok() || !IsSyncedPath(path)) return false;
            if (m_files.contains(path) && peer.requested.size() < 100000) peer.requested.push_back(path);
            return true;
        }
        case Msg::FileGone:
            peer.wanted.erase(in.Text(1024));
            return in.Ok();
        case Msg::FileBegin: {
            const auto transfer = in.Number<uint32_t>();
            std::string path;
            AssetInfo info;
            if (!ReadInfo(in, path, info)) return false;
            const auto wanted = peer.wanted.find(path);
            peer.receivingId = wanted != peer.wanted.end() ? transfer : 0;
            peer.receivingPath = path;
            peer.receivingInfo = info;
            peer.receivingData.clear();
            break;
        }
        case Msg::FileData: {
            const auto transfer = in.Number<uint32_t>();
            const auto data = in.Rest();
            if (!in.Ok()) return false;
            if (transfer != peer.receivingId || transfer == 0) return true;
            if (peer.receivingData.size() + data.size() > peer.receivingInfo.size) return false;
            peer.receivingData.append(reinterpret_cast<const char*>(data.data()), data.size());
            if (m_state == State::Downloading) m_downloadDone += data.size();
            break;
        }
        default:
            return false;
    }

    // Complete?
    if (peer.receivingId == 0 || peer.receivingData.size() != peer.receivingInfo.size) return true;
    peer.receivingId = 0;
    const std::string path = peer.receivingPath;
    const std::string data = std::exchange(peer.receivingData, {});
    const auto wanted = peer.wanted.find(path);
    if (wanted == peer.wanted.end()) return true; // Changed back meanwhile
    const AssetInfo info{HashBytes(data), data.size()};
    if (!(info == peer.receivingInfo)) return false;
    // Different from what was offered = it changed meanwhile, so another offer or file follows
    if (wanted->second == info) peer.wanted.erase(wanted);
    if (!WriteReceivedFile(m_root, path, data)) {
        Logger::Error("Could not write a file from a teammate: " + path);
        if (m_state == State::Downloading) End("Could not write " + path + ". Is the disk full?");
        return true;
    }
    m_files[path] = info;
    m_scanner.ScanNow();
    if (IsHost()) for (const auto& [other, p] : m_peers) if (p.stage != Stage::Greeting) OfferFile(other, path, info);
    if (IsLive()) {
        Logger::Info("Received " + path + (m_users.contains(peer.user) ? " from " + m_users[peer.user].name : std::string()));
        if (m_callbacks.assetChanged) m_callbacks.assetChanged(path);
    }
    return true;
}

void CollabSession::SendFiles() {
    for (auto& [id, peer] : m_peers) {
        while (m_net->UnsentBytes(id) < kMaxInFlight && (peer.sending || !peer.requested.empty())) {
            if (!peer.sending) {
                Transfer t;
                t.path = peer.requested.front();
                peer.requested.pop_front();
                t.id = m_nextTransfer++;
                const auto file = ResolveInside(m_root, t.path);
                if (!file || !ReadFile(*file, t.data) || t.data.size() > kMaxSyncedFile) {
                    Logger::Warn("Could not send " + t.path + " to a teammate.");
                    m_net->Send(id, Message(Msg::FileGone).Text(t.path).Take());
                    continue;
                }
                ByteWriter w = Message(Msg::FileBegin);
                w.Number(t.id);
                WriteInfo(w, t.path, AssetInfo{HashBytes(t.data), t.data.size()});
                m_net->Send(id, w.Take());
                peer.sending = std::move(t);
            }
            Transfer& t = *peer.sending;
            const size_t size = std::min(kChunkSize, t.data.size() - t.sent);
            if (size > 0) {
                ByteWriter w = Message(Msg::FileData);
                w.Number(t.id).Raw(t.data.data() + t.sent, size);
                m_net->Send(id, w.Take());
                t.sent += size;
            }
            if (t.sent >= t.data.size()) peer.sending.reset();
        }
    }
}

} // namespace velvet

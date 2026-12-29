#pragma once

// Team Create: several Studios editing one project live. One Studio hosts and decides the order of
// all edits; the others join it and send it what they change. They find each other with a join code
// (online) or an IP address (same network). Independent of the user interface:
// StudioApp calls Update() every frame and gets the callbacks below.

#include <deque>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "editor/collab/AssetSync.hpp"
#include "editor/collab/NetTransport.hpp"
#include "editor/collab/SceneSync.hpp"
#include "engine/project/Project.hpp"

namespace velvet {

using UserId = uint32_t; // The host is always 1

struct CollabUser {
    UserId id = 0;
    std::string name;
    glm::vec3 color{1.0f};
    uint32_t pingMs = 0;
    bool playing = false;
    // Where they look, smoothed between network updates
    bool hasCamera = false;
    SceneCamera camera;
    SceneCamera cameraTarget;
};

struct ChatLine {
    UserId from = 0; // 0 = Studio itself ("Bob joined")
    std::string name;
    glm::vec3 color{0.7f};
    std::string text;
};

// What this Studio is doing right now
struct CollabLocalState {
    SceneCamera camera;
    uint64_t selected = 0;      // UUID, or 0
    std::vector<uint64_t> alsoSelected; // With a multi-selection
    uint64_t editedScript = 0;  // UUID, or FileLockId() of an open project file
    bool interacting = false;   // Dragging the gizmo or typing in a field
    bool playing = false;
};

// How to reach each other
struct CollabRoute {
    std::string servers, code; // Online: see OnlineConfig.hpp, and the join code
    std::string address;      // Same network: the host's IP address...
    uint16_t port = 0;        // ...and port. 0 = online.
    std::string password;     // Same network only. Online, the code is the password.
    bool cloudMode = false;   // Enables deterministic host election beacons for Cloud Team Create
    double probeTimeoutSeconds = 0.0; // >0 overrides default CodeNotFound timeout
};

struct CollabCallbacks {
    // Joining: open the local copy of the host's project and return its folder, or nothing on failure
    std::function<std::optional<std::filesystem::path>(const ProjectConfig& config, std::string& error)> openProjectCopy;
    std::function<void(World& scene, const SceneCamera& camera, const std::string& scenePath)> sceneLoaded;
    std::function<void(const std::string& path)> assetChanged;
    std::function<void(entt::entity)> beforeDestroy;
    std::function<bool()> saveScene; // Host: save the open scene
    std::function<void(const std::string& path)> sceneSaved; // Joined: the host saved it
    std::function<void(const std::string& reason)> ended;
};

class CollabSession {
public:
    static constexpr uint16_t kDefaultPort = 7777;
    static constexpr size_t kMaxUsers = 16;
    static constexpr UserId kHostId = 1;

    enum class State { Offline, Hosting, Connecting, Downloading, Joined };

    CollabSession(World& world, CollabCallbacks callbacks) : m_world(world), m_callbacks(std::move(callbacks)) {}
    ~CollabSession() { Leave(); }

    bool Host(const CollabRoute& route, const std::string& userName, const glm::vec3& color,
              const Project& project, const std::string& scenePath, std::string& error);
    bool Join(const CollabRoute& route, const std::string& userName, const glm::vec3& color, std::string& error);
    void Leave(); // Also stops hosting. Does not call `ended`.
    void Update(const CollabLocalState& local, float dt);

    State GetState() const { return m_state; }
    bool IsActive() const { return m_state != State::Offline; }
    bool IsHost() const { return m_state == State::Hosting; }
    bool IsLive() const { return m_state == State::Hosting || m_state == State::Joined; }
    float DownloadProgress() const; // 0..1
    const std::string& JoinCode() const { return m_code; } // Empty if not online
    bool IsSlow() const { return m_net && m_net->IsSlow(); }
    NetTransport::Status Connection() const { return m_net ? m_net->GetStatus() : NetTransport::Status::Connecting; }
    NetCloseReason LastCloseReason() const { return m_lastCloseReason; }

    UserId MyId() const { return m_myId; }
    const std::map<UserId, CollabUser>& Users() const { return m_users; } // Includes this one
    const std::deque<ChatLine>& Chat() const { return m_chat; }
    void SendChat(const std::string& text);
    void Kick(UserId user);
    void RequestSave();                               // Joined: ask the host to save the scene
    void SceneReplaced(const std::string& scenePath); // Host: opened another scene
    void SceneSaved(const std::string& scenePath);    // Host
    void FilesChanged() { if (IsActive()) m_scanner.ScanNow(); } // Send them now, not at the next check

    // The teammate who is editing it, or null if it is free or ours
    const CollabUser* LockedByOther(uint64_t id) const;
    const CollabUser* SubtreeLockedByOther(uint64_t uuid) const; // Moving or deleting needs all of it
    const std::unordered_map<uint64_t, UserId>& Locks() const { return m_locks; }
    static uint64_t FileLockId(const std::string& path);

    size_t TeammateEdits() const { return m_teammateEdits; } // Counts up, to tell what happened during Play

private:
    enum class Stage { Greeting, Downloading, Live };
    struct Transfer { uint32_t id = 0; std::string path, data; size_t sent = 0; };
    struct Peer { // On the host: one per teammate. On a joined Studio: only the host.
        Stage stage = Stage::Greeting;
        UserId user = 0;
        double since = 0.0;
        std::string nonce;
        std::deque<std::string> requested; // Files to send
        std::optional<Transfer> sending;
        // A file arriving
        uint32_t receivingId = 0;
        std::string receivingPath;
        AssetInfo receivingInfo;
        std::string receivingData;
        std::map<std::string, AssetInfo> wanted;
        // On the host: which edits this teammate has not seen yet, see AcceptOps
        uint32_t opsSent = 0;
        std::unordered_map<uint64_t, uint32_t> touched; // UUID -> the last of those messages that was about it
    };

    void HandleEvent(NetEvent& event);
    bool HandleHostMessage(PeerId id, Peer& peer, ByteReader& in);  // We are the host. False = bad message
    bool HandleClientMessage(PeerId id, Peer& peer, ByteReader& in); // We joined
    bool HandleFileMessage(PeerId id, Peer& peer, uint8_t type, ByteReader& in);

    void AcceptOps(PeerId id, Peer& peer, const SceneOps& ops, uint32_t tick, uint32_t seen);
    void SendOpsTo(PeerId id, Peer& peer, UserId author, uint32_t tick, const SceneOps& ops);
    SceneOps Correction(const SceneOp& rejected) const;
    void ApplyRemote(const SceneOps& ops);
    void SendLocalChanges(bool released, bool everything = false);
    void SendOps(const SceneOps& ops);
    void SendSnapshot(PeerId id);
    void SendUsers();
    void SendLocks();
    void UpdateLocks();
    void SetWants(UserId user, std::vector<uint64_t> wants);
    using Drags = std::vector<std::pair<uint64_t, TransformValue>>; // UUID and where it is right now
    static void WriteDrags(ByteWriter& out, const Drags& drags);
    static bool ReadDrags(ByteReader& in, Drags& drags);
    void ApplyLive(UserId user, const SceneCamera& camera, bool playing, uint32_t tick, const Drags& drags);
    bool IsDragging(uint64_t uuid) const; // We are, right now
    bool Owns(UserId user, uint64_t uuid) const { const auto it = m_locks.find(uuid); return it != m_locks.end() && it->second == user; }
    void SendLive();
    void UpdateFiles();
    void SendFiles();
    void OfferFile(PeerId id, const std::string& path, const AssetInfo& info);
    void Broadcast(const Bytes& message, PeerId except = 0, bool alsoDownloading = false);
    void AddChat(UserId from, const std::string& text);
    void RemovePeer(PeerId id, const std::string& what);
    void End(const std::string& reason); // Calls `ended`

    World& m_world;
    CollabCallbacks m_callbacks;
    std::unique_ptr<NetTransport> m_net; // Set by the first Host or Join
    std::string m_code;
    AssetScanner m_scanner;
    SceneSync m_sync;
    State m_state = State::Offline;
    CollabLocalState m_local;

    std::unordered_map<PeerId, Peer> m_peers;
    std::map<UserId, CollabUser> m_users;
    UserId m_myId = 0, m_nextUser = kHostId + 1;
    std::string m_password, m_userName;
    glm::vec3 m_color{1.0f};
    ProjectConfig m_config;
    std::string m_scenePath;

    std::filesystem::path m_root;
    AssetManifest m_files;        // Last known contents of our project folder
    AssetManifest m_hostManifest; // Joining: what the host has
    bool m_filesKnown = false;
    bool m_manifestReceived = false, m_manifestCompared = false, m_readySent = false;
    uint64_t m_downloadTotal = 0, m_downloadDone = 0;
    uint32_t m_nextTransfer = 1;

    std::unordered_map<UserId, std::vector<uint64_t>> m_wants; // Host only
    std::unordered_map<uint64_t, UserId> m_locks;
    std::vector<uint64_t> m_sentWants;
    std::unordered_set<uint64_t> m_repair; // Joined: Instances to ask the host about, see ApplyRemote

    uint32_t m_tick = 0;                               // Counts our live updates
    std::unordered_map<UserId, uint32_t> m_opsTick;    // Drag previews older than an edit are ignored
    std::deque<ChatLine> m_chat;
    size_t m_teammateEdits = 0;
    uint32_t m_opsReceived = 0; // Joined: messages with edits from the host
    double m_now = 0.0, m_nextSync = 0.0, m_nextFields = 0.0, m_nextLive = 0.0, m_nextUsers = 0.0;
    bool m_wasInteracting = false;
    Bytes m_sentLive;             // Without its number, to notice when nothing moves
    double m_nextFullLive = 0.0;
    std::unordered_map<UserId, Bytes> m_liveOf; // Host: newest live state of each teammate, to pass on
    NetCloseReason m_lastCloseReason = NetCloseReason::Left;
};

} // namespace velvet

// StudioApp: Team Create. Hosting and joining, the Team Create panel, and teammates in the 3D view.

#include "editor/StudioApp.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdlib>
#include <random>

#include <imgui_stdlib.h>

#include "editor/collab/DirectTransport.hpp"
#include "editor/collab/OnlineConfig.hpp"
#include "editor/collab/OnlineTransport.hpp"
#include "engine/core/Json.hpp"
#include "engine/core/Log.hpp"
#include "engine/core/Paths.hpp"

namespace fs = std::filesystem;

namespace velvet {

namespace {

const ImVec4 kGood(0.35f, 0.92f, 0.45f, 1.0f);
const ImVec4 kBad(0.98f, 0.45f, 0.45f, 1.0f);
const ImVec4 kWait(1.0f, 0.80f, 0.35f, 1.0f);

constexpr glm::vec3 kUserColors[] = {
    {0.95f, 0.35f, 0.35f}, {0.98f, 0.65f, 0.20f}, {0.45f, 0.85f, 0.35f}, {0.25f, 0.80f, 0.85f},
    {0.40f, 0.60f, 1.00f}, {0.75f, 0.50f, 1.00f}, {1.00f, 0.50f, 0.80f},
};

ImVec4 ToImVec4(const glm::vec3& c) { return ImVec4(c.r, c.g, c.b, 1.0f); }
ImU32 ToImU32(const glm::vec3& c, float alpha = 1.0f) { return ImGui::ColorConvertFloat4ToU32(ImVec4(c.r, c.g, c.b, alpha)); }

fs::path SettingsFile() { return GetStudioConfigDir() / "collab.json"; }

std::string OnlineServers(const std::string& fromSettings) {
    if (const char* v = std::getenv("VELVET_SERVERS"); v && *v) return v;
    return fromSettings.empty() ? kOnlineServers : fromSettings;
}

// "192.168.1.5:7777" -> address and port. False if the port is not a number from 1 to 65535.
bool SplitAddress(const std::string& text, std::string& address, uint16_t& port) {
    const size_t from = text.find_first_not_of(" \t\r\n"), to = text.find_last_not_of(" \t\r\n");
    address = from == std::string::npos ? "" : text.substr(from, to - from + 1);
    port = CollabSession::kDefaultPort;
    const size_t colon = address.rfind(':');
    if (colon == std::string::npos) return true;
    const std::string digits = address.substr(colon + 1);
    address.resize(colon);
    const auto [end, error] = std::from_chars(digits.data(), digits.data() + digits.size(), port);
    return error == std::errc() && end == digits.data() + digits.size() && port != 0;
}

bool LooksLikeAddress(const std::string& text) { return text.find_first_of(".:") != std::string::npos; }

} // namespace

// -----------------------------------------------------------------------------
// Connecting the session to Studio
// -----------------------------------------------------------------------------

CollabCallbacks StudioApp::MakeCollabCallbacks() {
    CollabCallbacks c;
    c.openProjectCopy = [this](const ProjectConfig& config, std::string& error) { return OpenTeamCopy(config, error); };
    c.sceneLoaded = [this](World& scene, const SceneCamera& camera, const std::string& path) {
        if (m_isPlaying) { // The running game stays as it is. Stop shows the new scene.
            m_vfx.ClearWorldRuntime(&m_editWorld);
            m_anim.ClearWorldRuntime(&m_editWorld);
            scene.CloneTo(m_editWorld);
            m_cameraBeforePlay = camera;
            ClearUndo();
        } else {
            ReplaceEditWorld(scene, camera);
        }
        m_scenePath = path;
        m_teamCopyReady = true;
        MarkSceneSaved();
        m_showHub = false;
    };
    c.assetChanged = [this](const std::string& path) {
        if (m_isPlaying) m_assetsChangedDuringPlay.push_back(path);
        else OnAssetChanged(path);
    };
    c.beforeDestroy = [this](entt::entity e) { m_audio.Stop(m_editWorld, e); };
    c.saveScene = [this] {
        if (m_scenePath.empty()) return false;
        SaveScene();
        return !HasUnsavedChanges();
    };
    c.sceneSaved = [this](const std::string& path) {
        m_scenePath = path;
        MarkSceneSaved();
        Logger::Info("The scene was saved by the host: " + path);
    };
    c.ended = [this](const std::string& reason) {
        const NetCloseReason code = m_collab.LastCloseReason();
        if (m_cloudState == CloudState::Probing) {
            if (code == NetCloseReason::CodeNotFound) {
                if (m_cloudMigratingPromote) {
                    // Host left during live session -> promote our live in-memory world directly!
                    m_cloudMigratingPromote = false;
                    if (!m_scenePath.empty()) {
                        for (entt::entity e : m_editWorld.Registry().view<InstanceComponent>()) MakeAssetPathsRelative(m_editWorld, e);
                        SaveSceneFile(m_scenePath, m_editWorld, m_isPlaying ? m_cameraBeforePlay : CurrentSceneCamera());
                        MarkSceneSaved();
                    }
                    CollabRoute route;
                    route.servers = OnlineServers(m_collabServers);
                    route.code = m_project.config.cloudRoomCode;
                    route.cloudMode = true;
                    std::string err;
                    if (m_collab.Host(route, m_collabName, m_collabColor, m_project, m_scenePath, err)) {
                        m_cloudState = CloudState::Hosting;
                        m_cloudNextAutoSave = glfwGetTime() + 45.0;
                        TriggerCloudPush("Host handoff to " + m_collabName);
                        ShowPill("You are now hosting this Cloud Project.");
                    } else {
                        m_cloudError = err;
                        m_cloudState = CloudState::OfflineFallback;
                    }
                    return;
                }
                // Nobody is hosting right now -> pull latest from GitHub and become host
                m_cloudState = CloudState::Pulling;
                m_cloudWorker.EnqueuePull(m_project.Root(), m_project.config.cloudBranch, m_collabName, m_cloudToken);
                return;
            }
            if (code == NetCloseReason::NoInternet) {
                m_cloudMigratingPromote = false;
                m_cloudError = "Offline — editing locally. Click Reconnect when back online.";
                m_cloudState = CloudState::OfflineFallback;
                return;
            }
            m_cloudMigratingPromote = false;
            m_cloudError = reason;
            m_cloudState = CloudState::OfflineFallback;
            return;
        }
        if (m_cloudState == CloudState::Hosting && code == NetCloseReason::HostConflict) {
            Logger::Info("[Cloud Team Create] Another teammate is already hosting — joining them...");
            m_cloudState = CloudState::Probing;
            CollabRoute route;
            route.servers = OnlineServers(m_collabServers);
            route.code = m_project.config.cloudRoomCode;
            route.cloudMode = true;
            route.probeTimeoutSeconds = 3.0;
            std::string err;
            if (!m_collab.Join(route, m_collabName, m_collabColor, err)) {
                m_cloudError = err;
                m_cloudState = CloudState::OfflineFallback;
            }
            return;
        }
        if (m_cloudState == CloudState::Joined && (code == NetCloseReason::HostStopped || code == NetCloseReason::Lost)) {
            m_cloudState = CloudState::Migrating;
            m_cloudMigratingPromote = true;
            m_cloudMigrateAt = glfwGetTime() + 0.6 + (m_cloudPrevUserId % 5) * 0.55;
            ShowPill("Host left — migrating Cloud session...");
            Logger::Info("[Cloud Team Create] Host disconnected — preparing seamless handoff...");
            return;
        }
        Logger::Warn("[Team Create] " + reason);
        m_collabEndReason = reason;
    };
    return c;
}

// A joined project gets a folder of its own, so it can never overwrite one of the user's projects.
std::optional<fs::path> StudioApp::OpenTeamCopy(const ProjectConfig& config, std::string& error) {
    if ((m_cloudState == CloudState::Probing || m_cloudState == CloudState::Joined || m_cloudState == CloudState::Migrating) &&
        m_project.IsOpen() && m_project.config.projectId == config.projectId) {
        m_project.config = config;
        m_project.Save();
        m_isTeamCopy = false;
        m_teamCopyReady = true;
        return m_project.Root();
    }
    for (int i = 1; i <= 16; ++i) {
        const fs::path folder = GetStudioConfigDir() / "TeamCreate" / PathFromUtf8(config.projectId + (i > 1 ? "-" + std::to_string(i) : std::string()));
        std::error_code ec;
        fs::create_directories(folder, ec);
        if (!m_project.IsOpen() || m_project.Root() != fs::weakly_canonical(folder, ec)) {
            ProjectLock probe;
            if (!probe.Acquire(folder)) continue; // Another Studio on this PC joined too
        }
        Project copy;
        if (!copy.Open(folder, error) && !copy.Create(folder, config, error)) return std::nullopt;
        copy.config = config;
        copy.Save();
        copy.Close();
        m_openingTeamCopy = true;
        CloseProject();
        const bool ok = OpenProject(folder);
        m_openingTeamCopy = false;
        if (!ok) { error = m_hubError; return std::nullopt; }
        m_isTeamCopy = true;
        m_teamCopyReady = false;
        return m_project.Root();
    }
    error = "Too many copies of this project are open on this PC.";
    return std::nullopt;
}

void StudioApp::UpdateCollab(float dt) {
    UpdateCloud(dt);
    if (m_collab.IsActive()) {
        CollabLocalState local;
        local.camera = CurrentSceneCamera();
        local.playing = m_isPlaying;
        if (!m_isPlaying) {
            local.selected = m_editWorld.GetUuid(Selected());
            for (const uint64_t uuid : m_selection.Uuids()) if (uuid != local.selected) local.alsoSelected.push_back(uuid);
            local.interacting = m_uiInteracting;
            if (m_activeFile >= 0 && m_activeFile < static_cast<int>(m_openFiles.size())) {
                const OpenTextFile& f = m_openFiles[static_cast<size_t>(m_activeFile)];
                if (m_editingScriptText || f.text != f.saved) local.editedScript = CollabSession::FileLockId(f.path);
            } else if (const auto* script = m_editWorld.Registry().valid(m_activeScript) ? m_editWorld.Registry().try_get<ScriptComponent>(m_activeScript) : nullptr) {
                if (m_editingScriptText) local.editedScript = script->filePath.empty() ? m_editWorld.GetUuid(m_activeScript) : CollabSession::FileLockId(script->filePath);
            }
        }
        m_collab.Update(local, dt);
    }

    if (!m_collabEndReason.empty() && !m_openCollabEnded) {
        // Joining failed halfway: there is nothing useful in the local copy yet
        if (m_isTeamCopy && !m_teamCopyReady) { CloseProject(); ShowHub(); }
        m_openCollabEnded = true;
    }
}

const CollabUser* StudioApp::LockedByTeammate(entt::entity entity) const {
    return m_isPlaying || !m_collab.IsLive() ? nullptr : m_collab.LockedByOther(m_editWorld.GetUuid(entity));
}
const CollabUser* StudioApp::FileLockedByTeammate(const std::string& path) const {
    return m_collab.IsLive() ? m_collab.LockedByOther(CollabSession::FileLockId(path)) : nullptr;
}

void StudioApp::LoadCollabSettings() {
    std::random_device random;
    m_collabColor = kUserColors[random() % std::size(kUserColors)];
    std::string text;
    JsonValue root;
    if (!ReadFile(SettingsFile(), text) || !JsonParser(text).Parse(root)) return;
    if (const JsonValue* j = root.Get("Name")) m_collabName = j->AsStr(m_collabName);
    if (const JsonValue* j = root.Get("Color"); j && j->arr.size() == 3) {
        m_collabColor = glm::clamp(glm::vec3(j->arr[0].AsFloat(1), j->arr[1].AsFloat(1), j->arr[2].AsFloat(1)), 0.0f, 1.0f);
    }
    if (const JsonValue* j = root.Get("LastAddress")) m_joinText = j->AsStr("");
    if (const JsonValue* j = root.Get("Servers")) m_collabServers = j->AsStr("");
    if (const JsonValue* j = root.Get("HostPort")) m_collabPort = std::clamp(j->AsInt(m_collabPort), 1, 65535);
    if (const JsonValue* j = root.Get("GitToken")) m_cloudToken = j->AsStr("");
}

void StudioApp::SaveCollabSettings() const { // Room password is not stored; optional GitToken is local-only
    const glm::vec3& c = m_collabColor;
    WriteFileAtomic(SettingsFile(), "{ \"Name\": " + JsonEscape(m_collabName) + ", \"Color\": [" + std::to_string(c.r) + ", " + std::to_string(c.g) + ", " + std::to_string(c.b) +
                    "], \"LastAddress\": " + JsonEscape(m_joinText) + ", \"HostPort\": " + std::to_string(m_collabPort) +
                    (m_collabServers.empty() ? std::string() : ", \"Servers\": " + JsonEscape(m_collabServers)) +
                    (m_cloudToken.empty() ? std::string() : ", \"GitToken\": " + JsonEscape(m_cloudToken)) + " }\n");
}

// -----------------------------------------------------------------------------
// Always-On Cloud Team Create (GitHub-backed)
// -----------------------------------------------------------------------------

void StudioApp::StartCloudSession() {
    if (!m_project.IsOpen() || !m_project.config.IsCloudProject()) return;
    m_cloudError.clear();
    m_cloudDirty = false;
    m_cloudPushQueued = false;
    m_cloudMigratingPromote = false;
    m_cloudState = CloudState::Probing;
    CollabRoute route;
    route.servers = OnlineServers(m_collabServers);
    route.code = m_project.config.cloudRoomCode;
    route.cloudMode = true;
    route.probeTimeoutSeconds = 3.0;
    std::string err;
    if (!m_collab.Join(route, m_collabName, m_collabColor, err)) {
        m_cloudError = err;
        m_cloudState = CloudState::OfflineFallback;
    }
}

void StudioApp::StopCloudSession(bool pushFinal) {
    if (pushFinal && m_cloudState == CloudState::Hosting && m_project.IsOpen() && !m_scenePath.empty()) {
        SaveAllFiles();
        for (entt::entity e : m_editWorld.Registry().view<InstanceComponent>()) MakeAssetPathsRelative(m_editWorld, e);
        SaveSceneFile(m_scenePath, m_editWorld, m_isPlaying ? m_cameraBeforePlay : CurrentSceneCamera());
        MarkSceneSaved();
        bool pushed = false;
        std::string err;
        GitCloudSync::PushAuthoritative(m_project.Root(), m_project.config.cloudBranch, m_collabName,
                                        "Session save by " + m_collabName, m_cloudToken, pushed, err);
        if (!err.empty()) Logger::Warn("[Cloud Team Create] Final push warning: " + err);
        else if (pushed) Logger::Info("[Cloud Team Create] Final changes pushed to GitHub.");
    }
    m_cloudState = CloudState::Off;
    m_cloudDirty = false;
    m_cloudPushQueued = false;
    m_cloudMigratingPromote = false;
    m_cloudError.clear();
}

void StudioApp::TriggerCloudPush(const std::string& reason) {
    if (!m_project.IsOpen() || !m_project.config.IsCloudProject()) return;
    if (m_cloudWorker.IsBusy()) {
        m_cloudPushQueued = true;
        return;
    }
    m_cloudError.clear();
    m_cloudWorker.EnqueuePush(m_project.Root(), m_project.config.cloudBranch, m_collabName, reason, m_cloudToken);
}

void StudioApp::EnableCloudOnProject() {
    if (!m_project.IsOpen()) return;
    m_cloudError.clear();
    const std::string url = GitCloudSync::SanitizeRepoUrl(m_cloudRepoInput);
    if (url.empty()) { m_cloudError = "Enter a GitHub repository URL."; return; }
    if (!GitCloudSync::IsGitAvailable()) { m_cloudError = "Git is not installed or not in PATH."; return; }
    const std::string branch = m_cloudBranchInput.empty() ? "main" : m_cloudBranchInput;
    const std::string code = OnlineTransport::MakeCode();
    if (code.empty()) { m_cloudError = "Could not generate a permanent room code."; return; }

    SaveCollabSettings();
    SaveAllFiles();
    if (!m_scenePath.empty()) SaveScene();

    m_project.config.cloudRepo = url;
    m_project.config.cloudBranch = branch;
    m_project.config.cloudRoomCode = code;
    if (!m_project.Save()) {
        m_cloudError = "Could not update project.velvet.json.";
        return;
    }
    m_cloudState = CloudState::Enabling;
    m_cloudWorker.EnqueueEnable(m_project.Root(), url, branch, m_collabName, m_cloudToken);
}

void StudioApp::UpdateCloud(float /*dt*/) {
    CloudSyncResult res;
    if (m_cloudWorker.TakeFinished(res)) {
        switch (res.kind) {
            case CloudTaskKind::Clone:
                m_cloudState = CloudState::Off;
                if (res.ok) {
                    OpenProject(res.folder);
                } else {
                    m_cloudError = res.error;
                    m_openCloudModal = true;
                }
                break;
            case CloudTaskKind::Enable:
                if (res.ok) {
                    m_cloudLastSyncText = UtcTimestamp();
                    Logger::Info("[Cloud Team Create] Enabled and pushed initial project snapshot.");
                    StartCloudSession();
                } else {
                    m_cloudError = res.error;
                    m_cloudState = CloudState::OfflineFallback;
                }
                break;
            case CloudTaskKind::Pull:
                if (res.ok) {
                    if (!res.backupBranch.empty()) {
                        Logger::Warn("[Cloud Team Create] Offline edits were safely backed up to branch: " + res.backupBranch);
                        ShowPill("Offline edits saved to " + res.backupBranch);
                    }
                    if (res.updated && !m_scenePath.empty() && !m_isPlaying) {
                        OpenScene(m_scenePath);
                    }
                    m_cloudLastSyncText = UtcTimestamp();
                    CollabRoute route;
                    route.servers = OnlineServers(m_collabServers);
                    route.code = m_project.config.cloudRoomCode;
                    route.cloudMode = true;
                    std::string err;
                    if (m_collab.Host(route, m_collabName, m_collabColor, m_project, m_scenePath, err)) {
                        m_cloudState = CloudState::Hosting;
                        m_cloudNextAutoSave = glfwGetTime() + 45.0;
                        Logger::Info("[Cloud Team Create] Hosting permanent room " + m_project.config.cloudRoomCode);
                    } else {
                        m_cloudError = err;
                        m_cloudState = CloudState::OfflineFallback;
                    }
                } else {
                    m_cloudError = res.error;
                    m_cloudState = CloudState::OfflineFallback;
                }
                break;
            case CloudTaskKind::Push:
                if (res.ok) {
                    m_cloudLastSyncText = UtcTimestamp();
                    if (!m_cloudPushQueued) m_cloudDirty = false;
                    if (std::exchange(m_cloudPushQueued, false)) {
                        TriggerCloudPush("Auto-save by " + m_collabName);
                    }
                } else {
                    m_cloudError = res.error;
                    Logger::Warn("[Cloud Team Create] Push failed: " + res.error);
                }
                break;
            case CloudTaskKind::None:
                break;
        }
    }

    if (m_cloudState == CloudState::Probing && m_collab.GetState() == CollabSession::State::Joined) {
        m_cloudState = CloudState::Joined;
        m_cloudMigratingPromote = false;
        m_cloudPrevUserId = m_collab.MyId();
        Logger::Info("[Cloud Team Create] Joined active teammate session.");
    }

    if (m_cloudState == CloudState::Migrating && glfwGetTime() >= m_cloudMigrateAt) {
        m_cloudState = CloudState::Probing;
        CollabRoute route;
        route.servers = OnlineServers(m_collabServers);
        route.code = m_project.config.cloudRoomCode;
        route.cloudMode = true;
        route.probeTimeoutSeconds = 2.5;
        std::string err;
        if (!m_collab.Join(route, m_collabName, m_collabColor, err)) {
            m_cloudError = err;
            m_cloudState = CloudState::OfflineFallback;
        }
    }

    if (m_cloudState == CloudState::Hosting && !m_isPlaying && !m_cloudWorker.IsBusy() && m_project.IsOpen()) {
        if (glfwGetTime() >= m_cloudNextAutoSave) {
            m_cloudNextAutoSave = glfwGetTime() + 45.0;
            bool dirty = m_cloudDirty || HasUnsavedChanges();
            for (const OpenTextFile& f : m_openFiles) dirty |= (f.text != f.saved);
            if (dirty && !m_scenePath.empty()) {
                SaveAllFiles();
                for (entt::entity e : m_editWorld.Registry().view<InstanceComponent>()) MakeAssetPathsRelative(m_editWorld, e);
                if (SaveSceneFile(m_scenePath, m_editWorld, CurrentSceneCamera())) {
                    MarkSceneSaved();
                    m_collab.SceneSaved(m_scenePath);
                }
                TriggerCloudPush("Auto-save by " + m_collabName);
            }
        }
    }
}

void StudioApp::HostTeamSession(bool online) {
    m_collabError.clear();
    m_collabPort = std::clamp(m_collabPort, 1, 65535);
    SaveCollabSettings();
    CollabRoute route;
    if (online) {
        route.servers = OnlineServers(m_collabServers);
        route.code = OnlineTransport::MakeCode();
    } else {
        route.port = static_cast<uint16_t>(m_collabPort);
        route.password = m_collabPassword;
    }
    if (!m_collab.Host(route, m_collabName, m_collabColor, m_project, m_scenePath, m_collabError)) return;
    if (!online) m_collabAddresses = DirectTransport::LocalAddresses();
    Logger::Info(online ? "[Team Create] Hosting online." : "[Team Create] Hosting on port " + std::to_string(m_collabPort) + ".");
}

void StudioApp::JoinTeamSession() {
    m_collabError.clear();
    CollabRoute route;
    if (const auto code = OnlineTransport::ReadCode(m_joinText)) {
        route.servers = OnlineServers(m_collabServers);
        route.code = m_joinText = *code;
    } else if (LooksLikeAddress(m_joinText)) {
        if (!SplitAddress(m_joinText, route.address, route.port)) { m_collabError = "The port must be a number from 1 to 65535."; return; }
        route.password = m_collabPassword;
    } else {
        m_collabError = m_joinText.empty() ? "Enter the code from your friend." : "That is not a join code. It looks like K7QF-2M9X.";
        return;
    }
    SaveCollabSettings();
    RunGuarded([this, route] {
        ExitPlayMode();
        m_collab.Join(route, m_collabName, m_collabColor, m_collabError);
    });
}

void StudioApp::LeaveTeamSession() {
    if (m_project.config.IsCloudProject()) {
        RunGuarded([this] { CloseProject(); ShowHub(); });
        return;
    }
    if (m_collab.IsHost()) {
        m_collab.Leave();
        Logger::Info("[Team Create] Stopped hosting.");
    } else {
        RunGuarded([this] { CloseProject(); ShowHub(); }); // The project belongs to the host
    }
}

// -----------------------------------------------------------------------------
// Panel and dialogs
// -----------------------------------------------------------------------------

void StudioApp::DrawCollabMenu() {
    if (!ImGui::BeginMenu("Collaborate")) return;
    const bool active = m_collab.IsActive();
    if (ImGui::MenuItem("Invite Friends", nullptr, false, !active && m_project.IsOpen())) { HostTeamSession(true); m_focusTeamPanel = true; }
    if (ImGui::MenuItem("Join a Friend...", nullptr, false, !active)) m_openJoin = true;
    if (ImGui::MenuItem("Open Cloud Project...", nullptr, false, !active)) {
        m_cloudError.clear();
        if (m_cloudCloneFolder.empty()) m_cloudCloneFolder = PathToUtf8(GetDefaultProjectsDir());
        m_openCloudModal = true;
    }
    if (ImGui::MenuItem("Team Create Panel")) m_focusTeamPanel = true;
    if (active) {
        ImGui::Separator();
        if (ImGui::MenuItem(m_collab.IsHost() ? "End Session" : "Leave Session")) LeaveTeamSession();
    }
    ImGui::EndMenu();
}

void StudioApp::DrawUserFields() {
    ImGui::InputTextWithHint("Your Name", "Shown to teammates", &m_collabName);
    ImGui::ColorEdit3("Your Color", &m_collabColor.x, ImGuiColorEditFlags_NoInputs);
}

void StudioApp::DrawJoinModal() {
    if (m_openJoin) {
        m_openJoin = false;
        m_collabError.clear();
        // A code that was just copied from a chat is most likely the one to join
        const char* copied = ImGui::GetClipboardText();
        if (const auto code = OnlineTransport::ReadCode(copied ? std::string(copied).substr(0, 64) : std::string())) m_joinText = *code;
        ImGui::OpenPopup("Join a Friend");
    }
    CenterNextModal(440.0f);
    if (ImGui::BeginPopupModal("Join a Friend", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        if (m_collab.IsActive()) ImGui::CloseCurrentPopup();
        ImGui::PushItemWidth(260.0f * UiScale());
        if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
        bool join = ImGui::InputTextWithHint("Code", "K7QF-2M9X", &m_joinText, ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_AutoSelectAll);
        if (LooksLikeAddress(m_joinText)) ImGui::InputTextWithHint("Password", "Only if the host set one", &m_collabPassword, ImGuiInputTextFlags_Password);
        DrawUserFields();
        ImGui::PopItemWidth();
        ImGui::PushTextWrapPos(420.0f * UiScale());
        if (!m_collabError.empty()) ImGui::TextColored(IconColorOnTheme(kBad), "%s", m_collabError.c_str());
        ImGui::TextDisabled("Only join people you trust: you get their project files, and their scripts run when you press Play.");
        ImGui::PopTextWrapPos();
        join |= ImGui::Button("Join", Scaled(110, 0));
        ImGui::SameLine();
        if (ImGui::Button("Cancel", Scaled(110, 0))) ImGui::CloseCurrentPopup();
        if (join) {
            JoinTeamSession();
            if (m_collabError.empty()) ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }

    // Blocks Studio until the scene has arrived (skipped while silently probing/migrating a Cloud Project)
    const bool joining = (m_collab.GetState() == CollabSession::State::Connecting || m_collab.GetState() == CollabSession::State::Downloading)
        && m_cloudState != CloudState::Probing && m_cloudState != CloudState::Migrating;
    if (joining && !ImGui::IsPopupOpen("Joining Session")) ImGui::OpenPopup("Joining Session");
    CenterNextModal(400.0f);
    if (ImGui::BeginPopupModal("Joining Session", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        const bool connecting = m_collab.GetState() == CollabSession::State::Connecting;
        ImGui::TextUnformatted(connecting ? "Connecting..." : "Downloading project files...");
        ImGui::ProgressBar(connecting ? 0.0f : m_collab.DownloadProgress(), Scaled(380, 0));
        if (!connecting && m_collab.Connection() == NetTransport::Status::Reconnecting) ImGui::TextDisabled("Connection interrupted. Trying again...");
        const bool cancel = ImGui::Button("Cancel", Scaled(110, 0));
        if (!joining || cancel) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
        if (cancel && joining) {
            m_collab.Leave();
            if (m_isTeamCopy && !m_teamCopyReady) { CloseProject(); ShowHub(); }
        }
    }

    if (m_openCollabEnded && !m_collabEndReason.empty() && !ImGui::IsPopupOpen("Team Create##Message")) ImGui::OpenPopup("Team Create##Message");
    CenterNextModal(440.0f);
    if (ImGui::BeginPopupModal("Team Create##Message", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        const bool wasIn = m_isTeamCopy && m_project.IsOpen();
        ImGui::PushTextWrapPos(420.0f * UiScale());
        ImGui::TextUnformatted(m_collabEndReason.c_str());
        if (wasIn) ImGui::TextDisabled("You still have your copy of the project. Changes you make now are not sent to the host, and joining again replaces them with the host's version.");
        ImGui::PopTextWrapPos();
        ImGui::Spacing();
        bool close = false, again = false, hub = false;
        if (ImGui::Button("Try Again", Scaled(110, 0))) close = again = true;
        ImGui::SameLine();
        if (wasIn) {
            if (ImGui::Button("Keep Working", Scaled(110, 0))) close = true;
            ImGui::SameLine();
            if (ImGui::Button("Project Hub", Scaled(110, 0))) close = hub = true;
        } else if (ImGui::Button("OK", Scaled(110, 0))) {
            close = true;
        }
        if (close) { m_collabEndReason.clear(); m_openCollabEnded = false; ImGui::CloseCurrentPopup(); }
        ImGui::EndPopup();
        if (again) m_openJoin = true; // The fields are still filled in
        if (hub) RunGuarded([this] { CloseProject(); ShowHub(); });
    }

    DrawCloudProjectModal();
}

void StudioApp::DrawCloudProjectModal() {
    if (m_openCloudModal) {
        m_openCloudModal = false;
        if (m_cloudCloneFolder.empty()) m_cloudCloneFolder = PathToUtf8(GetDefaultProjectsDir());
        ImGui::OpenPopup("Open Cloud Project");
    }
    CenterNextModal(500.0f);
    if (!ImGui::BeginPopupModal("Open Cloud Project", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) return;

    const bool busy = m_cloudState == CloudState::Cloning || m_cloudWorker.IsBusy();
    ImGui::BeginDisabled(busy);
    ImGui::PushItemWidth(340.0f * UiScale());
    if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
    ImGui::InputTextWithHint("GitHub Repo URL", "https://github.com/you/my-game.git", &m_cloudRepoInput);
    ImGui::InputTextWithHint("Branch", "main", &m_cloudBranchInput);
    ImGui::InputTextWithHint("Token (optional)", "Only for private repos (kept local)", &m_cloudToken, ImGuiInputTextFlags_Password);
    ImGui::InputText("Save Into", &m_cloudCloneFolder);
    ImGui::PopItemWidth();
    if (HasFileDialogs()) {
        ImGui::SameLine();
        if (ImGui::Button("Browse...")) {
            if (const fs::path picked = PickFolder("Where should the Cloud Project be saved?"); !picked.empty()) {
                m_cloudCloneFolder = PathToUtf8(picked);
            }
        }
    }
    ImGui::EndDisabled();

    ImGui::PushTextWrapPos(480.0f * UiScale());
    if (busy) {
        ImGui::TextColored(IconColorOnTheme(kWait), "%s", m_cloudWorker.StatusText().c_str());
    } else if (!m_cloudError.empty()) {
        ImGui::TextColored(IconColorOnTheme(kBad), "%s", m_cloudError.c_str());
    } else {
        ImGui::TextDisabled("Clones the shared project and auto-joins Team Create. Anyone can open and edit anytime, even if the other person's PC is off.");
    }
    ImGui::PopTextWrapPos();
    ImGui::Spacing();

    ImGui::BeginDisabled(busy || m_cloudRepoInput.empty());
    if (PrimaryButton("Clone & Join", Scaled(130, 0))) {
        m_cloudError.clear();
        SaveCollabSettings();
        m_cloudState = CloudState::Cloning;
        const std::string branch = m_cloudBranchInput.empty() ? "main" : m_cloudBranchInput;
        m_cloudWorker.EnqueueClone(GitCloudSync::SanitizeRepoUrl(m_cloudRepoInput), PathFromUtf8(m_cloudCloneFolder), branch, m_cloudToken);
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    if (ImGui::Button("Cancel", Scaled(110, 0)) || (m_cloudState == CloudState::Off && !m_openCloudModal && m_project.IsOpen() && m_project.config.IsCloudProject() && !m_showHub)) {
        ImGui::CloseCurrentPopup();
    }
    if (m_cloudState == CloudState::Probing || m_cloudState == CloudState::Pulling || m_cloudState == CloudState::Hosting || m_cloudState == CloudState::Joined) {
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
}

void StudioApp::DrawTeamPanel() {
    if (std::exchange(m_focusTeamPanel, false)) ImGui::SetNextWindowFocus();
    if (!BeginPanel("Team Create")) { ImGui::End(); return; }

    if (!m_collab.IsLive()) {
        ImGui::PushItemWidth(220.0f * UiScale());
        DrawUserFields();
        ImGui::PopItemWidth();
        ImGui::Spacing();

        if (m_project.IsOpen() && m_project.config.IsCloudProject()) {
            const char* label = "Cloud Offline";
            ImVec4 col = kBad;
            switch (m_cloudState) {
                case CloudState::Probing:   label = "Connecting to Cloud..."; col = kWait; break;
                case CloudState::Pulling:   label = "Pulling latest Cloud changes..."; col = kWait; break;
                case CloudState::Enabling:  label = "Enabling Cloud Team Create..."; col = kWait; break;
                case CloudState::Migrating: label = "Migrating Host..."; col = kWait; break;
                default: break;
            }
            ImGui::TextColored(IconColorOnTheme(col), "%s", label);
            ImGui::TextDisabled("Room: %s  (%s)", m_project.config.cloudRoomCode.c_str(), m_project.config.cloudBranch.c_str());
            if (!m_cloudError.empty()) {
                ImGui::PushTextWrapPos();
                ImGui::TextColored(IconColorOnTheme(kBad), "%s", m_cloudError.c_str());
                ImGui::PopTextWrapPos();
            }
            if (m_cloudState == CloudState::OfflineFallback) {
                if (PrimaryButton("Reconnect", Scaled(130, 28))) StartCloudSession();
                ImGui::SameLine();
                if (ImGui::Button("Push Local", Scaled(110, 28))) TriggerCloudPush("Manual sync by " + m_collabName);
            }
            ImGui::End();
            return;
        }

        ImGui::BeginDisabled(m_collab.IsActive());
        if (PrimaryButton("Invite Friends", Scaled(150, 32))) HostTeamSession(true);
        ImGui::SameLine();
        if (ImGui::Button("Join a Friend...", Scaled(150, 32))) m_openJoin = true;
        ImGui::EndDisabled();
        ImGui::PushTextWrapPos();
        if (!m_collabError.empty()) ImGui::TextColored(IconColorOnTheme(kBad), "%s", m_collabError.c_str());
        ImGui::TextDisabled("You get a code to send to your friends. It works from anywhere, and everything is encrypted. Whoever has the code can edit this project while you host. Your PCs connect directly, so friends could see your internet address.");
        ImGui::PopTextWrapPos();

        if (m_project.IsOpen() && !m_project.config.IsCloudProject()) {
            ImGui::Spacing();
            ImGui::SeparatorText("Always-On Cloud Team Create (GitHub)");
            ImGui::PushTextWrapPos();
            ImGui::TextDisabled("Collaborate anytime — even when your laptop is off. Whoever opens the project first auto-pulls and hosts the permanent room; edits auto-save and hand off seamlessly.");
            ImGui::PopTextWrapPos();
            const bool busy = m_cloudState == CloudState::Enabling || m_cloudWorker.IsBusy();
            ImGui::BeginDisabled(busy);
            ImGui::PushItemWidth(260.0f * UiScale());
            ImGui::InputTextWithHint("Repo URL", "https://github.com/you/my-game.git", &m_cloudRepoInput);
            if (ImGui::CollapsingHeader("Token & Branch")) {
                ImGui::InputTextWithHint("Branch", "main", &m_cloudBranchInput);
                ImGui::InputTextWithHint("GitHub Token", "Optional (private repos, local-only)", &m_cloudToken, ImGuiInputTextFlags_Password);
            }
            ImGui::PopItemWidth();
            if (PrimaryButton("Enable Cloud Team Create", Scaled(220, 30))) EnableCloudOnProject();
            ImGui::EndDisabled();
            if (busy) ImGui::TextColored(IconColorOnTheme(kWait), "%s", m_cloudWorker.StatusText().c_str());
            if (!m_cloudError.empty()) {
                ImGui::PushTextWrapPos();
                ImGui::TextColored(IconColorOnTheme(kBad), "%s", m_cloudError.c_str());
                ImGui::PopTextWrapPos();
            }
        }

        if (ImGui::CollapsingHeader("Without internet (same network)")) {
            ImGui::PushItemWidth(220.0f * UiScale());
            ImGui::InputInt("Port", &m_collabPort, 0);
            ImGui::InputTextWithHint("Password", "Optional", &m_collabPassword, ImGuiInputTextFlags_Password);
            ImGui::PopItemWidth();
            ImGui::BeginDisabled(m_collab.IsActive());
            if (ImGui::Button("Host on This Network", Scaled(170, 0))) HostTeamSession(false);
            ImGui::EndDisabled();
        }
        ImGui::End();
        return;
    }

    const bool host = m_collab.IsHost();
    const bool isCloud = m_project.config.IsCloudProject();
    const bool wide = ImGui::GetContentRegionAvail().x >= 420.0f; // Chat beside the users, or below them
    if (wide) ImGui::BeginChild("Session", ImVec2(std::max(290.0f, ImGui::GetContentRegionAvail().x * 0.4f), 0));
    const bool leave = ImGui::SmallButton(isCloud ? "Sync & Close" : (host ? "End Session" : "Leave"));
    ImGui::SameLine();
    const NetTransport::Status connection = m_collab.Connection();
    const bool online = !m_collab.JoinCode().empty();
    if (isCloud) {
        if (m_cloudWorker.IsBusy()) ImGui::TextColored(IconColorOnTheme(kWait), "%s", m_cloudWorker.StatusText().c_str());
        else if (connection == NetTransport::Status::Online) ImGui::TextColored(IconColorOnTheme(kGood), "%s", host ? "Cloud Live (Hosting)" : "Cloud Live (Joined)");
        else ImGui::TextColored(IconColorOnTheme(kWait), "Cloud Reconnecting...");
    } else if (connection == NetTransport::Status::Online) ImGui::TextColored(IconColorOnTheme(kGood), "%s", host ? "Hosting" : "Joined");
    else if (connection == NetTransport::Status::Unreachable) ImGui::TextColored(IconColorOnTheme(kBad), "No connection");
    else ImGui::TextColored(IconColorOnTheme(kWait), "%s", connection == NetTransport::Status::Connecting ? "Going online..." : "Reconnecting...");
    ImGui::SameLine(); ImGui::TextDisabled("%s", m_project.config.name.c_str());
    if (isCloud) {
        ImGui::TextDisabled("Room: %s", m_project.config.cloudRoomCode.c_str());
        if (!m_cloudLastSyncText.empty()) { ImGui::SameLine(); ImGui::TextDisabled("  Synced: %s", m_cloudLastSyncText.c_str()); }
        if (host && ImGui::SmallButton("Sync Now")) { SaveScene(); }
        if (host) ImGui::SameLine();
        if (ImGui::SmallButton("Copy Repo URL")) ImGui::SetClipboardText(m_project.config.cloudRepo.c_str());
        if (!m_cloudError.empty()) {
            ImGui::PushTextWrapPos();
            ImGui::TextColored(IconColorOnTheme(kBad), "%s", m_cloudError.c_str());
            ImGui::PopTextWrapPos();
        }
    }
    if (connection == NetTransport::Status::Unreachable) {
        ImGui::PushTextWrapPos();
        ImGui::TextDisabled("Could not go online. Check your internet connection. Studio keeps trying.");
        ImGui::PopTextWrapPos();
    } else if (connection == NetTransport::Status::Reconnecting) {
        ImGui::TextDisabled("Keep working, nothing gets lost.");
    } else if (m_collab.IsSlow()) {
        ImGui::TextColored(IconColorOnTheme(kWait), "Slow connection");
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Your networks do not allow a direct connection, so everything\ntakes a detour. Big files need a while. A VPN can cause this.");
    }
    if (host && online && connection != NetTransport::Status::Connecting && connection != NetTransport::Status::Unreachable) {
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted("Code:");
        ImGui::SameLine();
        ImGui::PushFont(m_fonts.bold, m_fontSize * 1.6f);
        ImGui::TextColored(IconColorOnTheme(kGood), "%s", m_collab.JoinCode().c_str());
        ImGui::PopFont();
        ImGui::SameLine();
        if (ImGui::Button("Copy Code")) ImGui::SetClipboardText(m_collab.JoinCode().c_str());
        if (m_collab.Users().size() == 1) ImGui::TextDisabled("Send this code to your friends.");
    } else if (host && !online) {
        for (const std::string& ip : m_collabAddresses) {
            const std::string address = ip + ":" + std::to_string(m_collabPort);
            ImGui::PushID(ip.c_str());
            if (ImGui::SmallButton("Copy IP:Port")) ImGui::SetClipboardText(address.c_str());
            ImGui::SameLine(); ImGui::TextUnformatted(address.c_str());
            ImGui::PopID();
        }
    }

    ImGui::SeparatorText("Connected Users");
    UserId toKick = 0;
    for (const auto& [id, user] : m_collab.Users()) {
        const bool me = id == m_collab.MyId();
        ImGui::PushID(static_cast<int>(id));
        const float dot = ImGui::GetTextLineHeight() * 0.35f;
        const ImVec2 at = ImGui::GetCursorScreenPos();
        ImGui::GetWindowDrawList()->AddCircleFilled(ImVec2(at.x + dot, at.y + ImGui::GetTextLineHeight() * 0.5f), dot, ToImU32(user.color));
        ImGui::Dummy(ImVec2(dot * 2.0f, 0.0f)); ImGui::SameLine();
        ImGui::TextUnformatted((user.name + (me ? " (you)" : "")).c_str());
        ImGui::SameLine();
        ImGui::TextDisabled("%s", id == CollabSession::kHostId ? "host" : (std::to_string(user.pingMs) + " ms").c_str());
        if (me ? m_isPlaying : user.playing) { ImGui::SameLine(); ImGui::TextColored(IconColorOnTheme(kGood), "playing"); }
        if (!me) {
            ImGui::SameLine();
            ImGui::BeginDisabled(!user.hasCamera || m_isPlaying);
            if (ImGui::SmallButton("Teleport")) SetEditorCamera(user.cameraTarget);
            ImGui::EndDisabled();
            if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ImGui::SetTooltip("Move your camera to where %s is.", user.name.c_str());
            if (host) { ImGui::SameLine(); if (ImGui::SmallButton("Kick")) toKick = id; }
        }
        ImGui::PopID();
    }
    if (toKick != 0) m_collab.Kick(toKick);
    if (wide) { ImGui::EndChild(); ImGui::SameLine(); ImGui::BeginChild("ChatSide"); }

    ImGui::SeparatorText("Team Chat");
    const float footer = ImGui::GetFrameHeightWithSpacing() + 4.0f;
    if (ImGui::BeginChild("Chat", ImVec2(0, std::max(60.0f, ImGui::GetContentRegionAvail().y - footer)))) {
        ImGui::PushTextWrapPos();
        for (const ChatLine& line : m_collab.Chat()) {
            if (line.from == 0) { ImGui::TextDisabled("%s", line.text.c_str()); continue; }
            ImGui::TextColored(IconColorOnTheme(ToImVec4(line.color)), "%s:", line.name.c_str());
            ImGui::SameLine();
            ImGui::TextWrapped("%s", line.text.c_str());
        }
        ImGui::PopTextWrapPos();
        if (ImGui::GetScrollY() >= ImGui::GetScrollMaxY() - 10.0f) ImGui::SetScrollHereY(1.0f);
    }
    ImGui::EndChild();
    ImGui::SetNextItemWidth(-64.0f * UiScale());
    bool send = ImGui::InputTextWithHint("##ChatInput", "Message your team", &m_chatInput, ImGuiInputTextFlags_EnterReturnsTrue);
    if (send) ImGui::SetKeyboardFocusHere(-1); // Stay in the field for the next message
    ImGui::SameLine();
    send |= ImGui::Button("Send", Scaled(56, 0));
    if (send && !m_chatInput.empty()) { m_collab.SendChat(m_chatInput); m_chatInput.clear(); }
    if (wide) ImGui::EndChild();
    ImGui::End();
    if (leave) LeaveTeamSession();
}

// -----------------------------------------------------------------------------
// Teammates in the 3D view
// -----------------------------------------------------------------------------

void StudioApp::DrawTeammates(const glm::mat4& viewProj, const ImVec2& origin, const ImVec2& size) {
    if (!m_collab.IsLive() || m_isPlaying) return;
    ImDrawList* draw = ImGui::GetWindowDrawList();
    draw->PushClipRect(origin, ImVec2(origin.x + size.x, origin.y + size.y), true);

    constexpr float kNear = 0.05f;
    auto toScreen = [&](const glm::vec4& clip) {
        return ImVec2(origin.x + (clip.x / clip.w * 0.5f + 0.5f) * size.x, origin.y + (0.5f - clip.y / clip.w * 0.5f) * size.y);
    };
    auto line = [&](const glm::vec3& a, const glm::vec3& b, ImU32 color, float width) {
        glm::vec4 p = viewProj * glm::vec4(a, 1.0f), q = viewProj * glm::vec4(b, 1.0f);
        if (p.w < kNear && q.w < kNear) return;
        if (p.w < kNear) p = glm::mix(p, q, (kNear - p.w) / (q.w - p.w)); // Cut off what is behind the camera
        else if (q.w < kNear) q = glm::mix(q, p, (kNear - q.w) / (p.w - q.w));
        draw->AddLine(toScreen(p), toScreen(q), color, width);
    };
    auto tag = [&](const glm::vec3& at, const std::string& text, const glm::vec3& color, float raise) {
        const glm::vec4 clip = viewProj * glm::vec4(at, 1.0f);
        if (clip.w < kNear) return;
        const ImVec2 p = toScreen(clip), t = ImGui::CalcTextSize(text.c_str());
        const ImVec2 from(p.x - t.x * 0.5f - 6.0f, p.y - t.y - raise - 4.0f), to(p.x + t.x * 0.5f + 6.0f, p.y - raise);
        draw->AddRectFilled(from, to, ToImU32(color, 0.9f), 4.0f);
        const bool light = glm::dot(color, glm::vec3(0.30f, 0.59f, 0.11f)) > 0.5f;
        draw->AddText(ImVec2(from.x + 6.0f, from.y + 2.0f), light ? IM_COL32(15, 15, 20, 255) : IM_COL32_WHITE, text.c_str());
    };

    const auto& reg = m_editWorld.Registry();
    for (const auto& [uuid, owner] : m_collab.Locks()) {
        const CollabUser* user = m_collab.LockedByOther(uuid);
        const entt::entity e = m_editWorld.FindByUuid(uuid);
        if (!user || e == entt::null || !reg.any_of<PartComponent, MeshPartComponent, VfxSystemComponent, SoundComponent>(e)) continue;
        glm::vec3 half(0.5f), center(0.0f);
        if (reg.all_of<PartComponent>(e)) half = reg.get<TransformComponent>(e).size * 0.5f;
        else if (reg.all_of<MeshPartComponent>(e)) { half = {0.6f, 1.0f, 0.6f}; center.y = 1.0f; }
        half += 0.03f;
        const glm::mat4 world = m_editWorld.GetWorldMatrix(e);
        glm::vec3 corner[8];
        for (int i = 0; i < 8; ++i) corner[i] = glm::vec3(world * glm::vec4(center + half * glm::vec3(i & 1 ? 1 : -1, i & 2 ? 1 : -1, i & 4 ? 1 : -1), 1.0f));
        for (int i = 0; i < 8; ++i) for (const int bit : {1, 2, 4}) if (!(i & bit)) line(corner[i], corner[i | bit], ToImU32(user->color), 2.5f);
        tag(glm::vec3(world * glm::vec4(center.x, center.y + half.y, center.z, 1.0f)), user->name, user->color, 4.0f);
    }

    for (const auto& [id, user] : m_collab.Users()) {
        if (id == m_collab.MyId() || !user.hasCamera) continue;
        const glm::vec3 eye = user.camera.position, forward = user.camera.GetForward();
        if (glm::distance(eye, m_camera.position) < 0.5f) continue; // Would fill the whole view, e.g. after a teleport
        const glm::vec3 right = glm::normalize(glm::cross(forward, glm::vec3(0, 1, 0))), up = glm::cross(right, forward);
        const float h = std::tan(glm::radians(user.camera.fovDeg) * 0.5f), w = h * 16.0f / 9.0f;
        constexpr float kLength = 1.3f;
        const ImU32 color = ToImU32(user.color);
        glm::vec3 corner[4];
        for (int i = 0; i < 4; ++i) corner[i] = eye + (forward + right * (i == 0 || i == 3 ? -w : w) + up * (i < 2 ? h : -h)) * kLength;
        for (int i = 0; i < 4; ++i) { line(eye, corner[i], color, 2.0f); line(corner[i], corner[(i + 1) % 4], color, 2.0f); }
        const glm::vec3 top = (corner[0] + corner[1]) * 0.5f; // Shows which way is up
        line(corner[0] + (corner[1] - corner[0]) * 0.35f, top + up * 0.35f, color, 2.0f);
        line(corner[0] + (corner[1] - corner[0]) * 0.65f, top + up * 0.35f, color, 2.0f);
        tag(eye, user.playing ? user.name + " (playing)" : user.name, user.color, 14.0f);
    }
    draw->PopClipRect();
}

} // namespace velvet

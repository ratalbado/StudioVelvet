#pragma once

#include <filesystem>
#include <functional>
#include <string>
#include <vector>

#include <glad/gl.h>
#include <GLFW/glfw3.h>
#include <imgui.h>
#include <ImGuizmo.h>

#include "editor/EditorCamera.hpp"
#include "editor/GameExporter.hpp"
#include "editor/ProjectTemplates.hpp"
#include "editor/UserFiles.hpp"
#include "editor/collab/CollabSession.hpp"
#include "engine/animation/AnimationSystem.hpp"
#include "engine/audio/AudioEngine.hpp"
#include "engine/ecs/World.hpp"
#include "engine/input/InputService.hpp"
#include "engine/physics/PhysicsWorld.hpp"
#include "engine/project/Project.hpp"
#include "engine/render/Framebuffer.hpp"
#include "engine/render/SceneRenderer.hpp"
#include "engine/script/LuaEngine.hpp"
#include "engine/ui/UiSystem.hpp"
#include "engine/vfx/VfxSystem.hpp"

namespace lego {

void CenterNextModal(float width);

class StudioApp {
public:
    StudioApp() = default;
    ~StudioApp();

    bool Init(const std::string& projectToOpen); // Empty = start on the Project Hub
    void Run();
    void Shutdown();

private:
    World& ActiveWorld() { return m_isPlaying ? m_playWorld : m_editWorld; }

    void EnterPlayMode();
    void ExitPlayMode();

    void BuildDefaultDockLayout(ImGuiID dockspaceId);
    void DrawMainMenuAndToolbar();
    void DrawViewportPanel(float dt);
    void DrawExplorerPanel();
    void DrawExplorerNode(entt::entity entity);
    void DrawPropertiesPanel();
    void DrawVfxInspector(World& w, entt::entity entity, VfxSystemComponent& vfx);
    void DrawScriptEditorPanel();
    void DrawOutputConsolePanel();

    // Scene files & Export Game (StudioProject.cpp)
    void DrawFileMenuSceneItems();
    void DrawSceneModals();
    void DrawExportModal();
    void RunExport();
    bool OpenScene(const std::string& path);
    void OpenSceneGuarded(const std::string& path);
    void ReplaceEditWorld(const World& world, const SceneCamera& camera);
    void SaveScene();
    void MarkSceneSaved();
    bool HasUnsavedChanges() const;
    void ClearEditRuntime();
    SceneCamera CurrentSceneCamera() const;
    void SetEditorCamera(const SceneCamera& camera);

    // Projects (StudioHub.cpp)
    void ShowHub();
    void DrawHub();
    void DrawNewProjectModal();
    bool OpenProject(const std::filesystem::path& folderOrFile);
    void CloseProject();
    void RunGuarded(std::function<void()> action); // Asks about unsaved work first
    void DrawUnsavedModal();
    void UpdateAutosave();
    void RemoveAutosave();
    void DrawRecoveryModal();

    // Project files (StudioAssets.cpp)
    struct OpenTextFile { std::string path, text, saved; };
    struct AssetEntry { std::string name; bool isFolder; std::uintmax_t size; };
    enum class NewAsset { Script, Scene, VfxPreset, Folder };
    void DrawAssetBrowserPanel();
    void DrawNewAssetModal();
    void RefreshAssetList();
    void BeginCreateAsset(NewAsset kind);
    void OpenAsset(const std::string& path);
    void InsertAsset(const std::string& path);
    std::string ImportFile(const std::filesystem::path& source, const std::string& folder); // Returns the new path
    void ImportFiles(const std::vector<std::filesystem::path>& files);
    int  LoadTextFile(const std::string& path); // Index into m_openFiles, -1 on failure
    bool SaveTextFile(OpenTextFile& file);
    bool SaveAllFiles();
    void OnAssetChanged(const std::string& path);
    void MakeAssetPathsRelative(World& world, entt::entity entity);

    // Team Create (StudioCollab.cpp)
    CollabCallbacks MakeCollabCallbacks();
    std::optional<std::filesystem::path> OpenTeamCopy(const ProjectConfig& config, std::string& error);
    void UpdateCollab(float dt);
    void HostTeamSession(bool online);
    void JoinTeamSession();
    void LeaveTeamSession();
    void LoadCollabSettings();
    void SaveCollabSettings() const;
    void DrawCollabMenu();
    void DrawTeamPanel();
    void DrawUserFields();
    void DrawJoinModal();
    void DrawTeammates(const glm::mat4& viewProj, const ImVec2& origin, const ImVec2& size);
    bool IsGuest() const { return m_collab.GetState() == CollabSession::State::Joined; } // The host owns the project
    const CollabUser* LockedByTeammate(entt::entity entity) const; // Null if free, or during Play
    const CollabUser* FileLockedByTeammate(const std::string& path) const;

    void ApplyGraphicsSettings();

    void InsertEntity(ClassType type, entt::entity parent);
    void DeleteSelected();

    GLFWwindow* m_window = nullptr;

    World m_editWorld;
    World m_playWorld;
    bool m_isPlaying = false;

    Framebuffer m_viewportFbo;
    SceneRenderer m_renderer;
    PhysicsWorld m_physics;
    AnimationManager m_anim;
    VfxManager m_vfx;
    AudioEngine m_audio;
    UiSystem m_ui;
    InputService m_input;
    LuaEngine m_lua;
    EditorCamera m_camera;

    Project m_project;
    ProjectLock m_projectLock;
    RecentProjects m_recent;
    bool m_showHub = true;
    bool m_quit = false;
    std::string m_iniPath;
    std::string m_hubError, m_hubSearch, m_openProjectPath;
    std::string m_newProjectName, m_newProjectFolder, m_newProjectError;
    int m_newProjectTemplate = 0;

    std::function<void()> m_guardedAction;
    std::vector<std::string> m_unsavedItems;
    bool m_openUnsavedModal = false;
    bool m_recoveryPending = false;     // An auto-save from a crash waits for the user's decision
    double m_lastAutosaveTime = 0.0;

    std::string m_assetFolder;          // Shown in the Asset Browser. Empty = project root
    std::vector<AssetEntry> m_assetEntries;
    double m_assetRefreshTime = 0.0;
    NewAsset m_newAssetKind = NewAsset::Script;
    std::string m_newAssetName;
    bool m_openNewAsset = false;
    std::vector<OpenTextFile> m_openFiles;
    int m_activeFile = -1;              // Shown in the Script Editor instead of m_activeScript
    bool m_focusScriptEditor = false;
    bool m_scriptEditorFocused = false;
    bool m_wasEditingItem = false;

    SceneCamera m_playCamera;           // workspace.CurrentCamera during Play Mode
    SceneCamera m_cameraBeforePlay;
    bool m_scriptMovedCamera = false;

    GraphicsSettings m_playGraphics;    // Changed by the Luau `Settings` API during Play Mode
    GraphicsSettings m_appliedGraphics;

    std::string m_scenePath;            // Empty until the scene is saved or opened
    std::string m_savedScene;           // Last saved contents, to detect unsaved changes
    std::string m_saveAsName;
    bool m_openSaveAs = false;
    bool m_openExport = false;
    GameExportOptions m_export;
    GameExportResult m_exportResult;
    std::string m_exportScene;          // Empty = the scene open in Studio
    std::string m_exportFolder;         // Empty = exports/<game name>
    std::vector<std::string> m_exportScenes;

    entt::entity m_selected = entt::null;
    entt::entity m_activeScript = entt::null;
    int m_selectedEmitterIdx = 0;
    entt::entity m_propertiesShown = entt::null; // Instance in the Properties panel last frame

    bool m_isFlying = false;
    bool m_viewportHovered = false;
    bool m_showColliders = false;
    bool m_lastUiConsumed = false;
    ImVec2 m_lastViewportMin{0.0f, 0.0f};
    ImVec2 m_lastViewportSize{960.0f, 540.0f};
    std::vector<DebugColliderBox> m_debugBoxes;

    CollabSession m_collab{m_editWorld, MakeCollabCallbacks()};
    std::string m_collabName = "Builder", m_collabServers, m_joinText, m_collabPassword, m_collabError, m_chatInput;
    glm::vec3 m_collabColor{0.4f, 0.6f, 1.0f};
    int m_collabPort = CollabSession::kDefaultPort;
    std::vector<std::string> m_collabAddresses;
    std::string m_collabEndReason;      // Shown until the user closes the message
    bool m_openCollabEnded = false, m_openJoin = false, m_focusTeamPanel = false;
    bool m_openingTeamCopy = false;     // OpenProject is part of joining
    bool m_isTeamCopy = false, m_teamCopyReady = false;
    bool m_uiInteracting = false;       // Dragging the gizmo or using a field, last frame
    bool m_editingScriptText = false;
    size_t m_teammateEditsAtPlay = 0;
    std::vector<std::string> m_assetsChangedDuringPlay;

    ImGuizmo::OPERATION m_gizmoOp = ImGuizmo::TRANSLATE;
    ImGuizmo::MODE m_gizmoMode = ImGuizmo::WORLD;
    bool m_snapEnabled = false;
    float m_snapTranslate = 0.5f;
    float m_snapRotateDeg = 15.0f;
    float m_snapScale = 0.25f;

    bool m_dockLayoutBuilt = false;
    bool m_consoleAutoScroll = true;
    std::string m_consoleCommand;
    float m_smoothedFps = 60.0f;
};

} // namespace lego
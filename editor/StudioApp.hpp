#pragma once

#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include <glad/gl.h>
#include <GLFW/glfw3.h>
#include <imgui.h>
#include <ImGuizmo.h>

#include "editor/EditorCamera.hpp"
#include "editor/building/BuildTools.hpp"
#include "editor/building/Keybinds.hpp"
#include "editor/building/Selection.hpp"
#include "editor/building/TerrainBrush.hpp"
#include "editor/building/TerrainGenerator.hpp"
#include "editor/building/TerrainRing.hpp"
#include "editor/building/UndoRedoStack.hpp"
#include "editor/GameExporter.hpp"
#include "editor/ProjectTemplates.hpp"
#include "editor/UserFiles.hpp"
#include "editor/VfxStudioPanel.hpp"
#include "editor/collab/CollabSession.hpp"
#include "editor/collab/GitCloudSync.hpp"
#include "editor/ui/AnimatedBackground.hpp"
#include "editor/ui/ThemeManager.hpp"
#include "editor/ui/Widgets.hpp"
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
#include "engine/vfx/DestructionSystem.hpp"
#include "engine/vfx/VfxSystem.hpp"

namespace velvet {

void CenterNextModal(float width);
void BeginCard(); // A group in the ribbon, with a caption at the bottom
void EndCard(const char* caption);

class StudioApp {
public:
    StudioApp() = default;
    ~StudioApp();

    bool Init(const std::string& projectToOpen); // Empty = start on the Project Hub
    void Run();
    void Shutdown();

private:
    friend class VfxStudioPanel;
    World& ActiveWorld() { return m_isPlaying ? m_playWorld : m_editWorld; }

    void EnterPlayMode();
    void ExitPlayMode();

    void BuildDefaultDockLayout(ImGuiID dockspaceId);

    // Menus, ribbon and command palette (StudioRibbon.cpp)
    void DrawMainMenu();
    void DrawRibbon();
    void DrawCommandPalette();
    void DrawInsertMenuItems(entt::entity parent);
    void DrawClassPicker(entt::entity parent); // The "+" popup, with search

    // 3D view and building tools (StudioViewport.cpp)
    enum class Tool { Select, Move, Scale, Rotate };
    struct ViewRect { ImVec2 min, size; glm::mat4 view, proj; };
    void DrawViewportPanel(float dt);
    void UpdateCameraInput(bool lockedCursor);
    void UpdateBuildTools(const ViewRect& rect, float dt);
    void DrawSelectionBoxes(const ViewRect& rect);
    void DrawMoveRotateGizmo(const ViewRect& rect);
    void DrawFaceHandles(const ViewRect& rect);
    void DrawViewportHints(const ViewRect& rect);
    void DrawPerformance(const ViewRect& rect);
    static Ray RayAt(const ViewRect& rect, ImVec2 point);
    entt::entity PickEntity(const ViewRect& rect) const;
    void BeginDrag(const char* name, bool wholeSubtrees);
    void EndDrag(bool keep);
    void MoveDragged(const glm::mat4& delta);
    void UpdateSurfaceDrag(const Ray& ray);
    void UpdateFaceDrag(const Ray& ray);

    // Terrain tools (StudioTerrain.cpp)
    bool IsBrushing() const { return m_brush.tool != TerrainTool::None && !m_isPlaying; } // Instead of the building tools
    void SetTerrainTool(TerrainTool tool, TerrainLayer layer = TerrainLayer::Grass);
    void ResizeBrush(float factor);
    void AimBrush(const ViewRect& rect);
    void UpdateBrush(float dt);
    void EndStroke(bool keep);
    void DrawBrushRing(const glm::mat4& viewProj);
    void GenerateLandscape(std::optional<TerrainPreset> preset); // Nothing = flat
    void DrawTerrainTab();
    void EndWaterDrag(bool now = false); // Otherwise when the slider is let go
    void SelectInMarquee(const ViewRect& rect, ImVec2 from, ImVec2 to);
    bool IsTransforming() const { return m_drag.kind == DragKind::Surface || m_drag.kind == DragKind::Gizmo || m_drag.kind == DragKind::Face; }
    float MoveStep() const { return ImGui::GetIO().KeyAlt ? 0.0f : m_moveSnap; }     // Alt = without snapping
    float RotateStep() const { return ImGui::GetIO().KeyAlt ? 0.0f : m_rotateSnap; }
    MeshBounds GetMeshBounds() { return [this](const World& w, entt::entity e, glm::vec3& c, glm::vec3& h) { return m_anim.GetMeshBounds(w, e, c, h); }; }
    void ShowPill(std::string text) { m_pillText = std::move(text); m_pillTime = glfwGetTime(); }

    // Commands (StudioEdit.cpp)
    entt::entity Selected() const { return m_selection.Primary(m_isPlaying ? m_playWorld : m_editWorld); }
    void Select(entt::entity entity);
    void RunAction(Action action);
    bool CanRun(Action action) const;
    void HandleShortcuts();
    void RecordEdit(const char* name, const std::function<void()>& change); // One undo step
    void BeginPropertyEdit(); // Everything until EndPropertyEdit is one undo step, if something changed
    void EndPropertyEdit();
    void UndoRedo(bool undo);
    void ClearUndo();
    entt::entity ParentFor(ClassType type, entt::entity wanted);
    void InsertEntity(ClassType type, entt::entity parent);
    void DeleteSelected();
    void DuplicateSelected();
    void CopySelected();
    void Paste(entt::entity into); // Null = where the originals are
    void GroupSelected();
    void UngroupSelected();
    void ReparentSelected(entt::entity parent);
    void RenameEntity(entt::entity entity, const std::string& name);
    void TurnSelected(const glm::vec3& axis);
    void FocusSelected();
    const CollabUser* AnyLockedByTeammate(const std::vector<entt::entity>& roots) const;

    // Explorer and Properties (StudioExplorer.cpp, StudioProperties.cpp)
    struct ExplorerRow { entt::entity entity; int depth; bool hasChildren, open; };
    void DrawExplorerPanel();
    void CollectExplorerRows(entt::entity entity, int depth, std::vector<ExplorerRow>& rows);
    void DrawExplorerRow(const ExplorerRow& row, int index, const std::vector<ExplorerRow>& rows);
    void DrawInstanceMenu(entt::entity entity);
    void DrawPropertiesPanel();
    bool m_showLighting=false;
    std::string m_presetPath="Aero.lighting.json", m_presetStatus;
    void DrawLightingStudio();
    void DrawGrassButton(); // In the ribbon
    VfxStudioPanel m_vfxStudio;
    void DrawPropertyRows(World& w, entt::entity entity);
    void DrawVfxInspector(World& w, entt::entity entity, VfxSystemComponent& vfx);
    bool DrawAssetPicker(std::string& value, AssetKind kind, bool allowBuiltIns = false);
    template <typename C, typename T, typename Draw> bool PropertyRow(const char* label, T C::*member, Draw&& draw);
    bool BeginPropertyRow(const char* label, bool mixed = false);
    bool EndPropertyRow(bool canReset, const char* label); // True if the reset button was pressed
    bool BeginPropertyGroup(const char* title, std::initializer_list<const char*> rows, bool open = true);
    void EndPropertyGroup();

    // Settings and themes (StudioSettings.cpp)
    void LoadSettings();
    void SaveSettings();
    void ApplyAppearance();           // Between frames
    void OpenSettings(const char* tab) { m_showSettings = true; m_settingsTab = tab; }
    void DrawSettingsWindow();
    void DrawAppearanceTab();
    void DrawBackgroundsTab();
    void DrawKeybindsTab();
    void DrawWallpaper(float dt);
    bool BeginPanel(const char* name, ImGuiWindowFlags flags = 0); // ImGui::Begin plus the panel's own background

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
    void ImportSfxIntoSoundService(const std::vector<std::filesystem::path>& files);
    bool ApplyAssetToEntity(entt::entity entity, const std::string& path);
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
    void DrawCloudProjectModal();
    void StartCloudSession();
    void StopCloudSession(bool pushFinal);
    void UpdateCloud(float dt);
    void TriggerCloudPush(const std::string& reason);
    void EnableCloudOnProject();
    void DrawTeammates(const glm::mat4& viewProj, const ImVec2& origin, const ImVec2& size);
    bool IsGuest() const { return m_collab.GetState() == CollabSession::State::Joined; } // The host owns the project
    const CollabUser* LockedByTeammate(entt::entity entity) const; // Null if free, or during Play
    const CollabUser* FileLockedByTeammate(const std::string& path) const;

    void ApplyGraphicsSettings();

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
    DestructionManager m_destruction;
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

    Selection m_selection;
    entt::entity m_activeScript = entt::null;
    int m_selectedEmitterIdx = 0;
    size_t m_propertiesShown = 0;       // Version of the selection in the Properties panel last frame
    std::string m_propertyFilter;
    bool m_groupMatches = false;        // The title of the group matches the filter, so all its rows show
    uint64_t m_angleOwner = 0;          // Rotation as typed, see DrawPropertyRows
    glm::vec3 m_angles{0.0f};
    glm::quat m_angleRotation{1.0f, 0.0f, 0.0f, 0.0f};

    UndoRedoStack m_undo;
    bool m_editingProperties = false;   // BeginPropertyEdit was called
    std::string m_editName;             // For the undo step
    bool m_fieldsHovered = false;       // Mouse over Properties, the Script Editor or a popup, last frame
    struct ClipboardItem { SceneOps instances; glm::mat4 world{1.0f}; uint64_t parent = 0; };
    std::vector<ClipboardItem> m_clipboard;

    Keybinds m_keys;
    int m_rebinding = -1;               // Action waiting for keys * 2 + slot
    std::string m_rebindNote;

    // Explorer
    std::unordered_map<uint64_t, bool> m_explorerOpen;
    std::string m_explorerFilter;
    std::unordered_set<uint64_t> m_explorerMatches; // With a filter: matches and what they are in
    uint64_t m_explorerAnchor = 0;      // Where a Shift+Click range starts
    size_t m_explorerSeen = 0;          // Version of the selection it last scrolled to
    uint64_t m_renaming = 0;
    bool m_renameFocus = false;
    std::string m_renameText;
    std::string m_classFilter;

    bool m_isFlying = false;
    bool m_viewportHovered = false;
    bool m_showColliders = false;
    bool m_showPerformance = false; // F3
    float m_frameTimes[120]{};      // Of the last frames in ms, a ring
    int m_frameTimeAt = 0;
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

    // Always-On Cloud Team Create (GitHub-backed)
    enum class CloudState { Off, Cloning, Enabling, Probing, Pulling, Hosting, Joined, Migrating, OfflineFallback };
    CloudSyncWorker m_cloudWorker;
    CloudState m_cloudState = CloudState::Off;
    std::string m_cloudRepoInput;
    std::string m_cloudBranchInput = "main";
    std::string m_cloudToken;
    std::string m_cloudCloneFolder;
    std::string m_cloudError;
    std::string m_cloudLastSyncText;
    double m_cloudNextAutoSave = 0.0;
    double m_cloudMigrateAt = 0.0;
    UserId m_cloudPrevUserId = 0;
    bool m_openCloudModal = false;
    bool m_cloudDirty = false;
    bool m_cloudPushQueued = false;
    bool m_cloudMigratingPromote = false;

    Tool m_tool = Tool::Select;
    bool m_localSpace = false;
    bool m_collisions = true;
    float m_moveSnap = 0.5f;            // 0 = off
    float m_rotateSnap = 15.0f;
    enum class DragKind { None, Pending, Surface, Marquee, Gizmo, Face, Cancelled };
    struct DragItem { uint64_t uuid; glm::mat4 world; glm::vec3 size; bool isRoot, hasSize; };
    struct ViewDrag {
        DragKind kind = DragKind::None;
        ImVec2 from{0.0f, 0.0f};
        uint64_t pressed = 0;           // Part under the mouse when the button went down
        bool wasSelected = false, adding = false;
        std::vector<DragItem> items;    // As they were. Parents before children
        std::unordered_set<entt::entity> moving;
        std::vector<OrientedBox> bodies;
        OrientedBox start, now;         // Box around everything
        glm::vec3 grabbed{0.0f};        // Where the mouse holds it, in its own space
        float distance = 0.0f, along = 0.0f, sign = 1.0f;
        glm::quat turned{1.0f, 0.0f, 0.0f, 0.0f}; // By the R and T keys
        int axis = 0;
        bool single = false;            // One Part or MeshPart: pull a face instead of scaling everything
        glm::mat4 gizmo{1.0f}, gizmoStart{1.0f};
    };
    ViewDrag m_drag;
    TerrainBrush m_brush;
    TerrainStroke m_stroke;             // While the mouse button is down
    TerrainRing m_ring;
    std::optional<glm::vec2> m_brushAt; // World x and z under the mouse
    TerrainRecipe m_recipe;
    float m_newTerrainSize = 512.0f;
    bool m_draggingWater = false;
    ImVec2 m_rightPressed{0.0f, 0.0f};
    bool m_panning = false;
    float m_viewDistance = 25.0f;       // To what is in the middle of the view, for zoom and pan
    bool m_viewMenu = false;
    std::string m_pillText;             // Shown briefly in the 3D view
    double m_pillTime = -10.0;

    ThemeManager m_themes;
    AnimatedBackgrounds m_backgrounds;
    UiFonts m_fonts;
    bool m_appearanceChanged = true;    // Colors, sizes or font: applied before the next frame
    bool m_settingsChanged = false;     // Saved when the mouse is let go
    float m_interfaceScale = 1.0f, m_fontSize = 15.0f;
    std::string m_fontPath, m_fontNote; // Empty = the usual font
    bool m_fontChanged = true;
    bool m_showSettings = false;
    std::string m_settingsTab, m_themeName, m_themeNote;
    int m_backgroundSlot = 0;
    int m_ribbonTab = 0;
    bool m_openPalette = false;
    std::string m_paletteText;
    int m_paletteRow = 0;

    bool m_dockLayoutBuilt = false, m_firstLayout = true;
    int m_frontTabsIn = 0; // Frames
    bool m_consoleAutoScroll = true;
    std::string m_consoleCommand;
    float m_smoothedFps = 60.0f;
};

} // namespace velvet
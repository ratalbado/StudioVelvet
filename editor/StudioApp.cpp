#include "editor/StudioApp.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <functional>
#include <utility>

#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp>

#include <imgui_internal.h>
#include <imgui_stdlib.h>
#include <imgui_impl_glfw.h>
#include <imgui_impl_opengl3.h>

#include "engine/core/Log.hpp"
#include "engine/core/Paths.hpp"
#include "engine/vfx/VfxSerializer.hpp"

namespace lego {

namespace {

constexpr const char* kDragDropEntityPayload = "LEGO_ENTITY_ID";

void ApplyStudioTheme() {
    ImGui::StyleColorsDark();
    ImGuiStyle& s = ImGui::GetStyle();
    s.WindowRounding = 3.0f;
    s.FrameRounding = 3.0f;
    s.TabRounding = 3.0f;
    s.ScrollbarRounding = 3.0f;
    s.WindowPadding = ImVec2(6.0f, 6.0f);
    s.FramePadding = ImVec2(6.0f, 3.0f);
    s.ItemSpacing = ImVec2(6.0f, 4.0f);

    auto& c = s.Colors;
    c[ImGuiCol_WindowBg]      = ImVec4(0.14f, 0.15f, 0.17f, 1.00f);
    c[ImGuiCol_Header]        = ImVec4(0.22f, 0.25f, 0.30f, 1.00f);
    c[ImGuiCol_HeaderHovered] = ImVec4(0.27f, 0.44f, 0.68f, 0.85f);
    c[ImGuiCol_HeaderActive]  = ImVec4(0.22f, 0.50f, 0.82f, 1.00f);
    c[ImGuiCol_TitleBg]       = ImVec4(0.11f, 0.12f, 0.14f, 1.00f);
    c[ImGuiCol_TitleBgActive] = ImVec4(0.16f, 0.18f, 0.22f, 1.00f);
    c[ImGuiCol_Tab]           = ImVec4(0.16f, 0.18f, 0.21f, 1.00f);
    c[ImGuiCol_TabSelected]   = ImVec4(0.24f, 0.36f, 0.52f, 1.00f);
    c[ImGuiCol_Button]        = ImVec4(0.22f, 0.24f, 0.28f, 1.00f);
    c[ImGuiCol_ButtonHovered] = ImVec4(0.28f, 0.44f, 0.66f, 1.00f);
    c[ImGuiCol_FrameBg]       = ImVec4(0.10f, 0.11f, 0.13f, 1.00f);
}

const char* ClassBadge(ClassType type) {
    switch (type) {
        case ClassType::DataModel:    return "[Game]";
        case ClassType::Workspace:    return "[World]";
        case ClassType::Lighting:     return "[Sun]";
        case ClassType::SoundService: return "[Audio]";
        case ClassType::StarterGui:   return "[GUI]";
        case ClassType::Folder:       return "[Dir]";
        case ClassType::Part:         return "[Part]";
        case ClassType::MeshPart:     return "[Mesh]";
        case ClassType::VfxSystem:    return "[VFX]";
        case ClassType::Sound:        return "[Snd]";
        case ClassType::ScreenGui:    return "[UI]";
        case ClassType::Script:       return "[Lua]";
    }
    return "[Inst]";
}

ImVec4 ClassBadgeColor(ClassType type) {
    switch (type) {
        case ClassType::DataModel:    return ImVec4(0.95f, 0.82f, 0.35f, 1.0f);
        case ClassType::Workspace:    return ImVec4(0.45f, 0.85f, 0.55f, 1.0f);
        case ClassType::Lighting:     return ImVec4(1.00f, 0.86f, 0.38f, 1.0f);
        case ClassType::SoundService: return ImVec4(0.45f, 0.94f, 0.72f, 1.0f);
        case ClassType::StarterGui:   return ImVec4(0.96f, 0.56f, 0.86f, 1.0f);
        case ClassType::Folder:       return ImVec4(0.92f, 0.78f, 0.42f, 1.0f);
        case ClassType::Part:         return ImVec4(0.40f, 0.74f, 0.98f, 1.0f);
        case ClassType::MeshPart:     return ImVec4(0.35f, 0.92f, 0.82f, 1.0f);
        case ClassType::VfxSystem:    return ImVec4(1.00f, 0.58f, 0.22f, 1.0f);
        case ClassType::Sound:        return ImVec4(0.58f, 0.96f, 0.62f, 1.0f);
        case ClassType::ScreenGui:    return ImVec4(0.98f, 0.72f, 0.90f, 1.0f);
        case ClassType::Script:       return ImVec4(0.75f, 0.58f, 0.98f, 1.0f);
    }
    return ImVec4(0.8f, 0.8f, 0.8f, 1.0f);
}

} // namespace

StudioApp::~StudioApp() { Shutdown(); }

bool StudioApp::Init(const std::string& projectToOpen) {
    if (!glfwInit()) { Logger::Error("Failed to initialize GLFW"); return false; }

    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 3);
    glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
#ifdef __APPLE__
    glfwWindowHint(GLFW_OPENGL_FORWARD_COMPAT, GL_TRUE);
#endif

    m_window = glfwCreateWindow(1440, 860, "Lego Studio", nullptr, nullptr);
    if (!m_window) { Logger::Error("Failed to create GLFW window"); glfwTerminate(); return false; }

    glfwMakeContextCurrent(m_window);
    glfwSwapInterval(1);
    if (!gladLoadGL(glfwGetProcAddress)) { Logger::Error("Failed to load OpenGL 3.3 via GLAD"); return false; }

    Logger::Info(std::string("GPU: ") + reinterpret_cast<const char*>(glGetString(GL_RENDERER)));

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.ConfigFlags |= ImGuiConfigFlags_DockingEnable;
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    std::error_code ec;
    std::filesystem::create_directories(GetStudioConfigDir(), ec);
    m_iniPath = PathToUtf8(GetStudioConfigDir() / "imgui.ini"); // Not in the project: panel layout is personal
    io.IniFilename = m_iniPath.c_str();
    ApplyStudioTheme();

    ImGui_ImplGlfw_InitForOpenGL(m_window, true);
    ImGui_ImplOpenGL3_Init("#version 330 core");

    if (!m_renderer.Init() || !m_vfx.Init()) return false;
    m_audio.Init();
    m_viewportFbo.Create(960, 540);

    m_renderer.SetMeshDrawProvider([this](const World& w, entt::entity e, CustomMeshDraw& out) {
        return m_anim.FillMeshDraw(w, e, out);
    });
    m_physics.SetMeshColliderProvider([this](const World& w, entt::entity e, MeshColliderData& out) {
        return m_anim.FillMeshCollider(w, e, out);
    });

    // Files dropped on the window are imported into the project
    glfwSetWindowUserPointer(m_window, this);
    glfwSetDropCallback(m_window, [](GLFWwindow* window, int count, const char** paths) {
        std::vector<std::filesystem::path> files;
        for (int i = 0; i < count; ++i) files.push_back(PathFromUtf8(paths[i]));
        static_cast<StudioApp*>(glfwGetWindowUserPointer(window))->ImportFiles(files);
    });

    m_recent.Load();
    LoadCollabSettings();
    if (!projectToOpen.empty()) OpenProject(std::filesystem::absolute(projectToOpen, ec));
    return true;
}

void StudioApp::EnterPlayMode() {
    if (m_isPlaying) return;

    m_audio.StopWorld(&m_editWorld);
    m_ui.UnloadAll();
    m_input.Reset();
    SaveAllFiles(); // Scripts and HUD files run from disk

    m_editWorld.CloneTo(m_playWorld);
    m_isPlaying = true;
    m_teammateEditsAtPlay = m_collab.TeammateEdits();
    m_playGraphics = GraphicsSettings{};

    m_playCamera = m_cameraBeforePlay = CurrentSceneCamera();
    m_scriptMovedCamera = false;

    // Same Instances, different entity numbers
    m_selected = m_playWorld.FindByUuid(m_editWorld.GetUuid(m_selected));
    m_activeScript = m_playWorld.FindByUuid(m_editWorld.GetUuid(m_activeScript));

    m_anim.ClearWorldRuntime(&m_playWorld);
    m_anim.Update(m_playWorld, 0.0f);
    m_vfx.ClearWorldRuntime(&m_playWorld);

    // Load RmlUi ScreenGui documents BEFORE Lua starts so startup scripts can bind OnClick / SetText!
    m_ui.Update(m_playWorld, static_cast<int>(m_lastViewportSize.x), static_cast<int>(m_lastViewportSize.y));

    m_physics.Start(m_playWorld);
    m_audio.StartPlayOnStartSounds(m_playWorld);
    m_lua.Start(m_playWorld, &m_physics, &m_anim, &m_vfx, &m_audio, &m_ui, &m_input, m_window, &m_playGraphics, &m_playCamera);
}

void StudioApp::ExitPlayMode() {
    if (!m_isPlaying) return;

    m_input.SetMouseBehavior(m_window, MouseBehavior::Default);
    m_input.Reset();

    m_lua.Stop();
    m_ui.UnloadAll(); // Cleanly unloads all Play-mode RmlUi HUD documents & DOM listeners
    m_audio.StopWorld(&m_playWorld);
    m_physics.Stop();
    m_vfx.ClearWorldRuntime(&m_playWorld);
    m_anim.ClearWorldRuntime(&m_playWorld);
    const uint64_t selected = m_playWorld.GetUuid(m_selected), activeScript = m_playWorld.GetUuid(m_activeScript);
    m_playWorld.ResetEmpty();
    m_isPlaying = false;
    m_selected = m_editWorld.FindByUuid(selected); // Null if it only existed during Play
    m_activeScript = m_editWorld.FindByUuid(activeScript);
    if (m_scriptMovedCamera) SetEditorCamera(m_cameraBeforePlay);

    // Teammates kept editing m_editWorld during Play, so it is up to date already
    for (const std::string& path : std::exchange(m_assetsChangedDuringPlay, {})) OnAssetChanged(path);
    if (const size_t edits = m_collab.TeammateEdits() - m_teammateEditsAtPlay; edits > 0) {
        Logger::Info("[Team Create] " + std::to_string(edits) + (edits == 1 ? " edit" : " edits") + " by teammates while you were playing.");
    }

    m_anim.ResetWorldPlayback(m_editWorld);
    m_anim.Update(m_editWorld, 0.0f);
    m_vfx.ClearWorldRuntime(&m_editWorld);
}

void StudioApp::BuildDefaultDockLayout(ImGuiID dockspaceId) {
    m_dockLayoutBuilt = true;
    ImGui::DockBuilderRemoveNode(dockspaceId);
    ImGui::DockBuilderAddNode(dockspaceId, ImGuiDockNodeFlags_DockSpace);
    ImGui::DockBuilderSetNodeSize(dockspaceId, ImGui::GetMainViewport()->Size);

    ImGuiID dockMain = dockspaceId;
    ImGuiID dockRight = ImGui::DockBuilderSplitNode(dockMain, ImGuiDir_Right, 0.27f, nullptr, &dockMain);
    ImGuiID dockBottom = ImGui::DockBuilderSplitNode(dockMain, ImGuiDir_Down, 0.25f, nullptr, &dockMain);
    ImGuiID dockRightBottom = ImGui::DockBuilderSplitNode(dockRight, ImGuiDir_Down, 0.62f, nullptr, &dockRight);
    ImGuiID dockBottomRight = ImGui::DockBuilderSplitNode(dockBottom, ImGuiDir_Right, 0.50f, nullptr, &dockBottom);

    ImGui::DockBuilderDockWindow("3D Viewport", dockMain);
    ImGui::DockBuilderDockWindow("Explorer", dockRight);
    ImGui::DockBuilderDockWindow("Properties", dockRightBottom);
    ImGui::DockBuilderDockWindow("Asset Browser", dockBottom);
    ImGui::DockBuilderDockWindow("Output", dockBottom);
    ImGui::DockBuilderDockWindow("Team Create", dockBottom);
    ImGui::DockBuilderDockWindow("Script Editor", dockBottomRight);
    ImGui::DockBuilderFinish(dockspaceId);
}

void StudioApp::InsertEntity(ClassType type, entt::entity parent) {
    World& w = ActiveWorld();
    if (type == ClassType::ScreenGui) {
        parent = w.GetStarterGui();
    } else if (!w.IsValid(parent) || parent == w.GetDataModel() || parent == w.GetLighting() ||
               parent == w.GetStarterGui() || (parent == w.GetSoundService() && type != ClassType::Sound))
    {
        parent = w.GetWorkspace();
    }

    entt::entity e = w.CreateInstance(type, ClassTypeToString(type), parent);
    if (type == ClassType::Part || type == ClassType::MeshPart ||
        type == ClassType::VfxSystem || type == ClassType::Sound)
    {
        bool attachToParent = (type == ClassType::VfxSystem || type == ClassType::Sound) &&
                              w.Registry().any_of<PartComponent, MeshPartComponent>(parent);
        if (attachToParent) {
            w.Registry().get<TransformComponent>(e).position = glm::vec3(0.0f);
            w.MarkTransformDirty(e);
        } else {
            glm::vec3 spawnPos = m_camera.position + m_camera.GetForward() * 7.0f;
            spawnPos.y = (type == ClassType::MeshPart) ? 0.0f : std::max(spawnPos.y, 0.5f);
            w.SetWorldTransform(e, spawnPos, glm::quat(1.0f, 0.0f, 0.0f, 0.0f));
        }
        if (type == ClassType::MeshPart) {
            w.Registry().get<AnimatorComponent>(e).currentClip = "Idle";
            m_anim.Update(w, 0.0f);
        }
        if (m_isPlaying && (type == ClassType::Part || type == ClassType::MeshPart)) {
            m_physics.SyncEntityHierarchy(w, e);
        }
    }
    m_selected = e;
    m_selectedEmitterIdx = 0;
    if (type == ClassType::Script) { m_activeScript = e; m_activeFile = -1; }
}

void StudioApp::DeleteSelected() {
    World& w = ActiveWorld();
    if (!w.IsValid(m_selected) || w.IsProtectedService(m_selected)) return;

    std::function<void(entt::entity)> cleanupSubtree = [&](entt::entity e) {
        for (entt::entity c : w.GetChildren(e)) cleanupSubtree(c);
        if (m_isPlaying) m_physics.SyncEntityDestroyed(e);
        m_audio.Stop(w, e);
    };
    if (const CollabUser* user = m_isPlaying ? nullptr : m_collab.SubtreeLockedByOther(w.GetUuid(m_selected))) {
        Logger::Warn("Not deleted: " + user->name + " is editing it.");
        return;
    }
    cleanupSubtree(m_selected);

    if (m_activeScript == m_selected) m_activeScript = entt::null;
    w.DestroyEntity(m_selected);
    m_selected = entt::null;
}

void StudioApp::DrawMainMenuAndToolbar() {
    if (ImGui::BeginMainMenuBar()) {
        if (ImGui::BeginMenu("File")) {
            if (ImGui::MenuItem("Reset Default Scene", nullptr, false, !m_isPlaying && !IsGuest())) {
                RunGuarded([this] {
                    ClearEditRuntime();
                    WriteStarterAudioFiles(m_project.Root()); // The demo scene uses these
                    WriteStarterHudFiles(m_project.Root());
                    m_editWorld.PopulateDefaultScene();
                    m_scenePath.clear(); // So Ctrl+S cannot overwrite the scene that was open
                    MarkSceneSaved();
                    m_anim.Update(m_editWorld, 0.0f);
                    m_selected = m_editWorld.FindFirstChild(m_editWorld.GetStarterGui(), "MainHud");
                    m_activeScript = m_editWorld.FindFirstChild(m_editWorld.GetWorkspace(), "HudCombatScript");
                    Logger::Info("Default scene reset.");
                    m_collab.SceneReplaced("");
                });
            }
            DrawFileMenuSceneItems();
            ImGui::Separator();
            if (ImGui::MenuItem("Switch Project / Project Hub")) ShowHub();
            if (ImGui::MenuItem("Exit")) glfwSetWindowShouldClose(m_window, GLFW_TRUE);
            ImGui::EndMenu();
        }
        if (ImGui::BeginMenu("Insert")) {
            if (ImGui::MenuItem("Part"))       InsertEntity(ClassType::Part, m_selected);
            if (ImGui::MenuItem("MeshPart"))   InsertEntity(ClassType::MeshPart, m_selected);
            if (ImGui::MenuItem("VFX System")) InsertEntity(ClassType::VfxSystem, m_selected);
            if (ImGui::MenuItem("Sound"))      InsertEntity(ClassType::Sound, m_selected);
            if (ImGui::MenuItem("ScreenGui"))  InsertEntity(ClassType::ScreenGui, m_selected);
            if (ImGui::MenuItem("Script"))     InsertEntity(ClassType::Script, m_selected);
            if (ImGui::MenuItem("Folder"))     InsertEntity(ClassType::Folder, m_selected);
            ImGui::EndMenu();
        }
        DrawCollabMenu();
        if (ImGui::BeginMenu("Layout")) {
            if (ImGui::MenuItem("Reset Studio Dock Layout")) m_dockLayoutBuilt = false;
            ImGui::EndMenu();
        }

        std::string status = m_isPlaying ? "PLAYING" : "EDIT MODE";
        char buf[128];
        std::snprintf(buf, sizeof(buf), "%s  |  %.0f FPS  |  RmlUi: %s",
                      (status + (m_collab.IsLive() ? "  |  Team: " + std::to_string(m_collab.Users().size()) : std::string())).c_str(), m_smoothedFps, m_ui.IsInitialized() ? "Ready" : "Off");
        float textW = ImGui::CalcTextSize(buf).x;
        ImGui::SetCursorPosX(ImGui::GetWindowWidth() - textW - 14.0f);
        ImGui::TextColored(m_isPlaying ? ImVec4(0.35f, 0.92f, 0.45f, 1.0f) : ImVec4(0.75f, 0.80f, 0.88f, 1.0f),
                           "%s", buf);

        ImGui::EndMainMenuBar();
    }

    ImGuiWindowFlags tbFlags = ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse;
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(8.0f, 5.0f));
    if (ImGui::Begin("Toolbar", nullptr, tbFlags)) {
        if (!m_isPlaying) {
            ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.16f, 0.56f, 0.26f, 1.0f));
            ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.20f, 0.68f, 0.32f, 1.0f));
            if (ImGui::Button("  Play (F5)  ")) EnterPlayMode();
            ImGui::PopStyleColor(2);
        } else {
            ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.72f, 0.20f, 0.20f, 1.0f));
            ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.86f, 0.26f, 0.26f, 1.0f));
            if (ImGui::Button("  Stop (F5)  ")) ExitPlayMode();
            ImGui::PopStyleColor(2);
        }

        ImGui::SameLine(); ImGui::TextDisabled("|"); ImGui::SameLine();
        auto gizmoBtn = [&](const char* label, ImGuizmo::OPERATION op) {
            bool active = (m_gizmoOp == op);
            if (active) ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.24f, 0.48f, 0.78f, 1.0f));
            if (ImGui::Button(label)) m_gizmoOp = op;
            if (active) ImGui::PopStyleColor();
            ImGui::SameLine();
        };
        gizmoBtn("Move", ImGuizmo::TRANSLATE);
        gizmoBtn("Rotate", ImGuizmo::ROTATE);
        gizmoBtn("Scale", ImGuizmo::SCALE);

        if (ImGui::Button(m_gizmoMode == ImGuizmo::WORLD ? "World" : "Local")) {
            m_gizmoMode = (m_gizmoMode == ImGuizmo::WORLD) ? ImGuizmo::LOCAL : ImGuizmo::WORLD;
        }
        ImGui::SameLine(); ImGui::Checkbox("Snap", &m_snapEnabled);

        ImGui::SameLine(); ImGui::TextDisabled("|"); ImGui::SameLine();
        if (ImGui::Button("+Part")) InsertEntity(ClassType::Part, m_selected);
        ImGui::SameLine();
        if (ImGui::Button("+Mesh")) InsertEntity(ClassType::MeshPart, m_selected);
        ImGui::SameLine();
        if (ImGui::Button("+VFX"))  InsertEntity(ClassType::VfxSystem, m_selected);
        ImGui::SameLine();
        if (ImGui::Button("+Snd"))  InsertEntity(ClassType::Sound, m_selected);
        ImGui::SameLine();
        if (ImGui::Button("+UI"))   InsertEntity(ClassType::ScreenGui, m_selected);
        ImGui::SameLine();
        if (ImGui::Button("+Lua"))  InsertEntity(ClassType::Script, m_selected);

        ImGui::SameLine(); ImGui::TextDisabled("|"); ImGui::SameLine();
        ImGui::Checkbox("Colliders", &m_showColliders);
        ImGui::SameLine();
        if (ImGui::Button("Reload Shaders")) { m_renderer.ReloadShaders(); m_vfx.ReloadShaders(); }
        ImGui::SameLine();
        if (ImGui::Button("Reload UI")) { m_ui.ReloadAll(ActiveWorld()); }
    }
    ImGui::End();
    ImGui::PopStyleVar();
}

// Settings changed by game scripts are previewed during Play Mode and undone on Stop.
void StudioApp::ApplyGraphicsSettings() {
    const GraphicsSettings settings = m_isPlaying ? m_playGraphics : GraphicsSettings{};
    m_renderer.SetGraphicsSettings(settings);
    m_vfx.SetMaxParticles(settings.maxParticles);
    if (settings.vsync != m_appliedGraphics.vsync) glfwSwapInterval(settings.vsync ? 1 : 0);
    if (settings.fullscreen && !m_appliedGraphics.fullscreen) {
        Logger::Info("Settings.Fullscreen only takes effect in the exported game.");
    }
    m_appliedGraphics = settings;
}

void StudioApp::DrawViewportPanel(float dt) {
    ApplyGraphicsSettings();
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
    if (ImGui::Begin("3D Viewport")) {
        m_viewportHovered = ImGui::IsWindowHovered();
        ImVec2 contentPos = ImGui::GetCursorScreenPos();
        ImVec2 avail = ImGui::GetContentRegionAvail();
        int vpW = std::max(1, static_cast<int>(avail.x));
        int vpH = std::max(1, static_cast<int>(avail.y));

        m_lastViewportMin  = contentPos;
        m_lastViewportSize = ImVec2(static_cast<float>(vpW), static_cast<float>(vpH));
        m_viewportFbo.Resize(vpW, vpH, m_appliedGraphics.renderScale);

        ImGuiIO& io = ImGui::GetIO();
        bool lockedCursor = m_isPlaying && (m_input.GetMouseBehavior() == MouseBehavior::LockCenter);

        if (!lockedCursor && m_viewportHovered && ImGui::IsMouseDown(ImGuiMouseButton_Right)) m_isFlying = true;
        if (!ImGui::IsMouseDown(ImGuiMouseButton_Right) || lockedCursor) m_isFlying = false;

        if (m_isFlying) {
            m_camera.Look(io.MouseDelta.x, io.MouseDelta.y);
            float fwd   = (ImGui::IsKeyDown(ImGuiKey_W) ? 1.0f : 0.0f) - (ImGui::IsKeyDown(ImGuiKey_S) ? 1.0f : 0.0f);
            float right = (ImGui::IsKeyDown(ImGuiKey_D) ? 1.0f : 0.0f) - (ImGui::IsKeyDown(ImGuiKey_A) ? 1.0f : 0.0f);
            float up    = (ImGui::IsKeyDown(ImGuiKey_E) ? 1.0f : 0.0f) - (ImGui::IsKeyDown(ImGuiKey_Q) ? 1.0f : 0.0f);
            bool fast   = ImGui::IsKeyDown(ImGuiKey_LeftShift) || ImGui::IsKeyDown(ImGuiKey_RightShift);
            m_camera.Move(fwd, right, up, dt, fast);
            if (std::abs(io.MouseWheel) > 0.01f) m_camera.AdjustSpeed(io.MouseWheel);
        } else if (!m_isPlaying && !io.WantTextInput) {
            if (ImGui::IsKeyPressed(ImGuiKey_W)) m_gizmoOp = ImGuizmo::TRANSLATE;
            if (ImGui::IsKeyPressed(ImGuiKey_E)) m_gizmoOp = ImGuizmo::ROTATE;
            if (ImGui::IsKeyPressed(ImGuiKey_R)) m_gizmoOp = ImGuizmo::SCALE;
            if (ImGui::IsKeyPressed(ImGuiKey_F) && ActiveWorld().IsValid(m_selected)) {
                m_camera.FocusOn(glm::vec3(ActiveWorld().GetWorldMatrix(m_selected)[3]));
            }
        }

        // Forward viewport-relative pointer input to RmlUi during Play Mode
        m_lastUiConsumed = false;
        if (m_isPlaying && !lockedCursor && !m_isFlying) {
            ImVec2 mouse = ImGui::GetMousePos();
            float localX = mouse.x - contentPos.x;
            float localY = mouse.y - contentPos.y;
            bool inside = m_viewportHovered && localX >= 0.0f && localY >= 0.0f && localX <= avail.x && localY <= avail.y;
            m_lastUiConsumed = m_ui.ProcessPointer(
                localX, localY,
                ImGui::IsMouseDown(ImGuiMouseButton_Left),
                ImGui::IsMouseDown(ImGuiMouseButton_Right),
                inside ? io.MouseWheel : 0.0f,
                inside
            );
        }

        float aspect = static_cast<float>(vpW) / static_cast<float>(vpH);
        glm::mat4 view = m_camera.GetViewMatrix();
        glm::mat4 proj = m_camera.GetProjectionMatrix(aspect);
        float nowSec = static_cast<float>(glfwGetTime());

        World& world = ActiveWorld();

        // 1. Opaque Cel-Shader + Outlines + HDR Niagara VFX
        m_viewportFbo.Bind();
        m_viewportFbo.Clear(m_renderer.GetSkyColor(world));
        m_renderer.Render(world, view, proj, m_camera.position, m_isPlaying ? entt::null : m_selected, true, nowSec);
        m_viewportFbo.CopyDepthForSoftParticles();
        m_vfx.Render(world, view, proj, m_camera.position, m_viewportFbo.GetDepthCopyTexture(), m_viewportFbo.Width(), m_viewportFbo.Height(), nowSec, &m_anim);
        if (m_showColliders) {
            m_physics.GatherDebugBoxes(world, m_debugBoxes);
            m_renderer.RenderDebugColliders(m_debugBoxes, view, proj);
        }
        m_viewportFbo.Unbind();

        // 2. Dual-Kawase HDR Bloom + Tone-Mapping -> Display Texture (RGBA8)
        const auto& lc = world.GetLightingSettings();
        m_viewportFbo.ResolvePostProcess(lc.bloomEnabled && m_appliedGraphics.bloomEnabled, lc.bloomThreshold, lc.bloomIntensity, false);

        // 3. RmlUi Game HUD Overlay (AFTER Bloom/Tonemapping, BEFORE Dear ImGui!)
        m_ui.Update(world, vpW, vpH);
        m_viewportFbo.BindDisplayTarget();
        m_ui.Render(vpW, vpH);
        m_viewportFbo.Unbind();

        ImGui::Image(
            (ImTextureID)(uintptr_t)m_viewportFbo.GetColorTexture(),
            avail,
            ImVec2(0.0f, 1.0f),
            ImVec2(1.0f, 0.0f)
        );

        // ImGuizmo & 3D click-picking in Edit Mode (disabled in Play Mode so UI clicks & combat never conflict)
        if (!m_isPlaying) {
            DrawTeammates(proj * view, contentPos, avail);
            bool canGizmo = world.IsValid(m_selected) && !LockedByTeammate(m_selected) &&
                world.Registry().any_of<PartComponent, VfxSystemComponent, SoundComponent>(m_selected);
            ImGuizmo::Enable(canGizmo); // Off also ends a drag, e.g. when a teammate deleted the Instance
            if (canGizmo) {
                ImGuizmo::SetOrthographic(false);
                ImGuizmo::SetDrawlist();
                ImGuizmo::SetRect(contentPos.x, contentPos.y, avail.x, avail.y);

                auto& tr = world.Registry().get<TransformComponent>(m_selected);
                glm::mat4 gizmoMat = world.GetWorldMatrix(m_selected) * glm::scale(glm::mat4(1.0f), tr.size);

                bool useSnap = m_snapEnabled ^ io.KeyCtrl;
                float snapVals[3] = { m_snapTranslate, m_snapTranslate, m_snapTranslate };
                if (m_gizmoOp == ImGuizmo::ROTATE) snapVals[0] = snapVals[1] = snapVals[2] = m_snapRotateDeg;
                else if (m_gizmoOp == ImGuizmo::SCALE) snapVals[0] = snapVals[1] = snapVals[2] = m_snapScale;

                if (ImGuizmo::Manipulate(
                        glm::value_ptr(view), glm::value_ptr(proj),
                        m_gizmoOp, m_gizmoMode, glm::value_ptr(gizmoMat),
                        nullptr, useSnap ? snapVals : nullptr))
                {
                    glm::vec3 newPos = glm::vec3(gizmoMat[3]);
                    float sx = glm::length(glm::vec3(gizmoMat[0]));
                    float sy = glm::length(glm::vec3(gizmoMat[1]));
                    float sz = glm::length(glm::vec3(gizmoMat[2]));
                    if (sx > 1e-4f && sy > 1e-4f && sz > 1e-4f) {
                        glm::mat3 rotMat(glm::vec3(gizmoMat[0]) / sx, glm::vec3(gizmoMat[1]) / sy, glm::vec3(gizmoMat[2]) / sz);
                        world.SetWorldTransform(m_selected, newPos, glm::normalize(glm::quat_cast(rotMat)));
                        if (m_gizmoOp == ImGuizmo::SCALE && world.Registry().all_of<PartComponent>(m_selected)) {
                            tr.size = glm::max(glm::vec3(sx, sy, sz), glm::vec3(0.05f));
                        }
                    }
                }
            }

            if (m_viewportHovered && !m_isFlying &&
                ImGui::IsMouseClicked(ImGuiMouseButton_Left) &&
                !(canGizmo && ImGuizmo::IsOver()) && !ImGuizmo::IsUsing())
            {
                ImVec2 mouse = ImGui::GetMousePos();
                int px = static_cast<int>(mouse.x - contentPos.x);
                int py = vpH - 1 - static_cast<int>(mouse.y - contentPos.y);
                uint32_t picked = m_viewportFbo.ReadEntityIdAtPixel(px, py);
                if (picked == 0) m_selected = entt::null;
                else {
                    auto ent = static_cast<entt::entity>(picked - 1u);
                    if (world.IsValid(ent)) { m_selected = ent; m_selectedEmitterIdx = 0; }
                }
            }
        }
    }
    ImGui::End();
    ImGui::PopStyleVar();
}

void StudioApp::DrawExplorerNode(entt::entity entity) {
    World& w = ActiveWorld();
    if (!w.IsValid(entity)) return;

    auto& reg = w.Registry();
    const auto& inst = reg.get<InstanceComponent>(entity);
    const auto& hc = reg.get<HierarchyComponent>(entity);

    ImGuiTreeNodeFlags flags =
        ImGuiTreeNodeFlags_OpenOnArrow |
        ImGuiTreeNodeFlags_OpenOnDoubleClick |
        ImGuiTreeNodeFlags_SpanAvailWidth;

    if (hc.childCount == 0) flags |= ImGuiTreeNodeFlags_Leaf;
    if (entity == m_selected) flags |= ImGuiTreeNodeFlags_Selected;
    if (entity == w.GetDataModel() || entity == w.GetWorkspace() ||
        entity == w.GetStarterGui() || inst.classType == ClassType::MeshPart)
    {
        flags |= ImGuiTreeNodeFlags_DefaultOpen;
    }

    ImGui::PushID(static_cast<int>(static_cast<uint32_t>(entity)));
    ImGui::PushStyleColor(ImGuiCol_Text, ClassBadgeColor(inst.classType));
    bool opened = ImGui::TreeNodeEx("##Node", flags, "%s %s", ClassBadge(inst.classType), inst.name.c_str());
    ImGui::PopStyleColor();

    if (ImGui::IsItemClicked(ImGuiMouseButton_Left) && !ImGui::IsItemToggledOpen()) {
        m_selected = entity;
        m_selectedEmitterIdx = 0;
        if (inst.classType == ClassType::Script) { m_activeScript = entity; m_activeFile = -1; }
    }

    if (const CollabUser* user = LockedByTeammate(entity)) {
        ImGui::SameLine();
        ImGui::TextColored(ImVec4(user->color.r, user->color.g, user->color.b, 1.0f), "(%s)", user->name.c_str());
    }

    bool isProtected = w.IsProtectedService(entity);
    if (!isProtected && ImGui::BeginDragDropSource()) {
        uint32_t rawId = static_cast<uint32_t>(entity);
        ImGui::SetDragDropPayload(kDragDropEntityPayload, &rawId, sizeof(rawId));
        ImGui::Text("Move %s", inst.name.c_str());
        ImGui::EndDragDropSource();
    }

    if (entity != w.GetDataModel() && entity != w.GetLighting() && ImGui::BeginDragDropTarget()) {
        if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload(kDragDropEntityPayload)) {
            auto dragged = static_cast<entt::entity>(*static_cast<const uint32_t*>(payload->Data));
            if (const CollabUser* user = w.IsValid(dragged) ? LockedByTeammate(dragged) : nullptr) Logger::Warn("Not moved: " + user->name + " is editing it.");
            else if (w.SetParent(dragged, entity, true) && m_isPlaying) m_physics.SyncEntityHierarchy(w, dragged);
        }
        ImGui::EndDragDropTarget();
    }

    if (ImGui::BeginPopupContextItem()) {
        m_selected = entity;
        if (entity == w.GetStarterGui()) {
            if (ImGui::MenuItem("Insert ScreenGui")) InsertEntity(ClassType::ScreenGui, entity);
        } else if (entity == w.GetSoundService()) {
            if (ImGui::MenuItem("Insert Sound")) InsertEntity(ClassType::Sound, entity);
        } else if (entity != w.GetDataModel() && entity != w.GetLighting()) {
            if (ImGui::MenuItem("Insert Part"))       InsertEntity(ClassType::Part, entity);
            if (ImGui::MenuItem("Insert MeshPart"))   InsertEntity(ClassType::MeshPart, entity);
            if (ImGui::MenuItem("Insert VFX System")) InsertEntity(ClassType::VfxSystem, entity);
            if (ImGui::MenuItem("Insert Sound"))      InsertEntity(ClassType::Sound, entity);
            if (ImGui::MenuItem("Insert Script"))     InsertEntity(ClassType::Script, entity);
            if (ImGui::MenuItem("Insert Folder"))     InsertEntity(ClassType::Folder, entity);
        }
        if (!isProtected) {
            ImGui::Separator();
            if (ImGui::MenuItem("Duplicate")) {
                entt::entity copy = w.CloneEntity(entity, hc.parent);
                if (w.IsValid(copy)) { if (m_isPlaying) m_physics.SyncEntityHierarchy(w, copy); m_selected = copy; }
            }
            if (ImGui::MenuItem("Delete")) DeleteSelected();
        }
        ImGui::EndPopup();
    }

    if (opened) {
        for (entt::entity child : w.GetChildren(entity)) DrawExplorerNode(child);
        ImGui::TreePop();
    }
    ImGui::PopID();
}

void StudioApp::DrawExplorerPanel() {
    if (ImGui::Begin("Explorer")) {
        if (ImGui::SmallButton("+Part")) InsertEntity(ClassType::Part, m_selected);
        ImGui::SameLine(); if (ImGui::SmallButton("+Mesh")) InsertEntity(ClassType::MeshPart, m_selected);
        ImGui::SameLine(); if (ImGui::SmallButton("+VFX"))  InsertEntity(ClassType::VfxSystem, m_selected);
        ImGui::SameLine(); if (ImGui::SmallButton("+Snd"))  InsertEntity(ClassType::Sound, m_selected);
        ImGui::SameLine(); if (ImGui::SmallButton("+UI"))   InsertEntity(ClassType::ScreenGui, m_selected);
        ImGui::SameLine(); if (ImGui::SmallButton("+Lua"))  InsertEntity(ClassType::Script, m_selected);
        ImGui::SameLine(); if (ImGui::SmallButton("Del"))   DeleteSelected();
        ImGui::Separator();

        ImGui::BeginChild("ExplorerTree", ImVec2(0, 0), false);
        DrawExplorerNode(ActiveWorld().GetDataModel());
        ImGui::EndChild();
    }
    ImGui::End();
}

void StudioApp::DrawVfxInspector(World& w, entt::entity entity, VfxSystemComponent& vfx) {
    if (!ImGui::CollapsingHeader("VFX Stack Editor (Niagara-Style)", ImGuiTreeNodeFlags_DefaultOpen)) return;

    if (ImGui::SmallButton(vfx.playing ? "Pause" : "Play")) {
        if (vfx.playing) m_vfx.Stop(w, entity); else m_vfx.Play(w, entity);
    }
    ImGui::SameLine(); if (ImGui::SmallButton("Burst All")) m_vfx.Burst(w, entity, 24);
    ImGui::SameLine(); if (ImGui::SmallButton("Reset")) m_vfx.Reset(w, entity);
    ImGui::SameLine(); ImGui::TextDisabled("Active: %d", m_vfx.GetTotalActiveParticles(w, entity));

    ImGui::Checkbox("Looping", &vfx.looping);
    ImGui::SameLine(); ImGui::SetNextItemWidth(90.0f);
    ImGui::DragFloat("Duration", &vfx.duration, 0.1f, 0.1f, 30.0f, "%.2fs");

    entt::entity parent = w.Registry().get<HierarchyComponent>(entity).parent;
    auto bones = w.IsValid(parent) ? m_anim.GetBoneNames(w, parent) : std::vector<std::string>{};
    if (!bones.empty()) {
        const char* cur = vfx.attachBone.empty() ? "<None>" : vfx.attachBone.c_str();
        if (ImGui::BeginCombo("AttachBone", cur)) {
            if (ImGui::Selectable("<None>", vfx.attachBone.empty())) vfx.attachBone.clear();
            for (const auto& b : bones) if (ImGui::Selectable(b.c_str(), b == vfx.attachBone)) vfx.attachBone = b;
            ImGui::EndCombo();
        }
    } else {
        ImGui::InputTextWithHint("AttachBone", "e.g. WeaponTip", &vfx.attachBone);
    }

    ImGui::InputTextWithHint("Preset (.vfx.json)", "presets/slash.vfx.json", &vfx.presetPath);
    if (ImGui::SmallButton("Load")) {
        VfxSystemComponent loaded;
        if (LoadVfxPresetFile(vfx.presetPath, loaded)) {
            loaded.attachBone = vfx.attachBone; vfx = std::move(loaded); m_selectedEmitterIdx = 0; m_vfx.Reset(w, entity);
        }
    }
    ImGui::SameLine();
    if (ImGui::SmallButton("Save")) { if (!vfx.presetPath.empty()) SaveVfxPresetFile(vfx.presetPath, vfx); }

    ImGui::Separator();
    for (int i = 0; i < static_cast<int>(vfx.emitters.size()); ++i) {
        ImGui::PushID(i);
        ImGui::Checkbox("##En", &vfx.emitters[i].enabled); ImGui::SameLine();
        if (ImGui::Selectable(vfx.emitters[i].name.c_str(), i == m_selectedEmitterIdx)) m_selectedEmitterIdx = i;
        ImGui::PopID();
    }
    if (vfx.emitters.empty()) return;
    m_selectedEmitterIdx = std::clamp(m_selectedEmitterIdx, 0, static_cast<int>(vfx.emitters.size()) - 1);
    VfxEmitterConfig& e = vfx.emitters[m_selectedEmitterIdx];
    ImGui::Separator();
    ImGui::PushID(m_selectedEmitterIdx + 1000);
    ImGui::DragFloat("HDR Emissive", &e.emissiveBoost, 0.1f, 0.1f, 12.0f, "%.2fx");
    ImGui::DragFloat("SpawnRate", &e.spawnRate, 1.0f, 0.0f, 500.0f);
    ImGui::Checkbox("3D Curl Noise", &e.useCurlNoise);
    ImGui::Checkbox("Jolt Collision", &e.usePhysicsCollision);
    ImGui::PopID();
}

void StudioApp::DrawPropertiesPanel() {
    if (ImGui::Begin("Properties")) {
        World& w = ActiveWorld();
        if (m_selected != m_propertiesShown) {
            // A text field still in use would put its text into the newly selected Instance
            m_propertiesShown = m_selected;
            ImGuiContext& g = *ImGui::GetCurrentContext();
            if (g.ActiveIdWindow == ImGui::GetCurrentWindow()) ImGui::ClearActiveID();
            g.InputTextDeactivatedState.ID = 0;
        }
        if (!w.IsValid(m_selected)) { ImGui::TextDisabled("Select an Instance in Explorer or Viewport."); ImGui::End(); return; }

        auto& reg = w.Registry();
        auto& inst = reg.get<InstanceComponent>(m_selected);
        auto& hc = reg.get<HierarchyComponent>(m_selected);

        ImGui::TextColored(ClassBadgeColor(inst.classType), "%s", ClassTypeToString(inst.classType));
        ImGui::SameLine(); ImGui::TextDisabled("(ID %u)", static_cast<uint32_t>(m_selected));
        ImGui::Separator();

        const CollabUser* lockedBy = LockedByTeammate(m_selected);
        if (lockedBy) ImGui::TextColored(ImVec4(lockedBy->color.r, lockedBy->color.g, lockedBy->color.b, 1.0f), "Locked by %s", lockedBy->name.c_str());
        ImGui::BeginDisabled(lockedBy != nullptr);

        if (ImGui::CollapsingHeader("Data", ImGuiTreeNodeFlags_DefaultOpen)) {
            bool isProtected = w.IsProtectedService(m_selected);
            if (isProtected) ImGui::BeginDisabled();
            ImGui::InputText("Name", &inst.name);
            if (isProtected) ImGui::EndDisabled();
            std::string pName = (hc.parent != entt::null && w.IsValid(hc.parent))
                ? reg.get<InstanceComponent>(hc.parent).name : "<nil>";
            ImGui::LabelText("Parent", "%s", pName.c_str());
        }

        // Phase 5B: ScreenGui (RmlUi Document)
        if (auto* sg = reg.try_get<ScreenGuiComponent>(m_selected)) {
            if (ImGui::CollapsingHeader("ScreenGui (RmlUi HTML/CSS)", ImGuiTreeNodeFlags_DefaultOpen)) {
                ImGui::InputTextWithHint("DocumentPath", "assets/ui/hud.rml", &sg->documentPath);
                ImGui::Checkbox("Enabled", &sg->enabled);
                ImGui::DragInt("ZIndex", &sg->zIndex, 1, -100, 100);
                if (ImGui::Button("Reload UI (.rml / .rcss)")) {
                    m_ui.ReloadAll(w);
                }
            }
        }

        if (auto* ss = reg.try_get<SoundServiceComponent>(m_selected)) {
            if (ImGui::CollapsingHeader("Mixer Groups (miniaudio)", ImGuiTreeNodeFlags_DefaultOpen)) {
                ImGui::SliderFloat("MasterVolume", &ss->masterVolume, 0.0f, 2.0f, "%.2f");
                ImGui::SliderFloat("BGMVolume",    &ss->bgmVolume,    0.0f, 2.0f, "%.2f");
                ImGui::SliderFloat("SFXVolume",    &ss->sfxVolume,    0.0f, 2.0f, "%.2f");
                ImGui::SliderFloat("VoiceVolume",  &ss->voiceVolume,  0.0f, 2.0f, "%.2f");
            }
        }

        if (auto* snd = reg.try_get<SoundComponent>(m_selected)) {
            if (ImGui::CollapsingHeader("Sound (miniaudio 3D)", ImGuiTreeNodeFlags_DefaultOpen)) {
                if (ImGui::Button("Preview Play")) m_audio.Play(w, m_selected);
                ImGui::SameLine(); if (ImGui::Button("Pause")) m_audio.Pause(w, m_selected);
                ImGui::SameLine(); if (ImGui::Button("Stop")) m_audio.Stop(w, m_selected);
                ImGui::InputTextWithHint("AudioPath", "assets/audio/sound.wav", &snd->audioPath);
                const char* groups[] = {"BGM", "SFX", "Voice"};
                int gIdx = (snd->group == "BGM") ? 0 : (snd->group == "Voice" ? 2 : 1);
                if (ImGui::Combo("Group", &gIdx, groups, 3)) snd->group = groups[gIdx];
                ImGui::SliderFloat("Volume", &snd->volume, 0.0f, 2.0f, "%.2f");
                ImGui::SliderFloat("Pitch",  &snd->pitch,  0.25f, 3.0f, "%.2fx");
                ImGui::Checkbox("Looped", &snd->looped);
                ImGui::SameLine(); ImGui::Checkbox("PlayOnStart", &snd->playOnStart);
                ImGui::Checkbox("Spatial3D", &snd->spatial3D);
                if (snd->spatial3D) {
                    ImGui::DragFloat("MinDistance", &snd->minDistance, 0.25f, 0.1f, 100.0f);
                    ImGui::DragFloat("MaxDistance", &snd->maxDistance, 0.5f, 0.5f, 500.0f);
                }
            }
        }

        if (auto* lc = reg.try_get<LightingComponent>(m_selected)) {
            if (ImGui::CollapsingHeader("HDR Bloom (Dual-Kawase)", ImGuiTreeNodeFlags_DefaultOpen)) {
                ImGui::Checkbox("BloomEnabled", &lc->bloomEnabled);
                ImGui::SliderFloat("BloomThreshold", &lc->bloomThreshold, 0.50f, 3.00f, "%.2f");
                ImGui::SliderFloat("BloomIntensity", &lc->bloomIntensity, 0.00f, 2.50f, "%.2f");
            }
            if (ImGui::CollapsingHeader("Sun, Cel, Outlines & Fog", ImGuiTreeNodeFlags_DefaultOpen)) {
                if (ImGui::DragFloat3("SunDirection", glm::value_ptr(lc->sunDirection), 0.02f, -1.0f, 1.0f)) {
                    if (glm::length(lc->sunDirection) > 1e-4f) lc->sunDirection = glm::normalize(lc->sunDirection);
                }
                ImGui::ColorEdit3("SunColor", glm::value_ptr(lc->sunColor));
                ImGui::ColorEdit3("ShadowColor", glm::value_ptr(lc->shadowColor));
                ImGui::SliderInt("CelSteps", &lc->celSteps, 2, 4);
                ImGui::SliderFloat("CelSmoothness", &lc->celSmoothness, 0.001f, 0.35f, "%.3f");
                ImGui::Checkbox("OutlineEnabled", &lc->outlineEnabled);
                ImGui::SliderFloat("OutlineThickness", &lc->outlineThickness, 0.0f, 0.15f, "%.3f");
                ImGui::Checkbox("ShadowsEnabled", &lc->shadowsEnabled);
                ImGui::Checkbox("FogEnabled", &lc->fogEnabled);
                ImGui::ColorEdit3("FogColor", glm::value_ptr(lc->fogColor));
            }
        }

        if (auto* vfx = reg.try_get<VfxSystemComponent>(m_selected)) DrawVfxInspector(w, m_selected, *vfx);

        if (auto* mp = reg.try_get<MeshPartComponent>(m_selected)) {
            if (ImGui::CollapsingHeader("MeshPart (.glb)", ImGuiTreeNodeFlags_DefaultOpen)) {
                ImGui::InputTextWithHint("MeshPath", "path/to/character.glb", &mp->meshPath);
                if (ImGui::SmallButton("Load / Reload .glb")) {
                    m_anim.ReloadMesh(mp->meshPath);
                    if (m_isPlaying) m_physics.SyncEntityTransform(w, m_selected, true);
                }
            }
        }

        if (auto* anim = reg.try_get<AnimatorComponent>(m_selected)) {
            if (ImGui::CollapsingHeader("Animator (ozz-animation)", ImGuiTreeNodeFlags_DefaultOpen)) {
                auto clips = m_anim.GetAnimations(w, m_selected);
                const char* prev = anim->currentClip.empty() ? "<Rest Pose>" : anim->currentClip.c_str();
                if (ImGui::BeginCombo("Clip", prev)) {
                    for (const auto& c : clips) {
                        if (ImGui::Selectable(c.c_str(), c == anim->currentClip)) {
                            m_anim.PlayAnimation(w, m_selected, c, 0.25f, anim->speed, anim->looped);
                        }
                    }
                    ImGui::EndCombo();
                }
                ImGui::SliderFloat("Speed", &anim->speed, 0.0f, 3.0f, "%.2fx");
                ImGui::Checkbox("Looped", &anim->looped);
            }
        }

        if (reg.all_of<TransformComponent>(m_selected) &&
            reg.any_of<PartComponent, VfxSystemComponent, SoundComponent>(m_selected))
        {
            auto& tr = reg.get<TransformComponent>(m_selected);
            if (ImGui::CollapsingHeader("Transform", ImGuiTreeNodeFlags_DefaultOpen)) {
                bool ch = false, szCh = false;
                ch |= ImGui::DragFloat3("Position", glm::value_ptr(tr.position), 0.1f);
                glm::vec3 euler = tr.GetEulerDegrees();
                if (ImGui::DragFloat3("Rotation", glm::value_ptr(euler), 0.5f)) { tr.SetEulerDegrees(euler); ch = true; }
                if (reg.all_of<PartComponent>(m_selected)) {
                    if (ImGui::DragFloat3("Size", glm::value_ptr(tr.size), 0.1f, 0.05f, 500.0f)) {
                        tr.size = glm::max(tr.size, glm::vec3(0.05f)); szCh = true;
                    }
                }
                if (ch) w.MarkTransformDirty(m_selected);
                if ((ch || szCh) && m_isPlaying && reg.all_of<PhysicsBodyComponent>(m_selected)) {
                    m_physics.SyncEntityTransform(w, m_selected, szCh);
                }
            }
        }

        if (auto* part = reg.try_get<PartComponent>(m_selected)) {
            if (ImGui::CollapsingHeader("Appearance & Custom Shader")) {
                ImGui::ColorEdit3("Color", glm::value_ptr(part->color));
                ImGui::InputTextWithHint("Vert GLSL", "optional: custom.vert", &part->customVertPath);
                ImGui::InputTextWithHint("Frag GLSL", "optional: custom.frag", &part->customFragPath);
            }
        }

        if (auto* phys = reg.try_get<PhysicsBodyComponent>(m_selected)) {
            if (ImGui::CollapsingHeader("Physics (Jolt)")) {
                bool ch = false;
                ch |= ImGui::Checkbox("Anchored", &phys->anchored);
                ch |= ImGui::Checkbox("CanCollide", &phys->canCollide);
                ch |= ImGui::SliderFloat("Friction", &phys->friction, 0.0f, 2.0f);
                ch |= ImGui::SliderFloat("Restitution", &phys->restitution, 0.0f, 1.0f);
                if (ch && m_isPlaying) m_physics.SyncEntityPhysicsProps(w, m_selected);
            }
        }

        if (auto* sc = reg.try_get<ScriptComponent>(m_selected)) {
            if (ImGui::CollapsingHeader("Script", ImGuiTreeNodeFlags_DefaultOpen)) {
                ImGui::Checkbox("Enabled", &sc->enabled);
                ImGui::InputText("External File", &sc->filePath);
                if (ImGui::Button("Open in Script Editor")) { m_activeScript = m_selected; m_activeFile = -1; m_focusScriptEditor = true; }
            }
        }
        ImGui::EndDisabled();
    }
    ImGui::End();
}

void StudioApp::DrawScriptEditorPanel() {
    if (std::exchange(m_focusScriptEditor, false)) ImGui::SetNextWindowFocus();
    m_scriptEditorFocused = m_editingScriptText = false;
    if (ImGui::Begin("Script Editor")) {
        m_scriptEditorFocused = ImGui::IsWindowFocused(ImGuiFocusedFlags_ChildWindows);
        World& w = ActiveWorld();
        auto& reg = w.Registry();
        auto view = reg.view<InstanceComponent, ScriptComponent>();

        // Scripts in the scene, then project files that are open
        auto drawPicker = [&](const char* current) {
            ImGui::SetNextItemWidth(240.0f);
            if (!ImGui::BeginCombo("##ScriptPicker", current)) return;
            for (entt::entity e : view) {
                ImGui::PushID(static_cast<int>(static_cast<uint32_t>(e)));
                if (ImGui::Selectable(view.get<InstanceComponent>(e).name.c_str(), m_activeFile < 0 && e == m_activeScript)) { m_activeScript = e; m_activeFile = -1; }
                ImGui::PopID();
            }
            if (!m_openFiles.empty()) ImGui::SeparatorText("Files");
            for (int i = 0; i < static_cast<int>(m_openFiles.size()); ++i) {
                const OpenTextFile& f = m_openFiles[static_cast<size_t>(i)];
                if (ImGui::Selectable((f.path + (f.text != f.saved ? " *" : "")).c_str(), i == m_activeFile)) m_activeFile = i;
            }
            ImGui::EndCombo();
        };
        auto drawLock = [](const CollabUser* user) {
            if (!user) return;
            ImGui::SameLine();
            ImGui::TextColored(ImVec4(user->color.r, user->color.g, user->color.b, 1.0f), "Locked by %s", user->name.c_str());
        };
        auto drawText = [&](std::string& text, const CollabUser* lockedBy) {
            // Another ID when read-only: a field that is in use keeps its own copy of the text
            ImGui::InputTextMultiline(lockedBy ? "##Locked" : "##Text", &text, ImGui::GetContentRegionAvail(),
                                      ImGuiInputTextFlags_AllowTabInput | (lockedBy ? ImGuiInputTextFlags_ReadOnly : 0));
            m_editingScriptText = ImGui::IsItemActive();
        };
        auto drawFile = [&](OpenTextFile& f) {
            const bool changed = f.text != f.saved;
            const CollabUser* lockedBy = FileLockedByTeammate(f.path);
            ImGui::SameLine();
            ImGui::BeginDisabled(!changed || lockedBy);
            if (ImGui::Button("Save File")) SaveTextFile(f);
            ImGui::EndDisabled();
            ImGui::SameLine(); ImGui::TextDisabled("%s%s", f.path.c_str(), changed ? " (not saved)" : "");
            drawLock(lockedBy);
            ImGui::Separator();
            if (m_scriptEditorFocused && ImGui::GetIO().KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_S, false)) SaveTextFile(f);
            ImGui::PushID(f.path.c_str());
            drawText(f.text, lockedBy);
            ImGui::PopID();
        };
        if (m_activeFile >= static_cast<int>(m_openFiles.size())) m_activeFile = -1;
        if (m_activeFile >= 0) {
            OpenTextFile& f = m_openFiles[static_cast<size_t>(m_activeFile)];
            drawPicker(f.path.c_str());
            ImGui::SameLine();
            if (ImGui::Button("Close") && f.text == f.saved) {
                m_openFiles.erase(m_openFiles.begin() + m_activeFile);
                m_activeFile = -1;
            } else {
                if (f.text != f.saved && ImGui::IsItemHovered()) ImGui::SetTooltip("Save the file first.");
                drawFile(f);
            }
            ImGui::End();
            return;
        }
        if (!w.IsValid(m_activeScript) || !reg.all_of<ScriptComponent>(m_activeScript)) {
            m_activeScript = entt::null;
            for (entt::entity e : view) { m_activeScript = e; break; }
        }
        if (m_activeScript == entt::null) { ImGui::TextDisabled("No Scripts."); ImGui::End(); return; }

        auto& inst = reg.get<InstanceComponent>(m_activeScript);
        auto& sc = reg.get<ScriptComponent>(m_activeScript);

        drawPicker(inst.name.c_str());
        const CollabUser* lockedBy = LockedByTeammate(m_activeScript);
        ImGui::SameLine();
        ImGui::BeginDisabled(lockedBy != nullptr);
        ImGui::Checkbox("Enabled", &sc.enabled);
        ImGui::EndDisabled();
        if (!sc.filePath.empty()) { // The code lives in a project file
            const int index = LoadTextFile(sc.filePath);
            if (index >= 0) { drawFile(m_openFiles[static_cast<size_t>(index)]); ImGui::End(); return; }
            ImGui::TextColored(ImVec4(0.98f, 0.45f, 0.45f, 1.0f), "%s is missing. Fix External File in Properties.", sc.filePath.c_str());
            if (ImGui::Button("Use the Script's Own Code")) sc.filePath.clear();
            ImGui::End();
            return;
        }
        drawLock(lockedBy);
        ImGui::Separator();
        ImGui::PushID(static_cast<int>(static_cast<uint32_t>(m_activeScript)));
        drawText(sc.source, lockedBy);
        ImGui::PopID();
    }
    ImGui::End();
}

void StudioApp::DrawOutputConsolePanel() {
    if (ImGui::Begin("Output")) {
        if (ImGui::SmallButton("Clear")) Logger::Clear();
        ImGui::SameLine(); ImGui::Checkbox("Auto-scroll", &m_consoleAutoScroll);
        ImGui::Separator();

        float footerH = ImGui::GetFrameHeightWithSpacing() + 4.0f;
        if (ImGui::BeginChild("OutputScroll", ImVec2(0, -footerH), false, ImGuiWindowFlags_HorizontalScrollbar)) {
            for (const auto& entry : Logger::Snapshot()) {
                ImVec4 col(0.88f, 0.90f, 0.94f, 1.0f);
                const char* pfx = "";
                if (entry.level == LogLevel::Warning) { col = {0.98f, 0.78f, 0.30f, 1}; pfx = "[WARN] "; }
                else if (entry.level == LogLevel::Error) { col = {0.98f, 0.38f, 0.38f, 1}; pfx = "[ERR] "; }
                ImGui::PushStyleColor(ImGuiCol_Text, col);
                ImGui::TextUnformatted((pfx + entry.message).c_str());
                ImGui::PopStyleColor();
            }
            if (m_consoleAutoScroll && ImGui::GetScrollY() >= ImGui::GetScrollMaxY() - 10.0f) ImGui::SetScrollHereY(1.0f);
        }
        ImGui::EndChild();

        ImGui::Separator();
        ImGui::SetNextItemWidth(-64.0f);
        bool runCmd = ImGui::InputTextWithHint("##CommandBar", "Run Luau command during Play", &m_consoleCommand, ImGuiInputTextFlags_EnterReturnsTrue);
        ImGui::SameLine(); runCmd |= ImGui::Button("Run", ImVec2(56, 0));
        if (runCmd && !m_consoleCommand.empty()) {
            Logger::Info("> " + m_consoleCommand);
            m_lua.ExecuteSnippet(m_consoleCommand);
            m_consoleCommand.clear();
        }
    }
    ImGui::End();
}

void StudioApp::Run() {
    double prevTime = glfwGetTime();

    while (!m_quit) {
        glfwPollEvents();
        if (glfwWindowShouldClose(m_window)) {
            glfwSetWindowShouldClose(m_window, GLFW_FALSE);
            RunGuarded([this] { m_quit = true; });
        }
        UpdateAutosave();

        double now = glfwGetTime();
        float dt = static_cast<float>(std::clamp(now - prevTime, 0.0001, 0.1));
        prevTime = now;
        m_smoothedFps = m_smoothedFps * 0.92f + (1.0f / dt) * 0.08f;
        UpdateCollab(dt);

        ImGuiIO& io = ImGui::GetIO();

        if (m_isPlaying) {
            bool acceptGameInput = !io.WantTextInput &&
                (m_viewportHovered || m_input.GetMouseBehavior() == MouseBehavior::LockCenter);
            m_input.PollFrame(
                m_window,
                acceptGameInput,
                m_lastViewportMin.x, m_lastViewportMin.y,
                m_lastViewportSize.x, m_lastViewportSize.y,
                m_lastUiConsumed,
                m_isFlying
            );
            const SceneCamera viewCamera = CurrentSceneCamera();
            m_playCamera = viewCamera;
            m_lua.DispatchUiEvents(m_ui.ConsumeUiEvents());
            m_lua.DispatchInputEvents(m_input.ConsumeInputEvents(), m_input.ConsumeMouseDeltas());

            m_physics.Update(m_playWorld, dt);
            m_lua.DispatchTouchEvents(m_physics.ConsumeTouchEvents());
            m_lua.Step(dt);
            if (m_playCamera != viewCamera) { // A script set workspace.CurrentCamera
                SetEditorCamera(m_playCamera);
                m_scriptMovedCamera = true;
            }
            m_anim.Update(m_playWorld, dt);
            m_vfx.Update(m_playWorld, dt, &m_physics, &m_anim);
        } else {
            m_anim.Update(m_editWorld, dt);
            m_vfx.Update(m_editWorld, dt, nullptr, &m_anim);
        }

        m_audio.SetListener(m_camera.position, m_camera.GetForward(), m_camera.GetUp());
        m_audio.Update(ActiveWorld());

        ImGui_ImplOpenGL3_NewFrame();
        ImGui_ImplGlfw_NewFrame();
        ImGui::NewFrame();
        ImGuizmo::BeginFrame();

        if (m_showHub) {
            DrawHub();
        } else {
            if (ImGui::IsKeyPressed(ImGuiKey_F5)) {
                if (m_isPlaying) ExitPlayMode(); else EnterPlayMode();
            }
            if (io.KeyCtrl && io.KeyShift && ImGui::IsKeyPressed(ImGuiKey_R)) {
                m_ui.ReloadAll(ActiveWorld());
            }
            if (io.KeyCtrl && !m_isFlying && !m_isPlaying && !m_scriptEditorFocused && ImGui::IsKeyPressed(ImGuiKey_S, false)) {
                SaveScene();
            }
            if (!io.WantTextInput && !m_isFlying && !m_isPlaying && ImGui::IsKeyPressed(ImGuiKey_Delete)) {
                DeleteSelected();
            }

            ImGuiID dockspaceId = ImGui::GetID("LegoStudioDockSpace");
            ImGui::DockSpaceOverViewport(dockspaceId, ImGui::GetMainViewport(), ImGuiDockNodeFlags_None);
            if (!m_dockLayoutBuilt) BuildDefaultDockLayout(dockspaceId);

            DrawMainMenuAndToolbar();
            DrawViewportPanel(dt);
            DrawExplorerPanel();
            DrawPropertiesPanel();
            DrawScriptEditorPanel();
            DrawAssetBrowserPanel();
            DrawOutputConsolePanel();
            DrawTeamPanel();
            DrawSceneModals();
            DrawNewAssetModal();
            DrawRecoveryModal();

            // When a Properties field was just edited, keep file paths inside the project
            const bool editing = ImGui::IsAnyItemActive();
            if (m_wasEditingItem && !editing) MakeAssetPathsRelative(ActiveWorld(), m_selected);
            m_wasEditingItem = editing;
        }
        m_uiInteracting = !m_showHub && (ImGuizmo::IsUsing() || ImGui::IsAnyItemActive());
        DrawJoinModal();
        DrawUnsavedModal();

        int fbW = 0, fbH = 0;
        glfwGetFramebufferSize(m_window, &fbW, &fbH);
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        glViewport(0, 0, fbW, fbH);
        glClearColor(0.10f, 0.11f, 0.13f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT);

        ImGui::Render();
        ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
        glfwSwapBuffers(m_window);
    }
}

void StudioApp::Shutdown() {
    if (!m_window) return;

    CloseProject();
    m_audio.Shutdown();
    m_vfx.Shutdown();
    m_anim.Shutdown();
    m_viewportFbo.Destroy();
    m_renderer.Shutdown();

    ImGui_ImplOpenGL3_Shutdown();
    ImGui_ImplGlfw_Shutdown();
    ImGui::DestroyContext();

    glfwDestroyWindow(m_window);
    m_window = nullptr;
    PhysicsWorld::ShutdownGlobal();
    glfwTerminate();
}

} // namespace lego
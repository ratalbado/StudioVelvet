#include "editor/StudioApp.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <chrono>
#include <thread>
#include <utility>

#include <imgui_internal.h>
#include <imgui_impl_glfw.h>
#include <imgui_impl_opengl3.h>

#include "engine/core/Log.hpp"
#include "engine/core/Paths.hpp"

namespace velvet {

namespace {

// Fits smaller screens, and is not tiny on sharp ones
void SizeWindow(GLFWwindow* window) {
#ifndef __APPLE__
    float scale = 1.0f, ignored = 1.0f;
    glfwGetWindowContentScale(window, &scale, &ignored);
    int x = 0, y = 0, w = 0, h = 0;
    if (GLFWmonitor* monitor = glfwGetPrimaryMonitor()) glfwGetMonitorWorkarea(monitor, &x, &y, &w, &h);
    if (w <= 0 || h <= 0) return;
    const int width = std::min(static_cast<int>(1440 * scale), w * 92 / 100), height = std::min(static_cast<int>(860 * scale), h * 90 / 100);
    glfwSetWindowSize(window, width, height);
    glfwSetWindowPos(window, x + (w - width) / 2, y + (h - height) / 2 + 10);
#else
    (void)window;
#endif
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

    m_window = glfwCreateWindow(1440, 860, "StudioVelvet", nullptr, nullptr);
    if (!m_window) { Logger::Error("Failed to create GLFW window"); glfwTerminate(); return false; }

    SizeWindow(m_window);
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
    io.ConfigWindowsMoveFromTitleBarOnly = true;
    io.ConfigDragClickToInputText = false;
    LoadSettings();

    ImGui_ImplGlfw_InitForOpenGL(m_window, true);
    ImGui_ImplOpenGL3_Init("#version 330 core");

    if (!m_vfx.Init() || !m_destruction.Init() || !m_renderer.Init()) return false; // In this order, see player_main.cpp
    m_audio.Init();
    m_viewportFbo.Create(960, 540);
    m_renderer.SetDestructionManager(&m_destruction);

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

    EndStroke(true);
    EndWaterDrag(true);
    if (m_drag.kind != DragKind::None) EndDrag(true);
    EndPropertyEdit();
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

    // Same Instance, different entity number
    m_activeScript = m_playWorld.FindByUuid(m_editWorld.GetUuid(m_activeScript));

    m_anim.ClearWorldRuntime(&m_playWorld);
    m_anim.Update(m_playWorld, 0.0f);
    m_vfx.ClearWorldRuntime(&m_playWorld);
    m_destruction.ClearWorld(&m_playWorld);

    // Load RmlUi ScreenGui documents BEFORE Lua starts so startup scripts can bind OnClick / SetText!
    m_ui.Update(m_playWorld, static_cast<int>(m_lastViewportSize.x), static_cast<int>(m_lastViewportSize.y));

    m_physics.Start(m_playWorld);
    m_audio.StartPlayOnStartSounds(m_playWorld);
    m_lua.SetIsStudio(true);
    m_lua.Start(m_playWorld, &m_physics, &m_anim, &m_vfx, &m_audio, &m_ui, &m_input, m_window, &m_playGraphics, &m_playCamera, &m_destruction);
}

void StudioApp::ExitPlayMode() {
    if (!m_isPlaying) return;

    if (m_drag.kind != DragKind::None) EndDrag(true);
    m_input.SetMouseBehavior(m_window, MouseBehavior::Default);
    m_input.Reset();

    m_lua.Stop();
    m_ui.UnloadAll(); // Cleanly unloads all Play-mode RmlUi HUD documents & DOM listeners
    m_audio.StopWorld(&m_playWorld);
    m_physics.Stop();
    m_vfx.ClearWorldRuntime(&m_playWorld);
    m_destruction.ClearWorld(&m_playWorld);
    m_anim.ClearWorldRuntime(&m_playWorld);
    const uint64_t activeScript = m_playWorld.GetUuid(m_activeScript);
    m_playWorld.ResetEmpty();
    m_isPlaying = false;
    m_selection.DropMissing(m_editWorld); // Only existed during Play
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
    m_destruction.ClearWorld(&m_editWorld);
}

void StudioApp::BuildDefaultDockLayout(ImGuiID dockspaceId) {
    m_dockLayoutBuilt = true;
    m_frontTabsIn = 4;
    ImGui::DockBuilderRemoveNode(dockspaceId);
    ImGui::DockBuilderAddNode(dockspaceId, ImGuiDockNodeFlags_DockSpace);
    ImGui::DockBuilderSetNodeSize(dockspaceId, ImGui::GetMainViewport()->Size);

    ImGuiID dockMain = dockspaceId;
    ImGuiID dockRight = ImGui::DockBuilderSplitNode(dockMain, ImGuiDir_Right, 0.27f, nullptr, &dockMain);
    const float vfxShare = std::clamp(440.0f * UiScale() / (ImGui::GetMainViewport()->Size.x * 0.73f), 0.3f, 0.5f);
    ImGuiID dockVfx = ImGui::DockBuilderSplitNode(dockMain, ImGuiDir_Right, vfxShare, nullptr, &dockMain); // Takes no room while it is closed
    ImGuiID dockBottom = ImGui::DockBuilderSplitNode(dockMain, ImGuiDir_Down, 0.25f, nullptr, &dockMain);
    ImGuiID dockRightBottom = ImGui::DockBuilderSplitNode(dockRight, ImGuiDir_Down, 0.62f, nullptr, &dockRight);
    ImGuiID dockBottomRight = ImGui::DockBuilderSplitNode(dockBottom, ImGuiDir_Right, 0.50f, nullptr, &dockBottom);

    ImGui::DockBuilderDockWindow("3D Viewport", dockMain);
    ImGui::DockBuilderDockWindow("VFX Studio", dockVfx);
    ImGui::DockBuilderDockWindow("Explorer", dockRight);
    ImGui::DockBuilderDockWindow("Properties", dockRightBottom);
    ImGui::DockBuilderDockWindow("Asset Browser", dockBottom);
    ImGui::DockBuilderDockWindow("Output", dockBottom);
    ImGui::DockBuilderDockWindow("Team Create", dockBottom);
    ImGui::DockBuilderDockWindow("Script Editor", dockBottomRight);
    ImGui::DockBuilderFinish(dockspaceId);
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
            m_anim.Update(m_playWorld, dt, &m_physics);
            m_vfx.Update(m_playWorld, dt, &m_physics, &m_anim);
            m_destruction.Update(m_playWorld, dt, &m_physics);
        } else {
            m_anim.Update(m_editWorld, dt);
            m_vfx.Update(m_editWorld, dt, nullptr, &m_anim);
            m_destruction.Update(m_editWorld, dt, nullptr);
        }

        m_audio.SetListener(m_camera.position, m_camera.GetForward(), m_camera.GetUp());
        m_audio.Update(ActiveWorld());

        ApplyAppearance();
        ImGui_ImplOpenGL3_NewFrame();
        ImGui_ImplGlfw_NewFrame();
        ImGui::NewFrame();
        ImGuizmo::BeginFrame();
        DrawWallpaper(dt);
        m_selection.DropMissing(ActiveWorld()); // Deleted by a teammate or a script

        if (m_showHub) {
            DrawHub();
        } else {
            HandleShortcuts();

            // A click or key press in a panel with fields starts one undo step
            const bool pressed = ImGui::IsMouseClicked(ImGuiMouseButton_Left) || ImGui::IsMouseClicked(ImGuiMouseButton_Right) || ImGui::IsKeyPressed(ImGuiKey_Enter, false) ||
                                 ImGui::IsKeyPressed(ImGuiKey_Space, false) || ImGui::IsKeyPressed(ImGuiKey_Tab, false);
            if (pressed) m_vfxStudio.BeforeEdit(*this);
            if (pressed && !m_wasEditingItem && (std::exchange(m_fieldsHovered, false) || ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopup) || io.NavActive)) BeginPropertyEdit();
            m_fieldsHovered = false;

            DrawMainMenu();
            DrawRibbon();
            const ImGuiID dockspaceId = ImGui::GetID("StudioVelvetDocks");
            if (!m_dockLayoutBuilt) {
                const ImGuiDockNode* saved = std::exchange(m_firstLayout, false) ? ImGui::DockBuilderGetNode(dockspaceId) : nullptr;
                if (saved && saved->IsSplitNode()) m_dockLayoutBuilt = true; // As it was left last time
            }
            ImGui::DockSpaceOverViewport(dockspaceId, ImGui::GetMainViewport(), ImGuiDockNodeFlags_PassthruCentralNode);
            if (!m_dockLayoutBuilt) BuildDefaultDockLayout(dockspaceId);

            DrawViewportPanel(dt);
            DrawExplorerPanel();
            DrawPropertiesPanel();
            if(m_showLighting) DrawLightingStudio();
            m_vfxStudio.Draw(*this, dt);
            DrawScriptEditorPanel();
            DrawAssetBrowserPanel();
            DrawOutputConsolePanel();
            DrawTeamPanel();
            DrawSceneModals();
            DrawNewAssetModal();
            DrawRecoveryModal();
            DrawSettingsWindow();
            DrawCommandPalette();
            // A new layout shows the last tab of each place first. One per frame, each needs its own.
            if (m_frontTabsIn > 0 && --m_frontTabsIn < 2) ImGui::SetWindowFocus(m_frontTabsIn == 1 ? "Asset Browser" : "3D Viewport");

            const bool editing = ImGui::IsAnyItemActive();
            if (m_wasEditingItem && !editing) { // Keep file paths inside the project
                for (const entt::entity e : m_selection.Entities(ActiveWorld())) if (!LockedByTeammate(e)) MakeAssetPathsRelative(ActiveWorld(), e);
            }
            m_wasEditingItem = editing;
            if (!editing) EndPropertyEdit();
        }
        EndWaterDrag();
        m_uiInteracting = !m_showHub && (IsTransforming() || m_stroke.IsActive() || ImGui::IsAnyItemActive());
        DrawJoinModal();
        DrawUnsavedModal();
        if (m_settingsChanged && !ImGui::IsMouseDown(ImGuiMouseButton_Left)) { m_settingsChanged = false; SaveSettings(); }

        int fbW = 0, fbH = 0;
        glfwGetFramebufferSize(m_window, &fbW, &fbH);
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        glViewport(0, 0, fbW, fbH);
        const ImVec4 clear = m_themes.Current()[ThemeColor::Window];
        glClearColor(clear.x, clear.y, clear.z, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT);

        ImGui::Render();
        ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
        glfwSwapBuffers(m_window);
        // V-sync does not hold back a minimized window
        if (!m_isPlaying && glfwGetWindowAttrib(m_window, GLFW_ICONIFIED)) std::this_thread::sleep_for(std::chrono::milliseconds(30));
    }
}

void StudioApp::Shutdown() {
    if (!m_window) return;

    CloseProject();
    m_cloudWorker.Shutdown();
    if (m_settingsChanged) SaveSettings();
    m_backgrounds.Shutdown();
    m_audio.Shutdown();
    m_vfxStudio.Shutdown(*this);
    m_vfx.Shutdown();
    m_destruction.Shutdown();
    m_anim.Shutdown();
    m_ring.Destroy();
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

} // namespace velvet
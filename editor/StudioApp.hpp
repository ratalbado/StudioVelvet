#pragma once

#include <string>
#include <vector>

#include <glad/gl.h>
#include <GLFW/glfw3.h>
#include <imgui.h>
#include <ImGuizmo.h>

#include "editor/EditorCamera.hpp"
#include "engine/animation/AnimationSystem.hpp"
#include "engine/audio/AudioEngine.hpp"
#include "engine/ecs/World.hpp"
#include "engine/input/InputService.hpp"
#include "engine/physics/PhysicsWorld.hpp"
#include "engine/render/Framebuffer.hpp"
#include "engine/render/SceneRenderer.hpp"
#include "engine/script/LuaEngine.hpp"
#include "engine/ui/UiSystem.hpp"
#include "engine/vfx/VfxSystem.hpp"

namespace lego {

class StudioApp {
public:
    StudioApp() = default;
    ~StudioApp();

    bool Init();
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

    entt::entity m_selected = entt::null;
    entt::entity m_activeScript = entt::null;
    int m_selectedEmitterIdx = 0;

    bool m_isFlying = false;
    bool m_viewportHovered = false;
    bool m_showColliders = false;
    bool m_lastUiConsumed = false;
    ImVec2 m_lastViewportMin{0.0f, 0.0f};
    ImVec2 m_lastViewportSize{960.0f, 540.0f};
    std::vector<DebugColliderBox> m_debugBoxes;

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
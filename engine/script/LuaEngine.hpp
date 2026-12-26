#pragma once

#include <chrono>
#include <cstdint>
#include <string>
#include <vector>

#include <GLFW/glfw3.h>
#include <entt/entt.hpp>
#include <lua.h>

#include "engine/animation/AnimationSystem.hpp"
#include "engine/audio/AudioEngine.hpp"
#include "engine/core/GraphicsSettings.hpp"
#include "engine/ecs/World.hpp"
#include "engine/input/InputService.hpp"
#include "engine/physics/PhysicsWorld.hpp"
#include "engine/scene/SceneSerializer.hpp"
#include "engine/ui/UiSystem.hpp"
#include "engine/vfx/VfxSystem.hpp"

namespace lego {

enum class SignalKind : uint8_t {
    Heartbeat,
    Touched,
    InputBegan,
    InputEnded,
    MouseMoved,
    UiClick,
    UiHover
};

class LuaEngine {
public:
    LuaEngine() = default;
    void ApplyPreset(const LightingConfig& config,float duration);
private:
    struct Transition { LightingConfig from,to; float elapsed=0, duration=0; };
    std::optional<Transition> m_transition;
public:
    ~LuaEngine();

    LuaEngine(const LuaEngine&) = delete;
    LuaEngine& operator=(const LuaEngine&) = delete;

    bool Start(
        World& world,
        PhysicsWorld* physics = nullptr,
        AnimationManager* anim = nullptr,
        VfxManager* vfx = nullptr,
        AudioEngine* audio = nullptr,
        UiSystem* ui = nullptr,
        InputService* input = nullptr,
        GLFWwindow* window = nullptr,
        GraphicsSettings* graphics = nullptr, // Written by the Luau `Settings` API; the host applies it
        SceneCamera* camera = nullptr         // workspace.CurrentCamera; the host renders from it
    );
    void Step(float dt);
    void DispatchTouchEvents(const std::vector<TouchEvent>& events);
    void DispatchUiEvents(const std::vector<UiCallbackEvent>& events);
    void DispatchInputEvents(const std::vector<InputEvent>& events, const std::vector<MouseDeltaEvent>& deltas);
    void Stop();

    void ExecuteSnippet(const std::string& source, const std::string& chunkName = "=CommandBar");

    bool IsRunning() const { return m_L != nullptr; }
    World* GetWorld() const { return m_world; }
    PhysicsWorld* GetPhysics() const { return m_physics; }
    AnimationManager* GetAnimation() const { return m_anim; }
    VfxManager* GetVfx() const { return m_vfx; }
    AudioEngine* GetAudio() const { return m_audio; }
    UiSystem* GetUi() const { return m_ui; }
    InputService* GetInput() const { return m_input; }
    GLFWwindow* GetWindow() const { return m_window; }
    GraphicsSettings* GetGraphics() const { return m_graphics; }
    SceneCamera* GetCamera() const { return m_camera; }

    struct SignalConnection {
        int          id        = 0;
        int          fnRef     = LUA_NOREF;
        SignalKind   kind      = SignalKind::Heartbeat;
        entt::entity owner     = entt::null;
        std::string  elementId;
        bool         connected = false;
    };

    int AddConnection(SignalKind kind, entt::entity owner, int fnRef, std::string elementId = "");
    void Disconnect(int id);
    bool IsConnected(int id) const;
    double ElapsedSeconds() const;

private:
    void RegisterBindings();
    void RunScriptsRecursive(entt::entity entity);
    void RunScriptEntity(entt::entity scriptEntity);
    void FireTouchedForEntity(entt::entity receiver, entt::entity other);
    void PruneDisconnected();

    lua_State* m_L = nullptr;
    World* m_world = nullptr;
    PhysicsWorld* m_physics = nullptr;
    AnimationManager* m_anim = nullptr;
    VfxManager* m_vfx = nullptr;
    AudioEngine* m_audio = nullptr;
    UiSystem* m_ui = nullptr;
    InputService* m_input = nullptr;
    GLFWwindow* m_window = nullptr;
    GraphicsSettings* m_graphics = nullptr;
    SceneCamera* m_camera = nullptr;

    int m_nextConnId = 1;
    std::vector<SignalConnection> m_connections;
    std::chrono::steady_clock::time_point m_startTime{};
};

} // namespace lego
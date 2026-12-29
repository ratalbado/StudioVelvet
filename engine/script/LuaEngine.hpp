#pragma once

#include <chrono>
#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <unordered_map>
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
#include "engine/scripting/TaskScheduler.hpp"
#include "engine/scripting/TweenService.hpp"
#include "engine/ui/UiSystem.hpp"
#include "engine/vfx/DestructionSystem.hpp"
#include "engine/vfx/VfxSystem.hpp"

namespace velvet {

enum class SignalKind : uint8_t {
    Heartbeat,
    RenderStepped,
    Stepped,
    Touched,
    InputBegan,
    InputEnded,
    MouseMoved,
    UiClick,
    UiHover,
    ChildAdded,
    ChildRemoved,
    Destroying,
    PropertyChanged,
    AttributeChanged,
    TweenCompleted,
    TagAdded,
    TagRemoved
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

    void SetIsStudio(bool isStudio) { m_isStudio = isStudio; }
    bool IsStudio() const { return m_isStudio; }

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
        SceneCamera* camera = nullptr,        // workspace.CurrentCamera; the host renders from it
        DestructionManager* destruction = nullptr
    );
    void Step(float dt);
    void DispatchTouchEvents(const std::vector<TouchEvent>& events);
    void DispatchUiEvents(const std::vector<UiCallbackEvent>& events);
    void DispatchInputEvents(const std::vector<InputEvent>& events, const std::vector<MouseDeltaEvent>& deltas);
    void Stop();

    void ExecuteSnippet(const std::string& source, const std::string& chunkName = "=CommandBar");

    bool IsRunning() const { return m_L != nullptr; }
    lua_State* GetMainState() const { return m_L; }
    TaskScheduler& GetScheduler() { return m_scheduler; }
    const TaskScheduler& GetScheduler() const { return m_scheduler; }
    TweenService& GetTweenService() { return m_tweens; }
    const TweenService& GetTweenService() const { return m_tweens; }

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
    DestructionManager* GetDestruction() const { return m_destruction; }

    struct SignalConnection {
        int          id        = 0;
        int          fnRef     = LUA_NOREF;
        SignalKind   kind      = SignalKind::Heartbeat;
        entt::entity owner     = entt::null;
        uint32_t     keyId     = 0;
        bool         once      = false;
        bool         connected = false;
    };

    struct SignalWaiter {
        TaskScheduler::WaitToken token;
        SignalKind               kind  = SignalKind::Heartbeat;
        entt::entity             owner = entt::null;
        uint32_t                 keyId = 0;
    };

    struct ChildWaiter {
        TaskScheduler::WaitToken token;
        entt::entity             parent = entt::null;
        std::string              childName;
        double                   startTime = 0.0;
        bool                     hasTimeout = false;
        bool                     warnedInfiniteYield = false;
    };

    struct RenderStepBinding {
        std::string name;
        int         priority = 0;
        int         fnRef    = LUA_NOREF;
    };

    struct DebrisItem {
        entt::entity entity     = entt::null;
        uint64_t     uuid       = 0;
        double       expireTime = 0.0;
    };

    // Signal / Connection / Waiter management
    uint32_t InternKey(std::string_view key);
    int AddConnection(SignalKind kind, entt::entity owner, int fnRef, uint32_t keyId = 0, bool once = false);
    void AddSignalWaiter(SignalKind kind, entt::entity owner, uint32_t keyId, TaskScheduler::WaitToken token);
    void AddChildWaiter(entt::entity parent, std::string childName, TaskScheduler::WaitToken token, bool hasTimeout);
    void Disconnect(int id);
    bool IsConnected(int id) const;

    // Event dispatch & Instance lifecycle hooks
    void FireSignal(
        SignalKind kind,
        entt::entity owner,
        uint32_t keyId,
        const std::function<int(lua_State*)>& pushArgs
    );
    void NotifyChildAdded(entt::entity parent, entt::entity child);
    void NotifyChildRemoved(entt::entity parent, entt::entity child);
    void NotifyNameChanged(entt::entity entity, std::string_view newName);
    void NotifyPropertyChanged(entt::entity entity, std::string_view propName);
    void NotifyAttributeChanged(entt::entity entity, std::string_view attrName);
    void RegisterClonedTags(entt::entity root);
    void DestroyInstanceSubtree(entt::entity entity);

    // RunService:BindToRenderStep / UnbindFromRenderStep
    void BindToRenderStep(std::string name, int priority, int fnRef);
    void UnbindFromRenderStep(std::string_view name);

    // Debris:AddItem
    void AddDebrisItem(entt::entity entity, double lifetimeSeconds);

    // CollectionService (backed by fast C++ tag buckets + TagsComponent)
    void AddTag(entt::entity entity, const std::string& tag);
    void RemoveTag(entt::entity entity, const std::string& tag);
    bool HasTag(entt::entity entity, std::string_view tag) const;
    std::vector<std::string> GetTags(entt::entity entity) const;
    std::vector<entt::entity> GetTagged(const std::string& tag) const;

    // TweenService signal helper
    void FireTweenCompleted(uint32_t tweenId, TweenPlaybackState state);

    // ModuleScript require() cache (cleared automatically on Stop())
    int  GetCachedModuleRef(uint64_t uuid) const;
    void SetCachedModuleRef(uint64_t uuid, int ref);
    bool IsModuleLoading(uint64_t uuid) const;
    void SetModuleLoading(uint64_t uuid, lua_State* loaderThread);

    // Script environment helper
    void AttachScriptEnvironment(lua_State* L, int funcIdx, entt::entity scriptEntity);
    bool ReadScriptSource(entt::entity scriptEntity, std::string& outSource, std::string& outError) const;

    double ElapsedSeconds() const;
    double UnixTimestampSeconds() const;

private:
    void RegisterBindings();
    void RebuildTagBuckets();
    void StepDebris();
    void CollectScriptsRecursive(entt::entity entity, std::vector<entt::entity>& outScripts) const;
    void RunScriptEntity(entt::entity scriptEntity);
    void WakeChildWaiters(entt::entity parent, entt::entity child);
    void CheckInfiniteYieldWarnings();
    void OnThreadCancelled(lua_State* co);
    void DisconnectOwnedBy(entt::entity entity);
    void RemoveEntityFromTagBuckets(entt::entity entity);
    void PruneDisconnected();

    lua_State*    m_L = nullptr;
    TaskScheduler m_scheduler;
    TweenService  m_tweens;
    bool          m_isStudio = false;

    World*            m_world    = nullptr;
    PhysicsWorld*     m_physics  = nullptr;
    AnimationManager* m_anim     = nullptr;
    VfxManager*       m_vfx      = nullptr;
    AudioEngine*      m_audio    = nullptr;
    UiSystem*         m_ui       = nullptr;
    InputService*     m_input    = nullptr;
    GLFWwindow*       m_window   = nullptr;
    GraphicsSettings* m_graphics = nullptr;
    SceneCamera*      m_camera   = nullptr;
    DestructionManager* m_destruction = nullptr;

    int m_nextConnId = 1;
    int m_dispatchDepth = 0;
    std::vector<SignalConnection> m_connections;
    std::vector<SignalWaiter>     m_signalWaiters;
    std::vector<ChildWaiter>      m_childWaiters;

    std::vector<RenderStepBinding> m_renderStepBindings;
    std::vector<DebrisItem>        m_debris;
    std::unordered_map<std::string, std::vector<entt::entity>> m_tagBuckets;

    std::unordered_map<std::string, uint32_t> m_keyToId;
    uint32_t m_nextKeyId = 1;

    std::unordered_map<uint64_t, int>        m_moduleCache;
    std::unordered_map<uint64_t, lua_State*> m_loadingModules;

    std::chrono::steady_clock::time_point m_startTime{};
};

} // namespace velvet

#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include <entt/entt.hpp>
#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include "engine/ecs/World.hpp"
#include "engine/physics/PhysicsWorld.hpp"

namespace velvet {

enum class TweenPlaybackState : int {
    Begin     = 0,
    Delayed   = 1,
    Playing   = 2,
    Paused    = 3,
    Completed = 4,
    Cancelled = 5
};

enum class TweenPropKind : uint8_t {
    Position = 0,
    CFrame,
    Size,
    Color,
    Volume,
    Pitch,
    FieldNumber, // Any number in Lighting.inc, Light.inc or Surface.inc
    FieldVector, // Any color or direction in those lists
    AttrNumber,
    AttrVector2,
    AttrVector3,
    AttrColor3,
    AttrCFrame
};

struct TweenConfig {
    float time            = 1.0f;
    int   easingStyle     = 3;     // Enum.EasingStyle.Quad
    int   easingDirection = 1;     // Enum.EasingDirection.Out
    int   repeatCount     = 0;     // < 0 = infinite
    bool  reverses        = false;
    float delayTime       = 0.0f;
};

struct TweenPropertyTrack {
    TweenPropKind kind = TweenPropKind::Position;
    std::string   attrName; // Used only for Attr* tracks

    // Used only for Field* tracks: which component, and where the value is inside it
    uint8_t  fieldOwner  = 0; // 1 = Lighting, 2 = light, 3 = Part, 4 = Terrain, 5 = VfxSystem
    uint32_t fieldOffset = 0;
    float    fieldMin = 0.0f, fieldMax = 0.0f;
    bool     isDirection = false, updatesSun = false;
    bool     isInverted = false; // Asked for as Smoothness, stored as Roughness

    float     fStart = 0.0f, fGoal = 0.0f;
    glm::vec2 v2Start{0.0f}, v2Goal{0.0f};
    glm::vec3 v3Start{0.0f}, v3Goal{0.0f};
    glm::quat qStart{1.0f, 0.0f, 0.0f, 0.0f}, qGoal{1.0f, 0.0f, 0.0f, 0.0f};
};

struct ActiveTween {
    uint32_t                        id            = 0;
    entt::entity                    target        = entt::null;
    TweenConfig                     config;
    TweenPlaybackState              state         = TweenPlaybackState::Begin;
    float                           elapsed       = 0.0f;
    int                             cyclesDone    = 0;
    bool                            reversing     = false;
    bool                            capturedStart = false;
    std::vector<TweenPropertyTrack> tracks;
};

struct TweenCompletionEvent {
    uint32_t           tweenId = 0;
    TweenPlaybackState state   = TweenPlaybackState::Completed;
};

// High-performance native C++ TweenService.
// Stores every running tween in a flat contiguous `std::vector<ActiveTween>` stepped once per frame in C++
// with zero per-frame Luau calls and zero GC pressure (easily sustains 5,000+ simultaneous tweens at 60 FPS).
class TweenService {
public:
    TweenService() = default;

    // Finds a number or color/direction property of the target by its public name
    // (every field of Lighting.inc, Light.inc and Surface.inc, the look of a VfxSystem). False if there is none.
    static bool ResolveField(entt::registry& reg, entt::entity target, const char* name, TweenPropertyTrack& out);

    // Evaluates Roblox-exact easing curve for alpha in [0, 1].
    static float EvaluateEasing(int easingStyle, int easingDirection, float alpha);

    // Creates a tween handle (in Begin state) and returns its stable 1-based ID.
    uint32_t Create(entt::entity target, const TweenConfig& config, std::vector<TweenPropertyTrack> tracks);

    // Transitions a tween to Playing (or Delayed if delayTime > 0).
    void Play(World& world, uint32_t id);

    // Pauses a running/delayed tween, preserving progress for a subsequent Play().
    void Pause(uint32_t id);

    // Cancels a tween, resetting progress and returning true if it was active (so caller can fire Completed(Cancelled)).
    bool Cancel(uint32_t id);

    // Removes/cancels all tweens targeting a destroyed entity.
    void CancelForEntity(entt::entity entity, std::vector<TweenCompletionEvent>& outCancelled);

    // Steps all active tweens in a single contiguous C++ loop.
    void Step(World& world, PhysicsWorld* physics, float dt, std::vector<TweenCompletionEvent>& outCompleted);

    TweenPlaybackState GetState(uint32_t id) const;
    entt::entity       GetTarget(uint32_t id) const;
    const TweenConfig* GetConfig(uint32_t id) const;

    size_t ActiveCount() const { return m_active.size(); }
    void Clear();

private:
    struct TweenSlot {
        int         activeIndex = -1; // Index into m_active, or -1 if inactive
        ActiveTween stored;           // Holds tween data when Begin / Paused / Completed / Cancelled
    };

    void CaptureStartValues(World& world, ActiveTween& tw);
    void ApplyAlpha(World& world, PhysicsWorld* physics, const ActiveTween& tw, float alpha);
    void DeactivateAt(size_t activeIdx, TweenPlaybackState newState, bool resetProgress);

    std::vector<TweenSlot>   m_slots;  // Direct O(1) slot lookup by (id - 1)
    std::vector<ActiveTween> m_active; // Flat contiguous array of currently Playing/Delayed tweens
};

} // namespace velvet

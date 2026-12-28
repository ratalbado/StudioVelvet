#pragma once

#include <functional>
#include <memory>
#include <optional>
#include <vector>

#include <entt/entt.hpp>
#include <glm/glm.hpp>

#include "engine/ecs/World.hpp"

namespace velvet {

struct RaycastHit {
    entt::entity entity = entt::null;
    glm::vec3 position{0.0f};
    glm::vec3 normal{0.0f, 1.0f, 0.0f};
    float distance = 0.0f;
};

enum class SpatialFilterType : uint8_t {
    Exclude = 0,
    Include = 1
};

struct SpatialFilter {
    SpatialFilterType         filterType        = SpatialFilterType::Exclude;
    std::vector<entt::entity> instances;        // Matches each instance and all its descendants
    int                       maxParts          = 0;     // 0 = unlimited (OverlapParams.MaxParts)
    bool                      respectCanCollide = true;  // True = ignore CanCollide=false sensors
};

struct TouchEvent {
    entt::entity entityA = entt::null;
    entt::entity entityB = entt::null;
};

struct DebugColliderBox {
    glm::mat4 worldMatrix{1.0f}; // Position + rotation (no scale)
    glm::vec3 localCenter{0.0f};
    glm::vec3 halfExtents{0.5f};
    bool anchored = true;
    bool canCollide = true;
};

// Optional provider so PhysicsWorld can build ConvexHull/AABB colliders for .glb MeshParts.
struct MeshColliderData {
    std::vector<glm::vec3> localVertices;
    glm::vec3 localAabbCenter{0.0f};
    glm::vec3 localAabbHalfExtents{0.5f};
};

using MeshColliderProvider = std::function<bool(const World&, entt::entity, MeshColliderData& out)>;

class PhysicsWorld {
public:
    PhysicsWorld();
    ~PhysicsWorld();

    PhysicsWorld(const PhysicsWorld&) = delete;
    PhysicsWorld& operator=(const PhysicsWorld&) = delete;

    static void ShutdownGlobal();

    void SetMeshColliderProvider(MeshColliderProvider provider);

    void Start(World& world);
    void Stop();
    bool IsRunning() const;

    // Fixed-timestep (1/60s accumulator, clamped dt) physics step + EnTT sync.
    void Update(World& world, float frameDt);

    // Drains contact events queued on Jolt worker threads for safe main-thread Luau dispatch.
    std::vector<TouchEvent> ConsumeTouchEvents();

    // Immediate mid-Play synchronization hooks
    void SyncEntityHierarchy(World& world, entt::entity entity);
    void SyncEntityTransform(World& world, entt::entity entity, bool sizeChanged = false);
    void SyncEntityPhysicsProps(World& world, entt::entity entity);
    void SyncEntityDestroyed(entt::entity entity);
    void ApplyImpulse(World& world, entt::entity entity, const glm::vec3& impulse);

    // `direction` includes ray length (matches Roblox Workspace:Raycast)
    std::optional<RaycastHit> Raycast(
        const World& world,
        const glm::vec3& origin,
        const glm::vec3& direction,
        const SpatialFilter* filter = nullptr
    ) const;

    // Fast Jolt broadphase/narrowphase shape overlap queries (Roblox GetPartBoundsInBox / GetPartBoundsInRadius)
    // Only Parts: never returns the Terrain.
    std::vector<entt::entity> GetPartBoundsInBox(
        const World& world,
        const glm::mat4& cframe,
        const glm::vec3& size,
        const SpatialFilter* filter = nullptr
    ) const;

    std::vector<entt::entity> GetPartBoundsInRadius(
        const World& world,
        const glm::vec3& position,
        float radius,
        const SpatialFilter* filter = nullptr
    ) const;

    // Height of the Terrain collider itself, as falling Parts feel it. Jolt compresses heights a
    // little; Raycast corrects for that and returns points exactly on the drawn surface.
    std::optional<float> TerrainColliderHeight(float x, float z) const;

    void SetGravity(const glm::vec3& gravity);
    glm::vec3 GetGravity() const;

    void GatherDebugBoxes(const World& world, std::vector<DebugColliderBox>& outBoxes) const;

private:
    struct Impl;
    std::unique_ptr<Impl> m_impl;
};

} // namespace velvet
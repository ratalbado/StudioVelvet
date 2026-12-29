#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include <entt/entt.hpp>
#include <glad/gl.h>
#include <glm/glm.hpp>

#include "engine/ecs/World.hpp"
#include "engine/physics/PhysicsWorld.hpp"

namespace velvet {

struct FootIKLegConfig {
    std::string hipBone;
    std::string kneeBone;
    std::string footBone;
    float soleHeight = 0.11f;                      // Model-space vertical height from Foot bone to flat sole
    float heelOffset = 0.055f;                     // Model-space distance behind ankle along footForwardAxis
    float toeOffset  = 0.140f;                     // Model-space distance ahead of ankle along footForwardAxis
    glm::vec3 footForwardAxis{0.0f, 0.0f, -1.0f};  // Foot bone local axis pointing toward toes
    glm::vec3 kneePoleHint{0.0f, 0.0f, 1.0f};      // Model-space fallback knee pole when leg is nearly straight
};

struct FootIKConfig {
    bool enabled = false;
    std::string pelvisBone;
    float maxPelvisDrop = 0.48f;          // Max downward pelvis shift in world meters
    float maxPelvisLift = 0.06f;          // Max upward pelvis shift in world meters
    float pelvisSmooth  = 20.0f;          // Exponential damping Hz for pelvis offset
    float footSmooth    = 24.0f;          // Exponential damping Hz for foot height offset (step-up uses 1.45x)
    float normalSmooth  = 18.0f;          // Exponential damping Hz for ground surface normal
    float weightSmooth  = 18.0f;          // Exponential damping Hz for master IK & lock weights
    float rayUp         = 0.70f;          // Ray start height above max(rootY, animFootY)
    float rayDown       = 0.90f;          // Ray distance below rootY
    float maxStepUp     = 0.50f;          // Max accepted ground height above rootY
    float maxStepDown   = 0.60f;          // Max accepted ground height below rootY
    float minWalkableNormalY = 0.65f;     // Reject steep walls (< ~49 deg from vertical)
    float maxAnkleTiltDeg    = 38.0f;     // Anatomical ankle pitch/roll clamp
    float soften             = 0.965f;    // Soft knee extension ratio (prevents robotic knee pop)
    bool  footLockEnabled       = true;   // World-space horizontal stance foot locking
    float footLockPlantHeight   = 0.026f; // Model units of animated sole lift to engage lock
    float footLockReleaseHeight = 0.058f; // Hysteresis lift to release lock
    float footLockMaxRadius     = 0.22f;  // Max horizontal leash in world meters before release
    float groundContactWindow   = 0.22f;  // Model units over which ankle alignment blends 1 -> 0
    std::vector<entt::entity> ignoreEntities; // Entities ignored by Foot IK raycasts (self always ignored)
    std::vector<FootIKLegConfig> legs;
};

struct CustomMeshDraw;

class AnimationManager {
public:
    static constexpr int kMaxBones = 128;

    AnimationManager();
    ~AnimationManager();

    AnimationManager(const AnimationManager&) = delete;
    AnimationManager& operator=(const AnimationManager&) = delete;

    void Shutdown();

    bool PreloadMesh(const std::string& path);
    void ReloadMesh(const std::string& path);

    void Update(World& world, float dt, const PhysicsWorld* physics = nullptr);

    void SetFootIK(World& world, entt::entity e, const FootIKConfig& config);
    void ClearFootIK(World& world, entt::entity e);
    void SetFootIKWeight(World& world, entt::entity e, float weight, float lockWeight = -1.0f);

    void PlayAnimation(World& world, entt::entity e, const std::string& clipName,
                       float fadeTime = 0.2f, float speed = 1.0f, bool looped = true);
    void StopAnimation(World& world, entt::entity e, float fadeTime = 0.2f);
    void SetAnimationSpeed(World& world, entt::entity e, float speed);
    std::vector<std::string> GetAnimations(const World& world, entt::entity e);

    // Phase 4C Bone/Socket attachment & .glb VFX mesh particle helpers
    bool GetBoneWorldMatrix(World& world, entt::entity e, std::string_view boneName, glm::mat4& outWorld);
    std::vector<std::string> GetBoneNames(const World& world, entt::entity e);
    // By index, without heap memory. Bones exist once Update has posed the skeleton, `parent` is -1 for a root.
    int GetPosedBoneCount(const World& world, entt::entity e) const;
    int FindPosedBone(const World& world, entt::entity e, std::string_view boneName) const; // -1 if there is none
    bool GetPosedBone(World& world, entt::entity e, int bone, glm::mat4& outWorld, int* parent = nullptr);
    bool GetStaticMeshTriangles(
        const std::string& path,
        std::vector<glm::vec3>& outPositions,
        std::vector<glm::vec3>& outNormals,
        std::vector<glm::vec2>& outUvs,
        std::vector<uint32_t>& outIndices
    );

    void ClearWorldRuntime(const World* world);
    void ResetWorldPlayback(World& world);

    bool FillMeshDraw(const World& world, entt::entity e, CustomMeshDraw& out);
    bool FillMeshCollider(const World& world, entt::entity e, MeshColliderData& out);
    bool GetMeshBounds(const World& world, entt::entity e, glm::vec3& center, glm::vec3& halfExtents); // At size 1, 1, 1

private:
    struct Impl;
    std::unique_ptr<Impl> m_impl;
};

} // namespace velvet
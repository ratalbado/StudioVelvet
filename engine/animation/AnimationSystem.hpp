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

    void Update(World& world, float dt);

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
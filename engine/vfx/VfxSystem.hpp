#pragma once

#include <functional>
#include <memory>
#include <string>
#include <vector>

#include <entt/entt.hpp>
#include <glad/gl.h>
#include <glm/glm.hpp>

#include "engine/ecs/World.hpp"
#include "engine/vfx/VfxTypes.hpp"

namespace velvet {

class PhysicsWorld;
class AnimationManager;

class VfxManager {
public:
    VfxManager();
    ~VfxManager();

    VfxManager(const VfxManager&) = delete;
    VfxManager& operator=(const VfxManager&) = delete;

    bool Init(); // Everything but Render also works without it
    void Shutdown();
    void ReloadShaders();
    void ReloadAsset(const std::string& path); // A texture, mesh, shader or preset file changed on disk
    void ClearAssetCache();                    // Forget every loaded file, e.g. for another project

    // Caps live particles across every VfxSystem (ribbon trails are one mesh each and not counted).
    // Particles over a lowered cap simply expire.
    void SetMaxParticles(int maxParticles);

    // Finds the ground at x, z when there is no physics to ask, e.g. while editing. For the
    // Terrain Surface shape and for collisions. It is the Terrain of the world unless this is called.
    using GroundProvider = std::function<bool(const World&, float x, float z, float& y, glm::vec3& normal)>;
    void SetGroundProvider(GroundProvider provider);
    void SetFloor(const World& world, float y); // Flat ground for a world without physics, e.g. a preview

    // Steps all VfxSystem entities in `world`. Allocates memory only when a system appears or its
    // settings change.
    void Update(World& world, float dt, const PhysicsWorld* physics = nullptr, AnimationManager* anim = nullptr);

    // Brings one system to exactly `seconds` after its start, always with the same result.
    // Going back starts again from zero. For previews, instead of Update.
    void Simulate(World& world, entt::entity e, float seconds, const PhysicsWorld* physics = nullptr, AnimationManager* anim = nullptr);

    // Renders all visible systems into the bound HDR FBO with scene depth test + soft depth fade.
    // Without `sceneColorCopyTex` it copies the bound color target itself when a heat haze needs it.
    void Render(
        World& world,
        const glm::mat4& view,
        const glm::mat4& projection,
        const glm::vec3& cameraPos,
        GLuint sceneDepthCopyTex,
        int viewportW,
        int viewportH,
        float elapsedTime,
        AnimationManager* anim = nullptr,
        GLuint sceneColorCopyTex = 0
    );

    // Runtime controls (called by Luau & Studio)
    void Play(World& world, entt::entity e); // A finished one-shot starts again
    void Stop(World& world, entt::entity e); // Living particles stay until they expire
    void Clear(World& world, entt::entity e);
    void Reset(World& world, entt::entity e);
    void Burst(World& world, entt::entity e, int count, const std::string& emitterName = "");
    void SetParam(World& world, entt::entity e, const std::string& name, const VfxParamValue& val);
    void SetTarget(World& world, entt::entity e, const glm::vec3& position);
    void SetTarget(World& world, entt::entity e, entt::entity instance); // entt::null = no target
    bool SetLayerEnabled(World& world, entt::entity e, const std::string& layerName, bool enabled); // False if there is no such layer

    // Spawns a one-shot preset (.vfx.json or a built-in name) into Workspace.
    entt::entity SpawnPreset(World& world, const std::string& pathOrName, const glm::mat4& worldCFrame);

    // Play / Stop cleanup
    void ClearWorldRuntime(const World* world);

    // For Studio
    int GetTotalActiveParticles(const World& world, entt::entity e) const;
    int GetLayerParticles(const World& world, entt::entity e, int layer) const; // Trail points for ribbons
    float GetTime(const World& world, entt::entity e) const; // Seconds into the current loop
    bool GetBounds(const World& world, entt::entity e, glm::vec3& low, glm::vec3& high) const; // Of what is alive. False = nothing

private:
    struct Impl;
    std::unique_ptr<Impl> m_impl;
};

} // namespace velvet

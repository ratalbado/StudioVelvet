#pragma once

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

    bool Init();
    void Shutdown();
    void ReloadShaders();
    void ReloadAsset(const std::string& path); // A texture or mesh file changed on disk
    void ClearAssetCache();                    // Forget every loaded file, e.g. for another project

    // Caps live particles across every VfxSystem (ribbon trails are one mesh each and not counted).
    // Particles over a lowered cap simply expire.
    void SetMaxParticles(int maxParticles);

    // Steps all VfxSystem entities in `world` (SoA simulation, 3D Curl Noise,
    // Jolt particle collisions, Sub-Emitters, Bone attachment, autoDestroy cleanup).
    void Update(World& world, float dt, const PhysicsWorld* physics = nullptr, AnimationManager* anim = nullptr);

    // Renders all active emitters (Sprite/Flipbook, Instanced 3D Mesh, Ribbon/Trail, Ring)
    // directly into the active HDR FBO with real scene depth test + soft depth fade.
    void Render(
        World& world,
        const glm::mat4& view,
        const glm::mat4& projection,
        const glm::vec3& cameraPos,
        GLuint sceneDepthCopyTex,
        int viewportW,
        int viewportH,
        float elapsedTime,
        AnimationManager* anim = nullptr
    );

    // Niagara-style runtime controls (called by Luau & Studio VFX Inspector)
    void Play(World& world, entt::entity e);
    void Stop(World& world, entt::entity e);
    void Clear(World& world, entt::entity e);
    void Reset(World& world, entt::entity e);
    void Burst(World& world, entt::entity e, int count, const std::string& emitterName = "");
    void SetParam(World& world, entt::entity e, const std::string& name, const VfxParamValue& val);

    // Spawns a one-shot preset (.vfx.json or built-in "AnimeSlash" / "ImpactExplosion") into Workspace.
    entt::entity SpawnPreset(World& world, const std::string& pathOrName, const glm::mat4& worldCFrame);

    // Play / Stop cleanup
    void ClearWorldRuntime(const World* world);

    // Stats for Studio Inspector
    int GetTotalActiveParticles(const World& world, entt::entity e) const;

private:
    struct Impl;
    std::unique_ptr<Impl> m_impl;
};

} // namespace velvet
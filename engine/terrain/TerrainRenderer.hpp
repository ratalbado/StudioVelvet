#pragma once

#include <memory>

#include <entt/entt.hpp>
#include <glm/glm.hpp>

#include "engine/ecs/World.hpp"
#include "engine/render/Frustum.hpp"

namespace velvet {

// Draws the Terrain Instance of a world. Owned by SceneRenderer, which calls Prepare once per
// frame and then the Draw functions from its shadow, depth and color passes.
class TerrainRenderer {
public:
    struct Water { bool enabled = false; float level = 0.0f; glm::vec3 min{0.0f}, max{0.0f}; };

    TerrainRenderer();
    ~TerrainRenderer();

    bool Init();     // Needs a GL context
    void Shutdown();

    // Uploads changed chunks and chooses the level of detail of each. `quality` is 0 (Potato) to 3 (High).
    void Prepare(World& world, const glm::vec3& cameraPos, int quality);
    bool HasTerrain() const;
    glm::vec3 LawnColor(float x, float z) const; // Of the grass there, linear. Vegetation grows blades in it
    static constexpr float kLawnMacro = 0.85f;   // How uneven that color is, see GrassColor in ShaderLib
    Water GetWater() const; // SceneRenderer draws the water surface itself

    // Depth only. No color writes needed, the caller has set the target and state.
    void DrawDepth(const glm::mat4& viewProj, const Frustum& frustum);
    // Lit color to location 0 and entity + 1 to location 1 (uint). shaderlib's buffers and textures are bound.
    void DrawColor(const Frustum& frustum, bool selected);

private:
    struct Impl;
    std::unique_ptr<Impl> m_impl;
};

} // namespace velvet

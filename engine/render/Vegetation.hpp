#pragma once

#include <unordered_map>
#include <vector>

#include <glad/gl.h>
#include <glm/glm.hpp>

#include "engine/render/Frustum.hpp"
#include "engine/render/Shader.hpp"
#include "engine/terrain/TerrainData.hpp"
#include "engine/terrain/TerrainRenderer.hpp"

namespace velvet {

// Real blades on Grass and real leaves on Foliage, near the camera. Nothing is stored: the
// vertex shader grows every blade and leaf from random numbers of its place, so they cost no
// memory and always stand at the same spot. Further away the textures take over.
class Vegetation {
public:
    struct Part {
        glm::mat4 model;            // Unit shape -> world, size included
        glm::vec3 min, max;         // In the world
        glm::vec3 color;            // Linear
        float macro = 1.0f;         // How uneven the color is
        int shape = 1;              // As Enum.PartType, -1 for meshes
        glm::uvec2 ids{0};          // Entity + 1, selected
        bool seen = true;           // False: only its shadow may be in view
    };

    struct Hills { // The Terrain of the world
        TerrainSurface surface; // Empty if there is none
        const TerrainRenderer* look = nullptr;
        float waterLevel = -1e9f;
        glm::uvec2 ids{0};
    };

    // How long the leaves of a Part are, in meters. 0 if they would be too small to see from there.
    static float LeafLength(const glm::vec3& size, float away, int quality);

    bool Init();
    void Shutdown();

    // Once per frame, with everything solid around the camera. Grass stays away from what stands on it.
    void Prepare(const std::vector<Part>& grass, const Hills& hills, const std::vector<Part>& leaves, const std::vector<Part>& solid,
                 const glm::vec3& camera, const Frustum& frustum, float grassHeight, const glm::vec2& wind, int quality);

    void Draw() const;                                 // Into the bound framebuffer, shaderlib is set up
    void DrawShadows(const glm::mat4& sun) const;      // Leaves only

private:
    static constexpr int kRings = 3;
    struct Patch { // One square meter
        glm::vec4 place;   // Corner x and z, height there, random number
        glm::vec4 ground;  // Slope along x and z, length of the blades, macro
        glm::vec4 room;    // Part of the patch that has grass: min x, min z, max x, max z
        glm::vec4 color;
        glm::uvec2 covered; // One bit for each of 8 x 8 spots with something on it
        glm::uvec2 ids;
    };
    struct Bush { const Part* part; int count; float leaf; };

    void SetBush(const Shader& shader, const Bush& bush, float thin) const;

    Shader m_grass, m_leaf, m_leafDepth;
    GLuint m_grassVao = 0, m_patches = 0;
    GLuint m_leafVao[2]{}, m_leafIndices[2]{}, m_bladeIndices[2][kRings]{}; // Leaves: round, simple. Blades: High, Medium
    std::vector<Patch> m_rings[kRings];
    std::vector<Bush> m_bushes;
    std::vector<Part> m_leafParts;
    std::unordered_map<long long, std::vector<int>> m_near; // Solid parts by square of 2 m
    float m_farthest = 0.0f;
    glm::vec2 m_wind{0.0f};
    int m_quality = 0;
};

} // namespace velvet

#pragma once

#include <vector>

#include <glad/gl.h>
#include <glm/glm.hpp>

#include "engine/render/Shader.hpp"
#include "engine/terrain/TerrainData.hpp"

namespace velvet {

// The glowing circle on the ground that shows where a terrain brush works. Follows every bump.
class TerrainRing {
public:
    ~TerrainRing() { Destroy(); }
    void Destroy();

    // Adds light to the bound HDR scene. `half`: where the brush has half its strength (0 = not shown).
    // `color` is linear. Leaves the entity ids alone.
    void Draw(const glm::mat4& viewProj, const glm::vec3& cameraPos, const TerrainSurface& surface,
              const glm::vec2& center, float radius, float half, const glm::vec3& color);

private:
    struct Vertex { glm::vec3 position; float across, light; };
    void AddCircle(const TerrainSurface& surface, const glm::vec3& cameraPos, const glm::vec2& center, float radius, float pixels, float light);

    Shader m_shader;
    GLuint m_vao = 0, m_buffer = 0;
    std::vector<Vertex> m_vertices;
};

} // namespace velvet

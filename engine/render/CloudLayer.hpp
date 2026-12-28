#pragma once

#include <glm/glm.hpp>

#include "engine/ecs/Components.hpp"
#include "engine/render/RenderTarget.hpp"
#include "engine/render/Shader.hpp"

namespace velvet {

// The clouds of the sky as real volumes. Each frame follows a ray for one of 16 pixels and moves
// the clouds of the frames before along with the camera, so a picture fills up within four frames
// at a fraction of the cost. MarchClouds() in ShaderLib does the actual work.
class CloudLayer {
public:
    bool Init();
    void Shutdown();

    // For the bound framebuffer, after everything solid is drawn: clouds behind it are skipped.
    // shaderlib's buffers must be uploaded. Leaves framebuffer and viewport as they were.
    void Render(const LightingComponent& lighting, const glm::mat4& view, const glm::mat4& projection, int width, int height, int steps);

    // Color in rgb, how much sky they hide in a. 0 without clouds.
    GLuint Texture() const { return m_visible ? m_history[m_front].texture : 0; }

private:
    Shader m_trace, m_gather;
    GLuint m_vao = 0;
    RenderTarget m_rays, m_history[2];
    int m_front = 0, m_part = 0;
    bool m_visible = false, m_hasHistory = false;
    glm::mat4 m_last{1.0f};
    LightingComponent m_look; // Of the picture so far
};

// A tiling block of cloud noise, 128 texels wide. Red: billowing shapes, green: small lumps that
// eat into the edges, blue: finer ones, alpha: wide, soft changes.
GLuint BuildCloudVolume();

} // namespace velvet

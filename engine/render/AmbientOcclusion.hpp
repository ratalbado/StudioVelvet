#pragma once

#include <glad/gl.h>

#include "engine/ecs/Components.hpp"
#include "engine/render/Shader.hpp"

namespace velvet {

// Soft contact shadows at half resolution: positions and normals come from the depth buffer,
// 10 samples per pixel, then a blur that stops at edges.
class AmbientOcclusion {
public:
    bool Init();
    void Shutdown();

    // Reads the depth texture of the bound framebuffer and leaves everything bound as it was.
    // False if there is no such texture. shaderlib's camera must be uploaded.
    bool Render(const LightingComponent& lighting, int width, int height, int samples);
    GLuint Texture() const { return m_texture[0]; }

private:
    void Resize(int width, int height);

    Shader m_occlusion, m_blur;
    GLuint m_vao = 0, m_fbo[2]{}, m_texture[2]{};
    int m_width = 0, m_height = 0;
};

} // namespace velvet

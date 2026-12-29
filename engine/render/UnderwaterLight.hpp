#pragma once

#include <glad/gl.h>

#include "engine/render/RenderTarget.hpp"
#include "engine/render/Shader.hpp"

namespace velvet {

// Sunbeams under water. Waves bundle the sunlight, and the water lights up where the bundles pass.
// Every ray is followed through the same moving pattern that draws the caustics on the ground, with
// the shadows of what stands in the way, so the beams come from the real sun even if it is out of view.
class UnderwaterLight {
public:
    bool Init();
    void Shutdown();

    // Adds the beams to the bound framebuffer. `depth` is a copy of its depth. shaderlib's buffers and
    // textures must be bound. Changes no alpha.
    void Render(GLuint depth, int width, int height, int quality, bool hasEntityIds);

private:
    Shader m_trace, m_blend;
    GLuint m_vao = 0;
    RenderTarget m_beams;
};

} // namespace velvet

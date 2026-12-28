#pragma once

#include <string>

#include <glad/gl.h>
#include <glm/glm.hpp>

#include "engine/ecs/Components.hpp"
#include "engine/render/Shader.hpp"

namespace velvet {

// The sky behind everything, and a small blurred copy of it in a cube map that surfaces reflect.
// The copy follows the live sky: one step of the work per frame, so it costs next to nothing.
class SkyEnvironment {
public:
    bool Init();
    void Shutdown();

    void LoadPanorama(const LightingComponent& lighting); // Only reads the file when the path changed
    void ForgetPanorama();
    GLuint Panorama() const { return m_panorama; }

    // Needs shaderlib's buffers and textures. Leaves framebuffer, viewport and state as they were.
    void UpdateReflections(const LightingComponent& lighting);
    GLuint ReflectionCube() const { return m_cube[m_front]; }

    void DrawSky(GLuint clouds); // Wherever nothing was drawn yet. `clouds` is from CloudLayer or 0.

private:
    static constexpr int kSize = 256, kLevels = 6, kSteps = 30;
    void Step(int step);
    void DrawFace(int face, int level, GLuint cube, float roughness);

    Shader m_sky, m_face, m_blur;
    GLuint m_vao = 0, m_fbo = 0, m_source = 0, m_cube[2]{};
    int m_front = 0, m_step = 0;
    bool m_ready = false;
    LightingComponent m_last;
    GLuint m_panorama = 0;
    std::string m_panoramaPath;
};

} // namespace velvet

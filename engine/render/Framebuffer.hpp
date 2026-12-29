#pragma once

#include <cstdint>
#include "engine/ecs/Components.hpp"
#include "engine/core/GraphicsSettings.hpp"
#include "engine/render/RenderTarget.hpp"
#include "engine/render/Shader.hpp"

#include <glad/gl.h>
#include <glm/glm.hpp>

namespace velvet {

class Framebuffer {
public:
    Framebuffer() = default;
    ~Framebuffer();

    Framebuffer(const Framebuffer&) = delete;
    Framebuffer& operator=(const Framebuffer&) = delete;

    // The player draws straight to the window and never click-picks, so it skips the
    // entity-ID and display textures. Call before Create.
    void SetGameOnly(bool gameOnly) { m_gameOnly = gameOnly; }

    // `renderScale` shrinks only the 3D scene; the display target stays at width x height.
    void Create(int width, int height, float renderScale = 1.0f);
    void Resize(int width, int height, float renderScale = 1.0f);
    void Destroy();

    void Bind() const;
    void BindDisplayTarget() const;
    void Unbind() const;
    void Clear(const glm::vec3& skyColor) const;

    // Once per frame, before drawing: the projection to draw this frame with. On Medium and High
    // it is moved by part of a pixel, and ResolvePostProcess adds the frames up to smooth edges.
    glm::mat4 NextProjection(const glm::mat4& projection, const GraphicsSettings& graphics);

    void CopyDepthForSoftParticles() const;

    // SceneRenderer::SkyCube(). Without it a lens flare does not know about clouds.
    void UseSky(GLuint cube) { m_sky = cube; }

    // `vp` is the view-projection the frame was drawn with
    void ResolvePostProcess(
        const LightingComponent& l, const GraphicsSettings& graphics, const glm::mat4& vp, float seconds,
        bool outputToSwapchain = false,
        int swapchainW = 0,
        int swapchainH = 0
    );

    uint32_t ReadEntityIdAtPixel(int x, int y) const;

    GLuint GetColorTexture() const { return m_displayTex; }
    GLuint GetHdrTexture() const { return m_hdrColorTex; }
    GLuint GetDepthCopyTexture() const { return m_depthCopyTex; }
    // Size of the 3D scene (after renderScale)
    int Width() const { return m_width; }
    int Height() const { return m_height; }

private:
    static constexpr int kBloomLevels = 3;

    void AllocateAttachments();
    void AllocateBloomTargets();
    void EnsurePostShaders();
    void DestroyPostShaders();
    GLuint AddUpFrames(const glm::mat4& vp); // Returns the picture to go on with
    void MeterLight(GLuint picture, float seconds);

    GLuint m_fbo = 0;
    GLuint m_hdrColorTex = 0;
    GLuint m_entityIdTex = 0;
    GLuint m_depthTex = 0;

    GLuint m_depthCopyFbo = 0;
    GLuint m_depthCopyTex = 0;

    GLuint m_bloomFbo[kBloomLevels]{};
    GLuint m_bloomTex[kBloomLevels]{};
    int    m_bloomW[kBloomLevels]{};
    int    m_bloomH[kBloomLevels]{};

    GLuint m_displayFbo = 0;
    GLuint m_displayTex = 0;

    GLuint m_rayFbo = 0, m_rayTex = 0;
    GLuint m_sky = 0;
    GLuint m_quadVao = 0;
    Shader m_brightDown, m_blurDown, m_blurUp, m_rays, m_composite, m_smooth;
    GLuint m_smoothFbo = 0, m_smoothTex = 0; // The finished picture before its edges are smoothed
    int m_smoothW = 0, m_smoothH = 0;

    Shader m_temporal, m_meterShader, m_adapt;
    RenderTarget m_history[2], m_meter, m_eye[2]; // Pictures of the last two frames; what the camera's eye is used to
    int m_historyAt = 0, m_eyeAt = 0;
    unsigned m_frame = 0;
    glm::vec2 m_jitter{0.0f};          // In clip space
    bool m_addUp = false, m_hasHistory = false, m_hasEye = false;
    glm::mat4 m_lastViewProj{1.0f};    // Without the movement inside the pixel
    float m_eyeTime = 0.0f;

    int m_width = 0;
    int m_height = 0;
    int m_displayW = 0;
    int m_displayH = 0;
    bool m_gameOnly = false;
};

} // namespace velvet
#include "engine/render/Framebuffer.hpp"

#include <algorithm>
#include <cmath>
#include <string>

#include <glm/gtc/matrix_transform.hpp>

#include "engine/core/Log.hpp"
#include "engine/render/RenderStats.hpp"
#include "engine/render/ShaderLib.hpp"

namespace velvet {

namespace {

const char* kFullscreenVertSrc = R"GLSL(#version 330 core
out vec2 vUV;
void main() {
    vec2 pos = vec2((gl_VertexID == 1) ? 3.0 : -1.0, (gl_VertexID == 2) ? 3.0 : -1.0);
    vUV = pos * 0.5 + 0.5;
    gl_Position = vec4(pos, 0.0, 1.0);
}
)GLSL";

// Pass 1: Soft-knee HDR bright threshold + 5-tap Kawase downsample
const char* kBrightDownFragSrc = R"GLSL(#version 330 core
in vec2 vUV;
out vec4 FragColor;

uniform sampler2D uSrcTex;
uniform vec2  uTexelSize;
uniform float uThreshold;

vec3 Prefilter(vec3 c) {
    c = clamp(c, vec3(0.0), vec3(24.0));
    float br = dot(c,vec3(.2126,.7152,.0722));
    float knee = 0.25;
    float soft = clamp(br - uThreshold + knee, 0.0, 2.0 * knee);
    soft = (soft * soft) / (4.0 * knee + 0.0001);
    float contrib = max(soft, br - uThreshold) / max(br, 0.0001);
    return c * contrib;
}

void main() {
    vec2 hs = uTexelSize * 0.5;
    vec3 sum = Prefilter(texture(uSrcTex, vUV).rgb) * 4.0;
    sum += Prefilter(texture(uSrcTex, vUV + vec2(-hs.x, -hs.y)).rgb);
    sum += Prefilter(texture(uSrcTex, vUV + vec2( hs.x, -hs.y)).rgb);
    sum += Prefilter(texture(uSrcTex, vUV + vec2(-hs.x,  hs.y)).rgb);
    sum += Prefilter(texture(uSrcTex, vUV + vec2( hs.x,  hs.y)).rgb);
    FragColor = vec4(sum / 8.0, 1.0);
}
)GLSL";

// Dual-Kawase Downsample (5 bilinear fetches — ultra-fast on Intel UHD)
const char* kKawaseDownFragSrc = R"GLSL(#version 330 core
in vec2 vUV;
out vec4 FragColor;

uniform sampler2D uSrcTex;
uniform vec2 uTexelSize;

void main() {
    vec2 hs = uTexelSize * 0.5;
    vec3 sum = texture(uSrcTex, vUV).rgb * 4.0;
    sum += texture(uSrcTex, vUV - hs).rgb;
    sum += texture(uSrcTex, vUV + hs).rgb;
    sum += texture(uSrcTex, vUV + vec2( hs.x, -hs.y)).rgb;
    sum += texture(uSrcTex, vUV + vec2(-hs.x,  hs.y)).rgb;
    FragColor = vec4(sum / 8.0, 1.0);
}
)GLSL";

// Dual-Kawase Upsample (8 bilinear fetches, additively blended onto higher mip)
const char* kKawaseUpFragSrc = R"GLSL(#version 330 core
in vec2 vUV;
out vec4 FragColor;

uniform sampler2D uSrcTex;
uniform vec2 uTexelSize;

void main() {
    vec2 hs = uTexelSize * 0.5;
    vec3 sum = vec3(0.0);
    sum += texture(uSrcTex, vUV + vec2(-hs.x * 2.0, 0.0)).rgb;
    sum += texture(uSrcTex, vUV + vec2(-hs.x,  hs.y)).rgb * 2.0;
    sum += texture(uSrcTex, vUV + vec2( 0.0,   hs.y * 2.0)).rgb;
    sum += texture(uSrcTex, vUV + vec2( hs.x,  hs.y)).rgb * 2.0;
    sum += texture(uSrcTex, vUV + vec2( hs.x * 2.0, 0.0)).rgb;
    sum += texture(uSrcTex, vUV + vec2( hs.x, -hs.y)).rgb * 2.0;
    sum += texture(uSrcTex, vUV + vec2( 0.0,  -hs.y * 2.0)).rgb;
    sum += texture(uSrcTex, vUV + vec2(-hs.x, -hs.y)).rgb * 2.0;
    FragColor = vec4(sum / 12.0, 1.0);
}
)GLSL";

#include "Grading.inl"
#include "Temporal.inl"
} // namespace

Framebuffer::~Framebuffer() {
    Destroy();
    DestroyPostShaders();
}

void Framebuffer::EnsurePostShaders() {
    if (m_quadVao != 0) return;
    glGenVertexArrays(1, &m_quadVao);
    m_brightDown.Start(kFullscreenVertSrc, kBrightDownFragSrc, "BloomStart");
    m_blurDown.Start(kFullscreenVertSrc, kKawaseDownFragSrc, "BloomDown");
    m_blurUp.Start(kFullscreenVertSrc, kKawaseUpFragSrc, "BloomUp");
    m_rays.Start(kFullscreenVertSrc, kRays, "GodRays");
    m_composite.Start(kFullscreenVertSrc, kCompositeFragSrc, "Grading");
    m_smooth.Start(kFullscreenVertSrc, kSmoothFrag, "Edges");
    m_temporal.Start(kFullscreenVertSrc, kTemporalFrag, "Temporal");
    m_meterShader.Start(kFullscreenVertSrc, kMeterFrag, "LightMeter");
    m_adapt.Start(kFullscreenVertSrc, kAdaptFrag, "Eye");
}

void Framebuffer::DestroyPostShaders() {
    for (Shader* s : {&m_brightDown, &m_blurDown, &m_blurUp, &m_rays, &m_composite, &m_smooth, &m_temporal, &m_meterShader, &m_adapt}) s->Destroy();
    if (m_quadVao)        { glDeleteVertexArrays(1, &m_quadVao); m_quadVao = 0; }
}

void Framebuffer::Create(int width, int height, float renderScale) {
    Resize(width, height, renderScale);
}

void Framebuffer::Resize(int width, int height, float renderScale) {
    width  = std::max(1, width);
    height = std::max(1, height);
    const int sceneW = std::max(1, static_cast<int>(std::lround(width * renderScale)));
    const int sceneH = std::max(1, static_cast<int>(std::lround(height * renderScale)));
    if (sceneW == m_width && sceneH == m_height && width == m_displayW && height == m_displayH && m_fbo != 0) return;
    EnsurePostShaders();
    m_width    = sceneW;
    m_height   = sceneH;
    m_displayW = width;
    m_displayH = height;
    AllocateAttachments();
}

void Framebuffer::Destroy() {
    for (RenderTarget* t : {&m_history[0], &m_history[1], &m_meter, &m_eye[0], &m_eye[1]}) t->Destroy();
    m_hasHistory = m_hasEye = false;
    if (m_smoothTex) { glDeleteTextures(1, &m_smoothTex); m_smoothTex = 0; }
    if (m_smoothFbo) { glDeleteFramebuffers(1, &m_smoothFbo); m_smoothFbo = 0; }
    m_smoothW = m_smoothH = 0;
    if(m_rayTex){ glDeleteTextures(1,&m_rayTex); m_rayTex=0; }
    if(m_rayFbo){ glDeleteFramebuffers(1,&m_rayFbo); m_rayFbo=0; }
    if (m_displayTex)   { glDeleteTextures(1, &m_displayTex);     m_displayTex = 0; }
    if (m_displayFbo)   { glDeleteFramebuffers(1, &m_displayFbo); m_displayFbo = 0; }

    for (int i = 0; i < kBloomLevels; ++i) {
        if (m_bloomTex[i]) { glDeleteTextures(1, &m_bloomTex[i]);     m_bloomTex[i] = 0; }
        if (m_bloomFbo[i]) { glDeleteFramebuffers(1, &m_bloomFbo[i]); m_bloomFbo[i] = 0; }
    }

    if (m_depthCopyTex) { glDeleteTextures(1, &m_depthCopyTex);     m_depthCopyTex = 0; }
    if (m_depthCopyFbo) { glDeleteFramebuffers(1, &m_depthCopyFbo); m_depthCopyFbo = 0; }

    if (m_depthTex)     { glDeleteTextures(1, &m_depthTex);         m_depthTex = 0; }
    if (m_entityIdTex)  { glDeleteTextures(1, &m_entityIdTex);      m_entityIdTex = 0; }
    if (m_hdrColorTex)  { glDeleteTextures(1, &m_hdrColorTex);      m_hdrColorTex = 0; }
    if (m_fbo)          { glDeleteFramebuffers(1, &m_fbo);          m_fbo = 0; }
}

void Framebuffer::AllocateAttachments() {
    Destroy();

    // 1. Main HDR Scene FBO (GL_RGBA16F + R32UI EntityID + Depth24 texture)
    glGenFramebuffers(1, &m_fbo);
    glBindFramebuffer(GL_FRAMEBUFFER, m_fbo);

    glGenTextures(1, &m_hdrColorTex);
    glBindTexture(GL_TEXTURE_2D, m_hdrColorTex);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA16F, m_width, m_height, 0, GL_RGBA, GL_HALF_FLOAT, nullptr);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, m_hdrColorTex, 0);

    if (!m_gameOnly) {
        glGenTextures(1, &m_entityIdTex);
        glBindTexture(GL_TEXTURE_2D, m_entityIdTex);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_R32UI, m_width, m_height, 0, GL_RED_INTEGER, GL_UNSIGNED_INT, nullptr);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT1, GL_TEXTURE_2D, m_entityIdTex, 0);
    }

    glGenTextures(1, &m_depthTex);
    glBindTexture(GL_TEXTURE_2D, m_depthTex);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT24, m_width, m_height, 0, GL_DEPTH_COMPONENT, GL_FLOAT, nullptr);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, m_depthTex, 0);

    const GLenum drawBuffers[2] = { GL_COLOR_ATTACHMENT0, GL_COLOR_ATTACHMENT1 };
    glDrawBuffers(m_gameOnly ? 1 : 2, drawBuffers);
    if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
        Logger::Error("HDR Scene Framebuffer is incomplete!");
    }

    // 2. Depth Copy FBO (spec-compliant read texture for soft-particle depth fade)
    glGenFramebuffers(1, &m_depthCopyFbo);
    glBindFramebuffer(GL_FRAMEBUFFER, m_depthCopyFbo);
    glGenTextures(1, &m_depthCopyTex);
    glBindTexture(GL_TEXTURE_2D, m_depthCopyTex);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT24, m_width, m_height, 0, GL_DEPTH_COMPONENT, GL_FLOAT, nullptr);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, m_depthCopyTex, 0);
    glDrawBuffer(GL_NONE);
    glReadBuffer(GL_NONE);

    // 3. Tone-Mapped RGBA8 Display FBO (for ImGui Viewport)
    if (!m_gameOnly) {
        glGenFramebuffers(1, &m_displayFbo);
        glBindFramebuffer(GL_FRAMEBUFFER, m_displayFbo);
        glGenTextures(1, &m_displayTex);
        glBindTexture(GL_TEXTURE_2D, m_displayTex);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, m_displayW, m_displayH, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, m_displayTex, 0);
    }

    glBindFramebuffer(GL_FRAMEBUFFER, 0);
}

// 3-Level Dual-Kawase Bloom Pyramid (1/2, 1/4, 1/8 res RGBA16F).
// Allocated on first use so games with bloom off never pay the video memory.
void Framebuffer::AllocateBloomTargets() {
    int bw = m_width;
    int bh = m_height;
    for (int i = 0; i < kBloomLevels; ++i) {
        bw = std::max(1, bw / 2);
        bh = std::max(1, bh / 2);
        m_bloomW[i] = bw;
        m_bloomH[i] = bh;

        glGenFramebuffers(1, &m_bloomFbo[i]);
        glBindFramebuffer(GL_FRAMEBUFFER, m_bloomFbo[i]);
        glGenTextures(1, &m_bloomTex[i]);
        glBindTexture(GL_TEXTURE_2D, m_bloomTex[i]);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA16F, bw, bh, 0, GL_RGBA, GL_HALF_FLOAT, nullptr);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, m_bloomTex[i], 0);
    }

    glBindFramebuffer(GL_FRAMEBUFFER, 0);
}

void Framebuffer::Bind() const {
    glBindFramebuffer(GL_FRAMEBUFFER, m_fbo);
    glViewport(0, 0, m_width, m_height);
}

void Framebuffer::BindDisplayTarget() const {
    glBindFramebuffer(GL_FRAMEBUFFER, m_displayFbo);
    glViewport(0, 0, m_displayW, m_displayH);
}

void Framebuffer::Unbind() const {
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
}

void Framebuffer::Clear(const glm::vec3& skyColor) const {
    glClearColor(skyColor.r, skyColor.g, skyColor.b, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    if (!m_gameOnly) {
        const GLuint zeroId = 0;
        glClearBufferuiv(GL_COLOR, 1, &zeroId);
    }
}

void Framebuffer::CopyDepthForSoftParticles() const {
    if (!m_fbo || !m_depthCopyFbo) return;
    glBindFramebuffer(GL_READ_FRAMEBUFFER, m_fbo);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, m_depthCopyFbo);
    glBlitFramebuffer(0, 0, m_width, m_height, 0, 0, m_width, m_height, GL_DEPTH_BUFFER_BIT, GL_NEAREST);
    glBindFramebuffer(GL_FRAMEBUFFER, m_fbo);
}

glm::mat4 Framebuffer::NextProjection(const glm::mat4& projection, const GraphicsSettings& graphics) {
    m_addUp = graphics.quality >= GraphicsQuality::Medium && m_temporal;
    if (!m_addUp) { m_hasHistory = false; m_jitter = glm::vec2(0.0f); return projection; }
    // Halton points: 16 spots spread evenly over the pixel
    const auto halton = [](unsigned i, unsigned base) {
        float result = 0.0f, part = 1.0f;
        for (; i > 0; i /= base) { part /= static_cast<float>(base); result += part * static_cast<float>(i % base); }
        return result;
    };
    m_frame = m_frame % 16 + 1;
    m_jitter = (glm::vec2(halton(m_frame, 2), halton(m_frame, 3)) * 2.0f - 1.0f) / glm::vec2(m_width, m_height);
    return glm::translate(glm::mat4(1.0f), glm::vec3(m_jitter, 0.0f)) * projection;
}

GLuint Framebuffer::AddUpFrames(const glm::mat4& vp) {
    if (!m_addUp) return m_hdrColorTex;
    glActiveTexture(GL_TEXTURE0);
    for (RenderTarget& t : m_history) if (t.Resize(m_width, m_height, GL_RGBA16F)) m_hasHistory = false;
    const RenderTarget& before = m_history[m_historyAt], &now = m_history[1 - m_historyAt];
    now.Bind();
    m_temporal.Use();
    m_temporal.Set("uNow", 0);
    m_temporal.Set("uBefore", 1);
    m_temporal.Set("uDepth", 2);
    m_temporal.Set("uReproject", m_lastViewProj * glm::inverse(vp));
    m_temporal.Set("uJitter", m_jitter * 0.5f);
    m_temporal.Set("uKeep", m_hasHistory ? 1.0f : 0.0f);
    glBindTexture(GL_TEXTURE_2D, m_hdrColorTex);
    glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, before.texture);
    glActiveTexture(GL_TEXTURE2);
    glBindTexture(GL_TEXTURE_2D, m_depthTex);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    FrameStats().Draw(1);
    m_historyAt = 1 - m_historyAt;
    m_hasHistory = true;
    m_lastViewProj = glm::translate(glm::mat4(1.0f), glm::vec3(-m_jitter, 0.0f)) * vp;
    return now.texture;
}

void Framebuffer::MeterLight(GLuint picture, float seconds) {
    glActiveTexture(GL_TEXTURE0);
    if (m_meter.Resize(32, 32, GL_RG16F)) glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_NEAREST);
    for (RenderTarget& t : m_eye) if (t.Resize(1, 1, GL_RG16F, GL_NEAREST)) m_hasEye = false;
    m_meter.Bind();
    m_meterShader.Use();
    m_meterShader.Set("uImage", 0);
    glBindTexture(GL_TEXTURE_2D, picture);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    glBindTexture(GL_TEXTURE_2D, m_meter.texture);
    glGenerateMipmap(GL_TEXTURE_2D);

    m_eye[1 - m_eyeAt].Bind();
    m_adapt.Use();
    m_adapt.Set("uMeter", 0);
    m_adapt.Set("uBefore", 1);
    m_adapt.Set("uSeconds", m_hasEye ? std::clamp(seconds - m_eyeTime, 0.0f, 0.5f) : -1.0f);
    glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, m_eye[m_eyeAt].texture);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    FrameStats().Draw(2);
    m_eyeAt = 1 - m_eyeAt;
    m_eyeTime = seconds;
    m_hasEye = true;
}

void Framebuffer::ResolvePostProcess(
    const LightingComponent& l, const GraphicsSettings& graphics, const glm::mat4& vp, float seconds,
    bool outputToSwapchain,
    int swapchainW,
    int swapchainH
) {
    if (!m_fbo || !m_composite) return;

    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    glDisable(GL_BLEND);
    glBindVertexArray(m_quadVao);
    const GLuint picture = AddUpFrames(vp);
    const bool adapts = l.autoExposure > 0.0f && graphics.quality > GraphicsQuality::Potato && m_adapt;
    if (adapts) MeterLight(picture, seconds); else m_hasEye = false;
    int quality=int(graphics.quality);
    bool bloomEnabled=l.bloomEnabled && graphics.bloomEnabled;
    float bloomThreshold=l.bloomThreshold,bloomIntensity=l.bloomIntensity;
    float radius=std::clamp(l.bloomRadius,.25f,4.f);
    const glm::vec4 clip=vp*glm::vec4(l.sunDirection,0);
    const glm::vec2 sun=glm::vec2(clip)*(.5f/std::max(.0001f,clip.w))+.5f;
    const bool ahead=l.sunEnabled && l.sunIntensity>0 && clip.w>0 && !l.underwater;
    const bool visible=ahead && sun.x>=0 && sun.x<=1 && sun.y>=0 && sun.y<=1;
    // A lens catches the sun a little before it comes into the picture
    const glm::vec2 outside=glm::max(glm::abs(sun-.5f)-.5f,glm::vec2(0.f));
    const float caught=ahead?1.f-glm::smoothstep(0.f,.45f,std::max(outside.x,outside.y)):0.f;
    bool shafts=visible && quality>=2 && m_rays && l.godRaysEnabled && l.godRaysIntensity>0.f;
    if(shafts){
        int w=std::max(1,m_width/4),h=std::max(1,m_height/4);
        if(!m_rayFbo){
            glGenFramebuffers(1,&m_rayFbo);
            glBindFramebuffer(GL_FRAMEBUFFER,m_rayFbo);
            glGenTextures(1,&m_rayTex);
            glBindTexture(GL_TEXTURE_2D,m_rayTex);
            glTexImage2D(GL_TEXTURE_2D,0,GL_R8,w,h,0,GL_RED,GL_UNSIGNED_BYTE,nullptr);
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE);
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);
            glFramebufferTexture2D(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_TEXTURE_2D,m_rayTex,0);
        }
        glBindFramebuffer(GL_FRAMEBUFFER,m_rayFbo);
        glViewport(0,0,w,h);
        m_rays.Use();
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D,m_depthTex);
        m_rays.Set("depthMap", 0);
        m_rays.Set("sun", glm::vec2(sun.x,sun.y));
        m_rays.Set("density", l.godRaysDensity);
        m_rays.Set("decay", l.godRaysDecay);
        m_rays.Set("taps", quality==3?16:9);
        glDrawArrays(GL_TRIANGLES, 0, 3);
        FrameStats().Draw(1);
    }

    // Dual-Kawase Bloom pyramid (skipped cleanly when BloomEnabled == false)
    bloomEnabled = bloomEnabled && bloomIntensity > 0.001f;
    if (bloomEnabled) {
        if (m_bloomFbo[0] == 0) AllocateBloomTargets();
        // 1. Bright extract + Downsample -> Mip 0 (1/2 res)
        glBindFramebuffer(GL_FRAMEBUFFER, m_bloomFbo[0]);
        glViewport(0, 0, m_bloomW[0], m_bloomH[0]);
        m_brightDown.Use();
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, picture);
        m_brightDown.Set("uSrcTex", 0);
        m_brightDown.Set("uTexelSize", glm::vec2(1.0f / m_width, 1.0f / m_height));
        m_brightDown.Set("uThreshold", bloomThreshold);
        glDrawArrays(GL_TRIANGLES, 0, 3);
        FrameStats().Draw(1);

        // 2. Downsample Mip 0 -> 1 -> 2
        m_blurDown.Use();
        m_blurDown.Set("uSrcTex", 0);
        for (int i = 1; i < kBloomLevels; ++i) {
            glBindFramebuffer(GL_FRAMEBUFFER, m_bloomFbo[i]);
            glViewport(0, 0, m_bloomW[i], m_bloomH[i]);
            glBindTexture(GL_TEXTURE_2D, m_bloomTex[i - 1]);
            m_blurDown.Set("uTexelSize", glm::vec2(radius / m_bloomW[i - 1], radius / m_bloomH[i - 1]));
            glDrawArrays(GL_TRIANGLES, 0, 3);
            FrameStats().Draw(1);
        }

        // 3. Upsample Mip 2 -> 1 -> 0 with additive accumulation
        glEnable(GL_BLEND);
        glBlendFunc(GL_ONE, GL_ONE);
        m_blurUp.Use();
        m_blurUp.Set("uSrcTex", 0);
        for (int i = kBloomLevels - 1; i >= 1; --i) {
            glBindFramebuffer(GL_FRAMEBUFFER, m_bloomFbo[i - 1]);
            glViewport(0, 0, m_bloomW[i - 1], m_bloomH[i - 1]);
            glBindTexture(GL_TEXTURE_2D, m_bloomTex[i]);
            m_blurUp.Set("uTexelSize", glm::vec2(radius / m_bloomW[i], radius / m_bloomH[i]));
            glDrawArrays(GL_TRIANGLES, 0, 3);
            FrameStats().Draw(1);
        }
        glDisable(GL_BLEND);
    }

    // 4. Final Composite + Anime HDR Tone Map
    const int outW = std::max(1, outputToSwapchain ? swapchainW : m_displayW), outH = std::max(1, outputToSwapchain ? swapchainH : m_displayH);
    const GLuint target = outputToSwapchain ? 0 : m_displayFbo;
    const bool smooth = quality > 0 && !m_addUp && m_smooth;
    if (smooth && (outW != m_smoothW || outH != m_smoothH)) {
        if (!m_smoothFbo) glGenFramebuffers(1, &m_smoothFbo);
        if (!m_smoothTex) glGenTextures(1, &m_smoothTex);
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, m_smoothTex);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, outW, outH, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
        for (const GLenum f : {GL_TEXTURE_MIN_FILTER, GL_TEXTURE_MAG_FILTER}) glTexParameteri(GL_TEXTURE_2D, f, GL_LINEAR);
        for (const GLenum a : {GL_TEXTURE_WRAP_S, GL_TEXTURE_WRAP_T}) glTexParameteri(GL_TEXTURE_2D, a, GL_CLAMP_TO_EDGE);
        glBindFramebuffer(GL_FRAMEBUFFER, m_smoothFbo);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, m_smoothTex, 0);
        m_smoothW = outW;
        m_smoothH = outH;
    }
    glBindFramebuffer(GL_FRAMEBUFFER, smooth ? m_smoothFbo : target);
    glViewport(0, 0, outW, outH);

    m_composite.Use();
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, picture);
    glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, m_bloomTex[0]);
    glActiveTexture(GL_TEXTURE4);
    glBindTexture(GL_TEXTURE_2D, m_eye[m_eyeAt].texture);
    m_composite.Set("uEye", 4);
    m_composite.Set("uAdapt", adapts ? l.autoExposure : 0.0f);
    m_composite.Set("uHdrTex", 0);
    m_composite.Set("forSmoothing", smooth ? 1 : 0);
    m_composite.Set("uBloomTex", 1);
    m_composite.Set("uBloomEnabled", bloomEnabled ? 1 : 0);
    m_composite.Set("uBloomIntensity", bloomIntensity);
    glActiveTexture(GL_TEXTURE2);
    glBindTexture(GL_TEXTURE_2D,m_rayTex);
    m_composite.Set("rays", 2);
    glActiveTexture(GL_TEXTURE3);
    glBindTexture(GL_TEXTURE_2D,m_depthTex);
    m_composite.Set("depthMap", 3);
    m_composite.Set("shafts", shafts?l.godRaysIntensity*l.godRaysWeight:0.f);
    m_composite.Set("flare", l.lensFlareEnabled && quality>0?l.lensFlareIntensity*caught:0.f);
    m_composite.Set("sun", glm::vec2(sun.x,sun.y));
    glActiveTexture(GL_TEXTURE5);
    glBindTexture(GL_TEXTURE_CUBE_MAP,m_sky);
    m_composite.Set("sky", 5);
    m_composite.Set("hasSky", m_sky ? 1 : 0);
    m_composite.Set("toSun", l.sunDirection);
    m_composite.Set("time", seconds);
    m_composite.Set("op", l.toneMapping=="None"?5:l.toneMapping=="Reinhard"?1:l.toneMapping=="ACES Filmic"?2:l.toneMapping=="AgX"?3:l.toneMapping=="Neutral"?4:0);
    m_composite.Set("glintThreshold", l.glintThreshold);
    m_composite.Set("glintPower", l.sparklesEnabled && quality>=2?l.glintIntensity:0.f);
    m_composite.Set("Sharpen", quality>0?l.sharpen+(m_addUp?.22f:0.f):0.f);
    m_composite.Set("ChromaticAberration", quality>0 && l.chromaticEnabled?l.chromaticAberration:0.f);
    m_composite.Set("Exposure", l.exposure);
    m_composite.Set("Contrast", l.contrast);
    m_composite.Set("Brightness", l.brightness);
    m_composite.Set("Saturation", l.saturation);
    m_composite.Set("Vibrance", l.vibrance);
    m_composite.Set("Temperature", l.temperature);
    m_composite.Set("Tint", l.tint);
    m_composite.Set("VignetteIntensity", l.vignetteIntensity);
    m_composite.Set("VignetteSmoothness", l.vignetteSmoothness);
    m_composite.Set("UnderwaterWaveIntensity", l.underwaterWaveIntensity);
    m_composite.Set("Midtones", l.midtones);
    m_composite.Set("Highlights", l.highlights);
    m_composite.Set("Shadows", l.shadows);
    m_composite.Set("SunColor", shaderlib::Lin(l.sunColor));
    m_composite.Set("BloomTint", shaderlib::Lin(l.bloomTint));
    m_composite.Set("GodRaysColor", shaderlib::Lin(l.godRaysColor));
    m_composite.Set("VignetteColor", l.vignetteColor);
    m_composite.Set("ColorFilter", l.colorFilter);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    FrameStats().Draw(1);
    if (smooth) {
        glBindFramebuffer(GL_FRAMEBUFFER, target);
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, m_smoothTex);
        m_smooth.Use();
        m_smooth.Set("image", 0);
        glDrawArrays(GL_TRIANGLES, 0, 3);
        FrameStats().Draw(1);
    }

    glActiveTexture(GL_TEXTURE0);
    glBindVertexArray(0);
    glUseProgram(0);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glEnable(GL_DEPTH_TEST);
}

uint32_t Framebuffer::ReadEntityIdAtPixel(int x, int y) const {
    if (m_fbo == 0 || x < 0 || y < 0 || x >= m_width || y >= m_height) {
        return 0;
    }
    glBindFramebuffer(GL_READ_FRAMEBUFFER, m_fbo);
    glReadBuffer(GL_COLOR_ATTACHMENT1);
    GLuint id = 0;
    glReadPixels(x, y, 1, 1, GL_RED_INTEGER, GL_UNSIGNED_INT, &id);
    glReadBuffer(GL_COLOR_ATTACHMENT0);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    return static_cast<uint32_t>(id);
}

} // namespace velvet

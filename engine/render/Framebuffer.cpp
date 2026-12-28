#include "engine/render/Framebuffer.hpp"

#include <algorithm>
#include <cmath>
#include <string>

#include "engine/core/Log.hpp"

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
GLuint CompilePostShader(const char* vertSrc, const char* fragSrc) {
    auto compile = [](GLenum type, const char* src) -> GLuint {
        GLuint s = glCreateShader(type);
        glShaderSource(s, 1, &src, nullptr);
        glCompileShader(s);
        GLint ok = 0;
        glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
        if (!ok) {
            char log[512];
            glGetShaderInfoLog(s, sizeof(log), nullptr, log);
            Logger::Error(std::string("Bloom shader compile error: ") + log);
            glDeleteShader(s);
            return 0;
        }
        return s;
    };
    GLuint vs = compile(GL_VERTEX_SHADER, vertSrc);
    GLuint fs = compile(GL_FRAGMENT_SHADER, fragSrc);
    if (!vs || !fs) {
        if (vs) glDeleteShader(vs);
        if (fs) glDeleteShader(fs);
        return 0;
    }
    GLuint prog = glCreateProgram();
    glAttachShader(prog, vs);
    glAttachShader(prog, fs);
    glLinkProgram(prog);
    glDeleteShader(vs);
    glDeleteShader(fs);
    return prog;
}

} // namespace

Framebuffer::~Framebuffer() {
    Destroy();
    DestroyPostShaders();
}

void Framebuffer::EnsurePostShaders() {
    if (m_quadVao != 0) return;
    glGenVertexArrays(1, &m_quadVao);
    m_brightDownProg = CompilePostShader(kFullscreenVertSrc, kBrightDownFragSrc);
    m_kawaseDownProg = CompilePostShader(kFullscreenVertSrc, kKawaseDownFragSrc);
    m_kawaseUpProg   = CompilePostShader(kFullscreenVertSrc, kKawaseUpFragSrc);
    m_rayProg=CompilePostShader(kFullscreenVertSrc,kRays);
    m_compositeProg  = CompilePostShader(kFullscreenVertSrc, kCompositeFragSrc);
}

void Framebuffer::DestroyPostShaders() {
    if(m_rayProg){ glDeleteProgram(m_rayProg); m_rayProg=0; }
    if (m_compositeProg)  { glDeleteProgram(m_compositeProg);  m_compositeProg = 0; }
    if (m_kawaseUpProg)   { glDeleteProgram(m_kawaseUpProg);   m_kawaseUpProg = 0; }
    if (m_kawaseDownProg) { glDeleteProgram(m_kawaseDownProg); m_kawaseDownProg = 0; }
    if (m_brightDownProg) { glDeleteProgram(m_brightDownProg); m_brightDownProg = 0; }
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

void Framebuffer::ResolvePostProcess(
    const LightingComponent& l, const GraphicsSettings& graphics, const glm::mat4& vp, float seconds,
    bool outputToSwapchain,
    int swapchainW,
    int swapchainH
) {
    if (!m_fbo || !m_compositeProg) return;

    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    glDisable(GL_BLEND);
    glBindVertexArray(m_quadVao);
    int quality=int(graphics.quality);
    bool bloomEnabled=l.bloomEnabled && graphics.bloomEnabled;
    float bloomThreshold=l.bloomThreshold,bloomIntensity=l.bloomIntensity;
    float radius=std::clamp(l.bloomRadius,.25f,4.f);
    const glm::vec4 clip=vp*glm::vec4(l.sunDirection,0);
    const glm::vec2 sun=glm::vec2(clip)*(.5f/std::max(.0001f,clip.w))+.5f;
    const bool visible=l.sunEnabled && l.sunIntensity>0 && clip.w>0 && sun.x>=0 && sun.x<=1 && sun.y>=0 && sun.y<=1;
    bool shafts=visible && quality>=2 && m_rayProg && l.godRaysEnabled && l.godRaysIntensity>0.f;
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
        glUseProgram(m_rayProg);
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D,m_depthTex);
        glUniform1i(glGetUniformLocation(m_rayProg,"depthMap"),0);
        glUniform2f(glGetUniformLocation(m_rayProg,"sun"),sun.x,sun.y);
        glUniform1f(glGetUniformLocation(m_rayProg,"density"),l.godRaysDensity);
        glUniform1f(glGetUniformLocation(m_rayProg,"decay"),l.godRaysDecay);
        glUniform1i(glGetUniformLocation(m_rayProg,"taps"),quality==3?16:9);
        glDrawArrays(GL_TRIANGLES,0,3);
    }

    // Dual-Kawase Bloom pyramid (skipped cleanly when BloomEnabled == false)
    bloomEnabled = bloomEnabled && bloomIntensity > 0.001f;
    if (bloomEnabled) {
        if (m_bloomFbo[0] == 0) AllocateBloomTargets();
        // 1. Bright extract + Downsample -> Mip 0 (1/2 res)
        glBindFramebuffer(GL_FRAMEBUFFER, m_bloomFbo[0]);
        glViewport(0, 0, m_bloomW[0], m_bloomH[0]);
        glUseProgram(m_brightDownProg);
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, m_hdrColorTex);
        glUniform1i(glGetUniformLocation(m_brightDownProg, "uSrcTex"), 0);
        glUniform2f(glGetUniformLocation(m_brightDownProg, "uTexelSize"), 1.0f / m_width, 1.0f / m_height);
        glUniform1f(glGetUniformLocation(m_brightDownProg, "uThreshold"), bloomThreshold);
        glDrawArrays(GL_TRIANGLES, 0, 3);

        // 2. Downsample Mip 0 -> 1 -> 2
        glUseProgram(m_kawaseDownProg);
        glUniform1i(glGetUniformLocation(m_kawaseDownProg, "uSrcTex"), 0);
        for (int i = 1; i < kBloomLevels; ++i) {
            glBindFramebuffer(GL_FRAMEBUFFER, m_bloomFbo[i]);
            glViewport(0, 0, m_bloomW[i], m_bloomH[i]);
            glBindTexture(GL_TEXTURE_2D, m_bloomTex[i - 1]);
            glUniform2f(glGetUniformLocation(m_kawaseDownProg, "uTexelSize"),
                        radius / m_bloomW[i - 1], radius / m_bloomH[i - 1]);
            glDrawArrays(GL_TRIANGLES, 0, 3);
        }

        // 3. Upsample Mip 2 -> 1 -> 0 with additive accumulation
        glEnable(GL_BLEND);
        glBlendFunc(GL_ONE, GL_ONE);
        glUseProgram(m_kawaseUpProg);
        glUniform1i(glGetUniformLocation(m_kawaseUpProg, "uSrcTex"), 0);
        for (int i = kBloomLevels - 1; i >= 1; --i) {
            glBindFramebuffer(GL_FRAMEBUFFER, m_bloomFbo[i - 1]);
            glViewport(0, 0, m_bloomW[i - 1], m_bloomH[i - 1]);
            glBindTexture(GL_TEXTURE_2D, m_bloomTex[i]);
            glUniform2f(glGetUniformLocation(m_kawaseUpProg, "uTexelSize"),
                        radius / m_bloomW[i], radius / m_bloomH[i]);
            glDrawArrays(GL_TRIANGLES, 0, 3);
        }
        glDisable(GL_BLEND);
    }

    // 4. Final Composite + Anime HDR Tone Map
    if (outputToSwapchain) {
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        glViewport(0, 0, std::max(1, swapchainW), std::max(1, swapchainH));
    } else {
        glBindFramebuffer(GL_FRAMEBUFFER, m_displayFbo);
        glViewport(0, 0, m_displayW, m_displayH);
    }

    glUseProgram(m_compositeProg);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, m_hdrColorTex);
    glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, m_bloomTex[0]);
    glUniform1i(glGetUniformLocation(m_compositeProg, "uHdrTex"), 0);
    glUniform1i(glGetUniformLocation(m_compositeProg, "uBloomTex"), 1);
    glUniform1i(glGetUniformLocation(m_compositeProg, "uBloomEnabled"), bloomEnabled ? 1 : 0);
    glUniform1f(glGetUniformLocation(m_compositeProg, "uBloomIntensity"), bloomIntensity);
    auto loc=[&](const char* name){return glGetUniformLocation(m_compositeProg,name);};
    glActiveTexture(GL_TEXTURE2);
    glBindTexture(GL_TEXTURE_2D,m_rayTex);
    glUniform1i(loc("rays"),2);
    glActiveTexture(GL_TEXTURE3);
    glBindTexture(GL_TEXTURE_2D,m_depthTex);
    glUniform1i(loc("depthMap"),3);
    glUniform1f(loc("shafts"),shafts?l.godRaysIntensity*l.godRaysWeight:0.f);
    glUniform1f(loc("flare"),visible && l.lensFlareEnabled && quality>0?l.lensFlareIntensity:0.f);
    glUniform2f(loc("sun"),sun.x,sun.y);
    glUniform1f(loc("time"),seconds);
    glUniform1i(loc("op"),l.toneMapping=="None"?5:l.toneMapping=="Reinhard"?1:l.toneMapping=="ACES Filmic"?2:l.toneMapping=="AgX"?3:l.toneMapping=="Neutral"?4:0);
    glUniform1f(loc("glintThreshold"),l.glintThreshold);
    glUniform1f(loc("glintPower"),l.sparklesEnabled && quality>=2?l.glintIntensity:0.f);
    glUniform1f(loc("aoStrength"),l.aoEnabled && quality>=2?l.aoStrength:0.f);
    glUniform1f(loc("aoRadius"),l.aoRadius);
    glUniform3fv(loc("aoColor"),1,&l.aoColor.x);
    const auto invVP=glm::inverse(vp);
    glUniformMatrix4fv(loc("invVP"),1,GL_FALSE,&invVP[0][0]);
    glUniform1f(loc("Sharpen"),quality>0?l.sharpen:0.f);
    glUniform1f(loc("ChromaticAberration"),quality>0 && l.chromaticEnabled?l.chromaticAberration:0.f);
    glUniform1f(loc("Exposure"),l.exposure);
    glUniform1f(loc("Contrast"),l.contrast);
    glUniform1f(loc("Brightness"),l.brightness);
    glUniform1f(loc("Saturation"),l.saturation);
    glUniform1f(loc("Vibrance"),l.vibrance);
    glUniform1f(loc("Temperature"),l.temperature);
    glUniform1f(loc("Tint"),l.tint);
    glUniform1f(loc("VignetteIntensity"),l.vignetteIntensity);
    glUniform1f(loc("VignetteSmoothness"),l.vignetteSmoothness);
    glUniform1f(loc("UnderwaterWaveIntensity"),l.underwaterWaveIntensity);
    glUniform3fv(loc("Midtones"),1,&l.midtones.x);
    glUniform3fv(loc("Highlights"),1,&l.highlights.x);
    glUniform3fv(loc("Shadows"),1,&l.shadows.x);
    glUniform3fv(loc("SunColor"),1,&l.sunColor.x);
    glUniform3fv(loc("BloomTint"),1,&l.bloomTint.x);
    glUniform3fv(loc("GodRaysColor"),1,&l.godRaysColor.x);
    glUniform3fv(loc("VignetteColor"),1,&l.vignetteColor.x);
    glUniform3fv(loc("ColorFilter"),1,&l.colorFilter.x);
    glDrawArrays(GL_TRIANGLES, 0, 3);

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

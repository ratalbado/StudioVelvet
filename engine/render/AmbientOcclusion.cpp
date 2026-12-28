#include "engine/render/AmbientOcclusion.hpp"

#include <algorithm>

#include "engine/render/RenderStats.hpp"
#include "engine/render/ShaderLib.hpp"

namespace velvet {

namespace {

const char* const kVert = R"GLSL(#version 330 core
out vec2 vUV;
void main() {
    vec2 p = vec2((gl_VertexID << 1) & 2, gl_VertexID & 2);
    vUV = p;
    gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0);
}
)GLSL";

// Red: how open the spot is, green: distance from the camera for the blur
const char* const kOcclusionFrag = R"GLSL(
in vec2 vUV;
out vec2 Result;
uniform sampler2D uDepth;
uniform float uRadius, uBias, uIntensity;
uniform int uSamples;

float Eye(float z) { return uProjection[3][2] / min(-0.000001, z * 2.0 - 1.0 + uProjection[2][2]); }
vec3 ViewPosition(vec2 uv) {
    float d = Eye(textureLod(uDepth, uv, 0.0).r);
    return vec3((uv * 2.0 - 1.0) * d / vec2(uProjection[0][0], uProjection[1][1]), -d);
}
void main() {
    if (textureLod(uDepth, vUV, 0.0).r > 0.999999) { Result = vec2(1.0, 60000.0); return; }
    vec2 texel = 1.0 / vec2(textureSize(uDepth, 0));
    vec3 p = ViewPosition(vUV);
    // From the nearer neighbor on each axis, so edges do not smear the normal
    vec3 r = ViewPosition(vUV + vec2(texel.x, 0.0)) - p, l = p - ViewPosition(vUV - vec2(texel.x, 0.0));
    vec3 u = ViewPosition(vUV + vec2(0.0, texel.y)) - p, d = p - ViewPosition(vUV - vec2(0.0, texel.y));
    vec3 n = normalize(cross(abs(r.z) < abs(l.z) ? r : l, abs(u.z) < abs(d.z) ? u : d));

    float radius = uRadius * min(1.0, 0.35 + 0.05 * -p.z);
    vec2 reach = radius * vec2(uProjection[0][0], uProjection[1][1]) * 0.5 / -p.z;
    float shrink = min(1.0, 0.16 / max(reach.x, reach.y)); // Close up, do not search half the screen
    if (max(reach.x, reach.y) < texel.x * 1.5) { Result = vec2(1.0, -p.z); return; }
    float noise = fract(52.9829189 * fract(dot(gl_FragCoord.xy, vec2(0.06711056, 0.00583715)))) * 6.2831853;
    float bias = uBias + -p.z * 0.0012;
    float sum = 0.0;
    for (int i = 0; i < uSamples; ++i) {
        float t = (float(i) + 0.5) / float(uSamples), a = noise + float(i) * 2.39996323;
        vec2 at = vUV + vec2(cos(a), sin(a)) * reach * shrink * mix(0.12, 1.0, t);
        vec3 v = ViewPosition(at) - p;
        float dist2 = dot(v, v), range = radius * shrink;
        sum += max(0.0, dot(v, n) - bias) / (sqrt(dist2) + 0.02) * max(0.0, 1.0 - dist2 / (range * range * 1.6));
    }
    float open = 1.0 - clamp(sum / float(uSamples) * 2.1 * uIntensity, 0.0, 0.92);
    Result = vec2(mix(open, 1.0, smoothstep(90.0, 160.0, -p.z)), -p.z);
}
)GLSL";

const char* const kBlurFrag = R"GLSL(#version 330 core
in vec2 vUV;
out vec2 Result;
uniform sampler2D uSource;
uniform vec2 uStep;
void main() {
    vec2 c = textureLod(uSource, vUV, 0.0).rg;
    float sum = c.r * 0.30, total = 0.30;
    for (int i = -3; i <= 3; ++i) {
        if (i == 0) continue;
        vec2 s = textureLod(uSource, vUV + uStep * float(i), 0.0).rg;
        float w = exp(-0.16 * float(i * i)) * 0.30 * max(0.0, 1.0 - abs(s.g - c.g) / (0.06 + c.g * 0.03));
        sum += s.r * w;
        total += w;
    }
    Result = vec2(sum / total, c.g);
}
)GLSL";

} // namespace

bool AmbientOcclusion::Init() {
    if (!m_occlusion.Compile(kVert, "#version 330 core\n" + shaderlib::Blocks() + kOcclusionFrag, "AmbientOcclusion") ||
        !m_blur.Compile(kVert, kBlurFrag, "AmbientOcclusionBlur")) return false;
    shaderlib::Attach(m_occlusion);
    m_occlusion.Set("uDepth", 0);
    m_blur.Use();
    m_blur.Set("uSource", 0);
    glGenVertexArrays(1, &m_vao);
    glGenFramebuffers(2, m_fbo);
    return true;
}

void AmbientOcclusion::Shutdown() {
    m_occlusion.Destroy();
    m_blur.Destroy();
    if (m_vao) glDeleteVertexArrays(1, &m_vao);
    if (m_fbo[0]) glDeleteFramebuffers(2, m_fbo);
    if (m_texture[0]) glDeleteTextures(2, m_texture);
    m_vao = m_fbo[0] = m_fbo[1] = m_texture[0] = m_texture[1] = 0;
    m_width = m_height = 0;
}

void AmbientOcclusion::Resize(int width, int height) {
    if (width == m_width && height == m_height) return;
    m_width = width;
    m_height = height;
    if (!m_texture[0]) glGenTextures(2, m_texture);
    for (int i = 0; i < 2; ++i) {
        glBindTexture(GL_TEXTURE_2D, m_texture[i]);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RG16F, width, height, 0, GL_RG, GL_HALF_FLOAT, nullptr);
        for (const GLenum filter : {GL_TEXTURE_MIN_FILTER, GL_TEXTURE_MAG_FILTER}) glTexParameteri(GL_TEXTURE_2D, filter, GL_LINEAR);
        for (const GLenum axis : {GL_TEXTURE_WRAP_S, GL_TEXTURE_WRAP_T}) glTexParameteri(GL_TEXTURE_2D, axis, GL_CLAMP_TO_EDGE);
        glBindFramebuffer(GL_FRAMEBUFFER, m_fbo[i]);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, m_texture[i], 0);
    }
}

bool AmbientOcclusion::Render(const LightingComponent& l, int width, int height, int samples) {
    GLint fbo = 0, viewport[4], kind = 0, depth = 0;
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &fbo);
    if (!fbo) return false;
    glGetFramebufferAttachmentParameteriv(GL_DRAW_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_FRAMEBUFFER_ATTACHMENT_OBJECT_TYPE, &kind);
    if (kind != GL_TEXTURE) return false;
    glGetFramebufferAttachmentParameteriv(GL_DRAW_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_FRAMEBUFFER_ATTACHMENT_OBJECT_NAME, &depth);
    glGetIntegerv(GL_VIEWPORT, viewport);

    glActiveTexture(GL_TEXTURE0);
    Resize(std::max(1, width / 2), std::max(1, height / 2));
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_BLEND);
    glDisable(GL_CULL_FACE);
    glBindVertexArray(m_vao);
    glViewport(0, 0, m_width, m_height);

    const auto pass = [&](const Shader& shader, int target, GLuint source) {
        glBindFramebuffer(GL_FRAMEBUFFER, m_fbo[target]);
        glBindTexture(GL_TEXTURE_2D, source);
        shader.Use();
        glDrawArrays(GL_TRIANGLES, 0, 3);
        FrameStats().Draw(1);
    };
    m_occlusion.Use();
    m_occlusion.Set("uRadius", l.aoRadius);
    m_occlusion.Set("uBias", l.ssaoBias);
    m_occlusion.Set("uIntensity", l.aoStrength);
    m_occlusion.Set("uSamples", samples);
    pass(m_occlusion, 0, static_cast<GLuint>(depth));
    m_blur.Use();
    m_blur.Set("uStep", glm::vec2(1.0f / static_cast<float>(m_width), 0.0f));
    pass(m_blur, 1, m_texture[0]);
    m_blur.Set("uStep", glm::vec2(0.0f, 1.0f / static_cast<float>(m_height)));
    pass(m_blur, 0, m_texture[1]);

    glBindVertexArray(0);
    glEnable(GL_DEPTH_TEST);
    glBindFramebuffer(GL_FRAMEBUFFER, static_cast<GLuint>(fbo));
    glViewport(viewport[0], viewport[1], viewport[2], viewport[3]);
    return true;
}

} // namespace velvet

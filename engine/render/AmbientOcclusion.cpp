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

// Alpha: how much sky the spot sees. Color: the light that what hides the rest throws at it,
// taken from the last frame's picture.
const char* const kOcclusionFrag = R"GLSL(
in vec2 vUV;
out vec4 Result;
uniform sampler2D uLast;
uniform float uLightRadius; // 0: no colored light
uniform sampler2D uDepth;
uniform float uRadius, uBias, uIntensity;
uniform int uSamples;

float Eye(float z) { return uProjection[3][2] / min(-0.000001, z * 2.0 - 1.0 + uProjection[2][2]); }
vec3 ViewPosition(vec2 uv) {
    float d = Eye(textureLod(uDepth, uv, 0.0).r);
    return vec3((uv * 2.0 - 1.0) * d / vec2(uProjection[0][0], uProjection[1][1]), -d);
}
void main() {
    if (textureLod(uDepth, vUV, 0.0).r > 0.999999) { Result = vec4(0.0, 0.0, 0.0, 1.0); return; }
    vec2 texel = 1.0 / vec2(textureSize(uDepth, 0));
    vec3 p = ViewPosition(vUV);
    // From the nearer neighbor on each axis, so edges do not smear the normal
    vec3 r = ViewPosition(vUV + vec2(texel.x, 0.0)) - p, l = p - ViewPosition(vUV - vec2(texel.x, 0.0));
    vec3 u = ViewPosition(vUV + vec2(0.0, texel.y)) - p, d = p - ViewPosition(vUV - vec2(0.0, texel.y));
    vec3 n = normalize(cross(abs(r.z) < abs(l.z) ? r : l, abs(u.z) < abs(d.z) ? u : d));

    float radius = uRadius * min(1.0, 0.35 + 0.05 * -p.z), farthest = max(radius, uLightRadius);
    vec2 reach = farthest * vec2(uProjection[0][0], uProjection[1][1]) * 0.5 / -p.z;
    float shrink = min(1.0, 0.24 / max(reach.x, reach.y)); // Close up, do not search half the screen
    if (max(reach.x, reach.y) < texel.x * 1.5) { Result = vec4(0.0, 0.0, 0.0, 1.0); return; }
    float noise = fract(52.9829189 * fract(dot(gl_FragCoord.xy + uTemporal.x * 5.588238, vec2(0.06711056, 0.00583715))));
    float bias = uBias + -p.z * 0.0012, sum = 0.0, hits = 0.0;
    vec3 light = vec3(0.0);
    for (int i = 0; i < uSamples; ++i) {
        float t = (float(i) + (uLightRadius > 0.0 ? fract(noise * 7.31) : 0.5)) / float(uSamples), a = noise * 6.2831853 + float(i) * 2.39996323;
        vec2 at = vUV + vec2(cos(a), sin(a)) * reach * shrink * mix(0.06, 1.0, uLightRadius > 0.0 ? t * t : t);
        vec3 v = ViewPosition(at) - p;
        float dist = length(v) + 0.02, above = max(0.0, dot(v, n) - bias) / dist, range = radius * min(shrink * farthest / radius, 1.0);
        sum += above * max(0.0, 1.0 - dist * dist / (range * range * 1.6)) * (uLightRadius > 0.0 ? 1.7 : 1.0);
        if (uLightRadius <= 0.0) continue;
        float w = above * max(0.0, 1.0 - dist / (uLightRadius * 1.3));
        if (w <= 0.002) continue;
        vec4 was = uLastViewProj * vec4(uCamPos + (p + v) * mat3(uView), 1.0);
        vec2 uv = was.xy / was.w * 0.5 + 0.5;
        if (was.w <= 0.0 || any(lessThan(uv, vec2(0.0))) || any(greaterThan(uv, vec2(1.0)))) continue;
        light += w * min(textureLod(uLast, uv, 0.0).rgb, vec3(6.0));
        hits += w;
    }
    float open = 1.0 - clamp(sum / float(uSamples) * 2.1 * uIntensity, 0.0, 0.92);
    // The average color around, times how much of the view it fills
    light *= min(2.2 / float(uSamples), 0.9 / max(hits, 0.0001));
    Result = vec4(light, mix(open, 1.0, smoothstep(90.0, 160.0, -p.z)));
}
)GLSL";

const char* const kBlurFrag = R"GLSL(
in vec2 vUV;
out vec4 Result;
uniform sampler2D uSource, uDepth;
uniform vec2 uStep;
float Eye(vec2 uv) { return uProjection[3][2] / min(-0.000001, textureLod(uDepth, uv, 0.0).r * 2.0 - 1.0 + uProjection[2][2]); }
void main() {
    float here = Eye(vUV), total = 0.30;
    vec4 sum = textureLod(uSource, vUV, 0.0) * total;
    for (int i = -3; i <= 3; ++i) {
        if (i == 0) continue;
        vec2 uv = vUV + uStep * float(i);
        float w = exp(-0.16 * float(i * i)) * 0.30 * max(0.0, 1.0 - abs(Eye(uv) - here) / (0.06 + here * 0.03));
        sum += textureLod(uSource, uv, 0.0) * w;
        total += w;
    }
    Result = sum / total;
}
)GLSL";

} // namespace

bool AmbientOcclusion::Init() {
    m_occlusion.Start(kVert, "#version 330 core\n" + shaderlib::Blocks() + kOcclusionFrag, "AmbientOcclusion", [](const Shader& s) {
        shaderlib::Attach(s);
        s.Set("uDepth", 0);
        s.Set("uLast", 1);
    });
    m_blur.Start(kVert, "#version 330 core\n" + shaderlib::Blocks() + kBlurFrag, "AmbientOcclusionBlur", [](const Shader& s) {
        shaderlib::Attach(s);
        s.Set("uSource", 0);
        s.Set("uDepth", 1);
    });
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
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA16F, width, height, 0, GL_RGBA, GL_HALF_FLOAT, nullptr);
        for (const GLenum filter : {GL_TEXTURE_MIN_FILTER, GL_TEXTURE_MAG_FILTER}) glTexParameteri(GL_TEXTURE_2D, filter, GL_LINEAR);
        for (const GLenum axis : {GL_TEXTURE_WRAP_S, GL_TEXTURE_WRAP_T}) glTexParameteri(GL_TEXTURE_2D, axis, GL_CLAMP_TO_EDGE);
        glBindFramebuffer(GL_FRAMEBUFFER, m_fbo[i]);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, m_texture[i], 0);
    }
}

bool AmbientOcclusion::Render(const LightingComponent& l, int width, int height, int samples, GLuint last, float lightRadius) {
    GLint fbo = 0, viewport[4];
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &fbo);
    const GLuint depth = BoundDepthTexture();
    if (!depth) return false;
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
    m_occlusion.Set("uLightRadius", last ? lightRadius : 0.0f);
    glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, last);
    glActiveTexture(GL_TEXTURE0);
    pass(m_occlusion, 0, depth);
    glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, depth);
    glActiveTexture(GL_TEXTURE0);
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

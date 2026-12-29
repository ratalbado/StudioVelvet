#include "engine/render/CloudLayer.hpp"

#include <algorithm>
#include <cmath>
#include <string>

#include "engine/render/RenderStats.hpp"
#include "engine/render/ShaderLib.hpp"

namespace velvet {

namespace {

const char* const kVert = R"GLSL(#version 330 core
out vec2 vUV;
void main() {
    vUV = vec2((gl_VertexID << 1) & 2, gl_VertexID & 2);
    gl_Position = vec4(vUV * 2.0 - 1.0, 0.0, 1.0);
}
)GLSL";

const char* const kRay = R"GLSL(
uniform mat4 uUnproject; // Clip space -> world, without the movement inside the pixel
uniform ivec2 uPart;     // Which pixel of each 2x2 block this frame does
uniform vec2 uSize;      // Of the finished cloud picture
vec3 Direction(vec2 uv) {
    vec4 far = uUnproject * vec4(uv * 2.0 - 1.0, 1.0, 1.0);
    return normalize(far.xyz / far.w - uCamPos);
}
)GLSL";

// Alpha -1: something solid covers all of it
const char* const kTraceFrag = R"GLSL(
in vec2 vUV;
out vec4 Result;
uniform sampler2D uDepth;
uniform int uHasDepth;
uniform float uFrame;
void main() {
    vec2 at = (gl_FragCoord.xy * 2.0 - 1.0 + vec2(uPart) + 0.5) / uSize;
    if (uHasDepth != 0) {
        vec2 block = 2.0 / uSize;
        float open = textureLod(uDepth, at, 0.0).r;
        for (int i = 0; i < 4; ++i) open = max(open, textureLod(uDepth, vUV + (vec2(i & 1, i >> 1) - 0.5) * block * 0.75, 0.0).r);
        if (open < 1.0) { Result = vec4(0.0, 0.0, 0.0, -1.0); return; }
    }
    float noise = fract(52.9829189 * fract(dot(gl_FragCoord.xy + uFrame * 5.588238, vec2(0.06711056, 0.00583715))));
    Result = MarchClouds(Direction(at), int(uScreenInfo.y), noise);
}
)GLSL";

const char* const kGatherFrag = R"GLSL(
in vec2 vUV;
out vec4 Result;
uniform sampler2D uRays, uBefore;
uniform mat4 uLastProject;
uniform int uHasHistory;
void main() {
    ivec2 pixel = ivec2(gl_FragCoord.xy), ray = pixel / 2, last = textureSize(uRays, 0) - 1;
    vec4 low = vec4(1e6), high = vec4(-1e6), sum = vec4(0.0);
    float weights = 0.0;
    for (int y = -1; y <= 1; ++y) for (int x = -1; x <= 1; ++x) {
        ivec2 at = clamp(ray + ivec2(x, y), ivec2(0), last);
        vec4 c = texelFetch(uRays, at, 0);
        if (c.a < 0.0) continue;
        vec2 d = vec2(at * 2 + uPart - pixel);
        float w = exp(-0.45 * dot(d, d));
        sum += c * w;
        weights += w;
        low = min(low, c);
        high = max(high, c);
    }
    vec4 now = weights > 0.0 ? sum / weights : vec4(0.0);
    vec4 was = uLastProject * vec4(uCamPos + Direction(vUV) * 9000.0, 1.0);
    vec2 uv = was.xy / was.w * 0.5 + 0.5;
    if (uHasHistory == 0 || was.w <= 0.0 || any(lessThan(uv, vec2(0.0))) || any(greaterThan(uv, vec2(1.0)))) { Result = now; return; }
    vec4 old = textureLod(uBefore, uv, 0.0);
    if (weights <= 0.0) { Result = old; return; }
    vec4 room = (high - low) * 0.35 + 0.01;
    old = clamp(old, low - room, high + room);
    bool mine = all(equal(pixel - ray * 2, uPart)) && texelFetch(uRays, ray, 0).a >= 0.0;
    Result = mix(old, mine ? texelFetch(uRays, ray, 0) : now, mine ? 0.22 : 0.02);
}
)GLSL";

const char* const kVolumeFrag = R"GLSL(#version 330 core
in vec2 vUV;
out vec4 Result;
uniform float uSlice;

vec3 Random(ivec3 cell, int period, uint seed) {
    uvec3 v = uvec3((cell % period + period) % period) + uvec3(seed, seed * 7u, seed * 13u);
    v = v * 1664525u + 1013904223u;
    v += v.yzx * v.zxy; v ^= v >> 16u; v += v.yzx * v.zxy;
    return vec3(v) / 4294967295.0;
}
float Lumps(vec3 p, int period, uint seed) { // Round puffs, 1 in their middle
    p *= float(period);
    ivec3 cell = ivec3(floor(p));
    float nearest = 9.0;
    for (int z = -1; z <= 1; ++z) for (int y = -1; y <= 1; ++y) for (int x = -1; x <= 1; ++x) {
        ivec3 c = cell + ivec3(x, y, z);
        vec3 d = vec3(c) + Random(c, period, seed) - p;
        nearest = min(nearest, dot(d, d));
    }
    return 1.0 - min(sqrt(nearest), 1.0);
}
float Waves(vec3 p, int period, uint seed) { // Gradient noise, -1 to 1
    p *= float(period);
    ivec3 cell = ivec3(floor(p));
    vec3 f = fract(p), u = f * f * f * (f * (f * 6.0 - 15.0) + 10.0);
    float c[8];
    for (int i = 0; i < 8; ++i) {
        ivec3 o = ivec3(i & 1, (i >> 1) & 1, i >> 2);
        c[i] = dot(normalize(Random(cell + o, period, seed) * 2.0 - 1.0), f - vec3(o));
    }
    return mix(mix(mix(c[0], c[1], u.x), mix(c[2], c[3], u.x), u.y), mix(mix(c[4], c[5], u.x), mix(c[6], c[7], u.x), u.y), u.z) * 1.5;
}
void main() {
    vec3 p = vec3(vUV, uSlice);
    float soft = 0.0, weight = 0.55;
    int period = 4;
    for (int i = 0; i < 5; ++i) { soft += weight * Waves(p, period, uint(i + 1)); period *= 2; weight *= 0.52; }
    soft = clamp(0.5 + 0.62 * soft, 0.0, 1.0);
    float big = Lumps(p, 6, 11u) * 0.62 + Lumps(p, 12, 12u) * 0.26 + Lumps(p, 24, 13u) * 0.12;
    float small = Lumps(p, 14, 21u) * 0.60 + Lumps(p, 28, 22u) * 0.40;
    // Soft noise pushed up by round puffs gives the cauliflower look
    float shape = clamp((soft - (0.62 - big)) / (1.62 - (0.62 - big) - 0.30), 0.0, 1.0);
    float wide = clamp(0.5 + 0.9 * (Waves(p, 3, 31u) + 0.5 * Waves(p, 6, 32u)), 0.0, 1.0);
    Result = vec4(shape, small, Lumps(p, 26, 23u), wide);
}
)GLSL";

bool SameLook(const LightingComponent& a, const LightingComponent& b) {
    const auto near = [](const glm::vec3& x, const glm::vec3& y) { const glm::vec3 d = glm::abs(x - y); return std::max({d.x, d.y, d.z}) < 0.05f; };
    return near(a.cloudColor, b.cloudColor) && near(a.cloudShadowColor, b.cloudShadowColor) && near(a.sunDirection, b.sunDirection) && near(a.sunColor, b.sunColor) &&
           std::abs(a.cloudCoverage - b.cloudCoverage) < 0.03f && std::abs(a.cloudBank - b.cloudBank) < 0.03f && std::abs(a.sunIntensity - b.sunIntensity) < 0.2f && a.cloudScale == b.cloudScale &&
           a.cloudAltitude == b.cloudAltitude && std::abs(a.cloudDensity - b.cloudDensity) < 0.1f;
}

} // namespace

bool CloudLayer::Init() {
    const std::string head = "#version 330 core\n" + shaderlib::Blocks() + shaderlib::Surface() + kRay;
    m_trace.Start(kVert, head + kTraceFrag, "Clouds", [](const Shader& s) {
        shaderlib::Attach(s);
        s.Set("uDepth", 0);
    });
    m_gather.Start(kVert, head + kGatherFrag, "CloudsGather", [](const Shader& s) {
        shaderlib::Attach(s);
        s.Set("uRays", 0);
        s.Set("uBefore", 1);
    });
    glGenVertexArrays(1, &m_vao);
    return true;
}

void CloudLayer::Shutdown() {
    m_trace.Destroy();
    m_gather.Destroy();
    for (RenderTarget* t : {&m_rays, &m_history[0], &m_history[1]}) t->Destroy();
    if (m_vao) glDeleteVertexArrays(1, &m_vao);
    m_vao = 0;
    m_visible = m_hasHistory = false;
}

void CloudLayer::Render(const LightingComponent& l, const glm::mat4& view, const glm::mat4& projection, int width, int height, int steps) {
    m_visible = l.cloudsEnabled && l.cloudCoverage > 0.0f && l.cloudDensity > 0.0f && l.skyboxTexture.empty() && steps > 0;
    if (!m_visible) { m_hasHistory = false; return; }
    GLint fbo = 0, viewport[4];
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &fbo);
    glGetIntegerv(GL_VIEWPORT, viewport);
    const GLuint depth = BoundDepthTexture();

    glActiveTexture(GL_TEXTURE0);
    const int w = std::max(2, (width + 1) / 2), h = std::max(2, (height + 1) / 2);
    m_rays.Resize((w + 1) / 2, (h + 1) / 2, GL_RGBA16F, GL_NEAREST);
    for (RenderTarget& t : m_history) if (t.Resize(w, h, GL_RGBA16F)) m_hasHistory = false;
    if (!SameLook(l, m_look)) m_hasHistory = false;
    if (!m_hasHistory) m_look = l;

    glm::mat4 still = projection;
    still[2][0] = still[2][1] = 0.0f;
    const glm::mat4 viewProj = still * view, inverse = glm::inverse(viewProj);
    static constexpr int kOrder[4][2] = {{0, 0}, {1, 1}, {1, 0}, {0, 1}};
    m_part = (m_part + 1) % 64;
    const int* part = kOrder[m_part % 4];
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_BLEND);
    glDisable(GL_CULL_FACE);
    glBindVertexArray(m_vao);
    const auto prepare = [&](const Shader& shader) {
        shader.Use();
        shader.Set("uUnproject", inverse);
        glUniform2i(glGetUniformLocation(shader.Id(), "uPart"), part[0], part[1]);
        shader.Set("uSize", glm::vec2(w, h));
    };

    m_rays.Bind();
    prepare(m_trace);
    m_trace.Set("uHasDepth", depth ? 1 : 0);
    m_trace.Set("uFrame", static_cast<float>(m_part));
    glBindTexture(GL_TEXTURE_2D, depth);
    glDrawArrays(GL_TRIANGLES, 0, 3);

    m_history[1 - m_front].Bind();
    prepare(m_gather);
    m_gather.Set("uLastProject", m_last);
    m_gather.Set("uHasHistory", m_hasHistory ? 1 : 0);
    glBindTexture(GL_TEXTURE_2D, m_rays.texture);
    glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, m_history[m_front].texture);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    glActiveTexture(GL_TEXTURE0);
    FrameStats().Draw(2);

    m_front = 1 - m_front;
    m_hasHistory = true;
    m_last = viewProj;
    glBindVertexArray(0);
    glEnable(GL_DEPTH_TEST);
    glBindFramebuffer(GL_FRAMEBUFFER, static_cast<GLuint>(fbo));
    glViewport(viewport[0], viewport[1], viewport[2], viewport[3]);
}

GLuint BuildCloudVolume() {
    constexpr int kSize = 128;
    Shader shader;
    GLuint volume = 0, fbo = 0, vao = 0;
    if (!shader.Compile(kVert, kVolumeFrag, "CloudVolume")) return 0;
    glActiveTexture(GL_TEXTURE0);
    glGenTextures(1, &volume);
    glBindTexture(GL_TEXTURE_3D, volume);
    glTexImage3D(GL_TEXTURE_3D, 0, GL_RGBA8, kSize, kSize, kSize, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
    for (const GLenum axis : {GL_TEXTURE_WRAP_S, GL_TEXTURE_WRAP_T, GL_TEXTURE_WRAP_R}) glTexParameteri(GL_TEXTURE_3D, axis, GL_REPEAT);
    glTexParameteri(GL_TEXTURE_3D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_3D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glGenFramebuffers(1, &fbo);
    glGenVertexArrays(1, &vao);
    glBindFramebuffer(GL_FRAMEBUFFER, fbo);
    glBindVertexArray(vao);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_BLEND);
    glDisable(GL_CULL_FACE);
    glViewport(0, 0, kSize, kSize);
    shader.Use();
    for (int z = 0; z < kSize; ++z) {
        glFramebufferTextureLayer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, volume, 0, z);
        shader.Set("uSlice", (static_cast<float>(z) + 0.5f) / kSize);
        glDrawArrays(GL_TRIANGLES, 0, 3);
    }
    glGenerateMipmap(GL_TEXTURE_3D);
    glTexParameteri(GL_TEXTURE_3D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glBindVertexArray(0);
    glDeleteFramebuffers(1, &fbo);
    glDeleteVertexArrays(1, &vao);
    glEnable(GL_DEPTH_TEST);
    return volume;
}

} // namespace velvet

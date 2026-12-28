#include "engine/render/SkyEnvironment.hpp"

#include <algorithm>
#include <filesystem>

#include <stb_image.h>

#include "engine/core/Log.hpp"
#include "engine/core/Paths.hpp"
#include "engine/project/Project.hpp"
#include "engine/render/RenderStats.hpp"
#include "engine/render/ShaderLib.hpp"
#include "engine/render/TextureFilter.hpp"

namespace velvet {

namespace {

const char* const kTriangleVert = R"GLSL(#version 330 core
out vec2 vClip;
void main() {
    vClip = vec2((gl_VertexID << 1) & 2, gl_VertexID & 2) * 2.0 - 1.0;
    gl_Position = vec4(vClip, 1.0, 1.0);
}
)GLSL";

const char* const kSkyFrag = R"GLSL(
in vec2 vClip;
layout (location = 0) out vec4 FragColor;
layout (location = 1) out uint FragEntityID;
uniform sampler2D uClouds;
uniform int uHasClouds;
void main() {
    vec4 far = uInvViewProj * vec4(vClip, 1.0, 1.0);
    vec3 dir = normalize(far.xyz / far.w - uCamPos);
    vec4 clouds = uHasClouds != 0 ? textureLod(uClouds, vClip * 0.5 + 0.5, 0.0) : vec4(0.0);
    float open = 1.0 - clouds.a;
    vec3 c = SkyColor(dir) * open + SunDisk(dir) * open * open * open * open + clouds.rgb;
    if (uUnderwaterDensity > 0.0) c = mix(c, uUnderwaterColor, 1.0 - exp(-20.0 * uUnderwaterDensity));
    FragColor = vec4(c, 1.0);
    FragEntityID = 0u;
}
)GLSL";

const char* const kFaceDirection = R"GLSL(
in vec2 vClip;
layout (location = 0) out vec4 FragColor;
uniform int uFace;
vec3 Direction() {
    vec2 p = vClip;
    vec3 d = uFace == 0 ? vec3(1.0, -p.y, -p.x) : uFace == 1 ? vec3(-1.0, -p.y, p.x) : uFace == 2 ? vec3(p.x, 1.0, p.y)
           : uFace == 3 ? vec3(p.x, -1.0, -p.y) : uFace == 4 ? vec3(p.x, -p.y, 1.0) : vec3(-p.x, -p.y, -1.0);
    return normalize(d);
}
)GLSL";

const char* const kFaceFrag = R"GLSL(
void main() { FragColor = vec4(min(SkyWithClouds(Direction()), vec3(60.0)), 1.0); }
)GLSL";

// Average of the sky over the directions a surface of this roughness reflects (GGX)
const char* const kBlurFrag = R"GLSL(
uniform samplerCube uSource;
uniform float uRoughness;
void main() {
    vec3 N = Direction();
    vec3 up = abs(N.y) < 0.99 ? vec3(0.0, 1.0, 0.0) : vec3(1.0, 0.0, 0.0);
    vec3 X = normalize(cross(up, N)), Y = cross(N, X);
    float a = max(uRoughness * uRoughness, 0.001), size = float(textureSize(uSource, 0).x);
    vec3 sum = vec3(0.0);
    float total = 0.0;
    const int kCount = 32;
    for (int i = 0; i < kCount; ++i) {
        float u = (float(i) + 0.5) / float(kCount), turn = float(i) * 2.39996323;
        float c = sqrt((1.0 - u) / (1.0 + (a * a - 1.0) * u)), s = sqrt(max(0.0, 1.0 - c * c));
        vec3 H = X * (s * cos(turn)) + Y * (s * sin(turn)) + N * c;
        vec3 L = 2.0 * dot(N, H) * H - N;
        float ndl = dot(N, L);
        if (ndl <= 0.0) continue;
        float d = c * c * (a * a - 1.0) + 1.0;
        float pdf = a * a / (PI * d * d) * 0.25;
        float level = 0.5 * log2(6.0 * size * size / (float(kCount) * pdf * 4.0 * PI) + 0.0001) + 0.5;
        sum += textureLod(uSource, L, max(level, 0.0)).rgb * ndl;
        total += ndl;
    }
    FragColor = vec4(sum / max(total, 0.001), 1.0);
}
)GLSL";

GLuint MakeCube(int size, int levels) {
    GLuint cube = 0;
    glGenTextures(1, &cube);
    glBindTexture(GL_TEXTURE_CUBE_MAP, cube);
    for (int level = 0; level < levels; ++level)
        for (int face = 0; face < 6; ++face)
            glTexImage2D(GL_TEXTURE_CUBE_MAP_POSITIVE_X + face, level, GL_RGBA16F, std::max(1, size >> level), std::max(1, size >> level), 0, GL_RGBA, GL_HALF_FLOAT, nullptr);
    glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_MAX_LEVEL, levels - 1);
    for (const GLenum axis : {GL_TEXTURE_WRAP_S, GL_TEXTURE_WRAP_T, GL_TEXTURE_WRAP_R}) glTexParameteri(GL_TEXTURE_CUBE_MAP, axis, GL_CLAMP_TO_EDGE);
    return cube;
}

// A cut to another look, not a slow change: refresh everything at once
bool LooksDifferent(const LightingComponent& a, const LightingComponent& b) {
    const auto far = [](const glm::vec3& x, const glm::vec3& y) { const glm::vec3 d = glm::abs(x - y); return std::max({d.x, d.y, d.z}) > 0.08f; };
    return far(a.skyZenithColor, b.skyZenithColor) || far(a.skyMidColor, b.skyMidColor) || far(a.skyHorizonColor, b.skyHorizonColor) ||
           far(a.groundColor, b.groundColor) || far(a.sunDirection, b.sunDirection) || a.cloudsEnabled != b.cloudsEnabled ||
           a.sunEnabled != b.sunEnabled || std::abs(a.sunIntensity - b.sunIntensity) > 0.25f || std::abs(a.cloudCoverage - b.cloudCoverage) > 0.1f ||
           a.skyboxTexture != b.skyboxTexture || std::abs(a.environmentRotation - b.environmentRotation) > 5.0f;
}

} // namespace

bool SkyEnvironment::Init() {
    const std::string head = "#version 330 core\n" + shaderlib::Blocks() + shaderlib::Surface();
    if (!m_sky.Compile(kTriangleVert, head + kSkyFrag, "Sky") ||
        !m_face.Compile(kTriangleVert, head + kFaceDirection + kFaceFrag, "SkyReflection") ||
        !m_blur.Compile(kTriangleVert, std::string("#version 330 core\nconst float PI = 3.14159265;\n") + kFaceDirection + kBlurFrag, "SkyBlur")) return false;
    shaderlib::Attach(m_sky);
    shaderlib::Attach(m_face);
    m_blur.Use();
    m_blur.Set("uSource", 0);
    glGenVertexArrays(1, &m_vao);
    glGenFramebuffers(1, &m_fbo);
    m_source = MakeCube(kSize, 8);
    for (GLuint& cube : m_cube) cube = MakeCube(kSize, kLevels);
    glEnable(GL_TEXTURE_CUBE_MAP_SEAMLESS);
    return true;
}

void SkyEnvironment::Shutdown() {
    ForgetPanorama();
    m_sky.Destroy();
    m_face.Destroy();
    m_blur.Destroy();
    if (m_vao) glDeleteVertexArrays(1, &m_vao);
    if (m_fbo) glDeleteFramebuffers(1, &m_fbo);
    for (GLuint* cube : {&m_source, &m_cube[0], &m_cube[1]}) { if (*cube) glDeleteTextures(1, cube); *cube = 0; }
    m_vao = m_fbo = 0;
    m_ready = false;
}

void SkyEnvironment::ForgetPanorama() {
    if (m_panorama) glDeleteTextures(1, &m_panorama);
    m_panorama = 0;
    m_panoramaPath.clear();
}

void SkyEnvironment::LoadPanorama(const LightingComponent& l) {
    const std::string path = l.skyboxTexture.empty() ? "" : PathToUtf8(std::filesystem::current_path()) + "/" + l.skyboxTexture;
    if (m_panoramaPath == path) return;
    ForgetPanorama();
    m_panoramaPath = path;
    if (path.empty()) return;
    std::string bytes;
    int w = 0, h = 0, channels = 0;
    const auto file = ResolveInside(std::filesystem::current_path(), l.skyboxTexture);
    stbi_uc* pixels = file && ReadFile(*file, bytes)
        ? stbi_load_from_memory(reinterpret_cast<const stbi_uc*>(bytes.data()), static_cast<int>(bytes.size()), &w, &h, &channels, 4) : nullptr;
    if (!pixels) { Logger::Warn("Could not load the sky picture: " + l.skyboxTexture); return; }
    glActiveTexture(GL_TEXTURE0);
    glGenTextures(1, &m_panorama);
    glBindTexture(GL_TEXTURE_2D, m_panorama);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_SRGB8_ALPHA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, pixels);
    glGenerateMipmap(GL_TEXTURE_2D);
    FilterSurfaceTexture(4);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    stbi_image_free(pixels);
}

void SkyEnvironment::DrawFace(int face, int level, GLuint cube, float roughness) {
    const int size = std::max(1, kSize >> level);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_CUBE_MAP_POSITIVE_X + face, cube, level);
    glViewport(0, 0, size, size);
    const Shader& shader = roughness < 0.0f ? m_face : m_blur;
    shader.Use();
    shader.Set("uFace", face);
    if (roughness >= 0.0f) shader.Set("uRoughness", roughness);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    FrameStats().Draw(1);
}

// 0-23: a quarter of one side of the sky each. 24-29: blurred copies, one side each, then show them.
void SkyEnvironment::Step(int step) {
    if (step < 24) {
        constexpr int kHalf = kSize / 2;
        glEnable(GL_SCISSOR_TEST);
        glScissor(step % 2 * kHalf, step / 2 % 2 * kHalf, kHalf, kHalf);
        DrawFace(step / 4, 0, m_source, -1.0f);
        glDisable(GL_SCISSOR_TEST);
        return;
    }
    const GLuint back = m_cube[1 - m_front];
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_CUBE_MAP, m_source);
    if (step == 24) glGenerateMipmap(GL_TEXTURE_CUBE_MAP);
    for (int level = 0; level < kLevels; ++level) {
        const float r = static_cast<float>(level) / static_cast<float>(kLevels - 1);
        DrawFace(step - 24, level, back, r * r); // Matches Reflection() in ShaderLib
    }
    if (step == kSteps - 1) m_front = 1 - m_front;
}

void SkyEnvironment::UpdateReflections(const LightingComponent& lighting) {
    GLint fbo = 0, viewport[4];
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &fbo);
    glGetIntegerv(GL_VIEWPORT, viewport);
    glBindFramebuffer(GL_FRAMEBUFFER, m_fbo);
    glBindVertexArray(m_vao);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_BLEND);
    glDisable(GL_CULL_FACE);
    if (!m_ready || LooksDifferent(lighting, m_last)) {
        for (int i = 0; i < kSteps; ++i) Step(i);
        m_step = 0;
        m_ready = true;
        m_last = lighting;
    } else {
        Step(m_step);
        if (++m_step == kSteps) { m_step = 0; m_last = lighting; }
    }
    glBindTexture(GL_TEXTURE_CUBE_MAP, 0);
    glBindVertexArray(0);
    glEnable(GL_DEPTH_TEST);
    glBindFramebuffer(GL_FRAMEBUFFER, static_cast<GLuint>(fbo));
    glViewport(viewport[0], viewport[1], viewport[2], viewport[3]);
}

void SkyEnvironment::DrawSky(GLuint clouds) {
    m_sky.Use();
    m_sky.Set("uClouds", 0);
    m_sky.Set("uHasClouds", clouds ? 1 : 0);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, clouds);
    glDepthMask(GL_FALSE);
    glDepthFunc(GL_LEQUAL);
    glBindVertexArray(m_vao);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    FrameStats().Draw(1);
    glDepthFunc(GL_LESS);
    glDepthMask(GL_TRUE);
}

} // namespace velvet

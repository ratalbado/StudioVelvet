#include "engine/render/ShaderLib.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace velvet::shaderlib {

namespace {

#include "engine/render/ShaderLibSurface.inl"

GLuint g_camera = 0, g_lighting = 0, g_lights = 0, g_destruction = 0;

glm::vec3 SunLight(const LightingComponent& l) { return Lin(KeyColor(l)); }
glm::vec3 Absorb(const glm::vec3& c) { return glm::max(c, glm::vec3(0.0f)); } // Per meter and color, not a color of light

// How far the wind has carried the clouds. Kept as a sum, so changing the speed never makes them jump.
glm::dvec2 g_cloudTravel{0.0};
double g_cloudTime = -1.0;
glm::vec3 CloudWind(const LightingComponent&) {
    const auto wrap = [](double v) { return static_cast<float>(std::fmod(v, 100000.0)); };
    return {wrap(g_cloudTravel.x), 0.0f, wrap(g_cloudTravel.y)};
}

float FogMode(const LightingComponent& l) {
    if (!l.fogEnabled || l.fogMode == "None" || l.fogMode == "Height") return 0.0f;
    return l.fogMode == "Exp" ? 2.0f : l.fogMode == "Exp2" ? 3.0f : 1.0f;
}

struct LightingBlock {
#define ROW(a, x, b, y) glm::vec3 a; float b;
#include "engine/render/LightingBlock.inc"
#undef ROW
    glm::mat4 cascades[2];
};
static_assert(sizeof(LightingBlock) % 16 == 0);

struct LightsBlock {
    LightData lamps[kMaxLights];
    glm::mat4 blockers[kMaxBlockers];
    glm::ivec4 counts;
};
static_assert(sizeof(LightData) == 96);

void Upload(GLuint& buffer, BlockBinding binding, const void* data, size_t size) {
    if (!buffer) glGenBuffers(1, &buffer);
    glBindBuffer(GL_UNIFORM_BUFFER, buffer);
    glBufferData(GL_UNIFORM_BUFFER, static_cast<GLsizeiptr>(size), data, GL_DYNAMIC_DRAW);
    glBindBufferBase(GL_UNIFORM_BUFFER, binding, buffer);
}

} // namespace

glm::vec3 Lin(const glm::vec3& c) {
    const auto one = [](float v) { return v <= 0.04045f ? v / 12.92f : std::pow((v + 0.055f) / 1.055f, 2.4f); };
    return {one(std::max(c.x, 0.0f)), one(std::max(c.y, 0.0f)), one(std::max(c.z, 0.0f))};
}

glm::vec3 KeyColor(const LightingComponent& c) {
    if (!c.kelvinEnabled) return c.sunColor;
    const float k = std::clamp(c.sunKelvin * 0.01f, 10.0f, 160.0f);
    const float r = k <= 66 ? 1.0f : 1.29294f * std::pow(k - 60, -0.133205f);
    const float g = k <= 66 ? 0.39008f * std::log(k) - 0.63184f : 1.12989f * std::pow(k - 60, -0.075515f);
    const float b = k >= 66 ? 1.0f : k <= 19 ? 0.0f : 0.543207f * std::log(k - 10) - 1.19625f;
    return c.sunColor * glm::clamp(glm::vec3(r, g, b), 0.0f, 1.0f);
}

const std::string& Blocks() {
    static const std::string text = R"GLSL(
layout(std140) uniform CameraBlock {
    mat4 uViewProj;
    mat4 uView;
    mat4 uProjection;
    mat4 uInvViewProj;
    vec3 uCamPos; float uTime;
    vec2 uResolution; float uNear; float uFar;
    mat4 uLastViewProj;
    vec4 uTemporal;
};
layout(std140) uniform LightingBlock {
)GLSL"
#define ROW(a, x, b, y) "    vec3 " #a "; float " #b ";\n"
#include "engine/render/LightingBlock.inc"
#undef ROW
    R"GLSL(    mat4 uCascadeMatrix[2];
};
struct Lamp { vec4 position; vec4 color; vec4 cone; vec4 axisX; vec4 axisY; vec4 params; };
layout(std140) uniform LightsBlock {
    Lamp  uLamps[16];
    mat4  uBlockers[12];
    ivec4 uLightCounts;
};
layout(std140) uniform DestructionBlock {
    vec4  uCraters[16];
    vec4  uCraterMeta[16];
    vec4  uWaterImpacts[16];
    vec4  uWaterMeta[16];
    ivec4 uDestrCounts;
};
float CraterRadiusAt(float ang, float baseR, float seed, float jag) {
    return baseR * (1.0 + jag * (0.55 * sin(ang * 5.0 + seed * 1.7)
                               + 0.30 * cos(ang * 9.0 - seed * 2.9)
                               + 0.15 * sin(ang * 13.0 + seed * 4.3)));
}
bool InsideCraterCutout(vec3 worldPos, float normalY) {
    if (uDestrCounts.x <= 0 || normalY < 0.35) return false;
    for (int i = 0; i < 16; ++i) {
        if (i >= uDestrCounts.x) break;
        vec4 c = uCraters[i];
        vec4 m = uCraterMeta[i];
        if (m.z <= 0.01) continue;
        if (abs(worldPos.y - c.y) > max(1.45, c.w * 0.65)) continue;
        vec2 d = worldPos.xz - c.xz;
        float r2 = dot(d, d);
        float maxR = c.w * (1.0 + m.y);
        if (r2 > maxR * maxR) continue;
        float ang = atan(d.y, d.x);
        float cr = CraterRadiusAt(ang, c.w, m.x, m.y) * m.z;
        if (r2 < cr * cr) return true;
    }
    return false;
}
float CraterRimShade(vec3 worldPos, float normalY) {
    if (uDestrCounts.x <= 0 || normalY < 0.25) return 1.0;
    float shade = 1.0;
    for (int i = 0; i < 16; ++i) {
        if (i >= uDestrCounts.x) break;
        vec4 c = uCraters[i];
        vec4 m = uCraterMeta[i];
        if (m.z <= 0.01) continue;
        if (abs(worldPos.y - c.y) > max(2.2, c.w * 0.90)) continue;
        vec2 d = worldPos.xz - c.xz;
        float maxR = c.w * (1.0 + m.y) + 1.8;
        float r2 = dot(d, d);
        if (r2 > maxR * maxR) continue;
        float ang = atan(d.y, d.x);
        float cr = CraterRadiusAt(ang, c.w, m.x, m.y) * m.z;
        float edgeDist = sqrt(r2) - cr;
        if (edgeDist > -0.15 && edgeDist < 0.45) {
            float edge = 1.0 - smoothstep(0.0, 0.45, max(edgeDist, 0.0));
            shade = min(shade, mix(1.0, 0.86, edge * m.z));
        }
    }
    return shade;
}
uniform sampler2DArrayShadow uShadowMap;
uniform sampler2DArray uShadowDepth;
uniform samplerCube uEnvCube;
uniform sampler3D uCloudNoise;
uniform sampler2D uDetail;
uniform sampler2D uWaterNoise;
uniform sampler2D uPanorama;
uniform sampler2D uAmbientOcclusion;
)GLSL";
    return text;
}

const std::string& Surface() {
    static const std::string text = kSurfaceGlsl;
    return text;
}

std::string SurfaceInVertexShader() {
    std::string text = kSurfaceGlsl;
    const std::string pixel = "gl_FragCoord";
    for (size_t at; (at = text.find(pixel)) != std::string::npos;) text.replace(at, pixel.size(), "vec4(0.5)"); // There is no pixel yet
    return "#define dFdx(x) ((x) * 0.0)\n#define dFdy(x) ((x) * 0.0)\n" + text;
}

void Attach(const Shader& shader) {
    if (!shader) return;
    const auto block = [&](const char* name, GLuint binding) {
        const GLuint index = glGetUniformBlockIndex(shader.Id(), name);
        if (index != GL_INVALID_INDEX) glUniformBlockBinding(shader.Id(), index, binding);
    };
    block("CameraBlock", kCameraBlock);
    block("LightingBlock", kLightingBlock);
    block("LightsBlock", kLightsBlock);
    block("DestructionBlock", kDestructionBlock);
    shader.Use();
    shader.Set("uShadowMap", int(kShadowMap));
    shader.Set("uShadowDepth", int(kShadowDepth));
    shader.Set("uEnvCube", int(kEnvironment));
    shader.Set("uCloudNoise", int(kCloudNoise));
    shader.Set("uDetail", int(kDetailNoise));
    shader.Set("uWaterNoise", int(kWaterNoise));
    shader.Set("uPanorama", int(kPanorama));
    shader.Set("uAmbientOcclusion", int(kAmbientOcclusion));
}

void UploadCamera(const CameraData& c) {
    static_assert(sizeof(CameraData) == 5 * 64 + 48);
    Upload(g_camera, kCameraBlock, &c, sizeof(c));
}

void AdvanceClouds(const LightingComponent& l, double seconds) {
    const double dt = g_cloudTime < 0.0 ? 0.0 : std::clamp(seconds - g_cloudTime, 0.0, 0.25);
    g_cloudTime = seconds;
    glm::vec2 wind(l.windDirection.x, l.windDirection.z);
    if (glm::dot(wind, wind) < 1e-8f) wind = {1.0f, 0.0f};
    g_cloudTravel += glm::dvec2(glm::normalize(wind)) * static_cast<double>(l.cloudSpeed) * dt;
}

void UploadLighting(const LightingComponent& l, const FrameData& f) {
    const glm::vec3 sun = glm::dot(l.sunDirection, l.sunDirection) > 1e-8f ? glm::normalize(l.sunDirection) : glm::vec3(0.0f, 1.0f, 0.0f);
    LightingBlock b;
#define ROW(a, x, c, y) b.a = x; b.c = y;
#include "engine/render/LightingBlock.inc"
#undef ROW
    b.cascades[0] = f.cascadeMatrix[0];
    b.cascades[1] = f.cascadeMatrix[1];
    Upload(g_lighting, kLightingBlock, &b, sizeof(b));
}

void UploadLights(const LightData* lights, int count, const glm::mat4* blockers, int blockerCount) {
    LightsBlock b{};
    count = std::clamp(count, 0, kMaxLights);
    blockerCount = std::clamp(blockerCount, 0, kMaxBlockers);
    std::copy_n(lights, count, b.lamps);
    std::copy_n(blockers, blockerCount, b.blockers);
    b.counts = {count, blockerCount, 0, 0};
    Upload(g_lights, kLightsBlock, &b, sizeof(b));
}

void UploadDestruction(const DestructionData& data) {
    static_assert(sizeof(DestructionData) % 16 == 0);
    Upload(g_destruction, kDestructionBlock, &data, sizeof(data));
}

void DestroyBuffers() {
    for (GLuint* b : {&g_camera, &g_lighting, &g_lights, &g_destruction}) { if (*b) glDeleteBuffers(1, b); *b = 0; }
}

} // namespace velvet::shaderlib

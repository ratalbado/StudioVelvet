#include "engine/vfx/DestructionSystem.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstring>

#include <glad/gl.h>
#include <glm/gtc/matrix_transform.hpp>

#include "engine/ecs/Components.hpp"
#include "engine/ecs/World.hpp"
#include "engine/physics/PhysicsWorld.hpp"
#include "engine/terrain/TerrainData.hpp"

namespace velvet {

namespace {

constexpr size_t kMaxCraters = shaderlib::kMaxCraters;
constexpr size_t kMaxWaterImpacts = shaderlib::kMaxWaterImpacts;
constexpr size_t kMaxTweens = 2048;
constexpr size_t kMaxRocks = 1024;
constexpr size_t kMaxPlumes = 2048;
constexpr size_t kMaxDust = 512;
constexpr float kPi = 3.14159265358979323846f;
constexpr float kTwoPi = 6.28318530717958647692f;
constexpr float kDegToRad = kPi / 180.0f;

// Must match ShaderLib.cpp CraterRadiusAt() identically.
float CraterRadiusAt(float ang, float baseR, float seed, float jag) {
    return baseR * (1.0f + jag * (0.55f * std::sin(ang * 5.0f + seed * 1.7f)
                                + 0.30f * std::cos(ang * 9.0f - seed * 2.9f)
                                + 0.15f * std::sin(ang * 13.0f + seed * 4.3f)));
}

void PackMatrix(const glm::mat4& m, glm::vec4& row0, glm::vec4& row1, glm::vec4& row2) {
    row0 = glm::vec4(m[0][0], m[1][0], m[2][0], m[3][0]);
    row1 = glm::vec4(m[0][1], m[1][1], m[2][1], m[3][1]);
    row2 = glm::vec4(m[0][2], m[1][2], m[2][2], m[3][2]);
}

void PackTransform(const glm::vec3& pos, const glm::quat& rot, const glm::vec3& scale,
                   glm::vec4& row0, glm::vec4& row1, glm::vec4& row2) {
    const glm::mat3 r = glm::mat3_cast(rot);
    const glm::vec3 c0 = r[0] * scale.x;
    const glm::vec3 c1 = r[1] * scale.y;
    const glm::vec3 c2 = r[2] * scale.z;
    row0 = glm::vec4(c0.x, c1.x, c2.x, pos.x);
    row1 = glm::vec4(c0.y, c1.y, c2.y, pos.y);
    row2 = glm::vec4(c0.z, c1.z, c2.z, pos.z);
}

glm::quat RotationFromUp(const glm::vec3& upIn) {
    const glm::vec3 up = glm::length(upIn) > 1e-4f ? glm::normalize(upIn) : glm::vec3(0.0f, 1.0f, 0.0f);
    const glm::vec3 worldUp(0.0f, 1.0f, 0.0f);
    const float d = glm::clamp(glm::dot(worldUp, up), -1.0f, 1.0f);
    if (d > 0.9999f) return glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
    if (d < -0.9999f) return glm::angleAxis(kPi, glm::vec3(1.0f, 0.0f, 0.0f));
    const glm::vec3 axis = glm::normalize(glm::cross(worldUp, up));
    return glm::angleAxis(std::acos(d), axis);
}

glm::mat4 BasisMatrix(const glm::vec3& pos, const glm::vec3& right, const glm::vec3& up, const glm::vec3& back) {
    glm::mat4 m(1.0f);
    m[0] = glm::vec4(right, 0.0f);
    m[1] = glm::vec4(up, 0.0f);
    m[2] = glm::vec4(back, 0.0f);
    m[3] = glm::vec4(pos, 1.0f);
    return m;
}

float EaseBackOut(float t) {
    constexpr float c1 = 1.70158f;
    constexpr float c3 = c1 + 1.0f;
    const float u = t - 1.0f;
    return 1.0f + c3 * u * u * u + c1 * u * u;
}

float SmoothStep01(float t) {
    t = std::clamp(t, 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

// Exact port of Knights Battlegrounds RockModule TriangleWedges(A, B, C, Thickness, Sky).
void AppendTriangleWedges(const glm::vec3& aIn, const glm::vec3& bIn, const glm::vec3& cIn,
                          float thickness, std::vector<std::pair<glm::mat4, glm::vec3>>& out) {
    glm::vec3 A = aIn, B = bIn, C = cIn;
    const glm::vec3 ab0 = B - A, ac0 = C - A, bc0 = C - B;
    const float abd = glm::dot(ab0, ab0);
    const float acd = glm::dot(ac0, ac0);
    const float bcd = glm::dot(bc0, bc0);
    if (abd > acd && abd > bcd) {
        std::swap(A, C);
    } else if (acd > bcd && acd > abd) {
        std::swap(A, B);
    }
    const glm::vec3 AB = B - A;
    const glm::vec3 AC = C - A;
    const glm::vec3 BC = C - B;
    const glm::vec3 rawRight = glm::cross(AC, AB);
    const float bcLen = glm::length(BC);
    const float rightLen = glm::length(rawRight);
    if (bcLen < 1e-4f || rightLen < 1e-5f) return;

    const glm::vec3 Right = rawRight / rightLen;
    const glm::vec3 Back = BC / bcLen;
    const glm::vec3 Up = glm::normalize(glm::cross(BC, Right));
    const float Height = std::abs(glm::dot(AB, Up));
    const float w1 = std::abs(glm::dot(AB, Back));
    const float w2 = std::abs(glm::dot(AC, Back));
    if (Height < 0.01f) return;

    if (w1 >= 0.02f) {
        out.emplace_back(BasisMatrix((A + B) * 0.5f, Right, Up, Back), glm::vec3(thickness, Height, w1));
    }
    if (w2 >= 0.02f) {
        out.emplace_back(BasisMatrix((A + C) * 0.5f, -Right, Up, -Back), glm::vec3(thickness, Height, w2));
    }
}

glm::mat4 PoseSlabMatrix(const glm::vec3& pivot, const glm::vec3& axis, float angle, float drop,
                         const glm::vec3& middle, const glm::vec3& rollAxis, float roll, float alpha) {
    glm::mat4 m = glm::translate(glm::mat4(1.0f), glm::vec3(0.0f, -drop * alpha, 0.0f));
    m = glm::translate(m, pivot);
    m = glm::rotate(m, angle * alpha, axis);
    m = glm::translate(m, -pivot);
    m = glm::translate(m, middle);
    m = glm::rotate(m, roll * alpha, rollAxis);
    m = glm::translate(m, -middle);
    return m;
}

template <typename T>
void SwapErase(std::vector<T>& v, size_t idx) {
    if (idx + 1 < v.size()) v[idx] = std::move(v.back());
    v.pop_back();
}

const char* const kShadowVert = R"GLSL(
layout (location = 0) in vec3 aPos;
layout (location = 5) in vec4 iRow0;
layout (location = 6) in vec4 iRow1;
layout (location = 7) in vec4 iRow2;
uniform mat4 uTarget;
void main() {
    vec4 v = vec4(aPos, 1.0);
    vec3 w = vec3(dot(iRow0, v), dot(iRow1, v), dot(iRow2, v));
    gl_Position = uTarget * vec4(w, 1.0);
}
)GLSL";

const char* const kShadowFrag = "void main() {}\n";

const char* const kSolidVert = R"GLSL(
layout (location = 0) in vec3 aPos;
layout (location = 1) in vec3 aNormal;
layout (location = 5) in vec4 iRow0;
layout (location = 6) in vec4 iRow1;
layout (location = 7) in vec4 iRow2;
layout (location = 8) in vec4 iColorRough;
layout (location = 9) in vec4 iParams;

out vec3 vWorldPos;
out vec3 vWorldNormal;
flat out vec4 vColorRough;
flat out vec4 vParams;

void main() {
    vec4 v = vec4(aPos, 1.0);
    vWorldPos = vec3(dot(iRow0, v), dot(iRow1, v), dot(iRow2, v));

    vec3 ax = vec3(iRow0.x, iRow1.x, iRow2.x);
    vec3 ay = vec3(iRow0.y, iRow1.y, iRow2.y);
    vec3 az = vec3(iRow0.z, iRow1.z, iRow2.z);
    vec3 sz2 = max(vec3(dot(ax, ax), dot(ay, ay), dot(az, az)), vec3(1e-6));
    vec3 nLocal = aNormal / sz2;
    vWorldNormal = normalize(ax * nLocal.x + ay * nLocal.y + az * nLocal.z);

    vColorRough = iColorRough;
    vParams = iParams;
    gl_Position = uViewProj * vec4(vWorldPos, 1.0);
}
)GLSL";

const char* const kSolidFrag = R"GLSL(
layout (location = 0) out vec4 FragColor;

in vec3 vWorldPos;
in vec3 vWorldNormal;
flat in vec4 vColorRough;
flat in vec4 vParams;

float SlabGridLine(vec2 p, float s, float t) {
    vec2 q = p / s;
    vec2 f = max(fwidth(q), vec2(0.0001));
    vec2 a = abs(fract(q - 0.5) - 0.5);
    vec2 l = 1.0 - smoothstep(vec2(t / s), vec2(t / s) + f * 1.4, a);
    return max(l.x, l.y) * (1.0 - smoothstep(0.16, 0.5, max(f.x, f.y)));
}

void main() {
    vec3 N = normalize(vWorldNormal);
    vec3 baseCol = vColorRough.rgb;
    float mode = vParams.x;
    float rough = clamp(vColorRough.a, 0.08, 1.0);
    float coat = clamp(vParams.y, 0.0, 1.0);

    vec3 albedo = baseCol;
    if (mode > 0.5 && mode < 1.5) {
        // Baseplate tactical concrete grid preserved across tilted shatter slabs & ring blocks
        if (N.y > 0.35) {
            vec3 plateCol = vec3(0.56, 0.60, 0.64);
            plateCol = mix(plateCol, vec3(0.49, 0.53, 0.57), SlabGridLine(vWorldPos.xz, 1.0, 0.015));
            plateCol = mix(plateCol, vec3(0.39, 0.43, 0.47), SlabGridLine(vWorldPos.xz, 4.0, 0.032));
            albedo = ToLinear(plateCol);
            rough = 0.46;
            coat = 0.22;
        } else {
            albedo = ToLinear(vec3(0.46, 0.50, 0.54));
            rough = 0.78;
            coat = 0.04;
        }
    } else if (mode > 1.5) {
        // Terrain grass-topped block/slab with Knights Battlegrounds brown dirt sides (91, 67, 51)
        if (N.y > 0.35) {
            albedo = baseCol;
            rough = clamp(rough, 0.75, 0.96);
            coat = 0.0;
        } else {
            albedo = ToLinear(vec3(91.0 / 255.0, 67.0 / 255.0, 51.0 / 255.0));
            rough = 0.92;
            coat = 0.0;
        }
    }

    albedo *= clamp(1.0 - vParams.z, 0.15, 1.0);

    SurfaceData s = NewSurface(albedo, N);
    s.roughness = rough;
    s.clearcoat = coat;
    s.clearcoatRoughness = 0.16;
    s.caustics = 0.0;
    MicroDetail(s, vWorldPos, 0.9, 0.10, 0.16);

    vec3 c = ShadeSurface(s, vWorldPos);
    FragColor = vec4(ApplyAtmosphere(c, vWorldPos), 1.0);
}
)GLSL";

const char* const kTransVert = R"GLSL(
layout (location = 0) in vec3 aPos;
layout (location = 1) in vec3 aNormal;
layout (location = 5) in vec4 iRow0;
layout (location = 6) in vec4 iRow1;
layout (location = 7) in vec4 iRow2;
layout (location = 8) in vec4 iColorAlpha;
layout (location = 9) in vec4 iParams;

out vec3 vWorldPos;
out vec3 vWorldNormal;
flat out vec4 vColorAlpha;
flat out vec4 vParams;

void main() {
    vec4 v = vec4(aPos, 1.0);
    vWorldPos = vec3(dot(iRow0, v), dot(iRow1, v), dot(iRow2, v));

    vec3 ax = vec3(iRow0.x, iRow1.x, iRow2.x);
    vec3 ay = vec3(iRow0.y, iRow1.y, iRow2.y);
    vec3 az = vec3(iRow0.z, iRow1.z, iRow2.z);
    vec3 sz2 = max(vec3(dot(ax, ax), dot(ay, ay), dot(az, az)), vec3(1e-6));
    vec3 nLocal = aNormal / sz2;
    vWorldNormal = normalize(ax * nLocal.x + ay * nLocal.y + az * nLocal.z);

    vColorAlpha = iColorAlpha;
    vParams = iParams;
    gl_Position = uViewProj * vec4(vWorldPos, 1.0);
}
)GLSL";

const char* const kTransFrag = R"GLSL(
layout (location = 0) out vec4 FragColor;

in vec3 vWorldPos;
in vec3 vWorldNormal;
flat in vec4 vColorAlpha;
flat in vec4 vParams;

void main() {
    vec3 N = normalize(vWorldNormal);
    vec3 V = normalize(uCamPos - vWorldPos);
    if (dot(N, V) < 0.0) N = -N;
    float ndv = clamp(dot(N, V), 0.0, 1.0);
    float fresnel = 0.04 + 0.96 * pow(1.0 - ndv, 4.0);
    float shadow = mix(1.0, SunShadow(vWorldPos, N), uShadowStrength);
    float kind = vParams.x;

    vec3 c;
    float alpha = vColorAlpha.a;

    if (kind < 0.5) {
        float ndlWrap = clamp((dot(N, uSunDir) + 0.65) / 1.65, 0.0, 1.0);
        vec3 lit = SkyLight(N, 0.4) + uSunColor * uSunIntensity * ndlWrap * shadow * 0.85;
        c = vColorAlpha.rgb * lit;
        float softEdge = smoothstep(0.0, 0.55, ndv);
        alpha *= softEdge;
    } else {
        float foamAmt = clamp(vParams.y, 0.0, 1.0);
        float wetRefl = clamp(vParams.z, 0.0, 1.0);
        vec3 waterTint = mix(vColorAlpha.rgb, vec3(0.92, 0.97, 1.0), foamAmt);
        float ndlWrap = clamp((dot(N, uSunDir) + 0.45) / 1.45, 0.0, 1.0);
        vec3 body = waterTint * (SkyLight(N, 0.25) * 0.75 + uSunColor * uSunIntensity * (0.35 + 0.65 * ndlWrap) * shadow);
        vec3 refl = Reflection(reflect(-V, N), mix(0.04, 0.35, foamAmt));
        float glint = pow(max(dot(reflect(-V, N), uSunDir), 0.0), mix(260.0, 48.0, foamAmt));
        c = mix(body, refl, fresnel * wetRefl * (1.0 - foamAmt * 0.55))
          + uSunColor * uSunIntensity * glint * shadow * (1.15 - foamAmt * 0.55);
        float edgeMask = kind > 3.5 ? smoothstep(0.0, 0.62, ndv) : smoothstep(0.0, 0.22, ndv);
        alpha *= mix(edgeMask, 1.0, foamAmt * 0.45);
    }

    if (alpha <= 0.004) discard;
    FragColor = vec4(ApplyAtmosphere(c, vWorldPos), clamp(alpha, 0.0, 1.0));
}
)GLSL";

struct VertexPN {
    float px, py, pz;
    float nx, ny, nz;
};

void BuildIcoSubdiv1(std::vector<glm::vec3>& outVerts, std::vector<uint16_t>& outIdx) {
    const float t = (1.0f + std::sqrt(5.0f)) * 0.5f;
    std::vector<glm::vec3> v = {
        glm::normalize(glm::vec3(-1,  t,  0)), glm::normalize(glm::vec3( 1,  t,  0)),
        glm::normalize(glm::vec3(-1, -t,  0)), glm::normalize(glm::vec3( 1, -t,  0)),
        glm::normalize(glm::vec3( 0, -1,  t)), glm::normalize(glm::vec3( 0,  1,  t)),
        glm::normalize(glm::vec3( 0, -1, -t)), glm::normalize(glm::vec3( 0,  1, -t)),
        glm::normalize(glm::vec3( t,  0, -1)), glm::normalize(glm::vec3( t,  0,  1)),
        glm::normalize(glm::vec3(-t,  0, -1)), glm::normalize(glm::vec3(-t,  0,  1)),
    };
    const uint16_t baseTris[20][3] = {
        {0,11,5},{0,5,1},{0,1,7},{0,7,10},{0,10,11},
        {1,5,9},{5,11,4},{11,10,2},{10,7,6},{7,1,8},
        {3,9,4},{3,4,2},{3,2,6},{3,6,8},{3,8,9},
        {4,9,5},{2,4,11},{6,2,10},{8,6,7},{9,8,1}
    };
    auto mid = [&](uint16_t a, uint16_t b) -> uint16_t {
        const glm::vec3 m = glm::normalize(v[a] + v[b]);
        for (size_t i = 0; i < v.size(); ++i) {
            if (glm::dot(v[i], m) > 0.9999f) return static_cast<uint16_t>(i);
        }
        v.push_back(m);
        return static_cast<uint16_t>(v.size() - 1);
    };
    outIdx.clear();
    outIdx.reserve(80 * 3);
    for (int i = 0; i < 20; ++i) {
        const uint16_t a = baseTris[i][0], b = baseTris[i][1], c = baseTris[i][2];
        const uint16_t ab = mid(a, b), bc = mid(b, c), ca = mid(c, a);
        outIdx.insert(outIdx.end(), {a, ab, ca, b, bc, ab, c, ca, bc, ab, bc, ca});
    }
    outVerts = std::move(v);
}

void UploadStaticMesh(unsigned& vao, unsigned& vbo, unsigned& ebo, int& indexCount,
                      const std::vector<VertexPN>& verts, const std::vector<uint16_t>& idx) {
    glGenVertexArrays(1, &vao);
    glGenBuffers(1, &vbo);
    glGenBuffers(1, &ebo);
    glBindVertexArray(vao);
    glBindBuffer(GL_ARRAY_BUFFER, vbo);
    glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(verts.size() * sizeof(VertexPN)), verts.data(), GL_STATIC_DRAW);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, ebo);
    glBufferData(GL_ELEMENT_ARRAY_BUFFER, static_cast<GLsizeiptr>(idx.size() * sizeof(uint16_t)), idx.data(), GL_STATIC_DRAW);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(VertexPN), reinterpret_cast<void*>(offsetof(VertexPN, px)));
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, sizeof(VertexPN), reinterpret_cast<void*>(offsetof(VertexPN, nx)));
    glBindVertexArray(0);
    indexCount = static_cast<int>(idx.size());
}

void BindInstanceAttribs(unsigned meshVao, unsigned instanceVbo) {
    glBindVertexArray(meshVao);
    glBindBuffer(GL_ARRAY_BUFFER, instanceVbo);
    constexpr GLsizei stride = 80;
    for (GLuint i = 0; i < 5; ++i) {
        const GLuint loc = 5 + i;
        glEnableVertexAttribArray(loc);
        glVertexAttribPointer(loc, 4, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<void*>(static_cast<size_t>(i) * 16));
        glVertexAttribDivisor(loc, 1);
    }
}

void PushTriangle(std::vector<VertexPN>& verts, std::vector<uint16_t>& idx,
                  const glm::vec3& a, const glm::vec3& b, const glm::vec3& c) {
    const glm::vec3 n = glm::normalize(glm::cross(b - a, c - a));
    const uint16_t base = static_cast<uint16_t>(verts.size());
    verts.push_back({a.x, a.y, a.z, n.x, n.y, n.z});
    verts.push_back({b.x, b.y, b.z, n.x, n.y, n.z});
    verts.push_back({c.x, c.y, c.z, n.x, n.y, n.z});
    idx.push_back(base);
    idx.push_back(static_cast<uint16_t>(base + 1));
    idx.push_back(static_cast<uint16_t>(base + 2));
}

} // namespace

DestructionManager::~DestructionManager() {
    Shutdown();
}

float DestructionManager::Rand01() {
    uint32_t x = m_rngState;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    m_rngState = x;
    return static_cast<float>(x & 0x00FFFFFFu) / static_cast<float>(0x01000000u);
}

float DestructionManager::RandRange(float lo, float hi) {
    return lo + (hi - lo) * Rand01();
}

int DestructionManager::RandInt(int lo, int hi) {
    if (hi <= lo) return lo;
    return lo + static_cast<int>(Rand01() * static_cast<float>(hi - lo + 1)) % (hi - lo + 1);
}

bool DestructionManager::Init() {
    m_craters.reserve(kMaxCraters);
    m_waterImpacts.reserve(kMaxWaterImpacts);
    m_tweens.reserve(512);
    m_rocks.reserve(256);
    m_plumes.reserve(512);
    m_dust.reserve(128);
    m_boxInstances.reserve(512);
    m_wedgeInstances.reserve(512);
    m_transInstances.reserve(512);

    if (!glGenVertexArrays) return true; // Headless test mode
    if (m_glInitialized) return true;

    const std::string blockHead = "#version 330 core\n" + shaderlib::Blocks();
    const std::string fullHead = blockHead + shaderlib::Surface();

    m_shadowShader.Start(blockHead + kShadowVert, "#version 330 core\n" + std::string(kShadowFrag),
                         "DestructionShadow", [](const Shader& s) { shaderlib::Attach(s); });
    m_solidShader.Start(blockHead + kSolidVert, fullHead + kSolidFrag,
                        "DestructionSolid", [](const Shader& s) { shaderlib::Attach(s); });
    m_transShader.Start(blockHead + kTransVert, fullHead + kTransFrag,
                        "DestructionTrans", [](const Shader& s) { shaderlib::Attach(s); });

    CreateStaticMeshes();

    glGenBuffers(1, &m_boxVbo);
    glGenBuffers(1, &m_wedgeVbo);
    glGenBuffers(1, &m_transVbo);

    m_glInitialized = true;
    return true;
}

void DestructionManager::DestroyGpuResources() {
    if (!glGenVertexArrays) {
        m_glInitialized = false;
        return;
    }
    auto destroyMesh = [](MeshGpu& m) {
        if (m.vao) glDeleteVertexArrays(1, &m.vao);
        if (m.vbo) glDeleteBuffers(1, &m.vbo);
        if (m.ebo) glDeleteBuffers(1, &m.ebo);
        m = {};
    };
    destroyMesh(m_boxMesh);
    destroyMesh(m_wedgeMesh);
    destroyMesh(m_waterMesh);

    for (unsigned* b : {&m_boxVbo, &m_wedgeVbo, &m_transVbo}) {
        if (*b) { glDeleteBuffers(1, b); *b = 0; }
    }
    m_shadowShader.Destroy();
    m_solidShader.Destroy();
    m_transShader.Destroy();
    m_glInitialized = false;
}

void DestructionManager::Shutdown() {
    DestroyGpuResources();
    Clear();
}

void DestructionManager::Clear() {
    m_craters.clear();
    m_tweens.clear();
    m_rocks.clear();
    m_waterImpacts.clear();
    m_plumes.clear();
    m_dust.clear();
    m_dashEmitters.clear();
    m_trailEmitters.clear();
    m_boxInstances.clear();
    m_wedgeInstances.clear();
    m_transInstances.clear();
    m_activeWaterInstances = 0;
    m_terrainSlabInstances = 0;
    m_secondaryRippleCooldown = 0.0f;
}

void DestructionManager::ClearWorld(const World* world) {
    if (!world || world == m_lastWorld) {
        Clear();
        m_ignoreEntities.clear();
    }
}

void DestructionManager::SetIgnoreList(const std::vector<entt::entity>& entities) {
    m_ignoreEntities = entities;
}

void DestructionManager::CreateStaticMeshes() {
    // 1. Crisp unit cube [-0.5, 0.5] (12 triangles, 6 flat outward CCW faces)
    // Used for Knights Battlegrounds ring blocks, cubes, rubble, cracks, flying debris, dash & trail rocks.
    {
        std::vector<VertexPN> verts;
        std::vector<uint16_t> idx;
        verts.reserve(36);
        idx.reserve(36);
        // +Z
        PushTriangle(verts, idx, {-0.5f,-0.5f, 0.5f}, { 0.5f,-0.5f, 0.5f}, { 0.5f, 0.5f, 0.5f});
        PushTriangle(verts, idx, { 0.5f, 0.5f, 0.5f}, {-0.5f, 0.5f, 0.5f}, {-0.5f,-0.5f, 0.5f});
        // -Z
        PushTriangle(verts, idx, { 0.5f,-0.5f,-0.5f}, {-0.5f,-0.5f,-0.5f}, {-0.5f, 0.5f,-0.5f});
        PushTriangle(verts, idx, {-0.5f, 0.5f,-0.5f}, { 0.5f, 0.5f,-0.5f}, { 0.5f,-0.5f,-0.5f});
        // +X
        PushTriangle(verts, idx, { 0.5f,-0.5f, 0.5f}, { 0.5f,-0.5f,-0.5f}, { 0.5f, 0.5f,-0.5f});
        PushTriangle(verts, idx, { 0.5f, 0.5f,-0.5f}, { 0.5f, 0.5f, 0.5f}, { 0.5f,-0.5f, 0.5f});
        // -X
        PushTriangle(verts, idx, {-0.5f,-0.5f,-0.5f}, {-0.5f,-0.5f, 0.5f}, {-0.5f, 0.5f, 0.5f});
        PushTriangle(verts, idx, {-0.5f, 0.5f, 0.5f}, {-0.5f, 0.5f,-0.5f}, {-0.5f,-0.5f,-0.5f});
        // +Y
        PushTriangle(verts, idx, {-0.5f, 0.5f, 0.5f}, { 0.5f, 0.5f, 0.5f}, { 0.5f, 0.5f,-0.5f});
        PushTriangle(verts, idx, { 0.5f, 0.5f,-0.5f}, {-0.5f, 0.5f,-0.5f}, {-0.5f, 0.5f, 0.5f});
        // -Y
        PushTriangle(verts, idx, {-0.5f,-0.5f,-0.5f}, { 0.5f,-0.5f,-0.5f}, { 0.5f,-0.5f, 0.5f});
        PushTriangle(verts, idx, { 0.5f,-0.5f, 0.5f}, {-0.5f,-0.5f, 0.5f}, {-0.5f,-0.5f,-0.5f});
        UploadStaticMesh(m_boxMesh.vao, m_boxMesh.vbo, m_boxMesh.ebo, m_boxMesh.indexCount, verts, idx);
    }

    // 2. Unit wedge [-0.5, 0.5], slope facing -Z/+Y (8 triangles, exact match to Roblox WedgePart)
    {
        std::vector<VertexPN> verts;
        std::vector<uint16_t> idx;
        verts.reserve(24);
        idx.reserve(24);
        const glm::vec3 a(-0.5f, -0.5f, -0.5f), b(0.5f, -0.5f, -0.5f);
        const glm::vec3 c(0.5f, -0.5f, 0.5f), d(-0.5f, -0.5f, 0.5f);
        const glm::vec3 e(-0.5f, 0.5f, 0.5f), f(0.5f, 0.5f, 0.5f);
        PushTriangle(verts, idx, a, b, c);
        PushTriangle(verts, idx, c, d, a);
        PushTriangle(verts, idx, d, c, f);
        PushTriangle(verts, idx, f, e, d);
        PushTriangle(verts, idx, b, a, e);
        PushTriangle(verts, idx, e, f, b);
        PushTriangle(verts, idx, c, b, f);
        PushTriangle(verts, idx, a, d, e);
        UploadStaticMesh(m_wedgeMesh.vao, m_wedgeMesh.vbo, m_wedgeMesh.ebo, m_wedgeMesh.indexCount, verts, idx);
    }

    // 3. Smooth 1-subdivision icosphere for water plumes, jets, droplets, mist & dust puffs
    {
        std::vector<glm::vec3> icoVerts;
        std::vector<uint16_t> icoIdx;
        BuildIcoSubdiv1(icoVerts, icoIdx);
        std::vector<VertexPN> verts;
        verts.reserve(icoVerts.size());
        for (const glm::vec3& n : icoVerts) {
            const glm::vec3 p = n * 0.5f;
            verts.push_back({p.x, p.y, p.z, n.x, n.y, n.z});
        }
        UploadStaticMesh(m_waterMesh.vao, m_waterMesh.vbo, m_waterMesh.ebo, m_waterMesh.indexCount, verts, icoIdx);
    }
}

DestructionManager::SurfaceSample DestructionManager::SampleSurface(
    World& world, const PhysicsWorld* physics, const glm::vec3& origin, const glm::vec3& dir) const {
    SurfaceSample out;
    const entt::entity terrainEnt = FindTerrain(world);
    TerrainSurface tSurf;
    if (terrainEnt != entt::null) {
        const auto& tc = world.Registry().get<TerrainComponent>(terrainEnt);
        out.waterEnabled = tc.waterEnabled;
        out.waterLevel = tc.waterLevel;
        if (tc.grid) {
            tSurf = TerrainSurface(tc, glm::vec3(world.GetWorldMatrix(terrainEnt)[3]));
        }
    }

    if (physics && physics->IsRunning()) {
        SpatialFilter filter;
        filter.filterType = SpatialFilterType::Exclude;
        filter.instances = m_ignoreEntities;
        filter.respectCanCollide = true;

        if (const auto hit = physics->Raycast(world, origin, dir, &filter)) {
            out.hitSolid = true;
            out.pos = hit->position;
            out.normal = glm::length(hit->normal) > 1e-4f ? glm::normalize(hit->normal) : glm::vec3(0.0f, 1.0f, 0.0f);

            const bool isTerrainHit = (terrainEnt != entt::null && hit->entity == terrainEnt);
            const auto* part = world.Registry().try_get<PartComponent>(hit->entity);
            const auto* inst = world.Registry().try_get<InstanceComponent>(hit->entity);

            if (part && part->material == "Water") {
                out.hitWater = true;
                out.hitSolid = false;
                out.waterLevel = hit->position.y;
                out.waterEnabled = true;
                return out;
            }
            if (out.waterEnabled && hit->position.y <= out.waterLevel + 0.08f) {
                out.hitWater = true;
                out.pos = {hit->position.x, out.waterLevel, hit->position.z};
                out.normal = {0.0f, 1.0f, 0.0f};
                return out;
            }

            if (isTerrainHit && tSurf) {
                out.hitTerrain = true;
                out.surfaceMode = 2.0f;
                out.roughness = 0.88f;
                out.clearcoat = 0.0f;
                const int res = tSurf.grid->Resolution();
                const int gx = std::clamp(static_cast<int>(std::lround((hit->position.x - tSurf.corner.x) / tSurf.cell)), 0, res - 1);
                const int gz = std::clamp(static_cast<int>(std::lround((hit->position.z - tSurf.corner.z) / tSurf.cell)), 0, res - 1);
                const auto& w = tSurf.grid->Weights(gx, gz);
                const float inv255 = 1.0f / 255.0f;
                const float wg = w[0] * inv255, ws = w[1] * inv255, wr = w[2] * inv255, wn = w[3] * inv255;
                const glm::vec3 srgb = wg * glm::vec3(0.33f, 0.48f, 0.16f)
                                     + ws * glm::vec3(0.76f, 0.67f, 0.50f)
                                     + wr * glm::vec3(0.46f, 0.44f, 0.42f)
                                     + wn * glm::vec3(0.90f, 0.92f, 0.95f);
                out.color = shaderlib::Lin(srgb);
                // Knights Battlegrounds MaterialList[Grass] earth brown (91, 67, 51)
                out.pitColor = shaderlib::Lin(glm::vec3(91.0f / 255.0f, 67.0f / 255.0f, 51.0f / 255.0f));
                return out;
            }

            if (part) {
                const bool baseplate = (!part->customFragPath.empty()) || (inst && inst->name == "Baseplate");
                if (baseplate) {
                    out.isBaseplate = true;
                    out.surfaceMode = 1.0f;
                    out.color = shaderlib::Lin(glm::vec3(0.56f, 0.60f, 0.64f));
                    out.pitColor = out.color;
                    out.roughness = 0.46f;
                    out.clearcoat = 0.22f;
                } else {
                    out.surfaceMode = 0.0f;
                    out.color = shaderlib::Lin(part->color);
                    out.pitColor = out.color;
                    out.roughness = part->roughness;
                    out.clearcoat = part->clearcoat;
                }
                return out;
            }
        }
    } else if (tSurf) {
        if (const auto th = tSurf.Raycast(origin, dir, glm::length(dir))) {
            out.hitSolid = true;
            out.hitTerrain = true;
            out.pos = th->position;
            out.normal = th->normal;
            out.surfaceMode = 2.0f;
            out.color = shaderlib::Lin(glm::vec3(0.33f, 0.48f, 0.16f));
            out.pitColor = shaderlib::Lin(glm::vec3(91.0f / 255.0f, 67.0f / 255.0f, 51.0f / 255.0f));
            out.roughness = 0.88f;
            out.clearcoat = 0.0f;
            if (out.waterEnabled && th->position.y <= out.waterLevel + 0.08f) {
                out.hitWater = true;
                out.pos = {th->position.x, out.waterLevel, th->position.z};
                out.normal = {0.0f, 1.0f, 0.0f};
            }
            return out;
        }
    }

    if (out.waterEnabled) {
        out.hitWater = true;
        float tx = origin.x, tz = origin.z;
        if (std::abs(dir.y) > 1e-4f) {
            const float t = (out.waterLevel - origin.y) / dir.y;
            if (t >= 0.0f) {
                tx = origin.x + dir.x * t;
                tz = origin.z + dir.z * t;
            }
        }
        out.pos = {tx, out.waterLevel, tz};
        out.normal = {0.0f, 1.0f, 0.0f};
    } else {
        out.pos = origin;
        out.normal = {0.0f, 1.0f, 0.0f};
    }
    return out;
}

void DestructionManager::SpawnRockChunk(const glm::vec3& pos, const glm::vec3& vel, const glm::vec3& scale,
                                        const glm::vec3& color, float roughness, float clearcoat,
                                        float surfaceMode, float lifetime) {
    if (m_rocks.size() >= kMaxRocks) return;
    BallisticRock r;
    r.pos = pos;
    r.vel = vel;
    r.rot = glm::normalize(glm::quat(glm::vec3(RandRange(0, kTwoPi), RandRange(0, kTwoPi), RandRange(0, kTwoPi))));
    r.angVel = glm::vec3(RandRange(-8.0f, 8.0f), RandRange(-8.0f, 8.0f), RandRange(-8.0f, 8.0f));
    r.scale = scale;
    r.color = color;
    r.roughness = roughness;
    r.clearcoat = clearcoat;
    r.surfaceMode = surfaceMode;
    r.lifetime = lifetime;
    m_rocks.push_back(r);
}

void DestructionManager::SpawnDustBurst(const glm::vec3& center, const glm::vec3& normal, float radius,
                                        const glm::vec3& tint, int count) {
    for (int i = 0; i < count && m_dust.size() < kMaxDust; ++i) {
        const float ang = RandRange(0.0f, kTwoPi);
        const float dist = radius * RandRange(0.35f, 1.05f);
        const glm::vec3 tangent(std::cos(ang), 0.0f, std::sin(ang));
        DustPuff p;
        p.pos = center + tangent * dist + normal * RandRange(0.08f, 0.42f);
        p.vel = tangent * RandRange(1.2f, 4.0f) + normal * RandRange(1.0f, 3.2f);
        p.color = tint * RandRange(0.88f, 1.12f);
        p.startRadius = radius * RandRange(0.18f, 0.34f);
        p.endRadius = radius * RandRange(0.62f, 1.05f);
        p.alpha = RandRange(0.28f, 0.48f);
        p.lifetime = RandRange(0.65f, 1.15f);
        m_dust.push_back(p);
    }
}

void DestructionManager::SpawnWaterJet(const glm::vec3& center, float radius, float intensity) {
    const float sc = std::clamp(intensity, 0.35f, 2.5f);
    const int jetCount = std::clamp(static_cast<int>(10 + sc * 12), 8, 36);
    const glm::vec3 deepAqua = shaderlib::Lin(glm::vec3(0.45f, 0.80f, 0.96f));
    const glm::vec3 foamWhite = shaderlib::Lin(glm::vec3(0.92f, 0.97f, 1.0f));

    for (int i = 0; i < jetCount && m_plumes.size() < kMaxPlumes; ++i) {
        const float t = static_cast<float>(i) / static_cast<float>(std::max(1, jetCount - 1));
        const float ang = RandRange(0.0f, kTwoPi);
        const float spread = radius * (0.04f + 0.14f * (1.0f - t));
        WaterPlume p;
        p.pos = center + glm::vec3(std::cos(ang) * spread, 0.08f + t * radius * 0.42f, std::sin(ang) * spread);
        p.vel = glm::vec3(std::cos(ang) * RandRange(0.15f, 1.3f) * sc,
                          RandRange(5.5f, 10.5f) * sc * (0.65f + 0.55f * (1.0f - t)),
                          std::sin(ang) * RandRange(0.15f, 1.3f) * sc);
        const float r = radius * (0.14f + 0.12f * (1.0f - t)) * RandRange(0.8f, 1.25f);
        p.baseScale = glm::vec3(r, r * RandRange(1.8f, 2.9f), r);
        p.color = glm::mix(deepAqua, foamWhite, 0.35f + 0.55f * t);
        p.alpha = RandRange(0.72f, 0.94f);
        p.foamAmt = 0.45f + 0.45f * t;
        p.wetReflect = 0.78f;
        p.gravityScale = 0.95f;
        p.drag = 0.25f;
        p.lifetime = RandRange(0.55f, 0.98f);
        p.kind = 2.0f;
        p.stretchByVel = true;
        p.canRipple = (i % 4 == 0);
        m_plumes.push_back(p);
    }

    for (int i = 0; i < 8 && m_plumes.size() < kMaxPlumes; ++i) {
        const float ang = RandRange(0.0f, kTwoPi);
        WaterPlume m;
        m.pos = center + glm::vec3(std::cos(ang) * radius * 0.18f, radius * 0.45f, std::sin(ang) * radius * 0.18f);
        m.vel = glm::vec3(std::cos(ang) * RandRange(0.6f, 2.4f), RandRange(3.2f, 6.2f) * sc, std::sin(ang) * RandRange(0.6f, 2.4f));
        const float r = radius * RandRange(0.28f, 0.48f);
        m.baseScale = glm::vec3(r);
        m.color = foamWhite;
        m.alpha = RandRange(0.28f, 0.48f);
        m.foamAmt = 0.92f;
        m.wetReflect = 0.25f;
        m.gravityScale = 0.12f;
        m.drag = 1.4f;
        m.lifetime = RandRange(0.65f, 1.15f);
        m.kind = 4.0f;
        m_plumes.push_back(m);
    }
}

void DestructionManager::SpawnSplashBurst(const glm::vec3& center, float radius, float intensity,
                                          bool spawnDroplets, bool withMist) {
    const float sc = std::clamp(intensity, 0.2f, 2.5f);
    const glm::vec3 deepAqua = shaderlib::Lin(glm::vec3(0.28f, 0.72f, 0.94f));
    const glm::vec3 brightAqua = shaderlib::Lin(glm::vec3(0.66f, 0.90f, 0.99f));
    const glm::vec3 foamWhite = shaderlib::Lin(glm::vec3(0.94f, 0.98f, 1.0f));

    const int crownCount = std::clamp(static_cast<int>(10 + sc * 12), 6, 28);
    for (int i = 0; i < crownCount && m_plumes.size() < kMaxPlumes; ++i) {
        const float ang = (kTwoPi * static_cast<float>(i) / static_cast<float>(crownCount)) + RandRange(-0.14f, 0.14f);
        const float rr = radius * RandRange(0.24f, 0.48f);
        const glm::vec3 dir(std::cos(ang), 0.0f, std::sin(ang));
        WaterPlume p;
        p.pos = center + dir * rr + glm::vec3(0.0f, 0.08f, 0.0f);
        p.vel = dir * RandRange(2.0f, 5.2f) * sc + glm::vec3(0.0f, RandRange(4.0f, 8.6f) * sc, 0.0f);
        const float w = radius * RandRange(0.16f, 0.30f);
        p.baseScale = glm::vec3(w, w * RandRange(1.7f, 2.8f), w);
        p.color = glm::mix(deepAqua, brightAqua, Rand01());
        p.alpha = RandRange(0.68f, 0.90f);
        p.foamAmt = RandRange(0.32f, 0.72f);
        p.wetReflect = 0.88f;
        p.gravityScale = 1.0f;
        p.drag = 0.32f;
        p.lifetime = RandRange(0.42f, 0.82f);
        p.kind = 1.0f;
        p.stretchByVel = true;
        m_plumes.push_back(p);
    }

    if (spawnDroplets) {
        const int dropCount = std::clamp(static_cast<int>(14 + sc * 22), 6, 56);
        for (int i = 0; i < dropCount && m_plumes.size() < kMaxPlumes; ++i) {
            const float ang = RandRange(0.0f, kTwoPi);
            const glm::vec3 dir(std::cos(ang), 0.0f, std::sin(ang));
            WaterPlume d;
            d.pos = center + dir * (radius * RandRange(0.10f, 0.55f)) + glm::vec3(0.0f, RandRange(0.10f, 0.38f), 0.0f);
            d.vel = dir * RandRange(2.2f, 8.8f) * sc + glm::vec3(0.0f, RandRange(4.8f, 11.8f) * sc, 0.0f);
            const float sz = std::clamp(radius * RandRange(0.055f, 0.12f), 0.07f, 0.38f);
            d.baseScale = glm::vec3(sz, sz * 1.9f, sz);
            d.color = glm::mix(brightAqua, foamWhite, RandRange(0.2f, 0.9f));
            d.alpha = RandRange(0.78f, 0.96f);
            d.foamAmt = RandRange(0.45f, 0.88f);
            d.wetReflect = 0.95f;
            d.gravityScale = 1.0f;
            d.drag = 0.16f;
            d.lifetime = RandRange(0.55f, 1.35f);
            d.kind = 3.0f;
            d.stretchByVel = true;
            d.canRipple = (i % 5 == 0);
            m_plumes.push_back(d);
        }
    }

    if (withMist) {
        const int mistCount = std::clamp(static_cast<int>(6 + sc * 6), 4, 18);
        for (int i = 0; i < mistCount && m_plumes.size() < kMaxPlumes; ++i) {
            const float ang = RandRange(0.0f, kTwoPi);
            const glm::vec3 dir(std::cos(ang), 0.0f, std::sin(ang));
            WaterPlume m;
            m.pos = center + dir * (radius * RandRange(0.15f, 0.65f)) + glm::vec3(0.0f, RandRange(0.12f, 0.50f), 0.0f);
            m.vel = dir * RandRange(1.2f, 3.6f) * sc + glm::vec3(0.0f, RandRange(1.6f, 4.2f) * sc, 0.0f);
            const float r = radius * RandRange(0.26f, 0.55f);
            m.baseScale = glm::vec3(r);
            m.color = foamWhite;
            m.alpha = RandRange(0.22f, 0.42f);
            m.foamAmt = 0.95f;
            m.wetReflect = 0.22f;
            m.gravityScale = 0.08f;
            m.drag = 1.65f;
            m.lifetime = RandRange(0.65f, 1.25f);
            m.kind = 4.0f;
            m_plumes.push_back(m);
        }
    }
}

void DestructionManager::CreateWaterSplash(World& world, const WaterSplashConfig& cfg) {
    m_lastWorld = &world;
    float level = cfg.waterLevel;
    if (!cfg.hasWaterLevel) {
        const entt::entity terrainEnt = FindTerrain(world);
        if (terrainEnt != entt::null) {
            const auto& tc = world.Registry().get<TerrainComponent>(terrainEnt);
            level = tc.waterEnabled ? tc.waterLevel : cfg.position.y;
        } else {
            level = cfg.position.y;
        }
    }

    const glm::vec3 center(cfg.position.x, level, cfg.position.z);
    if (m_waterImpacts.size() >= kMaxWaterImpacts) {
        size_t oldest = 0;
        for (size_t i = 1; i < m_waterImpacts.size(); ++i) {
            if (m_waterImpacts[i].age > m_waterImpacts[oldest].age) oldest = i;
        }
        SwapErase(m_waterImpacts, oldest);
    }

    ActiveWaterImpact wi;
    wi.center = center;
    wi.radius = std::max(0.55f, cfg.radius);
    wi.strength = std::clamp(cfg.intensity, 0.15f, 2.5f);
    wi.speed = 7.2f + std::min(wi.radius, 6.0f) * 1.15f;
    wi.seed = RandRange(0.0f, 100.0f);
    wi.lifetime = std::clamp(2.8f + wi.strength * 1.2f, 2.5f, 4.8f);
    wi.spawnJet = cfg.spawnJet;
    wi.jetSpawned = !cfg.spawnJet;
    m_waterImpacts.push_back(wi);

    SpawnSplashBurst(center, wi.radius, wi.strength, cfg.spawnDroplets, cfg.intensity >= 0.45f);
}

// Exact Knights Battlegrounds RockModule raised rectangular rock ring around crater perimeter.
void DestructionManager::SpawnRaisedRockRing(const SurfaceSample& surf, float sizeScale, float holdDelay) {
    const int amount = RandInt(8, 10);
    const float avgRadius = RandRange(2.0f, 2.3f) * sizeScale;
    const glm::quat align = RotationFromUp(surf.normal);
    const glm::quat spin = align * glm::angleAxis(RandRange(0.0f, kTwoPi), glm::vec3(0.0f, 1.0f, 0.0f));
    const float rockMode = surf.isBaseplate ? 1.0f : (surf.hitTerrain ? 2.0f : 0.0f);

    for (int i = 0; i < amount && m_tweens.size() < kMaxTweens; ++i) {
        const float angle = (kTwoPi * static_cast<float>(i + 1) / static_cast<float>(amount));
        const glm::vec3 localOffset(std::sin(angle) * avgRadius, 0.0f, std::cos(angle) * avgRadius);
        const glm::quat yawRot = spin * glm::angleAxis(angle, glm::vec3(0.0f, 1.0f, 0.0f));
        const glm::vec3 rockFwd = yawRot * glm::vec3(0.0f, 0.0f, -1.0f);
        const glm::vec3 posBase = surf.pos + (spin * localOffset) + rockFwd * RandRange(-0.15f, 0.15f);

        const float sx = RandRange(0.65f, 1.50f) * sizeScale * RandRange(0.7f, 1.3f);
        const float sy = RandRange(0.60f, 0.85f) * sizeScale * RandRange(0.5f, 1.8f);
        const float sz = RandRange(0.65f, 1.80f) * sizeScale * RandRange(0.7f, 1.3f);

        // Tilted outward -6..-42 degrees around local X, embedded cleanly into ground
        const glm::quat targetRot = yawRot * glm::angleAxis(-RandRange(6.0f, 42.0f) * kDegToRad, glm::vec3(1.0f, 0.0f, 0.0f));
        const glm::vec3 targetPos = posBase + (targetRot * glm::vec3(0.0f, -(sy / 3.0f + sz / 3.0f) / 3.0f, 0.0f));

        TweenPiece tp;
        tp.pos = targetPos;
        tp.rot = targetRot;
        tp.startOffset = targetRot * glm::vec3(0.0f, -1.1f * sizeScale, -0.5f * sizeScale);
        tp.startRotOffset = glm::normalize(glm::quat(glm::vec3(
            RandRange(-11.0f, 11.0f) * kDegToRad,
            RandRange(-11.0f, 11.0f) * kDegToRad,
            RandRange(-11.0f, 11.0f) * kDegToRad)));
        tp.startScale = glm::vec3(sx, sy, sz);
        tp.targetScale = glm::vec3(sx, sy, sz);
        tp.endPosOffset = surf.normal * (-2.6f * sizeScale);
        tp.endScaleFactor = glm::vec3(1.0f / 1.5f);
        tp.color = surf.color;
        tp.roughness = surf.roughness;
        tp.clearcoat = surf.clearcoat;
        tp.surfaceMode = rockMode;
        tp.riseTime = RandRange(0.20f, 0.30f);
        tp.holdTime = std::max(0.25f, holdDelay);
        tp.fadeTime = 1.4f;
        tp.ease = PieceEase::QuadOut;
        m_tweens.push_back(tp);
    }
}

// Exact Knights Battlegrounds blocky flying debris chunks (flyCount1 medium + flyCount2 small).
void DestructionManager::SpawnFlyingDebris(const SurfaceSample& surf, float sizeScale) {
    const glm::quat align = RotationFromUp(surf.normal);
    const int flyCount1 = RandInt(3, 5);
    const int flyCount2 = RandInt(4, 7);
    const float mode = surf.isBaseplate ? 0.0f : (surf.hitTerrain ? 2.0f : 0.0f);

    for (int i = 0; i < flyCount1; ++i) {
        const float s = RandRange(0.28f, 0.68f) * sizeScale;
        const glm::vec3 scale(s * RandRange(0.7f, 1.4f), s * RandRange(0.5f, 1.6f), s * RandRange(0.7f, 1.4f));
        const glm::vec3 localVel(RandRange(-7.5f, 7.5f), RandRange(4.8f, 11.8f), RandRange(-7.5f, 7.5f));
        SpawnRockChunk(surf.pos + surf.normal * 0.35f, align * localVel, scale,
                       surf.color, surf.roughness, surf.clearcoat, mode, RandRange(2.4f, 3.6f));
    }
    for (int i = 0; i < flyCount2; ++i) {
        const float s = RandRange(0.16f, 0.28f) * sizeScale;
        const glm::vec3 scale(s * RandRange(0.6f, 1.5f), s * RandRange(0.6f, 1.5f), s * RandRange(0.6f, 1.5f));
        const glm::vec3 localVel(RandRange(-8.5f, 8.5f), RandRange(4.2f, 11.0f), RandRange(-8.5f, 8.5f));
        SpawnRockChunk(surf.pos + surf.normal * 0.25f, align * localVel, scale,
                       surf.color, surf.roughness, surf.clearcoat, mode, RandRange(2.2f, 3.4f));
    }
}

// Exact Knights Battlegrounds RockModule createShatterCrater geometry & animation.
void DestructionManager::SpawnShatterAt(World& world, const SurfaceSample& surf, const ShatterConfig& cfg) {
    if (m_craters.size() >= kMaxCraters) {
        size_t oldest = 0;
        for (size_t i = 1; i < m_craters.size(); ++i) {
            if (m_craters[i].age > m_craters[oldest].age) oldest = i;
        }
        SwapErase(m_craters, oldest);
    }

    const float radius = std::max(0.85f, cfg.radius);
    const float thickness = std::clamp(0.14f * (radius / 2.6f), 0.10f, 0.26f);
    const float bedDepth = std::max(0.45f, cfg.depth);
    const float jag = std::clamp(cfg.jag, 0.04f, 0.30f);
    const float seed = RandRange(0.0f, 100.0f);
    const glm::vec3 normal = glm::length(surf.normal) > 1e-4f ? glm::normalize(surf.normal) : glm::vec3(0.0f, 1.0f, 0.0f);
    const glm::quat align = RotationFromUp(normal);
    const glm::mat4 frame = glm::translate(glm::mat4(1.0f), surf.pos) * glm::mat4_cast(align);
    const glm::vec3 down(0.0f, -thickness * 0.5f, 0.0f);
    const glm::vec3 sky(0.0f, 1.0f, 0.0f);

    ActiveCrater c;
    c.center = surf.pos;
    c.normal = normal;
    c.craterFrame = frame;
    c.surfaceColor = surf.color;
    c.bedColor = surf.pitColor * (1.0f - 0.22f); // BottomShade = 0.22
    c.radius = radius;
    c.depth = bedDepth;
    c.jag = jag;
    c.seed = seed;
    c.surfaceMode = surf.surfaceMode;
    c.roughness = surf.roughness;
    c.clearcoat = surf.clearcoat;
    c.caveIn = std::max(0.05f, cfg.caveIn);
    c.hold = std::max(0.10f, cfg.hold);
    c.closeDuration = std::max(0.08f, cfg.closeDuration);
    c.fade = 1.0f;
    c.slabAlpha = 0.0f;

    // 14 jagged outline points matching ShaderLib CraterRadiusAt() identically (1.02x tucks cleanly under rim)
    constexpr int kPoints = 14;
    std::array<float, kPoints> angles{};
    std::array<float, kPoints> dists{};
    std::array<glm::vec3, kPoints> outline{};
    float farthest = radius;
    for (int i = 0; i < kPoints; ++i) {
        const float ang = kTwoPi * static_cast<float>(i) / static_cast<float>(kPoints);
        const float d = CraterRadiusAt(ang, radius, seed, jag) * 1.02f;
        angles[i] = ang;
        dists[i] = d;
        outline[i] = glm::vec3(std::cos(ang) * d, 0.0f, std::sin(ang) * d);
        farthest = std::max(farthest, d);
    }

    // Conical darkened pit bed (14 segments -> 28 wedges)
    {
        std::vector<std::pair<glm::mat4, glm::vec3>> bedTris;
        bedTris.reserve(kPoints * 2);
        const glm::vec3 bedCenter(0.0f, -bedDepth, 0.0f);
        const float rimDrop = -std::min(0.22f, bedDepth * 0.22f);
        for (int i = 0; i < kPoints; ++i) {
            const int next = (i + 1) % kPoints;
            const glm::vec3 u0(std::cos(angles[i]) * dists[i] * 1.08f, rimDrop, std::sin(angles[i]) * dists[i] * 1.08f);
            const glm::vec3 u1(std::cos(angles[next]) * dists[next] * 1.08f, rimDrop, std::sin(angles[next]) * dists[next] * 1.08f);
            AppendTriangleWedges(bedCenter, u0, u1, thickness, bedTris);
        }
        c.bedWedges.reserve(bedTris.size());
        for (const auto& [m, sz] : bedTris) c.bedWedges.push_back({m, sz});
    }

    // Helper to build a HingedSlab matching Knights Battlegrounds AddSlab(...)
    const float cornerRise = 0.16f * (radius / 2.6f);
    const float maxRoll = 6.0f * kDegToRad;
    auto addSlab = [&](const std::vector<std::array<glm::vec3, 3>>& tris,
                       const glm::vec3& hinge0, const glm::vec3& hinge1,
                       float tiltDeg, float drop) -> float {
        const glm::vec3 pivot = (hinge0 + hinge1) * 0.5f;
        glm::vec3 outDir(pivot.x, 0.0f, pivot.z);
        outDir = glm::length(outDir) > 1e-3f ? glm::normalize(outDir) : glm::vec3(1.0f, 0.0f, 0.0f);
        glm::vec3 axis = hinge1 - hinge0;
        axis = glm::length(axis) > 1e-3f ? glm::normalize(axis) : glm::normalize(glm::cross(outDir, sky));
        if (glm::dot(axis, glm::cross(outDir, sky)) < 0.0f) axis = -axis;
        glm::vec3 across = outDir - axis * glm::dot(axis, outDir);
        const glm::vec3 outward = glm::length(across) > 1e-3f ? glm::normalize(across) : outDir;

        glm::vec3 sum(0.0f);
        int cornerCount = 0;
        float beyond = 0.0f, inward = 0.0f;
        for (const auto& tri : tris) {
            for (const glm::vec3& p : tri) {
                sum += p;
                ++cornerCount;
                const float along = glm::dot(p - pivot, outward);
                beyond = std::max(beyond, along);
                inward = std::max(inward, -along);
            }
        }
        if (cornerCount == 0) return 0.0f;

        float angle = tiltDeg * kDegToRad;
        if (beyond > 0.05f) {
            angle = std::min(angle, std::asin(std::clamp((cornerRise + drop) / beyond, 0.0f, 1.0f)));
        }

        HingedSlab slab;
        slab.pivot = pivot;
        slab.axis = axis;
        slab.angle = angle;
        slab.drop = drop;
        slab.middle = sum / static_cast<float>(cornerCount);
        slab.rollAxis = outDir;
        slab.roll = RandRange(-maxRoll, maxRoll);

        std::vector<std::pair<glm::mat4, glm::vec3>> wedgeList;
        wedgeList.reserve(tris.size() * 2);
        for (const auto& tri : tris) {
            AppendTriangleWedges(tri[0] + down, tri[1] + down, tri[2] + down, thickness, wedgeList);
        }
        slab.wedges.reserve(wedgeList.size());
        for (const auto& [m, sz] : wedgeList) slab.wedges.push_back({m, sz});
        c.slabs.push_back(std::move(slab));
        return drop + inward * std::sin(angle);
    };

    // Partition 14 outline points into Sections = 1..3 groups for outer hinged slabs
    std::vector<std::vector<int>> groups;
    const int startAt = RandInt(0, kPoints - 1);
    int covered = 0;
    while (covered < kPoints) {
        const int take = std::clamp(RandInt(1, 3), 1, kPoints - covered);
        std::vector<int> grp;
        grp.reserve(static_cast<size_t>(take + 1));
        for (int s = 0; s <= take; ++s) {
            grp.push_back((startAt + covered + s) % kPoints);
        }
        groups.push_back(std::move(grp));
        covered += take;
    }

    std::array<glm::vec3, kPoints> innerPoint{};
    for (const auto& grp : groups) {
        const int at = grp.front();
        const float ang = angles[at] + RandRange(-0.1f, 0.1f);
        const float d = dists[at] * RandRange(0.38f, 0.55f);
        innerPoint[at] = glm::vec3(std::cos(ang) * d, 0.0f, std::sin(ang) * d);
    }

    float sinkSum = 0.0f;
    int sinkCount = 0;
    for (const auto& grp : groups) {
        const int head = grp.front();
        const int tail = grp.back();
        const glm::vec3 innerHead = innerPoint[head];
        const glm::vec3 innerTail = innerPoint[tail];
        std::vector<std::array<glm::vec3, 3>> tris;
        for (size_t s = 0; s + 1 < grp.size(); ++s) {
            tris.push_back({innerHead, outline[grp[s]], outline[grp[s + 1]]});
        }
        tris.push_back({innerHead, outline[tail], innerTail});
        sinkSum += addSlab(tris, outline[head], outline[tail], RandRange(8.0f, 34.0f), 0.0f);
        ++sinkCount;
    }

    // Inner hinged slabs around off-center bottom point
    std::vector<glm::vec3> ring;
    ring.reserve(groups.size());
    for (const auto& grp : groups) ring.push_back(innerPoint[grp.front()]);
    const int ringSize = static_cast<int>(ring.size());
    const float avgSink = sinkCount > 0 ? sinkSum / static_cast<float>(sinkCount) : 0.25f;
    if (ringSize >= 3) {
        const glm::vec3 bottom(RandRange(-0.22f, 0.22f), 0.0f, RandRange(-0.22f, 0.22f));
        const int minSlabs = (ringSize + 1) / 2;
        const int count = std::clamp(RandInt(3, 4), minSlabs, ringSize);
        const int offset = RandInt(0, ringSize - 1);
        int taken = 0;
        for (int i = 0; i < count; ++i) {
            const int left = count - 1 - i;
            int take = (left == 0)
                ? (ringSize - taken)
                : static_cast<int>(std::lround(static_cast<float>(ringSize - taken) / static_cast<float>(left + 1) + RandRange(-0.5f, 0.5f)));
            take = std::clamp(take, 1, std::min(2, ringSize - taken - left));
            std::vector<std::array<glm::vec3, 3>> tris;
            const glm::vec3 head = ring[(offset + taken) % ringSize];
            glm::vec3 tail = head;
            for (int s = 0; s < take; ++s) {
                const glm::vec3 a = ring[(offset + taken + s) % ringSize];
                const glm::vec3 b = ring[(offset + taken + s + 1) % ringSize];
                tris.push_back({bottom, a, b});
                tail = b;
            }
            const float drop = RandRange(0.14f, 0.32f) * (radius / 2.6f) + avgSink * 0.5f;
            addSlab(tris, head, tail, RandRange(22.0f, 42.0f), drop);
            taken += take;
        }
    }

    m_craters.push_back(std::move(c));

    const float scaleRatio = radius / 2.6f;

    // 5 crisp dark radial cracks growing smoothly outward from outline vertices
    const glm::vec3 crackColor = surf.color * (1.0f - 0.45f); // CrackShade = 0.45
    const int crackCount = std::min(5, kPoints);
    std::array<int, kPoints> order{};
    for (int i = 0; i < kPoints; ++i) order[i] = i;
    for (int i = kPoints - 1; i > 0; --i) std::swap(order[i], order[RandInt(0, i)]);
    for (int i = 0; i < crackCount && m_tweens.size() < kMaxTweens; ++i) {
        const int at = order[i];
        const float ang = angles[at] + RandRange(-0.3f, 0.3f);
        const glm::vec3 dir(std::cos(ang), 0.0f, std::sin(ang));
        const float len = RandRange(0.55f, 1.35f) * scaleRatio;
        const float width = RandRange(0.05f, 0.075f) * std::max(0.75f, scaleRatio);
        const glm::vec3 from = outline[at] + glm::vec3(0.0f, 0.015f, 0.0f);
        const glm::vec3 midPos = from + dir * (len * 0.5f);

        TweenPiece tp;
        tp.pos = surf.pos + (align * midPos);
        tp.startOffset = surf.pos + (align * from) - tp.pos;
        tp.rot = align * glm::angleAxis(-ang + kPi * 0.5f, glm::vec3(0.0f, 1.0f, 0.0f));
        tp.startScale = glm::vec3(width, 0.025f, 0.05f);
        tp.targetScale = glm::vec3(width, 0.025f, len);
        tp.endPosOffset = -normal * 0.06f;
        tp.endScaleFactor = glm::vec3(0.95f, 0.3f, 0.95f);
        tp.color = crackColor;
        tp.roughness = 0.85f;
        tp.clearcoat = 0.0f;
        tp.surfaceMode = 0.0f;
        tp.riseTime = 0.18f;
        tp.holdTime = std::max(0.15f, cfg.hold + RandRange(0.0f, std::min(0.45f, cfg.closeDuration * 0.5f)));
        tp.fadeTime = RandRange(0.50f, 0.80f);
        tp.ease = PieceEase::CrackGrow;
        m_tweens.push_back(tp);
    }

    // Crisp BackOut-popping cubes & rubble (8 exterior, 3 interior, 8 rubble)
    if (cfg.spawnDebris) {
        const glm::vec3 homeWorld = surf.pos - normal * 0.25f;
        auto addCube = [&](const glm::vec3& localAt, float edge, bool isInterior) {
            if (m_tweens.size() >= kMaxTweens) return;
            const glm::quat localRot = glm::normalize(glm::quat(glm::vec3(
                RandRange(-25.0f, 25.0f) * kDegToRad,
                RandRange(0.0f, kTwoPi),
                RandRange(-25.0f, 25.0f) * kDegToRad)));
            const glm::vec3 worldPos = surf.pos + (align * localAt);
            const float fadeDur = isInterior ? RandRange(0.32f, 0.58f) : RandRange(0.42f, 0.78f);
            float hold = isInterior
                ? std::min(cfg.hold * RandRange(0.28f, 0.86f), std::max(0.20f, cfg.hold + cfg.closeDuration * 0.40f - fadeDur))
                : std::max(0.20f, cfg.hold * RandRange(0.35f, 1.05f) + RandRange(-0.15f, 0.35f));

            TweenPiece tp;
            tp.pos = worldPos;
            tp.rot = align * localRot;
            tp.startScale = glm::vec3(edge * 0.05f);
            tp.targetScale = glm::vec3(edge);
            tp.endScaleFactor = glm::vec3(0.05f);
            tp.endPosOffset = (isInterior ? glm::vec3(0.0f) : (homeWorld - worldPos) * 0.35f)
                            - normal * std::min(edge * 0.35f, 0.35f);
            tp.color = surf.color;
            tp.roughness = surf.roughness;
            tp.clearcoat = surf.clearcoat;
            tp.surfaceMode = surf.isBaseplate ? 1.0f : (surf.hitTerrain ? 2.0f : 0.0f);
            tp.riseTime = 0.12f; // SnapInfo BackOut
            tp.holdTime = std::max(0.15f, hold);
            tp.fadeTime = fadeDur;
            tp.ease = PieceEase::BackOut;
            m_tweens.push_back(tp);
        };

        for (int i = 0; i < 8; ++i) {
            const float ang = RandRange(0.0f, kTwoPi);
            const float edge = RandRange(0.28f, 0.56f) * scaleRatio;
            const float d = farthest + RandRange(0.25f, 2.2f) * scaleRatio;
            addCube(glm::vec3(std::cos(ang) * d, edge * 0.4f, std::sin(ang) * d), edge, false);
        }
        for (int i = 0; i < 3; ++i) {
            const float ang = RandRange(0.0f, kTwoPi);
            const float edge = RandRange(0.24f, 0.44f) * scaleRatio;
            const float d = radius * RandRange(0.25f, 0.60f);
            addCube(glm::vec3(std::cos(ang) * d, -avgSink * 0.7f + edge * 0.3f, std::sin(ang) * d), edge, true);
        }
        for (int i = 0; i < 8; ++i) {
            const float ang = RandRange(0.0f, kTwoPi);
            const float edge = RandRange(0.16f, 0.36f) * scaleRatio;
            const float d = radius * RandRange(0.0f, 0.40f);
            const float bedH = -bedDepth + (bedDepth - 0.22f) * std::min(d / (radius * 1.08f), 1.0f);
            addCube(glm::vec3(std::cos(ang) * d, bedH + edge * 0.3f, std::sin(ang) * d), edge, true);
        }
    }

    // Subtle ground-colored impact dust puffs
    const glm::vec3 dustTint = surf.hitTerrain
        ? shaderlib::Lin(glm::vec3(0.46f, 0.42f, 0.32f))
        : shaderlib::Lin(glm::vec3(0.70f, 0.72f, 0.75f));
    SpawnDustBurst(surf.pos, normal, radius, dustTint, std::clamp(static_cast<int>(5 + radius * 1.8f), 4, 12));

    // Shoreline ripple when crater blasts near water
    if (surf.waterEnabled && std::abs(surf.pos.y - surf.waterLevel) < 1.6f) {
        WaterSplashConfig sc;
        sc.position = {surf.pos.x, surf.waterLevel, surf.pos.z};
        sc.radius = radius * 0.95f;
        sc.intensity = 0.55f;
        sc.waterLevel = surf.waterLevel;
        sc.hasWaterLevel = true;
        sc.spawnJet = false;
        sc.spawnDroplets = true;
        CreateWaterSplash(world, sc);
    }
}

void DestructionManager::CreateCrater(World& world, const PhysicsWorld* physics, const CraterConfig& cfg) {
    m_lastWorld = &world;
    const SurfaceSample surf = SampleSurface(world, physics, cfg.start, cfg.end);
    const float sz = std::max(0.25f, cfg.size);
    const float radius = cfg.radiusOverride > 0.0f ? cfg.radiusOverride : (2.6f * sz);

    if (surf.hitWater) {
        WaterSplashConfig sc;
        sc.position = surf.pos;
        sc.radius = std::max(1.2f, radius * 1.15f);
        sc.intensity = std::clamp(0.85f * sz, 0.4f, 2.2f);
        sc.waterLevel = surf.waterLevel;
        sc.hasWaterLevel = true;
        sc.spawnJet = true;
        sc.spawnDroplets = !cfg.noDebris;
        CreateWaterSplash(world, sc);
        return;
    }

    ShatterConfig sc;
    sc.center = surf.pos;
    sc.radius = radius;
    sc.depth = 1.05f * sz;
    sc.jag = 0.19f;
    sc.spawnDebris = !cfg.noDebris;
    if (cfg.hasShatterOptions) {
        sc.hold = cfg.hold;
        sc.closeDuration = cfg.closeDuration;
        sc.caveIn = cfg.caveIn;
    } else if (cfg.disperseFast > 0.0f) {
        sc.hold = cfg.disperseFast;
        sc.closeDuration = std::min(0.75f, std::max(0.20f, cfg.disperseFast * 0.35f));
        sc.caveIn = 0.18f;
    } else {
        sc.hold = cfg.hold;
        sc.closeDuration = cfg.closeDuration;
        sc.caveIn = cfg.caveIn;
    }

    // 1. Original Knights Battlegrounds raised blocky rock ring + blocky flying debris
    SpawnRaisedRockRing(surf, sz, sc.hold);
    if (!cfg.noDebris) {
        SpawnFlyingDebris(surf, sz);
    }

    // 2. Integrated Shatter hinged cave-in fractured floor + dark conical bed + cracks + BackOut cubes
    SpawnShatterAt(world, surf, sc);
}

void DestructionManager::CreateShatter(World& world, const PhysicsWorld* physics, const ShatterConfig& cfg) {
    m_lastWorld = &world;
    const glm::vec3 origin = cfg.center + glm::vec3(0.0f, 3.0f, 0.0f);
    const SurfaceSample surf = SampleSurface(world, physics, origin, glm::vec3(0.0f, -9.0f, 0.0f));

    if (surf.hitWater) {
        WaterSplashConfig wc;
        wc.position = surf.pos;
        wc.radius = std::max(1.0f, cfg.radius);
        wc.intensity = std::clamp(cfg.radius / 2.4f, 0.35f, 2.0f);
        wc.waterLevel = surf.waterLevel;
        wc.hasWaterLevel = true;
        wc.spawnJet = true;
        wc.spawnDroplets = cfg.spawnDebris;
        CreateWaterSplash(world, wc);
        return;
    }

    SpawnShatterAt(world, surf, cfg);
}

void DestructionManager::EmitTerrainStepRock(World& world, const PhysicsWorld* physics,
                                             const glm::vec3& pos, const glm::vec3& fwd,
                                             const glm::vec3& right, float side,
                                             float sizeMulti, float lifetime) {
    const glm::vec3 probe = pos + right * (side * RandRange(0.32f, 0.58f) * sizeMulti) - fwd * (0.25f * sizeMulti) + glm::vec3(0.0f, 1.5f, 0.0f);
    const SurfaceSample surf = SampleSurface(world, physics, probe, glm::vec3(0.0f, -4.5f, 0.0f));

    if (surf.hitWater) {
        WaterSplashConfig wc;
        wc.position = surf.pos;
        wc.radius = 0.95f * sizeMulti;
        wc.intensity = 0.42f * std::clamp(sizeMulti, 0.5f, 1.8f);
        wc.waterLevel = surf.waterLevel;
        wc.hasWaterLevel = true;
        wc.spawnJet = false;
        wc.spawnDroplets = true;
        CreateWaterSplash(world, wc);
        return;
    }

    if (m_tweens.size() < kMaxTweens) {
        const float base = RandRange(0.12f, 0.24f) * sizeMulti;
        const glm::vec3 finalSize(
            base * RandRange(0.6f, 1.6f),
            base * RandRange(0.4f, 2.0f),
            base * RandRange(0.6f, 1.6f));
        const glm::quat align = RotationFromUp(surf.normal);
        const glm::quat rot = align * glm::normalize(glm::quat(glm::vec3(
            RandRange(-90.0f, 90.0f) * kDegToRad,
            RandRange(-90.0f, 90.0f) * kDegToRad,
            RandRange(-90.0f, 90.0f) * kDegToRad)));

        TweenPiece tp;
        tp.pos = surf.pos + surf.normal * (finalSize.y * 0.22f);
        tp.startOffset = -surf.normal * (finalSize.y * 1.15f);
        tp.endPosOffset = -surf.normal * (finalSize.y * 1.45f);
        tp.rot = rot;
        tp.startScale = glm::vec3(0.05f);
        tp.targetScale = finalSize;
        tp.endScaleFactor = glm::vec3(0.55f);
        tp.color = surf.hitTerrain
            ? shaderlib::Lin(glm::vec3(91.0f / 255.0f, 67.0f / 255.0f, 51.0f / 255.0f))
            : surf.color;
        tp.roughness = surf.roughness;
        tp.clearcoat = surf.clearcoat;
        tp.surfaceMode = 0.0f;
        tp.riseTime = 0.12f;
        tp.holdTime = std::max(0.25f, lifetime);
        tp.fadeTime = 0.65f;
        tp.ease = PieceEase::QuadOut;
        m_tweens.push_back(tp);
    }

    const float s = RandRange(0.11f, 0.20f) * sizeMulti;
    SpawnRockChunk(surf.pos + surf.normal * 0.22f,
                   -fwd * RandRange(1.2f, 3.0f) + right * (side * RandRange(1.2f, 3.2f)) + surf.normal * RandRange(2.4f, 5.0f),
                   glm::vec3(s * RandRange(0.7f, 1.4f), s * RandRange(0.5f, 1.5f), s * RandRange(0.7f, 1.4f)),
                   surf.hitTerrain ? shaderlib::Lin(glm::vec3(91.0f / 255.0f, 67.0f / 255.0f, 51.0f / 255.0f)) : surf.color,
                   surf.roughness, surf.clearcoat, 0.0f, RandRange(0.75f, 1.45f));
}

void DestructionManager::CreateDashRock(World& world, const DashRockConfig& cfg) {
    m_lastWorld = &world;
    ActiveDashEmitter em;
    em.character = cfg.character;
    em.remaining = std::max(0.05f, cfg.duration);
    em.spawnRate = std::max(0.03f, cfg.spawnRate);
    em.accum = em.spawnRate;
    em.sizeMulti = std::clamp(cfg.sizeMulti, 0.3f, 3.0f);
    glm::vec3 d = cfg.moveDirection;
    d.y = 0.0f;
    em.moveDir = glm::length(d) > 1e-4f ? glm::normalize(d) : glm::vec3(0.0f, 0.0f, 1.0f);
    if (cfg.hasOrigin) {
        em.lastPos = cfg.origin;
    } else if (cfg.character != entt::null && world.IsValid(cfg.character)) {
        em.lastPos = glm::vec3(world.GetWorldMatrix(cfg.character)[3]);
    }
    m_dashEmitters.push_back(em);
}

void DestructionManager::CreateTrail(World& world, const TrailConfig& cfg) {
    m_lastWorld = &world;
    if (cfg.targetPart == entt::null || !world.IsValid(cfg.targetPart)) return;
    ActiveTrailEmitter em;
    em.targetPart = cfg.targetPart;
    em.remaining = std::max(0.05f, cfg.duration);
    em.spawnRate = std::max(0.03f, cfg.spawnRate);
    em.accum = em.spawnRate;
    em.rockLifetime = std::max(0.25f, cfg.rockLifetime);
    em.sizeMulti = std::clamp(cfg.sizeMulti, 0.3f, 3.0f);
    em.lastPos = glm::vec3(world.GetWorldMatrix(cfg.targetPart)[3]);
    em.hasLastPos = true;
    m_trailEmitters.push_back(em);
}

void DestructionManager::Update(World& world, float dt, const PhysicsWorld* physics) {
    m_lastWorld = &world;
    dt = std::clamp(dt, 0.0f, 0.1f);
    m_secondaryRippleCooldown = std::max(0.0f, m_secondaryRippleCooldown - dt);

    const entt::entity terrainEnt = FindTerrain(world);
    bool waterEnabled = false;
    float waterLevel = -0.35f;
    TerrainSurface tSurf;
    if (terrainEnt != entt::null) {
        const auto& tc = world.Registry().get<TerrainComponent>(terrainEnt);
        waterEnabled = tc.waterEnabled;
        waterLevel = tc.waterLevel;
        if (tc.grid) tSurf = TerrainSurface(tc, glm::vec3(world.GetWorldMatrix(terrainEnt)[3]));
    }

    // 1. Dash emitters
    for (size_t i = 0; i < m_dashEmitters.size(); ) {
        auto& em = m_dashEmitters[i];
        em.remaining -= dt;
        em.accum += dt;
        if (em.character != entt::null && world.IsValid(em.character)) {
            const glm::vec3 cur = glm::vec3(world.GetWorldMatrix(em.character)[3]);
            glm::vec3 delta = cur - em.lastPos;
            delta.y = 0.0f;
            if (glm::length(delta) > 0.02f) em.moveDir = glm::normalize(delta);
            em.lastPos = cur;
        }
        while (em.accum >= em.spawnRate) {
            em.accum -= em.spawnRate;
            const glm::vec3 right = glm::normalize(glm::cross(em.moveDir, glm::vec3(0.0f, 1.0f, 0.0f)));
            const float side = (em.stepIndex % 2 == 0) ? -1.0f : 1.0f;
            EmitTerrainStepRock(world, physics, em.lastPos, em.moveDir, right, side, em.sizeMulti, 1.4f);
            ++em.stepIndex;
        }
        if (em.remaining <= 0.0f) SwapErase(m_dashEmitters, i);
        else ++i;
    }

    // 2. Trail emitters
    for (size_t i = 0; i < m_trailEmitters.size(); ) {
        auto& em = m_trailEmitters[i];
        if (em.targetPart == entt::null || !world.IsValid(em.targetPart)) {
            SwapErase(m_trailEmitters, i);
            continue;
        }
        em.remaining -= dt;
        em.accum += dt;
        const glm::vec3 cur = glm::vec3(world.GetWorldMatrix(em.targetPart)[3]);
        glm::vec3 fwd(0.0f, 0.0f, 1.0f);
        if (em.hasLastPos) {
            glm::vec3 d = cur - em.lastPos;
            d.y = 0.0f;
            if (glm::length(d) > 0.02f) fwd = glm::normalize(d);
        }
        em.lastPos = cur;
        em.hasLastPos = true;
        while (em.accum >= em.spawnRate) {
            em.accum -= em.spawnRate;
            const glm::vec3 right = glm::normalize(glm::cross(fwd, glm::vec3(0.0f, 1.0f, 0.0f)));
            const float side = Rand01() < 0.5f ? -1.0f : 1.0f;
            EmitTerrainStepRock(world, physics, cur, fwd, right, side, em.sizeMulti * 0.85f, em.rockLifetime);
        }
        if (em.remaining <= 0.0f) SwapErase(m_trailEmitters, i);
        else ++i;
    }

    // 3. Active shatter craters: keep hole cut (`fade = 1`) while hinged slabs cave in -> hold -> fold back flat!
    for (size_t i = 0; i < m_craters.size(); ) {
        auto& c = m_craters[i];
        c.age += dt;
        const float total = c.hold + c.closeDuration;
        if (c.age >= total) {
            SwapErase(m_craters, i);
            continue;
        }
        c.fade = 1.0f;
        if (c.age < c.caveIn) {
            const float t = std::clamp(c.age / std::max(0.01f, c.caveIn), 0.0f, 1.0f);
            c.slabAlpha = t * t; // QuadIn cave-in
        } else if (c.age < c.hold) {
            c.slabAlpha = 1.0f;
        } else {
            const float t = std::clamp((c.age - c.hold) / std::max(0.01f, c.closeDuration), 0.0f, 1.0f);
            c.slabAlpha = 1.0f - SmoothStep01(t); // Smooth close back flat
        }
        ++i;
    }

    // 4. Tween pieces
    for (size_t i = 0; i < m_tweens.size(); ) {
        auto& tp = m_tweens[i];
        tp.age += dt;
        if (tp.age >= tp.riseTime + tp.holdTime + tp.fadeTime) {
            SwapErase(m_tweens, i);
            continue;
        }
        ++i;
    }

    // 5. Ballistic blocky debris (gravity -24 m/s^2, ground bounce, auto ocean water splash)
    for (size_t i = 0; i < m_rocks.size(); ) {
        auto& r = m_rocks[i];
        r.age += dt;
        if (r.age >= r.lifetime) {
            SwapErase(m_rocks, i);
            continue;
        }
        r.vel.y -= 24.0f * dt;
        r.pos += r.vel * dt;
        const float wLen = glm::length(r.angVel);
        if (wLen > 1e-4f) {
            r.rot = glm::normalize(glm::angleAxis(wLen * dt, r.angVel / wLen) * r.rot);
        }

        if (waterEnabled && !r.splashedWater && r.pos.y <= waterLevel) {
            r.splashedWater = true;
            if (m_secondaryRippleCooldown <= 0.0f) {
                WaterSplashConfig wc;
                wc.position = {r.pos.x, waterLevel, r.pos.z};
                wc.radius = std::clamp(r.scale.x * 3.8f, 0.65f, 1.65f);
                wc.intensity = std::clamp(std::abs(r.vel.y) * 0.06f, 0.25f, 0.72f);
                wc.waterLevel = waterLevel;
                wc.hasWaterLevel = true;
                wc.spawnJet = false;
                wc.spawnDroplets = true;
                CreateWaterSplash(world, wc);
                m_secondaryRippleCooldown = 0.06f;
            } else {
                SpawnSplashBurst({r.pos.x, waterLevel, r.pos.z}, 0.8f, 0.35f, false, false);
            }
            r.vel *= 0.25f;
            r.lifetime = std::min(r.lifetime, r.age + 0.45f);
            ++i;
            continue;
        }

        float groundY = 0.0f;
        if (tSurf && tSurf.Contains(r.pos.x, r.pos.z)) {
            groundY = tSurf.HeightAt(r.pos.x, r.pos.z);
            if (std::abs(r.pos.x) <= 28.0f && std::abs(r.pos.z) <= 28.0f && groundY < 0.0f) {
                groundY = 0.0f;
            }
        }
        const float minH = groundY + r.scale.y * 0.45f;
        if (r.pos.y < minH && r.vel.y < 0.0f) {
            r.pos.y = minH;
            if (!r.bounced && r.vel.y < -3.0f) {
                r.bounced = true;
                r.vel.y = -r.vel.y * 0.34f;
                r.vel.x *= 0.68f;
                r.vel.z *= 0.68f;
                r.angVel *= 0.55f;
            } else {
                r.vel.y = 0.0f;
                r.vel.x *= std::exp(-5.0f * dt);
                r.vel.z *= std::exp(-5.0f * dt);
                r.angVel *= std::exp(-6.0f * dt);
            }
        }
        ++i;
    }

    // 6. Active water impacts (delayed Worthington rebound jet at 0.12s)
    for (size_t i = 0; i < m_waterImpacts.size(); ) {
        auto& wi = m_waterImpacts[i];
        wi.age += dt;
        if (!wi.jetSpawned && wi.age >= 0.12f) {
            wi.jetSpawned = true;
            SpawnWaterJet(wi.center, wi.radius, wi.strength);
        }
        if (wi.age >= wi.lifetime) SwapErase(m_waterImpacts, i);
        else ++i;
    }

    // 7. Water plumes
    for (size_t i = 0; i < m_plumes.size(); ) {
        auto& p = m_plumes[i];
        p.age += dt;
        if (p.age >= p.lifetime) {
            SwapErase(m_plumes, i);
            continue;
        }
        const float dragFactor = std::exp(-p.drag * dt);
        p.vel.x *= dragFactor;
        p.vel.z *= dragFactor;
        p.vel.y -= (19.0f * p.gravityScale) * dt;
        p.pos += p.vel * dt;

        if (waterEnabled && p.pos.y <= waterLevel && p.vel.y < -1.2f) {
            if (p.canRipple && m_secondaryRippleCooldown <= 0.0f && m_waterImpacts.size() < kMaxWaterImpacts) {
                ActiveWaterImpact mini;
                mini.center = {p.pos.x, waterLevel, p.pos.z};
                mini.radius = 0.55f;
                mini.strength = 0.24f;
                mini.speed = 5.5f;
                mini.seed = RandRange(0.0f, 100.0f);
                mini.lifetime = 1.6f;
                mini.jetSpawned = true;
                mini.spawnJet = false;
                m_waterImpacts.push_back(mini);
                m_secondaryRippleCooldown = 0.11f;
            }
            SwapErase(m_plumes, i);
            continue;
        }
        ++i;
    }

    // 8. Dust puffs
    for (size_t i = 0; i < m_dust.size(); ) {
        auto& d = m_dust[i];
        d.age += dt;
        if (d.age >= d.lifetime) {
            SwapErase(m_dust, i);
            continue;
        }
        const float drag = std::exp(-2.6f * dt);
        d.vel *= drag;
        d.pos += d.vel * dt;
        ++i;
    }

    BuildInstances();
}

void DestructionManager::BuildInstances() {
    m_boxInstances.clear();
    m_wedgeInstances.clear();
    m_transInstances.clear();
    m_activeWaterInstances = 0;
    m_terrainSlabInstances = 0;

    // 1. Active craters -> darkened conical bed wedges + triangulated hinged fractured floor slabs
    for (const auto& c : m_craters) {
        if (c.fade <= 0.01f) continue;

        for (const SlabWedge& w : c.bedWedges) {
            const glm::mat4 m = c.craterFrame * w.localFrame * glm::scale(glm::mat4(1.0f), w.size);
            SolidInstance inst{};
            PackMatrix(m, inst.row0, inst.row1, inst.row2);
            inst.colorRough = glm::vec4(c.bedColor, 0.90f);
            inst.params = glm::vec4(0.0f, 0.0f, 0.08f, 0.0f);
            m_wedgeInstances.push_back(inst);
        }

        for (const HingedSlab& slab : c.slabs) {
            const glm::mat4 moved = c.craterFrame * PoseSlabMatrix(
                slab.pivot, slab.axis, slab.angle, slab.drop, slab.middle, slab.rollAxis, slab.roll, c.slabAlpha);
            for (const SlabWedge& w : slab.wedges) {
                const glm::mat4 m = moved * w.localFrame * glm::scale(glm::mat4(1.0f), w.size);
                SolidInstance inst{};
                PackMatrix(m, inst.row0, inst.row1, inst.row2);
                inst.colorRough = glm::vec4(c.surfaceColor, c.roughness);
                inst.params = glm::vec4(c.surfaceMode, c.clearcoat, 0.0f, 0.0f);
                m_wedgeInstances.push_back(inst);
                if (c.surfaceMode > 1.5f) ++m_terrainSlabInstances;
            }
        }
    }

    // 2. Tween pieces (all crisp unit cubes: raised ring blocks, BackOut cubes/rubble, cracks, dash rocks)
    for (const auto& tp : m_tweens) {
        glm::vec3 pos = tp.pos;
        glm::quat rot = tp.rot;
        glm::vec3 sc = tp.targetScale;

        if (tp.age < tp.riseTime) {
            const float u = std::clamp(tp.age / std::max(0.01f, tp.riseTime), 0.0f, 1.0f);
            if (tp.ease == PieceEase::BackOut) {
                const float e = EaseBackOut(u);
                sc = glm::mix(tp.startScale, tp.targetScale, e);
            } else {
                const float e = 1.0f - (1.0f - u) * (1.0f - u); // QuadOut
                pos = tp.pos + tp.startOffset * (1.0f - e);
                rot = glm::slerp(tp.rot * tp.startRotOffset, tp.rot, e);
                sc = glm::mix(tp.startScale, tp.targetScale, e);
            }
        } else if (tp.age >= tp.riseTime + tp.holdTime) {
            const float u = std::clamp((tp.age - tp.riseTime - tp.holdTime) / std::max(0.01f, tp.fadeTime), 0.0f, 1.0f);
            const float e = u * u; // QuadIn sink/shrink
            pos = tp.pos + tp.endPosOffset * e;
            sc = tp.targetScale * glm::mix(glm::vec3(1.0f), tp.endScaleFactor, e);
        }

        SolidInstance inst{};
        PackTransform(pos, rot, glm::max(sc, glm::vec3(0.01f)), inst.row0, inst.row1, inst.row2);
        inst.colorRough = glm::vec4(tp.color, tp.roughness);
        inst.params = glm::vec4(tp.surfaceMode, tp.clearcoat, 0.0f, 0.0f);
        if (tp.surfaceMode > 1.5f) ++m_terrainSlabInstances;
        m_boxInstances.push_back(inst);
    }

    // 3. Ballistic blocky debris
    for (const auto& r : m_rocks) {
        const float fadeStart = r.lifetime * 0.78f;
        float scMul = 1.0f;
        if (r.age > fadeStart) {
            scMul = std::clamp(1.0f - (r.age - fadeStart) / std::max(0.05f, r.lifetime - fadeStart), 0.05f, 1.0f);
        }
        SolidInstance inst{};
        PackTransform(r.pos, r.rot, r.scale * scMul, inst.row0, inst.row1, inst.row2);
        inst.colorRough = glm::vec4(r.color, r.roughness);
        inst.params = glm::vec4(r.surfaceMode, r.clearcoat, 0.0f, 0.0f);
        if (r.surfaceMode > 1.5f) ++m_terrainSlabInstances;
        m_boxInstances.push_back(inst);
    }

    // 4. Dust puffs (kind = 0)
    for (const auto& d : m_dust) {
        const float t = std::clamp(d.age / std::max(0.05f, d.lifetime), 0.0f, 1.0f);
        const float ease = 1.0f - (1.0f - t) * (1.0f - t);
        const float r = glm::mix(d.startRadius, d.endRadius, ease);
        TransInstance inst{};
        PackTransform(d.pos, glm::quat(1.0f, 0.0f, 0.0f, 0.0f), glm::vec3(r), inst.row0, inst.row1, inst.row2);
        inst.colorAlpha = glm::vec4(d.color, d.alpha * (1.0f - t) * (1.0f - t));
        inst.params = glm::vec4(0.0f, 0.0f, 0.0f, 0.0f);
        m_transInstances.push_back(inst);
    }

    // 5. Water plumes (kind >= 1)
    for (const auto& p : m_plumes) {
        const float t = std::clamp(p.age / std::max(0.05f, p.lifetime), 0.0f, 1.0f);
        const float fade = (p.kind > 3.5f)
            ? std::sin(t * kPi) * (1.0f - t * 0.45f)
            : (1.0f - t * t);
        glm::vec3 sc = p.baseScale;
        if (p.kind > 3.5f) {
            sc *= (0.75f + 1.45f * t);
        } else if (p.kind < 1.5f) {
            sc *= glm::vec3(1.0f + t * 0.45f, 0.75f + std::sin(t * kPi) * 0.85f, 1.0f + t * 0.45f);
        } else if (p.stretchByVel) {
            const float spd = glm::length(p.vel);
            sc.y *= std::clamp(0.75f + spd * 0.14f, 0.75f, 2.4f);
        }
        const glm::quat rot = p.stretchByVel && glm::length(p.vel) > 0.25f
            ? RotationFromUp(p.vel)
            : glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
        TransInstance inst{};
        PackTransform(p.pos, rot, sc, inst.row0, inst.row1, inst.row2);
        inst.colorAlpha = glm::vec4(p.color, std::clamp(p.alpha * fade, 0.0f, 1.0f));
        inst.params = glm::vec4(p.kind, p.foamAmt, p.wetReflect, 0.0f);
        m_transInstances.push_back(inst);
        ++m_activeWaterInstances;
    }
}

void DestructionManager::FillShaderData(shaderlib::DestructionData& out) const {
    out = {};
    const int cc = static_cast<int>(std::min(m_craters.size(), kMaxCraters));
    for (int i = 0; i < cc; ++i) {
        const auto& c = m_craters[i];
        out.craters[i] = glm::vec4(c.center, c.radius);
        out.craterMeta[i] = glm::vec4(c.seed, c.jag, c.fade, c.depth);
    }
    const int wc = static_cast<int>(std::min(m_waterImpacts.size(), kMaxWaterImpacts));
    for (int i = 0; i < wc; ++i) {
        const auto& w = m_waterImpacts[i];
        out.waterImpacts[i] = glm::vec4(w.center, w.radius);
        out.waterMeta[i] = glm::vec4(w.age, w.strength, w.speed, w.seed);
    }
    out.counts = glm::ivec4(cc, wc, 0, 0);
}

void DestructionManager::UploadSolidVbo(unsigned vbo, const std::vector<SolidInstance>& data) {
    glBindBuffer(GL_ARRAY_BUFFER, vbo);
    const auto bytes = static_cast<GLsizeiptr>(data.size() * sizeof(SolidInstance));
    glBufferData(GL_ARRAY_BUFFER, bytes, nullptr, GL_STREAM_DRAW);
    glBufferSubData(GL_ARRAY_BUFFER, 0, bytes, data.data());
}

void DestructionManager::UploadTransVbo(unsigned vbo, const std::vector<TransInstance>& data) {
    glBindBuffer(GL_ARRAY_BUFFER, vbo);
    const auto bytes = static_cast<GLsizeiptr>(data.size() * sizeof(TransInstance));
    glBufferData(GL_ARRAY_BUFFER, bytes, nullptr, GL_STREAM_DRAW);
    glBufferSubData(GL_ARRAY_BUFFER, 0, bytes, data.data());
}

void DestructionManager::DrawMeshInstanced(const MeshGpu& mesh, unsigned instanceVbo, int count) {
    if (count <= 0 || !mesh.vao || !instanceVbo) return;
    BindInstanceAttribs(mesh.vao, instanceVbo);
    glDrawElementsInstanced(GL_TRIANGLES, mesh.indexCount, GL_UNSIGNED_SHORT, nullptr, count);
}

void DestructionManager::RenderShadows(const glm::mat4& lightViewProj) {
    if (!m_glInitialized || !glGenVertexArrays) return;
    if (m_boxInstances.empty() && m_wedgeInstances.empty()) return;

    m_shadowShader.Use();
    m_shadowShader.Set("uTarget", lightViewProj);
    if (!m_boxInstances.empty()) {
        UploadSolidVbo(m_boxVbo, m_boxInstances);
        DrawMeshInstanced(m_boxMesh, m_boxVbo, static_cast<int>(m_boxInstances.size()));
    }
    if (!m_wedgeInstances.empty()) {
        UploadSolidVbo(m_wedgeVbo, m_wedgeInstances);
        DrawMeshInstanced(m_wedgeMesh, m_wedgeVbo, static_cast<int>(m_wedgeInstances.size()));
    }
    glBindVertexArray(0);
}

void DestructionManager::RenderOpaque() {
    if (!m_glInitialized || !glGenVertexArrays) return;
    if (m_boxInstances.empty() && m_wedgeInstances.empty()) return;

    m_solidShader.Use();
    if (!m_boxInstances.empty()) {
        UploadSolidVbo(m_boxVbo, m_boxInstances);
        DrawMeshInstanced(m_boxMesh, m_boxVbo, static_cast<int>(m_boxInstances.size()));
    }
    if (!m_wedgeInstances.empty()) {
        UploadSolidVbo(m_wedgeVbo, m_wedgeInstances);
        DrawMeshInstanced(m_wedgeMesh, m_wedgeVbo, static_cast<int>(m_wedgeInstances.size()));
    }
    glBindVertexArray(0);
}

void DestructionManager::RenderTransparent() {
    if (!m_glInitialized || !glGenVertexArrays || m_transInstances.empty()) return;

    glEnablei(GL_BLEND, 0);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glDepthMask(GL_FALSE);
    glDisable(GL_CULL_FACE);

    m_transShader.Use();
    UploadTransVbo(m_transVbo, m_transInstances);
    DrawMeshInstanced(m_waterMesh, m_transVbo, static_cast<int>(m_transInstances.size()));

    glBindVertexArray(0);
    glEnable(GL_CULL_FACE);
    glDepthMask(GL_TRUE);
    glDisablei(GL_BLEND, 0);
}

DestructionStats DestructionManager::GetStats() const {
    return {
        static_cast<int>(m_craters.size()),
        static_cast<int>(m_waterImpacts.size()),
        ActiveSolidInstanceCount(),
        static_cast<int>(m_transInstances.size()),
        static_cast<int>(m_rocks.size()),
        static_cast<int>(m_plumes.size()),
        static_cast<int>(m_dust.size()),
        m_terrainSlabInstances,
    };
}

} // namespace velvet

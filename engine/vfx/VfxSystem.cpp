#include "engine/vfx/VfxSystem.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <fstream>
#include <sstream>
#include <unordered_map>

#include <stb_image.h>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp>

#include "engine/animation/AnimationSystem.hpp"
#include "engine/core/GraphicsSettings.hpp"
#include "engine/core/Log.hpp"
#include "engine/physics/PhysicsWorld.hpp"
#include "engine/vfx/VfxSerializer.hpp"

namespace velvet {

namespace {

constexpr float kPi = 3.14159265359f;

// -----------------------------------------------------------------------------
// Fast Deterministic PRNG & Analytic 3D Curl Noise (Zero heap allocs)
// -----------------------------------------------------------------------------

struct FastRng {
    uint32_t state = 0x12345678u;

    uint32_t NextU32() {
        uint32_t x = state;
        x ^= x << 13;
        x ^= x >> 17;
        x ^= x << 5;
        state = x ? x : 0x9E3779B9u;
        return state;
    }

    float Next01() {
        return static_cast<float>(NextU32() & 0x00FFFFFFu) / static_cast<float>(0x01000000u);
    }

    float Range(float lo, float hi) {
        return lo + (hi - lo) * Next01();
    }
};

inline float Hash31(int x, int y, int z) {
    uint32_t h = static_cast<uint32_t>(x * 374761393 + y * 668265263 + z * 2147483647);
    h = (h ^ (h >> 13)) * 1274126177u;
    h ^= (h >> 16);
    return static_cast<float>(h & 0x00FFFFFFu) / static_cast<float>(0x01000000u) * 2.0f - 1.0f;
}

float ValueNoise3D(const glm::vec3& p) {
    glm::vec3 i = glm::floor(p);
    glm::vec3 f = p - i;
    glm::vec3 u = f * f * (3.0f - 2.0f * f);

    int ix = static_cast<int>(i.x);
    int iy = static_cast<int>(i.y);
    int iz = static_cast<int>(i.z);

    float n000 = Hash31(ix,     iy,     iz);
    float n100 = Hash31(ix + 1, iy,     iz);
    float n010 = Hash31(ix,     iy + 1, iz);
    float n110 = Hash31(ix + 1, iy + 1, iz);
    float n001 = Hash31(ix,     iy,     iz + 1);
    float n101 = Hash31(ix + 1, iy,     iz + 1);
    float n011 = Hash31(ix,     iy + 1, iz + 1);
    float n111 = Hash31(ix + 1, iy + 1, iz + 1);

    float nx00 = glm::mix(n000, n100, u.x);
    float nx10 = glm::mix(n010, n110, u.x);
    float nx01 = glm::mix(n001, n101, u.x);
    float nx11 = glm::mix(n011, n111, u.x);
    float nxy0 = glm::mix(nx00, nx10, u.y);
    float nxy1 = glm::mix(nx01, nx11, u.y);
    return glm::mix(nxy0, nxy1, u.z);
}

glm::vec3 PotentialField3D(const glm::vec3& p) {
    return glm::vec3(
        ValueNoise3D(p),
        ValueNoise3D(p + glm::vec3(31.4f, 17.2f, 53.8f)),
        ValueNoise3D(p + glm::vec3(74.1f, 92.6f, 11.3f))
    );
}

// Divergence-free 3D Curl Noise via central finite differences
glm::vec3 SampleCurlNoise3D(const glm::vec3& p) {
    constexpr float eps = 0.08f;
    constexpr float inv2Eps = 1.0f / (2.0f * eps);

    glm::vec3 dx = (PotentialField3D(p + glm::vec3(eps, 0, 0)) - PotentialField3D(p - glm::vec3(eps, 0, 0))) * inv2Eps;
    glm::vec3 dy = (PotentialField3D(p + glm::vec3(0, eps, 0)) - PotentialField3D(p - glm::vec3(0, eps, 0))) * inv2Eps;
    glm::vec3 dz = (PotentialField3D(p + glm::vec3(0, 0, eps)) - PotentialField3D(p - glm::vec3(0, 0, eps))) * inv2Eps;

    return glm::vec3(
        dy.z - dz.y,
        dz.x - dx.z,
        dx.y - dy.x
    );
}

// -----------------------------------------------------------------------------
// GPU Data Structures & OpenGL 3.3 Stylized Anime VFX Shaders
// -----------------------------------------------------------------------------

struct BaseMeshVertex {
    glm::vec3 pos;
    glm::vec3 normal;
    glm::vec2 uv;
};

struct InstanceGpuData {
    glm::vec4 posSize;    // loc 3: xyz=worldPos, w=size
    glm::vec4 velStretch; // loc 4: xyz=worldVel, w=stretchFactor
    glm::vec4 rotAge;     // loc 5: xyz=eulerRad, w=age01
    glm::vec4 hdrColor;   // loc 6: rgb=HDR color, a=alpha
    glm::vec4 extra;      // loc 7: x=dissolve, y=flipFrame, z=seed, w=0
};

struct RibbonGpuVertex {
    glm::vec3 pos;        // loc 0
    glm::vec2 uv;         // loc 1
    glm::vec4 hdrColor;   // loc 2
    glm::vec4 extra;      // loc 3: x=age01, y=dissolve, z=seed, w=0
};

struct VfxMeshGpu {
    GLuint  vao = 0;
    GLuint  vbo = 0;
    GLuint  ebo = 0;
    GLsizei indexCount = 0;
    std::vector<glm::vec3> surfacePoints; // Used by MeshSurface spawn shape

    void Destroy() {
        if (ebo) { glDeleteBuffers(1, &ebo); ebo = 0; }
        if (vbo) { glDeleteBuffers(1, &vbo); vbo = 0; }
        if (vao) { glDeleteVertexArrays(1, &vao); vao = 0; }
        indexCount = 0;
    }
};

// Unified Instanced Vertex Shader for Sprite (0), 3D Mesh (1), and Shockwave Ring (3)
const char* kVfxInstancedVertSrc = R"GLSL(#version 330 core
layout (location = 0) in vec3 aPos;
layout (location = 1) in vec3 aNormal;
layout (location = 2) in vec2 aUV;

layout (location = 3) in vec4 iPosSize;
layout (location = 4) in vec4 iVelStretch;
layout (location = 5) in vec4 iRotAge;
layout (location = 6) in vec4 iColor;
layout (location = 7) in vec4 iExtra;

uniform mat4  uViewProj;
uniform vec3  uCamPos;
uniform vec3  uCamRight;
uniform vec3  uCamUp;
uniform int   uRendererMode;
uniform int   uVelocityAligned;
uniform int   uFlipRows;
uniform int   uFlipCols;
uniform float uRingInnerRatio;

out vec2  vUV;
out vec4  vColor;
out float vAge01;
out float vDissolve;
out float vSeed;
out vec3  vWorldPos;

mat3 EulerXYZ(vec3 r) {
    float cx = cos(r.x), sx = sin(r.x);
    float cy = cos(r.y), sy = sin(r.y);
    float cz = cos(r.z), sz = sin(r.z);
    mat3 rx = mat3(1, 0, 0,   0, cx, sx,   0, -sx, cx);
    mat3 ry = mat3(cy, 0, -sy, 0, 1, 0,    sy, 0, cy);
    mat3 rz = mat3(cz, sz, 0, -sz, cz, 0,  0, 0, 1);
    return rx * ry * rz;
}

void main() {
    vec3 worldPos;
    vec2 uv = aUV;

    if (uRendererMode == 0) {
        // Sprite / Flipbook billboard (camera-facing OR velocity-aligned stretched)
        vec3 right = uCamRight;
        vec3 up    = uCamUp;
        float size = iPosSize.w;
        float sx = size;
        float sy = size;

        float speed = length(iVelStretch.xyz);
        if (uVelocityAligned != 0 && speed > 0.05) {
            vec3 toCam = normalize(uCamPos - iPosSize.xyz);
            vec3 velDir = iVelStretch.xyz / speed;
            vec3 side = cross(toCam, velDir);
            if (length(side) > 0.001) {
                right = normalize(side);
                up    = velDir;
                sy    = size * (1.0 + speed * iVelStretch.w);
                sx    = size * 0.48;
            }
        } else {
            float c = cos(iRotAge.z);
            float s = sin(iRotAge.z);
            vec3 r0 = right * c + up * s;
            vec3 u0 = -right * s + up * c;
            right = r0;
            up    = u0;
        }

        worldPos = iPosSize.xyz + right * (aPos.x * sx) + up * (aPos.y * sy);

        // Flipbook UV sub-tile
        int rows = max(uFlipRows, 1);
        int cols = max(uFlipCols, 1);
        if (rows > 1 || cols > 1) {
            int total = rows * cols;
            int frame = int(floor(iExtra.y)) % total;
            int col = frame % cols;
            int row = frame / cols;
            uv = vec2((uv.x + float(col)) / float(cols), (uv.y + float(row)) / float(rows));
        }
    } else if (uRendererMode == 3) {
        // Procedural expanding shockwave ring (aPos.xz is unit circle dir, aUV.y = 0 inner / 1 outer)
        float radius = mix(clamp(uRingInnerRatio, 0.05, 0.96), 1.0, aUV.y) * iPosSize.w;
        vec3 local = vec3(aPos.x * radius, 0.0, aPos.z * radius);
        worldPos = iPosSize.xyz + EulerXYZ(iRotAge.xyz) * local;
    } else {
        // 3D Mesh particle
        vec3 local = aPos * iPosSize.w;
        worldPos = iPosSize.xyz + EulerXYZ(iRotAge.xyz) * local;
    }

    vUV       = uv;
    vColor    = iColor;
    vAge01    = iRotAge.w;
    vDissolve = iExtra.x;
    vSeed     = iExtra.z;
    vWorldPos = worldPos;
    gl_Position = uViewProj * vec4(worldPos, 1.0);
}
)GLSL";

// Dynamic Ribbon / Trail Vertex Shader
const char* kVfxRibbonVertSrc = R"GLSL(#version 330 core
layout (location = 0) in vec3 aPos;
layout (location = 1) in vec2 aUV;
layout (location = 2) in vec4 aColor;
layout (location = 3) in vec4 aExtra;

uniform mat4 uViewProj;

out vec2  vUV;
out vec4  vColor;
out float vAge01;
out float vDissolve;
out float vSeed;
out vec3  vWorldPos;

void main() {
    vUV       = aUV;
    vColor    = aColor;
    vAge01    = aExtra.x;
    vDissolve = aExtra.y;
    vSeed     = aExtra.z;
    vWorldPos = aPos;
    gl_Position = uViewProj * vec4(aPos, 1.0);
}
)GLSL";

// Stylized Anime VFX Fragment Shader:
// - Optional texture OR crisp procedural anime shapes (Glow, Spark, RingPulse, Smoke)
// - UV scrolling + procedural 2D FBM noise dissolve with sharp smoothstep cutoff & HDR burn edge
// - Soft scene-depth fade for Sprites
// - HDR Emissive boost feeding Dual-Kawase Bloom
const char* kVfxAnimeFragSrc = R"GLSL(#version 330 core
layout (location = 0) out vec4 FragColor;

in vec2  vUV;
in vec4  vColor;
in float vAge01;
in float vDissolve;
in float vSeed;
in vec3  vWorldPos;

uniform sampler2D uMainTex;
uniform sampler2D uDepthTex;
uniform int   uHasTexture;
uniform vec2  uInvViewport;
uniform vec2  uNearFar;
uniform float uSoftFade;
uniform vec2  uUvScroll;
uniform float uTime;
uniform int   uRendererMode;
uniform int   uProceduralShape;
uniform int   uDissolveEnabled;
uniform float uDissolveEdgeWidth;
uniform vec3  uDissolveEdgeColor;
uniform float uEmissiveBoost;
uniform int   uPremultiplied;

float Hash21(vec2 p) {
    p = fract(p * vec2(123.34, 456.21));
    p += dot(p, p + 45.32);
    return fract(p.x * p.y);
}

float Noise2D(vec2 p) {
    vec2 i = floor(p);
    vec2 f = fract(p);
    vec2 u = f * f * (3.0 - 2.0 * f);
    return mix(
        mix(Hash21(i), Hash21(i + vec2(1.0, 0.0)), u.x),
        mix(Hash21(i + vec2(0.0, 1.0)), Hash21(i + vec2(1.0, 1.0)), u.x),
        u.y
    );
}

float Fbm2D(vec2 p) {
    float v = 0.0;
    float a = 0.55;
    for (int i = 0; i < 3; ++i) {
        v += a * Noise2D(p);
        p = p * 2.07 + vec2(13.7, 7.1);
        a *= 0.5;
    }
    return v;
}

float LinearizeDepth(float d) {
    float z = d * 2.0 - 1.0;
    return (2.0 * uNearFar.x * uNearFar.y) / max(uNearFar.y + uNearFar.x - z * (uNearFar.y - uNearFar.x), 0.0001);
}

void main() {
    vec2 scrolledUV = vUV + uUvScroll * uTime;
    vec4 texCol = vec4(1.0);

    if (uHasTexture != 0) {
        texCol = texture(uMainTex, scrolledUV);
    } else if (uRendererMode == 0) {
        // Procedural crisp anime billboard masks
        vec2 c = vUV * 2.0 - 1.0;
        float r = length(c);
        if (uProceduralShape == 4) {
            vec2 axes = abs(c);
            float star = exp(-22.0*min(axes.x,axes.y))*(1.0-smoothstep(0.0,1.0,r));
            texCol = vec4(1.0,1.0,1.0,star + .6*exp(-15.0*r*r));
        } else if (uProceduralShape == 1) {
            // Sharp stretched anime spark diamond
            float d = length(vec2(c.x * 2.1, c.y));
            float mask = smoothstep(1.0, 0.12, d);
            texCol = vec4(1.0, 1.0, 1.0, mask * mask);
        } else if (uProceduralShape == 2) {
            // Crisp expanding micro-ring flash
            float ring = 1.0 - smoothstep(0.08, 0.22, abs(r - 0.68));
            texCol = vec4(1.0, 1.0, 1.0, ring);
        } else if (uProceduralShape == 3) {
            // Stylized cel smoke puff
            float n = Fbm2D(vUV * 3.5 + vec2(vSeed * 10.0));
            float mask = smoothstep(0.95, 0.35, r + (n - 0.5) * 0.35);
            texCol = vec4(1.0, 1.0, 1.0, mask);
        } else {
            // Soft luminous orb with hot center
            float mask = smoothstep(1.0, 0.0, r);
            texCol = vec4(1.0, 1.0, 1.0, pow(mask, 1.8));
        }
    } else if (uRendererMode == 2) {
        // Ribbon energy trail: bright center spine + soft feathered width edges
        float across = abs(vUV.y * 2.0 - 1.0);
        float core = smoothstep(1.0, 0.10, across);
        float streak = 0.72 + 0.28 * Noise2D(vec2(scrolledUV.x * 5.0, vUV.y * 3.0));
        texCol = vec4(1.0, 1.0, 1.0, core * streak);
    } else if (uRendererMode == 3) {
        // Shockwave ring: sharp leading outer edge, soft trailing inner edge
        float innerFade = smoothstep(0.0, 0.45, vUV.y);
        float outerEdge = smoothstep(1.0, 0.78, vUV.y);
        float streaks = 0.65 + 0.35 * Noise2D(vec2(scrolledUV.x * 14.0, scrolledUV.y * 4.0));
        texCol = vec4(1.0, 1.0, 1.0, innerFade * outerEdge * streaks);
    } else {
        // 3D Mesh Slash / Shard / Rune: subtle energetic UV streak
        float energy = 0.78 + 0.22 * Noise2D(scrolledUV * 4.0 + vec2(vSeed * 5.0));
        texCol = vec4(1.0, 1.0, 1.0, energy);
    }

    vec3 rgb = vColor.rgb * texCol.rgb * uEmissiveBoost;
    float alpha = vColor.a * texCol.a;

    // Anime Alpha Erosion / Noise Dissolve with blazing emissive burn edge
    if (uDissolveEnabled != 0 && vDissolve > 0.001) {
        float n = Fbm2D(scrolledUV * 3.8 + vec2(vSeed * 17.3, vSeed * 9.1));
        float cutoff = clamp(vDissolve, 0.0, 1.0);
        float keep = smoothstep(cutoff - 0.03, cutoff + 0.03, n);
        float edgeBand = smoothstep(cutoff - 0.02, cutoff + 0.02, n)
                       - smoothstep(cutoff + uDissolveEdgeWidth, cutoff + uDissolveEdgeWidth + 0.04, n);
        rgb = mix(rgb, uDissolveEdgeColor * uEmissiveBoost * 1.45, clamp(edgeBand, 0.0, 1.0));
        alpha *= keep;
    }

    // Soft depth fade for Sprites intersecting floor/geometry
    if (uRendererMode == 0 && uSoftFade > 0.001) {
        vec2 screenUV = gl_FragCoord.xy * uInvViewport;
        float sceneZ = LinearizeDepth(texture(uDepthTex, screenUV).r);
        float partZ  = LinearizeDepth(gl_FragCoord.z);
        float depthFade = clamp((sceneZ - partZ) / uSoftFade, 0.0, 1.0);
        alpha *= depthFade;
    }

    if (alpha < 0.004) discard;
    if (uPremultiplied != 0) {
        FragColor = vec4(rgb * alpha, alpha);
    } else {
        FragColor = vec4(rgb, alpha);
    }
}
)GLSL";

bool ReadTextFile(const std::string& path, std::string& out) {
    std::ifstream in(path, std::ios::binary);
    if (!in) return false;
    std::ostringstream ss;
    ss << in.rdbuf();
    out = ss.str();
    return true;
}

GLuint CompileVfxShader(const char* vertSrc, const char* fragSrc, const std::string& label) {
    auto compile = [&](GLenum type, const char* src, const char* st) -> GLuint {
        GLuint s = glCreateShader(type);
        glShaderSource(s, 1, &src, nullptr);
        glCompileShader(s);
        GLint ok = 0;
        glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
        if (!ok) {
            char log[1024];
            glGetShaderInfoLog(s, sizeof(log), nullptr, log);
            Logger::Error("VFX shader compile error [" + label + ":" + st + "]: " + log);
            glDeleteShader(s);
            return 0;
        }
        return s;
    };
    GLuint vs = compile(GL_VERTEX_SHADER, vertSrc, "vert");
    GLuint fs = compile(GL_FRAGMENT_SHADER, fragSrc, "frag");
    if (!vs || !fs) {
        if (vs) glDeleteShader(vs);
        if (fs) glDeleteShader(fs);
        return 0;
    }
    GLuint prog = glCreateProgram();
    glAttachShader(prog, vs);
    glAttachShader(prog, fs);
    glLinkProgram(prog);
    GLint ok = 0;
    glGetProgramiv(prog, GL_LINK_STATUS, &ok);
    if (!ok) {
        char log[1024];
        glGetProgramInfoLog(prog, sizeof(log), nullptr, log);
        Logger::Error("VFX shader link error [" + label + "]: " + log);
        glDeleteProgram(prog);
        prog = 0;
    }
    glDeleteShader(vs);
    glDeleteShader(fs);
    return prog;
}

// -----------------------------------------------------------------------------
// Procedural VFX Geometry Builders (Instanced-ready VAOs)
// -----------------------------------------------------------------------------

VfxMeshGpu BuildInstancedMeshGpu(
    const std::vector<BaseMeshVertex>& verts,
    const std::vector<uint32_t>& indices,
    GLuint sharedInstanceVbo
) {
    VfxMeshGpu m;
    if (verts.empty() || indices.empty()) return m;

    m.indexCount = static_cast<GLsizei>(indices.size());
    const size_t step = std::max<size_t>(1, verts.size() / 128);
    for (size_t i = 0; i < verts.size(); i += step) m.surfacePoints.push_back(verts[i].pos);

    glGenVertexArrays(1, &m.vao);
    glGenBuffers(1, &m.vbo);
    glGenBuffers(1, &m.ebo);

    glBindVertexArray(m.vao);
    glBindBuffer(GL_ARRAY_BUFFER, m.vbo);
    glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(verts.size() * sizeof(BaseMeshVertex)), verts.data(), GL_STATIC_DRAW);

    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, m.ebo);
    glBufferData(GL_ELEMENT_ARRAY_BUFFER, static_cast<GLsizeiptr>(indices.size() * sizeof(uint32_t)), indices.data(), GL_STATIC_DRAW);

    constexpr GLsizei vStride = sizeof(BaseMeshVertex);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, vStride, reinterpret_cast<void*>(offsetof(BaseMeshVertex, pos)));
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, vStride, reinterpret_cast<void*>(offsetof(BaseMeshVertex, normal)));
    glEnableVertexAttribArray(2);
    glVertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, vStride, reinterpret_cast<void*>(offsetof(BaseMeshVertex, uv)));

    // Bind shared streaming instance VBO on locations 3..7 (divisor = 1)
    glBindBuffer(GL_ARRAY_BUFFER, sharedInstanceVbo);
    constexpr GLsizei iStride = sizeof(InstanceGpuData);
    auto bindInst = [&](GLuint loc, size_t off) {
        glEnableVertexAttribArray(loc);
        glVertexAttribPointer(loc, 4, GL_FLOAT, GL_FALSE, iStride, reinterpret_cast<void*>(off));
        glVertexAttribDivisor(loc, 1);
    };
    bindInst(3, offsetof(InstanceGpuData, posSize));
    bindInst(4, offsetof(InstanceGpuData, velStretch));
    bindInst(5, offsetof(InstanceGpuData, rotAge));
    bindInst(6, offsetof(InstanceGpuData, hdrColor));
    bindInst(7, offsetof(InstanceGpuData, extra));

    glBindVertexArray(0);
    return m;
}

VfxMeshGpu CreateBillboardQuad(GLuint instVbo) {
    std::vector<BaseMeshVertex> v = {
        {{-0.5f, -0.5f, 0.0f}, {0, 0, 1}, {0, 0}},
        {{ 0.5f, -0.5f, 0.0f}, {0, 0, 1}, {1, 0}},
        {{ 0.5f,  0.5f, 0.0f}, {0, 0, 1}, {1, 1}},
        {{-0.5f,  0.5f, 0.0f}, {0, 0, 1}, {0, 1}},
    };
    std::vector<uint32_t> idx = {0, 1, 2, 0, 2, 3};
    return BuildInstancedMeshGpu(v, idx, instVbo);
}

VfxMeshGpu CreateShockwaveRing(GLuint instVbo, int segs = 36) {
    std::vector<BaseMeshVertex> v;
    std::vector<uint32_t> idx;
    v.reserve((segs + 1) * 2);
    for (int i = 0; i <= segs; ++i) {
        float u = static_cast<float>(i) / static_cast<float>(segs);
        float a = u * 2.0f * kPi;
        float ca = std::cos(a), sa = std::sin(a);
        v.push_back({{ca, 0.0f, sa}, {0, 1, 0}, {u, 0.0f}}); // Inner edge (scaled in VS by uRingInnerRatio)
        v.push_back({{ca, 0.0f, sa}, {0, 1, 0}, {u, 1.0f}}); // Outer edge
    }
    for (int i = 0; i < segs; ++i) {
        uint32_t b = static_cast<uint32_t>(i * 2);
        idx.insert(idx.end(), {b, b + 1, b + 3, b, b + 3, b + 2});
    }
    return BuildInstancedMeshGpu(v, idx, instVbo);
}

// Curved anime crescent sword slash arc mesh ("__slash_arc__")
VfxMeshGpu CreateSlashArcMesh(GLuint instVbo) {
    constexpr int segs = 24;
    std::vector<BaseMeshVertex> v;
    std::vector<uint32_t> idx;
    for (int i = 0; i <= segs; ++i) {
        float t = static_cast<float>(i) / static_cast<float>(segs);
        float angle = (t - 0.5f) * (kPi * 1.15f);
        float taper = std::sin(t * kPi); // Tapered tips
        float rOuter = 1.0f;
        float rInner = 1.0f - 0.55f * taper;
        float ca = std::cos(angle), sa = std::sin(angle);
        v.push_back({{ca * rInner, -0.06f * taper, sa * rInner}, {0, 1, 0}, {t, 0.0f}});
        v.push_back({{ca * rOuter,  0.08f * taper, sa * rOuter}, {0, 1, 0}, {t, 1.0f}});
    }
    for (int i = 0; i < segs; ++i) {
        uint32_t b = static_cast<uint32_t>(i * 2);
        idx.insert(idx.end(), {b, b + 1, b + 3, b, b + 3, b + 2});
    }
    return BuildInstancedMeshGpu(v, idx, instVbo);
}

// Sharp angular debris crystal shard ("__shard__")
VfxMeshGpu CreateShardMesh(GLuint instVbo) {
    std::vector<BaseMeshVertex> v = {
        {{ 0.0f,  0.9f,  0.0f}, { 0,  1,  0}, {0.5f, 1.0f}}, // Top tip
        {{-0.4f,  0.0f,  0.4f}, {-1,  0,  1}, {0.0f, 0.5f}},
        {{ 0.4f,  0.0f,  0.4f}, { 1,  0,  1}, {0.33f,0.5f}},
        {{ 0.4f,  0.0f, -0.4f}, { 1,  0, -1}, {0.66f,0.5f}},
        {{-0.4f,  0.0f, -0.4f}, {-1,  0, -1}, {1.0f, 0.5f}},
        {{ 0.0f, -0.6f,  0.0f}, { 0, -1,  0}, {0.5f, 0.0f}}, // Bottom tip
    };
    std::vector<uint32_t> idx = {
        0,1,2, 0,2,3, 0,3,4, 0,4,1,
        5,2,1, 5,3,2, 5,4,3, 5,1,4
    };
    return BuildInstancedMeshGpu(v, idx, instVbo);
}

// Low-poly sphere ("__sphere__")
VfxMeshGpu CreateSphereMesh(GLuint instVbo) {
    constexpr int rings = 8, sectors = 12;
    std::vector<BaseMeshVertex> v;
    std::vector<uint32_t> idx;
    for (int r = 0; r <= rings; ++r) {
        float vCoord = static_cast<float>(r) / rings;
        float phi = vCoord * kPi;
        for (int s = 0; s <= sectors; ++s) {
            float uCoord = static_cast<float>(s) / sectors;
            float theta = uCoord * 2.0f * kPi;
            glm::vec3 n(std::sin(phi) * std::cos(theta), std::cos(phi), std::sin(phi) * std::sin(theta));
            v.push_back({n * 0.5f, n, {uCoord, vCoord}});
        }
    }
    for (int r = 0; r < rings; ++r) {
        for (int s = 0; s < sectors; ++s) {
            uint32_t a = r * (sectors + 1) + s;
            uint32_t b = a + (sectors + 1);
            idx.insert(idx.end(), {a, b, a + 1, a + 1, b, b + 1});
        }
    }
    return BuildInstancedMeshGpu(v, idx, instVbo);
}

// -----------------------------------------------------------------------------
// Data-Oriented SoA Particle Pool + Ribbon Pool (Zero per-particle heap allocs)
// -----------------------------------------------------------------------------

struct RibbonPoint {
    glm::vec3 pos{0.0f};
    glm::vec3 axis{0.0f, 1.0f, 0.0f};
    float age = 0.0f;
    float lifetime = 0.3f;
    float width = 0.4f;
    float distAccum = 0.0f;
};

struct EmitterRuntime {
    // Structure-of-Arrays (SoA) flat pools
    std::vector<float> posX, posY, posZ;
    std::vector<float> velX, velY, velZ;
    std::vector<float> rotX, rotY, rotZ;
    std::vector<float> angVelX, angVelY, angVelZ;
    std::vector<float> age, lifetime, initSize, seed;
    int activeCount = 0;
    int capacity = 0;

    // Continuous & Burst timers
    float spawnAccum = 0.0f;
    std::vector<int> burstCyclesFired;

    // Ribbon trail state
    std::vector<RibbonPoint> ribbon;
    bool hasLastRibbonPos = false;
    glm::vec3 lastRibbonPos{0.0f};
    float totalRibbonDist = 0.0f;

    void Reserve(int maxP) {
        maxP = std::clamp(maxP, 16, 4096);
        if (capacity >= maxP) return;
        capacity = maxP;
        posX.resize(maxP); posY.resize(maxP); posZ.resize(maxP);
        velX.resize(maxP); velY.resize(maxP); velZ.resize(maxP);
        rotX.resize(maxP); rotY.resize(maxP); rotZ.resize(maxP);
        angVelX.resize(maxP); angVelY.resize(maxP); angVelZ.resize(maxP);
        age.resize(maxP); lifetime.resize(maxP); initSize.resize(maxP); seed.resize(maxP);
    }

    void Clear() {
        activeCount = 0;
        spawnAccum = 0.0f;
        burstCyclesFired.clear();
        ribbon.clear();
        hasLastRibbonPos = false;
        totalRibbonDist = 0.0f;
    }

    // O(1) swap-and-pop removal keeps SoA arrays densely packed
    void KillAt(int i) {
        int last = activeCount - 1;
        if (i != last) {
            posX[i] = posX[last]; posY[i] = posY[last]; posZ[i] = posZ[last];
            velX[i] = velX[last]; velY[i] = velY[last]; velZ[i] = velZ[last];
            rotX[i] = rotX[last]; rotY[i] = rotY[last]; rotZ[i] = rotZ[last];
            angVelX[i] = angVelX[last]; angVelY[i] = angVelY[last]; angVelZ[i] = angVelZ[last];
            age[i] = age[last]; lifetime[i] = lifetime[last];
            initSize[i] = initSize[last]; seed[i] = seed[last];
        }
        --activeCount;
    }
};

struct SystemRuntime {
    float systemTime = 0.0f;
    bool  emitting   = true;
    FastRng rng;
    std::vector<EmitterRuntime> emitters;

    void EnsureEmitterCount(size_t n) {
        if (emitters.size() != n) emitters.resize(n);
    }

    void ClearAll() {
        systemTime = 0.0f;
        for (auto& e : emitters) e.Clear();
    }

    int TotalActive() const {
        int total = 0;
        for (const auto& e : emitters) {
            total += e.activeCount + static_cast<int>(e.ribbon.size());
        }
        return total;
    }
};

struct PendingSubSpawn {
    std::string targetName;
    glm::vec3   pos{0.0f};
    glm::vec3   normal{0.0f, 1.0f, 0.0f};
    int         count = 1;
};

struct WorldEntityKey {
    const World* world = nullptr;
    entt::entity entity = entt::null;
    bool operator==(const WorldEntityKey&) const = default;
};

struct WorldEntityKeyHash {
    size_t operator()(const WorldEntityKey& k) const noexcept {
        size_t h1 = std::hash<const void*>{}(k.world);
        size_t h2 = std::hash<uint32_t>{}(static_cast<uint32_t>(k.entity));
        return h1 ^ (h2 * 2654435761u + 0x9e3779b9u + (h1 << 6) + (h1 >> 2));
    }
};

glm::vec3 RandomDirectionCone(FastRng& rng, const glm::vec3& baseDir, float spreadDeg) {
    glm::vec3 axis = (glm::length(baseDir) > 1e-4f) ? glm::normalize(baseDir) : glm::vec3(0, 1, 0);
    if (spreadDeg <= 0.1f) return axis;

    float maxAngle = glm::radians(std::clamp(spreadDeg, 0.0f, 180.0f));
    float cosMin = std::cos(maxAngle);
    float cosTheta = glm::mix(cosMin, 1.0f, rng.Next01());
    float sinTheta = std::sqrt(std::max(0.0f, 1.0f - cosTheta * cosTheta));
    float phi = rng.Next01() * 2.0f * kPi;

    glm::vec3 up = (std::abs(axis.y) < 0.99f) ? glm::vec3(0, 1, 0) : glm::vec3(1, 0, 0);
    glm::vec3 tangent = glm::normalize(glm::cross(up, axis));
    glm::vec3 bitan = glm::cross(axis, tangent);
    return glm::normalize(axis * cosTheta + (tangent * std::cos(phi) + bitan * std::sin(phi)) * sinTheta);
}

} // namespace

// -----------------------------------------------------------------------------
// VfxManager::Impl
// -----------------------------------------------------------------------------

struct VfxManager::Impl {
    GLuint instancedProg = 0;
    GLuint ribbonProg    = 0;

    GLuint instanceVbo = 0;
    GLuint ribbonVao   = 0;
    GLuint ribbonVbo   = 0;
    GLuint whiteTex    = 0;

    std::unordered_map<std::string, VfxMeshGpu> meshes;
    std::unordered_map<std::string, GLuint>     textures;
    std::unordered_map<std::string, GLuint>     customProgs;
    std::unordered_map<WorldEntityKey, SystemRuntime, WorldEntityKeyHash> runtimes;

    std::vector<InstanceGpuData> scratchInstances;
    std::vector<RibbonGpuVertex> scratchRibbonVerts;
    std::vector<PendingSubSpawn> scratchSubSpawns;
    float globalTime = 0.0f;
    int maxLiveParticles = GraphicsSettings::kMaxParticleLimit;
    int liveParticles = 0; // Recounted every Update, then bumped by each spawn

    bool InitGpu() {
        instancedProg = CompileVfxShader(kVfxInstancedVertSrc, kVfxAnimeFragSrc, "VfxInstanced");
        ribbonProg    = CompileVfxShader(kVfxRibbonVertSrc, kVfxAnimeFragSrc, "VfxRibbon");
        if (!instancedProg || !ribbonProg) return false;

        glGenBuffers(1, &instanceVbo);
        glBindBuffer(GL_ARRAY_BUFFER, instanceVbo);
        glBufferData(GL_ARRAY_BUFFER, sizeof(InstanceGpuData) * 4096, nullptr, GL_STREAM_DRAW);

        // Dynamic Ribbon VAO/VBO
        glGenVertexArrays(1, &ribbonVao);
        glGenBuffers(1, &ribbonVbo);
        glBindVertexArray(ribbonVao);
        glBindBuffer(GL_ARRAY_BUFFER, ribbonVbo);
        glBufferData(GL_ARRAY_BUFFER, sizeof(RibbonGpuVertex) * 512, nullptr, GL_STREAM_DRAW);
        constexpr GLsizei rStride = sizeof(RibbonGpuVertex);
        glEnableVertexAttribArray(0);
        glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, rStride, reinterpret_cast<void*>(offsetof(RibbonGpuVertex, pos)));
        glEnableVertexAttribArray(1);
        glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, rStride, reinterpret_cast<void*>(offsetof(RibbonGpuVertex, uv)));
        glEnableVertexAttribArray(2);
        glVertexAttribPointer(2, 4, GL_FLOAT, GL_FALSE, rStride, reinterpret_cast<void*>(offsetof(RibbonGpuVertex, hdrColor)));
        glEnableVertexAttribArray(3);
        glVertexAttribPointer(3, 4, GL_FLOAT, GL_FALSE, rStride, reinterpret_cast<void*>(offsetof(RibbonGpuVertex, extra)));
        glBindVertexArray(0);

        const uint32_t white = 0xFFFFFFFFu;
        glGenTextures(1, &whiteTex);
        glBindTexture(GL_TEXTURE_2D, whiteTex);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, &white);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);

        // Built-in procedural instanced meshes
        meshes["__quad__"]      = CreateBillboardQuad(instanceVbo);
        meshes["__ring__"]      = CreateShockwaveRing(instanceVbo);
        meshes["__slash_arc__"] = CreateSlashArcMesh(instanceVbo);
        meshes["__shard__"]     = CreateShardMesh(instanceVbo);
        meshes["__rune__"]      = CreateShockwaveRing(instanceVbo, 6); // Hexagonal anime magic rune!
        meshes["__sphere__"]    = CreateSphereMesh(instanceVbo);
        return true;
    }

    void ShutdownGpu() {
        for (auto& [k, m] : meshes) m.Destroy();
        meshes.clear();
        for (auto& [k, t] : textures) { if (t) glDeleteTextures(1, &t); }
        textures.clear();
        for (auto& [k, p] : customProgs) { if (p) glDeleteProgram(p); }
        customProgs.clear();
        if (whiteTex)      { glDeleteTextures(1, &whiteTex); whiteTex = 0; }
        if (ribbonVbo)     { glDeleteBuffers(1, &ribbonVbo); ribbonVbo = 0; }
        if (ribbonVao)     { glDeleteVertexArrays(1, &ribbonVao); ribbonVao = 0; }
        if (instanceVbo)   { glDeleteBuffers(1, &instanceVbo); instanceVbo = 0; }
        if (ribbonProg)    { glDeleteProgram(ribbonProg); ribbonProg = 0; }
        if (instancedProg) { glDeleteProgram(instancedProg); instancedProg = 0; }
        runtimes.clear();
    }

    VfxMeshGpu* GetOrLoadMesh(const std::string& path, AnimationManager* anim) {
        std::string key = path.empty() ? "__slash_arc__" : path;
        auto it = meshes.find(key);
        if (it != meshes.end()) return (it->second.vao != 0) ? &it->second : &meshes["__slash_arc__"];

        // Load external .glb triangles via AnimationManager's cgltf loader
        if (anim) {
            std::vector<glm::vec3> pos, norm;
            std::vector<glm::vec2> uv;
            std::vector<uint32_t> idx;
            if (anim->GetStaticMeshTriangles(key, pos, norm, uv, idx) && !pos.empty() && !idx.empty()) {
                std::vector<BaseMeshVertex> verts(pos.size());
                for (size_t i = 0; i < pos.size(); ++i) {
                    verts[i] = {pos[i], i < norm.size() ? norm[i] : glm::vec3(0,1,0), i < uv.size() ? uv[i] : glm::vec2(0)};
                }
                meshes[key] = BuildInstancedMeshGpu(verts, idx, instanceVbo);
                return &meshes[key];
            }
        }
        meshes[key] = VfxMeshGpu{};
        return &meshes["__slash_arc__"];
    }

    GLuint GetOrLoadTexture(const std::string& path) {
        if (path.empty()) return 0;
        auto it = textures.find(path);
        if (it != textures.end()) return it->second;

        stbi_set_flip_vertically_on_load(1);
        int w = 0, h = 0, comp = 0;
        unsigned char* pix = stbi_load(path.c_str(), &w, &h, &comp, 4);
        GLuint tex = 0;
        if (pix) {
            glGenTextures(1, &tex);
            glBindTexture(GL_TEXTURE_2D, tex);
            glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, pix);
            glGenerateMipmap(GL_TEXTURE_2D);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
            stbi_image_free(pix);
        } else {
            Logger::Error("Failed to load VFX texture: " + path);
        }
        textures[path] = tex;
        return tex;
    }

    GLuint GetProgramForEmitter(const VfxEmitterConfig& cfg, bool isRibbon) {
        GLuint fallback = isRibbon ? ribbonProg : instancedProg;
        if (cfg.customFragPath.empty()) return fallback;

        std::string key = cfg.customFragPath + (isRibbon ? "|rib" : "|inst");
        auto it = customProgs.find(key);
        if (it != customProgs.end()) return it->second ? it->second : fallback;

        std::string fragSrc;
        if (!ReadTextFile(cfg.customFragPath, fragSrc)) {
            Logger::Error("VFX custom .frag not found: " + cfg.customFragPath);
            customProgs[key] = 0;
            return fallback;
        }
        GLuint prog = CompileVfxShader(isRibbon ? kVfxRibbonVertSrc : kVfxInstancedVertSrc, fragSrc.c_str(), key);
        customProgs[key] = prog;
        return prog ? prog : fallback;
    }

    glm::mat4 ResolveEmitterWorldMatrix(World& world, entt::entity e, const VfxSystemComponent& sys, AnimationManager* anim) const {
        glm::mat4 base(1.0f);
        bool usedBone = false;

        if (!sys.attachBone.empty() && anim) {
            entt::entity parent = world.Registry().get<HierarchyComponent>(e).parent;
            if (world.IsValid(parent) && anim->GetBoneWorldMatrix(world, parent, sys.attachBone, base)) {
                usedBone = true;
            }
        }
        if (!usedBone) {
            base = world.GetWorldMatrix(e);
        }
        return base * glm::translate(glm::mat4(1.0f), sys.localOffset);
    }

    void SpawnParticle(
        EmitterRuntime& rt,
        const VfxEmitterConfig& cfg,
        FastRng& rng,
        const glm::mat4& emitterWorld,
        const glm::vec3* overridePos,
        const glm::vec3* overrideDir,
        AnimationManager* anim
    ) {
        rt.Reserve(cfg.maxParticles);
        if (rt.activeCount >= rt.capacity || liveParticles >= maxLiveParticles) return;
        ++liveParticles;

        glm::vec3 spawnPos(0.0f);
        glm::vec3 shapeNormal = cfg.baseDirection;

        if (overridePos) {
            spawnPos = *overridePos;
            if (overrideDir) shapeNormal = *overrideDir;
        } else {
            glm::vec3 localOffset(0.0f);
            switch (cfg.shape) {
                case VfxSpawnShape::Point:
                    break;
                case VfxSpawnShape::Sphere: {
                    glm::vec3 dir = RandomDirectionCone(rng, {0,1,0}, 180.0f);
                    float r = cfg.shapeRadius * std::cbrt(rng.Next01());
                    localOffset = dir * r;
                    shapeNormal = dir;
                    break;
                }
                case VfxSpawnShape::Box:
                    localOffset = glm::vec3(
                        rng.Range(-cfg.shapeBoxExtents.x, cfg.shapeBoxExtents.x),
                        rng.Range(-cfg.shapeBoxExtents.y, cfg.shapeBoxExtents.y),
                        rng.Range(-cfg.shapeBoxExtents.z, cfg.shapeBoxExtents.z)
                    );
                    break;
                case VfxSpawnShape::Cone: {
                    float a = rng.Next01() * 2.0f * kPi;
                    float r = cfg.shapeRadius * std::sqrt(rng.Next01());
                    localOffset = glm::vec3(std::cos(a) * r, 0.0f, std::sin(a) * r);
                    shapeNormal = RandomDirectionCone(rng, cfg.baseDirection, cfg.coneAngleDeg);
                    break;
                }
                case VfxSpawnShape::Torus: {
                    float a = rng.Next01() * 2.0f * kPi;
                    float b = rng.Next01() * 2.0f * kPi;
                    float tube = cfg.shapeInnerRadius * std::sqrt(rng.Next01());
                    float r = cfg.shapeRadius + std::cos(b) * tube;
                    localOffset = glm::vec3(std::cos(a) * r, std::sin(b) * tube, std::sin(a) * r);
                    break;
                }
                case VfxSpawnShape::MeshSurface: {
                    VfxMeshGpu* mesh = GetOrLoadMesh(cfg.shapeMeshPath.empty() ? cfg.meshPath : cfg.shapeMeshPath, anim);
                    if (mesh && !mesh->surfacePoints.empty()) {
                        size_t idx = rng.NextU32() % mesh->surfacePoints.size();
                        localOffset = mesh->surfacePoints[idx] * cfg.shapeRadius;
                    }
                    break;
                }
            }
            spawnPos = glm::vec3(emitterWorld * glm::vec4(localOffset, 1.0f));
            shapeNormal = glm::normalize(glm::mat3(emitterWorld) * shapeNormal);
        }

        glm::vec3 velDir = RandomDirectionCone(rng, shapeNormal, cfg.dirSpreadDeg);
        float speed = rng.Range(cfg.speedMin, cfg.speedMax);
        glm::vec3 vel = velDir * speed;

        int i = rt.activeCount++;
        rt.posX[i] = spawnPos.x; rt.posY[i] = spawnPos.y; rt.posZ[i] = spawnPos.z;
        rt.velX[i] = vel.x;      rt.velY[i] = vel.y;      rt.velZ[i] = vel.z;
        rt.rotX[i] = glm::radians(rng.Range(cfg.rotationMin.x, cfg.rotationMax.x));
        rt.rotY[i] = glm::radians(rng.Range(cfg.rotationMin.y, cfg.rotationMax.y));
        rt.rotZ[i] = glm::radians(rng.Range(cfg.rotationMin.z, cfg.rotationMax.z));
        rt.angVelX[i] = glm::radians(rng.Range(cfg.angVelMin.x, cfg.angVelMax.x));
        rt.angVelY[i] = glm::radians(rng.Range(cfg.angVelMin.y, cfg.angVelMax.y));
        rt.angVelZ[i] = glm::radians(rng.Range(cfg.angVelMin.z, cfg.angVelMax.z));
        rt.age[i] = 0.0f;
        rt.lifetime[i] = std::max(0.02f, rng.Range(cfg.lifetimeMin, cfg.lifetimeMax));
        rt.initSize[i] = rng.Range(cfg.sizeMin, cfg.sizeMax);
        rt.seed[i] = rng.Next01();

        if (cfg.subEmitterTrigger == VfxSubEmitterTrigger::OnSpawn && !cfg.subEmitterTarget.empty()) {
            scratchSubSpawns.push_back({cfg.subEmitterTarget, spawnPos, shapeNormal, cfg.subEmitterCount});
        }
    }

    float ReadFloatParam(const VfxSystemComponent& sys, const std::string& name, float fallback) const {
        if (name.empty()) return fallback;
        auto it = sys.params.find(name);
        if (it != sys.params.end() && it->second.type == VfxParamType::Float) return it->second.f;
        return fallback;
    }

    glm::vec3 ReadVec3Param(const VfxSystemComponent& sys, const std::string& name, const glm::vec3& fallback) const {
        if (name.empty()) return fallback;
        auto it = sys.params.find(name);
        if (it != sys.params.end() && (it->second.type == VfxParamType::Vector3 || it->second.type == VfxParamType::Color3)) {
            return it->second.v;
        }
        return fallback;
    }

    void ApplyBlendMode(VfxBlendMode mode) const {
        glEnable(GL_BLEND);
        switch (mode) {
            case VfxBlendMode::Additive:      glBlendFunc(GL_SRC_ALPHA, GL_ONE); break;
            case VfxBlendMode::Alpha:         glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA); break;
            case VfxBlendMode::Premultiplied: glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA); break;
        }
    }

    void UploadCommonFragUniforms(
        GLuint prog,
        const VfxEmitterConfig& cfg,
        const VfxSystemComponent& sys,
        GLuint mainTex,
        GLuint depthTex,
        int vpW,
        int vpH,
        float elapsedTime
    ) const {
        auto set1i = [&](const char* n, int v)   { if (GLint l = glGetUniformLocation(prog, n); l >= 0) glUniform1i(l, v); };
        auto set1f = [&](const char* n, float v) { if (GLint l = glGetUniformLocation(prog, n); l >= 0) glUniform1f(l, v); };
        auto set2f = [&](const char* n, const glm::vec2& v) { if (GLint l = glGetUniformLocation(prog, n); l >= 0) glUniform2fv(l, 1, glm::value_ptr(v)); };
        auto set3f = [&](const char* n, const glm::vec3& v) { if (GLint l = glGetUniformLocation(prog, n); l >= 0) glUniform3fv(l, 1, glm::value_ptr(v)); };

        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, mainTex ? mainTex : whiteTex);
        glActiveTexture(GL_TEXTURE1);
        glBindTexture(GL_TEXTURE_2D, depthTex ? depthTex : whiteTex);

        set1i("uMainTex", 0);
        set1i("uDepthTex", 1);
        set1i("uHasTexture", mainTex != 0 ? 1 : 0);
        set2f("uInvViewport", glm::vec2(1.0f / std::max(1, vpW), 1.0f / std::max(1, vpH)));
        set2f("uNearFar", glm::vec2(0.1f, 400.0f));
        set1f("uSoftFade", cfg.softFadeDistance);
        set2f("uUvScroll", cfg.uvScroll);
        set1f("uTime", elapsedTime);
        set1i("uRendererMode", static_cast<int>(cfg.rendererType));
        set1i("uProceduralShape", cfg.proceduralShape);
        set1i("uDissolveEnabled", cfg.dissolveEnabled ? 1 : 0);
        set1f("uDissolveEdgeWidth", cfg.dissolveEdgeWidth);
        set3f("uDissolveEdgeColor", cfg.dissolveEdgeColor);
        set1f("uEmissiveBoost", ReadFloatParam(sys, cfg.emissiveParamName, cfg.emissiveBoost));
        set1i("uPremultiplied", cfg.blendMode == VfxBlendMode::Premultiplied ? 1 : 0);

        // Bind any SetParam values as `uParam_<Name>` for custom user VFX .frag shaders
        for (const auto& [pName, pVal] : sys.params) {
            std::string uName = "uParam_" + pName;
            GLint loc = glGetUniformLocation(prog, uName.c_str());
            if (loc < 0) continue;
            if (pVal.type == VfxParamType::Float) glUniform1f(loc, pVal.f);
            else glUniform3fv(loc, 1, glm::value_ptr(pVal.v));
        }
    }
};

// -----------------------------------------------------------------------------
// VfxManager Public Interface
// -----------------------------------------------------------------------------

VfxManager::VfxManager() : m_impl(std::make_unique<Impl>()) {}
VfxManager::~VfxManager() { Shutdown(); }

bool VfxManager::Init() { return m_impl->InitGpu(); }
void VfxManager::Shutdown() { if (m_impl) m_impl->ShutdownGpu(); }

void VfxManager::ReloadShaders() {
    for (auto& [k, p] : m_impl->customProgs) {
        if (p) glDeleteProgram(p);
    }
    m_impl->customProgs.clear();
}

void VfxManager::ReloadAsset(const std::string& path) {
    if (const auto it = m_impl->textures.find(path); it != m_impl->textures.end()) {
        if (it->second) glDeleteTextures(1, &it->second);
        m_impl->textures.erase(it);
    }
    if (const auto it = m_impl->meshes.find(path); it != m_impl->meshes.end() && !path.starts_with("__")) {
        it->second.Destroy();
        m_impl->meshes.erase(it);
    }
}

void VfxManager::ClearAssetCache() {
    for (auto& [path, texture] : m_impl->textures) if (texture) glDeleteTextures(1, &texture);
    m_impl->textures.clear();
    std::erase_if(m_impl->meshes, [](auto& entry) {
        if (entry.first.starts_with("__")) return false; // Built-in shapes
        entry.second.Destroy();
        return true;
    });
    ReloadShaders();
}

void VfxManager::SetMaxParticles(int maxParticles) { m_impl->maxLiveParticles = std::max(0, maxParticles); }

void VfxManager::ClearWorldRuntime(const World* world) {
    for (auto it = m_impl->runtimes.begin(); it != m_impl->runtimes.end(); ) {
        if (it->first.world == world) it = m_impl->runtimes.erase(it);
        else ++it;
    }
}

void VfxManager::Play(World& world, entt::entity e) {
    if (!world.IsValid(e)) return;
    if (auto* sys = world.Registry().try_get<VfxSystemComponent>(e)) {
        sys->playing = true;
        auto& rt = m_impl->runtimes[WorldEntityKey{&world, e}];
        rt.emitting = true;
    }
}

void VfxManager::Stop(World& world, entt::entity e) {
    if (!world.IsValid(e)) return;
    if (auto* sys = world.Registry().try_get<VfxSystemComponent>(e)) {
        sys->playing = false;
        auto& rt = m_impl->runtimes[WorldEntityKey{&world, e}];
        rt.emitting = false;
    }
}

void VfxManager::Clear(World& world, entt::entity e) {
    auto it = m_impl->runtimes.find(WorldEntityKey{&world, e});
    if (it != m_impl->runtimes.end()) {
        it->second.ClearAll();
    }
}

void VfxManager::Reset(World& world, entt::entity e) {
    Clear(world, e);
    Play(world, e);
}

void VfxManager::Burst(World& world, entt::entity e, int count, const std::string& emitterName) {
    if (!world.IsValid(e) || count <= 0) return;
    auto* sys = world.Registry().try_get<VfxSystemComponent>(e);
    if (!sys) return;

    auto& rt = m_impl->runtimes[WorldEntityKey{&world, e}];
    rt.EnsureEmitterCount(sys->emitters.size());
    glm::mat4 emitterWorld = m_impl->ResolveEmitterWorldMatrix(world, e, *sys, nullptr);

    for (size_t idx = 0; idx < sys->emitters.size(); ++idx) {
        const auto& cfg = sys->emitters[idx];
        if (!cfg.enabled || cfg.rendererType == VfxRendererType::Ribbon) continue;
        if (!emitterName.empty() && cfg.name != emitterName) continue;

        float scale = std::max(0.0f, m_impl->ReadFloatParam(*sys, cfg.burstScaleParamName, 1.0f));
        int finalCount = std::max(1, static_cast<int>(std::round(count * scale)));
        for (int k = 0; k < finalCount; ++k) {
            m_impl->SpawnParticle(rt.emitters[idx], cfg, rt.rng, emitterWorld, nullptr, nullptr, nullptr);
        }
    }
}

void VfxManager::SetParam(World& world, entt::entity e, const std::string& name, const VfxParamValue& val) {
    if (!world.IsValid(e) || name.empty()) return;
    if (auto* sys = world.Registry().try_get<VfxSystemComponent>(e)) {
        sys->params[name] = val;
    }
}

entt::entity VfxManager::SpawnPreset(World& world, const std::string& pathOrName, const glm::mat4& worldCFrame) {
    VfxSystemComponent loaded;
    if (!LoadVfxPresetFile(pathOrName, loaded)) {
        loaded = CreateImpactExplosionPreset();
    }
    loaded.playing = true;
    loaded.looping = false;
    loaded.autoDestroy = true;

    entt::entity e = world.CreateInstance(ClassType::VfxSystem, "VfxPreset", world.GetWorkspace());
    world.Registry().get<VfxSystemComponent>(e) = std::move(loaded);

    glm::vec3 pos = glm::vec3(worldCFrame[3]);
    glm::quat rot = glm::normalize(glm::quat_cast(glm::mat3(worldCFrame)));
    world.SetWorldTransform(e, pos, rot);
    world.UpdateTransforms();

    auto& rt = m_impl->runtimes[WorldEntityKey{&world, e}];
    rt.ClearAll();
    rt.emitting = true;
    return e;
}

int VfxManager::GetTotalActiveParticles(const World& world, entt::entity e) const {
    auto it = m_impl->runtimes.find(WorldEntityKey{&world, e});
    return (it != m_impl->runtimes.end()) ? it->second.TotalActive() : 0;
}

void VfxManager::Update(World& world, float dt, const PhysicsWorld* physics, AnimationManager* anim) {
    dt = std::clamp(dt, 0.0f, 0.05f);
    m_impl->globalTime += dt;
    m_impl->liveParticles = 0;
    for (const auto& [key, rt] : m_impl->runtimes) {
        if (key.world != &world) continue;
        for (const auto& er : rt.emitters) m_impl->liveParticles += er.activeCount; // Not ribbon points
    }

    std::vector<entt::entity> toDestroy;
    auto view = world.Registry().view<VfxSystemComponent>();

    for (entt::entity e : view) {
        if (!world.IsDescendantOf(e, world.GetWorkspace())) continue;

        auto& sys = view.get<VfxSystemComponent>(e);
        auto& rt  = m_impl->runtimes[WorldEntityKey{&world, e}];
        rt.EnsureEmitterCount(sys.emitters.size());

        const glm::mat4 emitterWorld = m_impl->ResolveEmitterWorldMatrix(world, e, sys, anim);
        const glm::vec3 emitterPos   = glm::vec3(emitterWorld[3]);

        float prevSysTime = rt.systemTime;
        if (sys.playing) {
            rt.emitting = true;
            rt.systemTime += dt;
            if (sys.duration > 0.05f && rt.systemTime >= sys.duration) {
                if (sys.looping) {
                    rt.systemTime = std::fmod(rt.systemTime, sys.duration);
                    for (auto& er : rt.emitters) er.burstCyclesFired.clear();
                } else {
                    rt.emitting = false;
                }
            }
        } else {
            rt.emitting = false;
        }

        m_impl->scratchSubSpawns.clear();

        // Simulate each emitter layer in SoA layout
        for (size_t ei = 0; ei < sys.emitters.size(); ++ei) {
            const auto& cfg = sys.emitters[ei];
            auto& er = rt.emitters[ei];

            // --- Ribbon / Trail Emitter ---
            if (cfg.rendererType == VfxRendererType::Ribbon) {
                for (size_t r = 0; r < er.ribbon.size(); ) {
                    er.ribbon[r].age += dt;
                    if (er.ribbon[r].age >= er.ribbon[r].lifetime) {
                        er.ribbon.erase(er.ribbon.begin() + static_cast<ptrdiff_t>(r));
                    } else {
                        ++r;
                    }
                }
                if (cfg.enabled && rt.emitting) {
                    float dist = er.hasLastRibbonPos ? glm::length(emitterPos - er.lastRibbonPos) : cfg.ribbonMinSegmentDist + 1.0f;
                    if (dist >= cfg.ribbonMinSegmentDist) {
                        if (er.hasLastRibbonPos) er.totalRibbonDist += dist;
                        RibbonPoint pt;
                        pt.pos = emitterPos;
                        pt.axis = cfg.ribbonUseCustomAxis
                            ? glm::normalize(glm::mat3(emitterWorld) * cfg.ribbonCustomAxis)
                            : glm::vec3(0.0f, 1.0f, 0.0f);
                        pt.age = 0.0f;
                        pt.lifetime = std::max(0.05f, cfg.lifetimeMax);
                        pt.width = cfg.ribbonWidth;
                        pt.distAccum = er.totalRibbonDist;
                        er.ribbon.push_back(pt);
                        if (static_cast<int>(er.ribbon.size()) > cfg.ribbonMaxPoints) {
                            er.ribbon.erase(er.ribbon.begin());
                        }
                        er.lastRibbonPos = emitterPos;
                        er.hasLastRibbonPos = true;
                    }
                } else {
                    er.hasLastRibbonPos = false;
                }
                continue;
            }

            // --- Sprite / Mesh / Ring SoA Simulation ---
            er.Reserve(cfg.maxParticles);

            if (cfg.enabled && rt.emitting) {
                // Continuous rate spawn
                if (cfg.spawnRate > 0.0f) {
                    er.spawnAccum += cfg.spawnRate * dt;
                    int toSpawn = static_cast<int>(er.spawnAccum);
                    er.spawnAccum -= static_cast<float>(toSpawn);
                    for (int s = 0; s < toSpawn; ++s) {
                        m_impl->SpawnParticle(er, cfg, rt.rng, emitterWorld, nullptr, nullptr, anim);
                    }
                }

                // Timed Bursts ({time, count, cycles, interval})
                if (er.burstCyclesFired.size() != cfg.bursts.size()) {
                    er.burstCyclesFired.assign(cfg.bursts.size(), 0);
                }
                float burstScale = std::max(0.0f, m_impl->ReadFloatParam(sys, cfg.burstScaleParamName, 1.0f));
                for (size_t bi = 0; bi < cfg.bursts.size(); ++bi) {
                    const auto& b = cfg.bursts[bi];
                    int& fired = er.burstCyclesFired[bi];
                    if (b.cycles > 0 && fired >= b.cycles) continue;
                    float nextTime = b.time + static_cast<float>(fired) * std::max(0.01f, b.interval);
                    if (rt.systemTime >= nextTime && (prevSysTime <= nextTime || fired == 0)) {
                        ++fired;
                        int cnt = std::max(1, static_cast<int>(std::round(b.count * burstScale)));
                        for (int k = 0; k < cnt; ++k) {
                            m_impl->SpawnParticle(er, cfg, rt.rng, emitterWorld, nullptr, nullptr, anim);
                        }
                    }
                }
            }

            // Dynamic parameter overrides for forces
            glm::vec3 attractorPos = m_impl->ReadVec3Param(sys, cfg.attractorParamName, cfg.attractorPos);
            bool attractorActive   = cfg.useAttractor || (!cfg.attractorParamName.empty() && sys.params.contains(cfg.attractorParamName));
            float vortexStrength   = m_impl->ReadFloatParam(sys, cfg.vortexParamName, cfg.vortexStrength);
            glm::vec3 vortexAxis   = (glm::length(cfg.vortexAxis) > 1e-4f) ? glm::normalize(cfg.vortexAxis) : glm::vec3(0,1,0);
            float dragFactor       = cfg.useDrag ? std::exp(-std::max(0.0f, cfg.drag) * dt) : 1.0f;

            // Tight cache-friendly SoA update loop
            for (int i = 0; i < er.activeCount; ) {
                er.age[i] += dt;
                if (er.age[i] >= er.lifetime[i]) {
                    if (cfg.subEmitterTrigger == VfxSubEmitterTrigger::OnDeath && !cfg.subEmitterTarget.empty()) {
                        m_impl->scratchSubSpawns.push_back({
                            cfg.subEmitterTarget,
                            {er.posX[i], er.posY[i], er.posZ[i]},
                            {0.0f, 1.0f, 0.0f},
                            cfg.subEmitterCount
                        });
                    }
                    er.KillAt(i);
                    continue;
                }

                glm::vec3 pos(er.posX[i], er.posY[i], er.posZ[i]);
                glm::vec3 vel(er.velX[i], er.velY[i], er.velZ[i]);

                if (cfg.useGravity) vel += cfg.gravity * dt;

                if (cfg.useCurlNoise) {
                    glm::vec3 samplePt = pos * cfg.curlFrequency + glm::vec3(0.0f, m_impl->globalTime * cfg.curlScrollSpeed, er.seed[i] * 5.0f);
                    vel += SampleCurlNoise3D(samplePt) * (cfg.curlStrength * dt);
                }

                if (attractorActive) {
                    glm::vec3 toAttr = attractorPos - pos;
                    float dist = glm::length(toAttr);
                    if (dist > 0.08f && dist < cfg.attractorRadius) {
                        float falloff = 1.0f - (dist / cfg.attractorRadius);
                        vel += (toAttr / dist) * (cfg.attractorStrength * falloff * dt);
                    }
                }

                if (cfg.useVortex) {
                    glm::vec3 rel = pos - emitterPos;
                    glm::vec3 radial = rel - vortexAxis * glm::dot(rel, vortexAxis);
                    float rLen = glm::length(radial);
                    if (rLen > 0.04f) {
                        glm::vec3 radialDir = radial / rLen;
                        glm::vec3 tangent = glm::cross(vortexAxis, radialDir);
                        vel += (tangent * vortexStrength - radialDir * cfg.vortexPull) * dt;
                    }
                }

                if (cfg.useDrag) vel *= dragFactor;

                glm::vec3 nextPos = pos + vel * dt;

                // Optional Jolt Physics raycast collision (bouncing sparks & debris!)
                if (cfg.usePhysicsCollision && physics && physics->IsRunning()) {
                    glm::vec3 step = nextPos - pos;
                    if (glm::dot(step, step) > 1e-8f) {
                        if (auto hit = physics->Raycast(world, pos, step)) {
                            if (cfg.subEmitterTrigger == VfxSubEmitterTrigger::OnCollision && !cfg.subEmitterTarget.empty()) {
                                m_impl->scratchSubSpawns.push_back({
                                    cfg.subEmitterTarget,
                                    hit->position + hit->normal * 0.04f,
                                    hit->normal,
                                    cfg.subEmitterCount
                                });
                            }
                            if (cfg.killOnHit) {
                                er.KillAt(i);
                                continue;
                            }
                            nextPos = hit->position + hit->normal * 0.03f;
                            float vn = glm::dot(vel, hit->normal);
                            if (vn < 0.0f) {
                                glm::vec3 normalComp = hit->normal * vn;
                                glm::vec3 tangentComp = vel - normalComp;
                                vel = tangentComp * std::clamp(1.0f - cfg.friction, 0.0f, 1.0f)
                                    - normalComp * std::clamp(cfg.bounce, 0.0f, 1.2f);
                            }
                        }
                    }
                }

                er.posX[i] = nextPos.x; er.posY[i] = nextPos.y; er.posZ[i] = nextPos.z;
                er.velX[i] = vel.x;     er.velY[i] = vel.y;     er.velZ[i] = vel.z;
                er.rotX[i] += er.angVelX[i] * dt;
                er.rotY[i] += er.angVelY[i] * dt;
                er.rotZ[i] += er.angVelZ[i] * dt;
                ++i;
            }
        }

        // Flush queued Sub-Emitter bursts safely after emitter update pass
        for (const auto& sub : m_impl->scratchSubSpawns) {
            for (size_t ti = 0; ti < sys.emitters.size(); ++ti) {
                if (sys.emitters[ti].name == sub.targetName && sys.emitters[ti].enabled) {
                    for (int k = 0; k < sub.count; ++k) {
                        m_impl->SpawnParticle(rt.emitters[ti], sys.emitters[ti], rt.rng,
                                              emitterWorld, &sub.pos, &sub.normal, anim);
                    }
                    break;
                }
            }
        }

        // Auto-destroy completed one-shot SpawnPreset systems
        if (sys.autoDestroy && !rt.emitting && rt.TotalActive() == 0) {
            toDestroy.push_back(e);
        }
    }

    for (entt::entity dead : toDestroy) {
        m_impl->runtimes.erase(WorldEntityKey{&world, dead});
        world.DestroyEntity(dead);
    }
}

void VfxManager::Render(
    World& world,
    const glm::mat4& view,
    const glm::mat4& projection,
    const glm::vec3& cameraPos,
    GLuint sceneDepthCopyTex,
    int viewportW,
    int viewportH,
    float elapsedTime,
    AnimationManager* anim
) {
    if (!m_impl->instancedProg) return;

    GLint activeFbo = 0;
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &activeFbo);
    const bool hasPickingTarget = (activeFbo != 0);

    // Mask out EntityID attachment (index 1) so VFX never block editor click-picking!
    if (hasPickingTarget) {
        glColorMaski(1, GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
    }
    glEnable(GL_DEPTH_TEST);
    glDepthMask(GL_FALSE); // Read depth, don't write depth for transparent glowing VFX
    glDisable(GL_CULL_FACE);

    const glm::mat4 viewProj = projection * view;
    const glm::vec3 camRight(view[0][0], view[1][0], view[2][0]);
    const glm::vec3 camUp(view[0][1], view[1][1], view[2][1]);

    auto viewSys = world.Registry().view<VfxSystemComponent>();
    for (entt::entity e : viewSys) {
        if (!world.IsDescendantOf(e, world.GetWorkspace())) continue;

        auto it = m_impl->runtimes.find(WorldEntityKey{&world, e});
        if (it == m_impl->runtimes.end()) continue;

        const auto& sys = viewSys.get<VfxSystemComponent>(e);
        const auto& rt  = it->second;
        if (rt.emitters.size() != sys.emitters.size()) continue;

        for (size_t ei = 0; ei < sys.emitters.size(); ++ei) {
            const auto& cfg = sys.emitters[ei];
            const auto& er  = rt.emitters[ei];
            if (!cfg.enabled) continue;

            glm::vec3 colorMult = m_impl->ReadVec3Param(sys, cfg.colorParamName, glm::vec3(1.0f));
            GLuint tex = m_impl->GetOrLoadTexture(cfg.texturePath);
            m_impl->ApplyBlendMode(cfg.blendMode);

            // --- Ribbon / Trail Single-Call Triangle Strip ---
            if (cfg.rendererType == VfxRendererType::Ribbon) {
                if (er.ribbon.size() < 2) continue;

                m_impl->scratchRibbonVerts.clear();
                m_impl->scratchRibbonVerts.reserve(er.ribbon.size() * 2);

                for (size_t r = 0; r < er.ribbon.size(); ++r) {
                    const auto& pt = er.ribbon[r];
                    float age01 = std::clamp(pt.age / pt.lifetime, 0.0f, 1.0f);

                    glm::vec3 tangent(0.0f, 0.0f, 1.0f);
                    if (r + 1 < er.ribbon.size()) tangent = er.ribbon[r + 1].pos - pt.pos;
                    else if (r > 0) tangent = pt.pos - er.ribbon[r - 1].pos;
                    if (glm::length(tangent) < 1e-4f) tangent = glm::vec3(0, 0, 1);
                    else tangent = glm::normalize(tangent);

                    glm::vec3 side;
                    if (cfg.ribbonUseCustomAxis) {
                        side = pt.axis;
                    } else {
                        glm::vec3 toCam = glm::normalize(cameraPos - pt.pos);
                        side = glm::cross(tangent, toCam);
                        if (glm::length(side) < 1e-4f) side = camRight;
                        else side = glm::normalize(side);
                    }

                    float halfW = pt.width * 0.5f * EvaluateCurve(cfg.sizeOverLife, age01, 1.0f);
                    glm::vec4 col = EvaluateGradient(cfg.colorOverLife, age01);
                    col.r *= colorMult.r; col.g *= colorMult.g; col.b *= colorMult.b;
                    float diss = EvaluateCurve(cfg.dissolveOverLife, age01, 0.0f);
                    float u = pt.distAccum * cfg.ribbonUvTile;

                    m_impl->scratchRibbonVerts.push_back({pt.pos - side * halfW, {u, 0.0f}, col, {age01, diss, 0.5f, 0.0f}});
                    m_impl->scratchRibbonVerts.push_back({pt.pos + side * halfW, {u, 1.0f}, col, {age01, diss, 0.5f, 0.0f}});
                }

                GLuint prog = m_impl->GetProgramForEmitter(cfg, true);
                glUseProgram(prog);
                glUniformMatrix4fv(glGetUniformLocation(prog, "uViewProj"), 1, GL_FALSE, glm::value_ptr(viewProj));
                m_impl->UploadCommonFragUniforms(prog, cfg, sys, tex, sceneDepthCopyTex, viewportW, viewportH, elapsedTime);

                glBindVertexArray(m_impl->ribbonVao);
                glBindBuffer(GL_ARRAY_BUFFER, m_impl->ribbonVbo);
                glBufferData(GL_ARRAY_BUFFER,
                             static_cast<GLsizeiptr>(m_impl->scratchRibbonVerts.size() * sizeof(RibbonGpuVertex)),
                             m_impl->scratchRibbonVerts.data(), GL_STREAM_DRAW);
                glDrawArrays(GL_TRIANGLE_STRIP, 0, static_cast<GLsizei>(m_impl->scratchRibbonVerts.size()));
                continue;
            }

            // --- Instanced Sprite / 3D Mesh / Shockwave Ring (Single glDrawElementsInstanced!) ---
            if (er.activeCount <= 0) continue;

            m_impl->scratchInstances.resize(er.activeCount);
            for (int i = 0; i < er.activeCount; ++i) {
                float age01 = std::clamp(er.age[i] / er.lifetime[i], 0.0f, 1.0f);
                float size  = er.initSize[i] * EvaluateCurve(cfg.sizeOverLife, age01, 1.0f);
                glm::vec4 col = EvaluateGradient(cfg.colorOverLife, age01);
                col.r *= colorMult.r; col.g *= colorMult.g; col.b *= colorMult.b;
                float diss = EvaluateCurve(cfg.dissolveOverLife, age01, 0.0f);
                float flipFrame = (cfg.flipbookRows > 1 || cfg.flipbookCols > 1)
                    ? (er.age[i] * cfg.flipbookFps) : 0.0f;

                auto& dst = m_impl->scratchInstances[i];
                dst.posSize    = glm::vec4(er.posX[i], er.posY[i], er.posZ[i], size);
                dst.velStretch = glm::vec4(er.velX[i], er.velY[i], er.velZ[i], cfg.stretchFactor);
                dst.rotAge     = glm::vec4(er.rotX[i], er.rotY[i], er.rotZ[i], age01);
                dst.hdrColor   = col;
                dst.extra      = glm::vec4(diss, flipFrame, er.seed[i], 0.0f);
            }

            // Orphan & upload instance stream VBO (prevents GPU stalls on Intel UHD)
            glBindBuffer(GL_ARRAY_BUFFER, m_impl->instanceVbo);
            GLsizeiptr bytes = static_cast<GLsizeiptr>(m_impl->scratchInstances.size() * sizeof(InstanceGpuData));
            glBufferData(GL_ARRAY_BUFFER, bytes, nullptr, GL_STREAM_DRAW);
            glBufferSubData(GL_ARRAY_BUFFER, 0, bytes, m_impl->scratchInstances.data());

            VfxMeshGpu* mesh = nullptr;
            if (cfg.rendererType == VfxRendererType::Sprite)    mesh = &m_impl->meshes["__quad__"];
            else if (cfg.rendererType == VfxRendererType::Ring) mesh = &m_impl->meshes["__ring__"];
            else                                                mesh = m_impl->GetOrLoadMesh(cfg.meshPath, anim);
            if (!mesh || mesh->vao == 0) continue;

            GLuint prog = m_impl->GetProgramForEmitter(cfg, false);
            glUseProgram(prog);
            glUniformMatrix4fv(glGetUniformLocation(prog, "uViewProj"), 1, GL_FALSE, glm::value_ptr(viewProj));
            glUniform3fv(glGetUniformLocation(prog, "uCamPos"), 1, glm::value_ptr(cameraPos));
            glUniform3fv(glGetUniformLocation(prog, "uCamRight"), 1, glm::value_ptr(camRight));
            glUniform3fv(glGetUniformLocation(prog, "uCamUp"), 1, glm::value_ptr(camUp));
            glUniform1i(glGetUniformLocation(prog, "uRendererMode"), static_cast<int>(cfg.rendererType));
            glUniform1i(glGetUniformLocation(prog, "uVelocityAligned"), cfg.velocityAligned ? 1 : 0);
            glUniform1i(glGetUniformLocation(prog, "uFlipRows"), std::max(1, cfg.flipbookRows));
            glUniform1i(glGetUniformLocation(prog, "uFlipCols"), std::max(1, cfg.flipbookCols));
            glUniform1f(glGetUniformLocation(prog, "uRingInnerRatio"), cfg.ringInnerRatio);

            m_impl->UploadCommonFragUniforms(prog, cfg, sys, tex, sceneDepthCopyTex, viewportW, viewportH, elapsedTime);

            glBindVertexArray(mesh->vao);
            glDrawElementsInstanced(GL_TRIANGLES, mesh->indexCount, GL_UNSIGNED_INT, nullptr, er.activeCount);
        }
    }

    glActiveTexture(GL_TEXTURE0);
    glBindVertexArray(0);
    glUseProgram(0);
    glDisable(GL_BLEND);
    glDepthMask(GL_TRUE);
    glEnable(GL_CULL_FACE);
    if (hasPickingTarget) {
        glColorMaski(1, GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    }
}

} // namespace velvet
#include "engine/render/SceneRenderer.hpp"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <sstream>

#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp>

#include "engine/core/Log.hpp"
#include "engine/project/Project.hpp"

namespace lego {

namespace {

const char* kCelVertSrc = R"GLSL(#version 330 core
layout (location = 0) in vec3 aPos;
layout (location = 1) in vec3 aNormal;
layout (location = 2) in vec2 aUV;
layout (location = 3) in vec4 aJoints;
layout (location = 4) in vec4 aWeights;

uniform mat4 uModel;
uniform mat4 uViewProj;
uniform mat4 uLightSpace;
uniform int  uIsSkinned;
uniform mat4 uBones[128];

out vec3 vWorldPos;
out vec3 vNormal;
out vec2 vUV;
out vec4 vLightSpacePos;

void main() {
    mat4 skinMat = mat4(1.0);
    if (uIsSkinned != 0) {
        int j0 = clamp(int(aJoints.x + 0.5), 0, 127);
        int j1 = clamp(int(aJoints.y + 0.5), 0, 127);
        int j2 = clamp(int(aJoints.z + 0.5), 0, 127);
        int j3 = clamp(int(aJoints.w + 0.5), 0, 127);
        skinMat = aWeights.x * uBones[j0]
                + aWeights.y * uBones[j1]
                + aWeights.z * uBones[j2]
                + aWeights.w * uBones[j3];
    }

    vec4 localPos    = skinMat * vec4(aPos, 1.0);
    vec3 localNormal = mat3(skinMat) * aNormal;

    vec4 world = uModel * localPos;
    vWorldPos = world.xyz;
    vNormal = normalize(mat3(transpose(inverse(uModel))) * localNormal);
    vUV = aUV;
    vLightSpacePos = uLightSpace * world;
    gl_Position = uViewProj * world;
}
)GLSL";

const char* kCelFragSrc = R"GLSL(#version 330 core
layout (location = 0) out vec4 FragColor;
layout (location = 1) out uint FragEntityID;

in vec3 vWorldPos;
in vec3 vNormal;
in vec2 vUV;
in vec4 vLightSpacePos;

uniform vec3  uColor;
uniform float uAlpha;
uniform vec3  uCamPos;
uniform uint  uEntityID;
uniform int   uSelected;
uniform float uTime;

uniform sampler2D       uAlbedoMap;
uniform sampler2DShadow uShadowMap;

uniform vec3  uSunDir;
uniform vec3  uSunColor;
uniform vec3  uShadowColor;
uniform vec3  uAmbientColor;
uniform int   uCelSteps;
uniform float uCelSmoothness;
uniform vec3  uRimColor;
uniform float uRimStrength;
uniform int   uShadowsEnabled;
uniform int   uFogEnabled;
uniform float uFogStart;
uniform float uFogEnd;
uniform vec3  uFogColor;

float SampleShadow(vec3 N, vec3 L) {
    if (uShadowsEnabled == 0) return 1.0;
    vec3 proj = vLightSpacePos.xyz / max(vLightSpacePos.w, 0.0001);
    proj = proj * 0.5 + 0.5;
    if (proj.z > 1.0 || proj.x < 0.0 || proj.x > 1.0 || proj.y < 0.0 || proj.y > 1.0) {
        return 1.0;
    }
    float ndotl = max(dot(N, L), 0.0);
    float bias = max(0.0022 * (1.0 - ndotl), 0.0007);
    return texture(uShadowMap, vec3(proj.xy, proj.z - bias));
}

void main() {
    vec3 N = normalize(vNormal);
    vec3 V = normalize(uCamPos - vWorldPos);
    vec3 L = normalize(uSunDir);

    vec3 baseCol = uColor * texture(uAlbedoMap, vUV).rgb;

    float shadow = SampleShadow(N, L);
    float halfLambert = clamp(dot(N, L) * 0.5 + 0.5, 0.0, 1.0);
    float lit = min(halfLambert, mix(0.14, 1.0, shadow));

    float levels = float(clamp(uCelSteps, 2, 4)) - 1.0;
    float x = clamp(lit, 0.0, 0.9999) * levels;
    float baseBand = floor(x);
    float frac = fract(x);
    float w = clamp(uCelSmoothness, 0.001, 0.45);
    float celFactor = clamp((baseBand + smoothstep(0.5 - w, 0.5 + w, frac)) / levels, 0.0, 1.0);

    vec3 lightTint = mix(uShadowColor, uSunColor, celFactor);
    vec3 col = baseCol * (lightTint + uAmbientColor * 0.30);

    float fresnel = 1.0 - max(dot(N, V), 0.0);
    float rimEdge = smoothstep(0.60, 0.60 + max(w * 2.0, 0.06), fresnel);
    float sunFacing = smoothstep(-0.25, 0.40, dot(N, L));
    col += uRimColor * (rimEdge * uRimStrength * sunFacing * mix(0.25, 1.0, shadow));

    if (uFogEnabled != 0) {
        float dist = length(uCamPos - vWorldPos);
        float fogRange = max(uFogEnd - uFogStart, 0.001);
        float fogFactor = clamp((dist - uFogStart) / fogRange, 0.0, 1.0);
        col = mix(col, uFogColor, fogFactor);
    }

    if (uSelected != 0) {
        vec2 edgeDist = min(vUV, 1.0 - vUV);
        float minEdge = min(edgeDist.x, edgeDist.y);
        float selBorder = 1.0 - smoothstep(0.02, 0.05, minEdge);
        col = mix(col, vec3(0.15, 0.80, 1.0), selBorder * 0.85);
    }

    FragColor = vec4(col, uAlpha);
    FragEntityID = uEntityID;
}
)GLSL";

// Inverted-hull anime outline pass with full GPU skinning support
const char* kOutlineVertSrc = R"GLSL(#version 330 core
layout (location = 0) in vec3 aPos;
layout (location = 1) in vec3 aNormal;
layout (location = 3) in vec4 aJoints;
layout (location = 4) in vec4 aWeights;

uniform mat4  uWorldRigid;
uniform mat4  uModel;
uniform mat4  uViewProj;
uniform vec3  uPartSize;
uniform vec3  uCamPos;
uniform float uOutlineThickness;
uniform int   uIsBox;
uniform int   uIsSkinned;
uniform mat4  uBones[128];

out vec3 vWorldPos;

void main() {
    mat4 skinMat = mat4(1.0);
    if (uIsSkinned != 0) {
        int j0 = clamp(int(aJoints.x + 0.5), 0, 127);
        int j1 = clamp(int(aJoints.y + 0.5), 0, 127);
        int j2 = clamp(int(aJoints.z + 0.5), 0, 127);
        int j3 = clamp(int(aJoints.w + 0.5), 0, 127);
        skinMat = aWeights.x * uBones[j0]
                + aWeights.y * uBones[j1]
                + aWeights.z * uBones[j2]
                + aWeights.w * uBones[j3];
    }

    vec4 skinnedLocal = skinMat * vec4(aPos, 1.0);
    vec3 skinnedNormal = mat3(skinMat) * aNormal;

    vec4 baseWorld = uModel * skinnedLocal;
    float dist = length(uCamPos - baseWorld.xyz);
    float thickness = uOutlineThickness * clamp(dist * 0.075, 0.70, 2.60);

    vec4 extrudedWorld;
    if (uIsBox != 0) {
        vec3 localPos = aPos * uPartSize + sign(aPos) * thickness;
        extrudedWorld = uWorldRigid * vec4(localPos, 1.0);
    } else {
        vec3 worldNormal = normalize(mat3(transpose(inverse(uModel))) * skinnedNormal);
        extrudedWorld = vec4(baseWorld.xyz + worldNormal * thickness, 1.0);
    }

    vWorldPos = extrudedWorld.xyz;
    gl_Position = uViewProj * extrudedWorld;
}
)GLSL";

const char* kOutlineFragSrc = R"GLSL(#version 330 core
layout (location = 0) out vec4 FragColor;

in vec3 vWorldPos;

uniform vec3  uOutlineColor;
uniform vec3  uCamPos;
uniform int   uFogEnabled;
uniform float uFogStart;
uniform float uFogEnd;
uniform vec3  uFogColor;

void main() {
    vec3 col = uOutlineColor;
    if (uFogEnabled != 0) {
        float dist = length(uCamPos - vWorldPos);
        float fogRange = max(uFogEnd - uFogStart, 0.001);
        float fogFactor = clamp((dist - uFogStart) / fogRange, 0.0, 1.0);
        col = mix(col, uFogColor, fogFactor);
    }
    FragColor = vec4(col, 1.0);
}
)GLSL";

// Depth-only shadow pass with GPU skinning so animated characters cast live shadows
const char* kShadowVertSrc = R"GLSL(#version 330 core
layout (location = 0) in vec3 aPos;
layout (location = 3) in vec4 aJoints;
layout (location = 4) in vec4 aWeights;

uniform mat4 uModel;
uniform mat4 uLightSpace;
uniform int  uIsSkinned;
uniform mat4 uBones[128];

void main() {
    mat4 skinMat = mat4(1.0);
    if (uIsSkinned != 0) {
        int j0 = clamp(int(aJoints.x + 0.5), 0, 127);
        int j1 = clamp(int(aJoints.y + 0.5), 0, 127);
        int j2 = clamp(int(aJoints.z + 0.5), 0, 127);
        int j3 = clamp(int(aJoints.w + 0.5), 0, 127);
        skinMat = aWeights.x * uBones[j0]
                + aWeights.y * uBones[j1]
                + aWeights.z * uBones[j2]
                + aWeights.w * uBones[j3];
    }
    gl_Position = uLightSpace * uModel * (skinMat * vec4(aPos, 1.0));
}
)GLSL";

const char* kShadowFragSrc = R"GLSL(#version 330 core
void main() {}
)GLSL";

const char* kGridVertSrc = R"GLSL(#version 330 core
layout (location = 0) in vec3 aPos;

uniform mat4 uViewProj;
uniform vec3 uCamPos;

out vec3 vWorldPos;

void main() {
    vec2 snap = floor(uCamPos.xz / 4.0) * 4.0;
    vec3 world = vec3(aPos.x + snap.x, -1.02, aPos.z + snap.y);
    vWorldPos = world;
    gl_Position = uViewProj * vec4(world, 1.0);
}
)GLSL";

const char* kGridFragSrc = R"GLSL(#version 330 core
layout (location = 0) out vec4 FragColor;
layout (location = 1) out uint FragEntityID;

in vec3 vWorldPos;

uniform vec3  uCamPos;
uniform vec3  uSkyColor;
uniform int   uFogEnabled;
uniform float uFogStart;
uniform float uFogEnd;

float gridFactor(vec2 coord, float stepSize) {
    vec2 p = coord / stepSize;
    vec2 g = abs(fract(p - 0.5) - 0.5) / max(fwidth(p), vec2(0.0001));
    float line = min(g.x, g.y);
    return 1.0 - min(line, 1.0);
}

void main() {
    float minor = gridFactor(vWorldPos.xz, 1.0) * 0.18;
    float major = gridFactor(vWorldPos.xz, 4.0) * 0.42;
    float dist = length(vWorldPos.xz - uCamPos.xz);
    float fade = 1.0 - smoothstep(35.0, 145.0, dist);

    vec3 baseCol = mix(uSkyColor, vec3(0.22, 0.25, 0.30), fade);
    vec3 col = mix(baseCol, vec3(0.45, 0.50, 0.58), clamp(minor + major, 0.0, 1.0) * fade);

    if (abs(vWorldPos.z) < 0.05) col = mix(col, vec3(0.85, 0.25, 0.25), 0.75 * fade);
    if (abs(vWorldPos.x) < 0.05) col = mix(col, vec3(0.25, 0.48, 0.90), 0.75 * fade);

    if (uFogEnabled != 0) {
        float fogDist = length(uCamPos - vWorldPos);
        float fogRange = max(uFogEnd - uFogStart, 0.001);
        float fogFactor = clamp((fogDist - uFogStart) / fogRange, 0.0, 1.0);
        col = mix(col, uSkyColor, fogFactor);
    }

    FragColor = vec4(col, 1.0);
    FragEntityID = 0u;
}
)GLSL";

const char* kLineVertSrc = R"GLSL(#version 330 core
layout (location = 0) in vec3 aPos;
uniform mat4 uMVP;
void main() {
    gl_Position = uMVP * vec4(aPos, 1.0);
}
)GLSL";

const char* kLineFragSrc = R"GLSL(#version 330 core
layout (location = 0) out vec4 FragColor;
uniform vec3 uColor;
void main() {
    FragColor = vec4(uColor, 1.0);
}
)GLSL";

const float kCubeVertices[] = {
    -0.5f,-0.5f, 0.5f,  0, 0, 1,  0,0,   0.5f,-0.5f, 0.5f,  0, 0, 1,  1,0,   0.5f, 0.5f, 0.5f,  0, 0, 1,  1,1,
     0.5f, 0.5f, 0.5f,  0, 0, 1,  1,1,  -0.5f, 0.5f, 0.5f,  0, 0, 1,  0,1,  -0.5f,-0.5f, 0.5f,  0, 0, 1,  0,0,
     0.5f,-0.5f,-0.5f,  0, 0,-1,  0,0,  -0.5f,-0.5f,-0.5f,  0, 0,-1,  1,0,  -0.5f, 0.5f,-0.5f,  0, 0,-1,  1,1,
    -0.5f, 0.5f,-0.5f,  0, 0,-1,  1,1,   0.5f, 0.5f,-0.5f,  0, 0,-1,  0,1,   0.5f,-0.5f,-0.5f,  0, 0,-1,  0,0,
     0.5f,-0.5f, 0.5f,  1, 0, 0,  0,0,   0.5f,-0.5f,-0.5f,  1, 0, 0,  1,0,   0.5f, 0.5f,-0.5f,  1, 0, 0,  1,1,
     0.5f, 0.5f,-0.5f,  1, 0, 0,  1,1,   0.5f, 0.5f, 0.5f,  1, 0, 0,  0,1,   0.5f,-0.5f, 0.5f,  1, 0, 0,  0,0,
    -0.5f,-0.5f,-0.5f, -1, 0, 0,  0,0,  -0.5f,-0.5f, 0.5f, -1, 0, 0,  1,0,  -0.5f, 0.5f, 0.5f, -1, 0, 0,  1,1,
    -0.5f, 0.5f, 0.5f, -1, 0, 0,  1,1,  -0.5f, 0.5f,-0.5f, -1, 0, 0,  0,1,  -0.5f,-0.5f,-0.5f, -1, 0, 0,  0,0,
    -0.5f, 0.5f, 0.5f,  0, 1, 0,  0,0,   0.5f, 0.5f, 0.5f,  0, 1, 0,  1,0,   0.5f, 0.5f,-0.5f,  0, 1, 0,  1,1,
     0.5f, 0.5f,-0.5f,  0, 1, 0,  1,1,  -0.5f, 0.5f,-0.5f,  0, 1, 0,  0,1,  -0.5f, 0.5f, 0.5f,  0, 1, 0,  0,0,
    -0.5f,-0.5f,-0.5f,  0,-1, 0,  0,0,   0.5f,-0.5f,-0.5f,  0,-1, 0,  1,0,   0.5f,-0.5f, 0.5f,  0,-1, 0,  1,1,
     0.5f,-0.5f, 0.5f,  0,-1, 0,  1,1,  -0.5f,-0.5f, 0.5f,  0,-1, 0,  0,1,  -0.5f,-0.5f,-0.5f,  0,-1, 0,  0,0,
};

const float kGridQuad[] = {
    -180.0f, 0.0f, -180.0f,
    -180.0f, 0.0f,  180.0f,
     180.0f, 0.0f,  180.0f,
     180.0f, 0.0f,  180.0f,
     180.0f, 0.0f, -180.0f,
    -180.0f, 0.0f, -180.0f,
};

const float kWireCubeVertices[] = {
    -1,-1,-1,  1,-1,-1,   1,-1,-1,  1,-1, 1,   1,-1, 1, -1,-1, 1,  -1,-1, 1, -1,-1,-1,
    -1, 1,-1,  1, 1,-1,   1, 1,-1,  1, 1, 1,   1, 1, 1, -1, 1, 1,  -1, 1, 1, -1, 1,-1,
    -1,-1,-1, -1, 1,-1,   1,-1,-1,  1, 1,-1,   1,-1, 1,  1, 1, 1,  -1,-1, 1, -1, 1, 1,
};

bool ReadTextFile(const std::string& path, std::string& out) {
    std::ifstream in(path, std::ios::binary);
    if (!in) return false;
    std::ostringstream ss;
    ss << in.rdbuf();
    out = ss.str();
    return true;
}

} // namespace

SceneRenderer::~SceneRenderer() {
    Shutdown();
}

void SceneRenderer::SetMeshDrawProvider(MeshDrawProvider provider) {
    m_meshDrawProvider = std::move(provider);
}

GLuint SceneRenderer::CompileShader(const char* vertSrc, const char* fragSrc, const std::string& label) {
    auto compileStage = [&](GLenum type, const char* src, const char* stageName) -> GLuint {
        GLuint s = glCreateShader(type);
        glShaderSource(s, 1, &src, nullptr);
        glCompileShader(s);
        GLint ok = 0;
        glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
        if (!ok) {
            char log[1024];
            glGetShaderInfoLog(s, sizeof(log), nullptr, log);
            Logger::Error("Shader compile error [" + (label.empty() ? stageName : label + ":" + stageName) + "]: " + log);
            glDeleteShader(s);
            return 0;
        }
        return s;
    };

    GLuint vs = compileStage(GL_VERTEX_SHADER, vertSrc, "vert");
    GLuint fs = compileStage(GL_FRAGMENT_SHADER, fragSrc, "frag");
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
        Logger::Error("Shader link error [" + label + "]: " + log);
        glDeleteProgram(prog);
        prog = 0;
    }

    glDeleteShader(vs);
    glDeleteShader(fs);
    return prog;
}

void SceneRenderer::InitShadowMap() {
    glGenFramebuffers(1, &m_shadowFbo);
    glGenTextures(1, &m_shadowTex);
    glBindTexture(GL_TEXTURE_2D, m_shadowTex);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT24, kShadowMapSize, kShadowMapSize,
                 0, GL_DEPTH_COMPONENT, GL_FLOAT, nullptr);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_BORDER);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_BORDER);
    const float borderColor[4] = {1.0f, 1.0f, 1.0f, 1.0f};
    glTexParameterfv(GL_TEXTURE_2D, GL_TEXTURE_BORDER_COLOR, borderColor);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_COMPARE_MODE, GL_COMPARE_REF_TO_TEXTURE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_COMPARE_FUNC, GL_LEQUAL);

    glBindFramebuffer(GL_FRAMEBUFFER, m_shadowFbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, m_shadowTex, 0);
    glDrawBuffer(GL_NONE);
    glReadBuffer(GL_NONE);
    if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
        Logger::Error("Shadow map framebuffer is incomplete!");
    }
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
}

bool SceneRenderer::Init() {
    m_celProgram     = CompileShader(kCelVertSrc, kCelFragSrc, "CelShader");
    m_outlineProgram = CompileShader(kOutlineVertSrc, kOutlineFragSrc, "OutlineShader");
    m_shadowProgram  = CompileShader(kShadowVertSrc, kShadowFragSrc, "ShadowShader");
    m_gridProgram    = CompileShader(kGridVertSrc, kGridFragSrc, "GridShader");
    m_lineProgram    = CompileShader(kLineVertSrc, kLineFragSrc, "LineShader");
    if (!m_celProgram || !m_outlineProgram || !m_shadowProgram || !m_gridProgram || !m_lineProgram) {
        return false;
    }

    const uint32_t whitePixel = 0xFFFFFFFFu;
    glGenTextures(1, &m_whiteTex);
    glBindTexture(GL_TEXTURE_2D, m_whiteTex);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, &whitePixel);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);

    InitShadowMap();

    glGenVertexArrays(1, &m_cubeVao);
    glGenBuffers(1, &m_cubeVbo);
    glBindVertexArray(m_cubeVao);
    glBindBuffer(GL_ARRAY_BUFFER, m_cubeVbo);
    glBufferData(GL_ARRAY_BUFFER, sizeof(kCubeVertices), kCubeVertices, GL_STATIC_DRAW);

    constexpr GLsizei stride = 8 * sizeof(float);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<void*>(0));
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<void*>(3 * sizeof(float)));
    glEnableVertexAttribArray(2);
    glVertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<void*>(6 * sizeof(float)));

    InitPrimitiveShapes();

    glGenVertexArrays(1, &m_gridVao);
    glGenBuffers(1, &m_gridVbo);
    glBindVertexArray(m_gridVao);
    glBindBuffer(GL_ARRAY_BUFFER, m_gridVbo);
    glBufferData(GL_ARRAY_BUFFER, sizeof(kGridQuad), kGridQuad, GL_STATIC_DRAW);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 3 * sizeof(float), reinterpret_cast<void*>(0));

    glGenVertexArrays(1, &m_wireCubeVao);
    glGenBuffers(1, &m_wireCubeVbo);
    glBindVertexArray(m_wireCubeVao);
    glBindBuffer(GL_ARRAY_BUFFER, m_wireCubeVbo);
    glBufferData(GL_ARRAY_BUFFER, sizeof(kWireCubeVertices), kWireCubeVertices, GL_STATIC_DRAW);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 3 * sizeof(float), reinterpret_cast<void*>(0));

    glBindVertexArray(0);
    return true;
}

void SceneRenderer::InitPrimitiveShapes() {
    constexpr float kPi = 3.14159265358979323846f;
    auto uploadMesh = [](const std::vector<float>& verts, GLuint& vao, GLuint& vbo, GLsizei& count) {
        count = static_cast<GLsizei>(verts.size() / 8);
        glGenVertexArrays(1, &vao);
        glGenBuffers(1, &vbo);
        glBindVertexArray(vao);
        glBindBuffer(GL_ARRAY_BUFFER, vbo);
        glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(verts.size() * sizeof(float)), verts.data(), GL_STATIC_DRAW);
        constexpr GLsizei stride = 8 * sizeof(float);
        glEnableVertexAttribArray(0);
        glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<void*>(0));
        glEnableVertexAttribArray(1);
        glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<void*>(3 * sizeof(float)));
        glEnableVertexAttribArray(2);
        glVertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<void*>(6 * sizeof(float)));
    };
    auto pushV = [](std::vector<float>& dst, const glm::vec3& p, const glm::vec3& n, float u, float v) {
        dst.push_back(p.x); dst.push_back(p.y); dst.push_back(p.z);
        dst.push_back(n.x); dst.push_back(n.y); dst.push_back(n.z);
        dst.push_back(u);   dst.push_back(v);
    };

    // 1. UV Sphere (PartType::Ball = 0), radius 0.5
    {
        std::vector<float> verts;
        constexpr int kSlices = 24;
        constexpr int kStacks = 14;
        verts.reserve(kSlices * kStacks * 6 * 8);
        auto spherePt = [&](int i, int j) -> glm::vec3 {
            const float phi   = kPi * static_cast<float>(j) / static_cast<float>(kStacks);
            const float theta = 2.0f * kPi * static_cast<float>(i) / static_cast<float>(kSlices);
            return glm::vec3(std::sin(phi) * std::cos(theta), std::cos(phi), std::sin(phi) * std::sin(theta));
        };
        for (int j = 0; j < kStacks; ++j) {
            const float v0 = static_cast<float>(j) / static_cast<float>(kStacks);
            const float v1 = static_cast<float>(j + 1) / static_cast<float>(kStacks);
            for (int i = 0; i < kSlices; ++i) {
                const float u0 = static_cast<float>(i) / static_cast<float>(kSlices);
                const float u1 = static_cast<float>(i + 1) / static_cast<float>(kSlices);
                const glm::vec3 n00 = spherePt(i, j);
                const glm::vec3 n10 = spherePt(i + 1, j);
                const glm::vec3 n01 = spherePt(i, j + 1);
                const glm::vec3 n11 = spherePt(i + 1, j + 1);
                if (j > 0) {
                    pushV(verts, n00 * 0.5f, n00, u0, v0);
                    pushV(verts, n10 * 0.5f, n10, u1, v0);
                    pushV(verts, n01 * 0.5f, n01, u0, v1);
                }
                if (j < kStacks - 1) {
                    pushV(verts, n10 * 0.5f, n10, u1, v0);
                    pushV(verts, n11 * 0.5f, n11, u1, v1);
                    pushV(verts, n01 * 0.5f, n01, u0, v1);
                }
            }
        }
        uploadMesh(verts, m_sphereVao, m_sphereVbo, m_sphereVerts);
    }

    // 2. Upright Y-Axis Cylinder (PartType::Cylinder = 2), radius 0.5, height 1.0
    {
        std::vector<float> verts;
        constexpr int kSegs = 24;
        verts.reserve(kSegs * 12 * 8);
        for (int i = 0; i < kSegs; ++i) {
            const float t0 = 2.0f * kPi * static_cast<float>(i) / static_cast<float>(kSegs);
            const float t1 = 2.0f * kPi * static_cast<float>(i + 1) / static_cast<float>(kSegs);
            const float c0 = std::cos(t0), s0 = std::sin(t0);
            const float c1 = std::cos(t1), s1 = std::sin(t1);
            const float u0 = static_cast<float>(i) / static_cast<float>(kSegs);
            const float u1 = static_cast<float>(i + 1) / static_cast<float>(kSegs);
            const glm::vec3 n0(c0, 0.0f, s0);
            const glm::vec3 n1(c1, 0.0f, s1);
            const glm::vec3 b0(c0 * 0.5f, -0.5f, s0 * 0.5f);
            const glm::vec3 b1(c1 * 0.5f, -0.5f, s1 * 0.5f);
            const glm::vec3 p0(c0 * 0.5f,  0.5f, s0 * 0.5f);
            const glm::vec3 p1(c1 * 0.5f,  0.5f, s1 * 0.5f);

            pushV(verts, b0, n0, u0, 0.0f);
            pushV(verts, p0, n0, u0, 1.0f);
            pushV(verts, b1, n1, u1, 0.0f);
            pushV(verts, b1, n1, u1, 0.0f);
            pushV(verts, p0, n0, u0, 1.0f);
            pushV(verts, p1, n1, u1, 1.0f);

            pushV(verts, {0.0f, 0.5f, 0.0f}, {0.0f, 1.0f, 0.0f}, 0.5f, 0.5f);
            pushV(verts, p1, {0.0f, 1.0f, 0.0f}, 0.5f + c1 * 0.5f, 0.5f + s1 * 0.5f);
            pushV(verts, p0, {0.0f, 1.0f, 0.0f}, 0.5f + c0 * 0.5f, 0.5f + s0 * 0.5f);

            pushV(verts, {0.0f, -0.5f, 0.0f}, {0.0f, -1.0f, 0.0f}, 0.5f, 0.5f);
            pushV(verts, b0, {0.0f, -1.0f, 0.0f}, 0.5f + c0 * 0.5f, 0.5f + s0 * 0.5f);
            pushV(verts, b1, {0.0f, -1.0f, 0.0f}, 0.5f + c1 * 0.5f, 0.5f + s1 * 0.5f);
        }
        uploadMesh(verts, m_cylinderVao, m_cylinderVbo, m_cylinderVerts);
    }

    // 3. Wedge (PartType::Wedge = 3), unit bounds [-0.5, 0.5], slope facing -Z/+Y
    {
        std::vector<float> verts;
        const glm::vec3 slopeN = glm::normalize(glm::vec3(0.0f, 1.0f, -1.0f));
        auto tri = [&](glm::vec3 a, glm::vec3 b, glm::vec3 c, glm::vec3 n) {
            pushV(verts, a, n, 0.0f, 0.0f);
            pushV(verts, b, n, 1.0f, 0.0f);
            pushV(verts, c, n, 1.0f, 1.0f);
        };
        tri({-0.5f,-0.5f,-0.5f}, { 0.5f,-0.5f,-0.5f}, { 0.5f,-0.5f, 0.5f}, {0,-1,0});
        tri({ 0.5f,-0.5f, 0.5f}, {-0.5f,-0.5f, 0.5f}, {-0.5f,-0.5f,-0.5f}, {0,-1,0});
        tri({-0.5f,-0.5f, 0.5f}, { 0.5f,-0.5f, 0.5f}, { 0.5f, 0.5f, 0.5f}, {0, 0, 1});
        tri({ 0.5f, 0.5f, 0.5f}, {-0.5f, 0.5f, 0.5f}, {-0.5f,-0.5f, 0.5f}, {0, 0, 1});
        tri({ 0.5f,-0.5f,-0.5f}, {-0.5f,-0.5f,-0.5f}, {-0.5f, 0.5f, 0.5f}, slopeN);
        tri({-0.5f, 0.5f, 0.5f}, { 0.5f, 0.5f, 0.5f}, { 0.5f,-0.5f,-0.5f}, slopeN);
        tri({ 0.5f,-0.5f, 0.5f}, { 0.5f,-0.5f,-0.5f}, { 0.5f, 0.5f, 0.5f}, {1, 0, 0});
        tri({-0.5f,-0.5f,-0.5f}, {-0.5f,-0.5f, 0.5f}, {-0.5f, 0.5f, 0.5f}, {-1, 0, 0});
        uploadMesh(verts, m_wedgeVao, m_wedgeVbo, m_wedgeVerts);
    }
}

void SceneRenderer::DrawPartShape(int shape) const {
    if (shape == 0 && m_sphereVao != 0) {
        glBindVertexArray(m_sphereVao);
        glDrawArrays(GL_TRIANGLES, 0, m_sphereVerts);
    } else if (shape == 2 && m_cylinderVao != 0) {
        glBindVertexArray(m_cylinderVao);
        glDrawArrays(GL_TRIANGLES, 0, m_cylinderVerts);
    } else if (shape == 3 && m_wedgeVao != 0) {
        glBindVertexArray(m_wedgeVao);
        glDrawArrays(GL_TRIANGLES, 0, m_wedgeVerts);
    } else {
        glBindVertexArray(m_cubeVao);
        glDrawArrays(GL_TRIANGLES, 0, 36);
    }
}

void SceneRenderer::ReloadShaders() {
    for (auto& [key, prog] : m_customPrograms) {
        if (prog != 0) glDeleteProgram(prog);
    }
    m_customPrograms.clear();
    Logger::Info("Reloaded custom GLSL shaders.");
}

void SceneRenderer::Shutdown() {
    for (auto& [key, prog] : m_customPrograms) {
        if (prog != 0) glDeleteProgram(prog);
    }
    m_customPrograms.clear();

    if (m_shadowTex)      { glDeleteTextures(1, &m_shadowTex); m_shadowTex = 0; }
    if (m_shadowFbo)      { glDeleteFramebuffers(1, &m_shadowFbo); m_shadowFbo = 0; }
    if (m_whiteTex)       { glDeleteTextures(1, &m_whiteTex); m_whiteTex = 0; }
    if (m_wireCubeVbo)    { glDeleteBuffers(1, &m_wireCubeVbo); m_wireCubeVbo = 0; }
    if (m_wireCubeVao)    { glDeleteVertexArrays(1, &m_wireCubeVao); m_wireCubeVao = 0; }
    if (m_gridVbo)        { glDeleteBuffers(1, &m_gridVbo); m_gridVbo = 0; }
    if (m_gridVao)        { glDeleteVertexArrays(1, &m_gridVao); m_gridVao = 0; }
    if (m_wedgeVbo)       { glDeleteBuffers(1, &m_wedgeVbo); m_wedgeVbo = 0; }
    if (m_wedgeVao)       { glDeleteVertexArrays(1, &m_wedgeVao); m_wedgeVao = 0; }
    if (m_cylinderVbo)    { glDeleteBuffers(1, &m_cylinderVbo); m_cylinderVbo = 0; }
    if (m_cylinderVao)    { glDeleteVertexArrays(1, &m_cylinderVao); m_cylinderVao = 0; }
    if (m_sphereVbo)      { glDeleteBuffers(1, &m_sphereVbo); m_sphereVbo = 0; }
    if (m_sphereVao)      { glDeleteVertexArrays(1, &m_sphereVao); m_sphereVao = 0; }
    if (m_cubeVbo)        { glDeleteBuffers(1, &m_cubeVbo); m_cubeVbo = 0; }
    if (m_cubeVao)        { glDeleteVertexArrays(1, &m_cubeVao); m_cubeVao = 0; }
    if (m_lineProgram)    { glDeleteProgram(m_lineProgram); m_lineProgram = 0; }
    if (m_gridProgram)    { glDeleteProgram(m_gridProgram); m_gridProgram = 0; }
    if (m_shadowProgram)  { glDeleteProgram(m_shadowProgram); m_shadowProgram = 0; }
    if (m_outlineProgram) { glDeleteProgram(m_outlineProgram); m_outlineProgram = 0; }
    if (m_celProgram)     { glDeleteProgram(m_celProgram); m_celProgram = 0; }
}

GLuint SceneRenderer::GetOrLoadCustomProgram(const std::string& vertPath, const std::string& fragPath) {
    if (vertPath.empty() && fragPath.empty()) return m_celProgram;

    const std::string resolvedVert = vertPath.empty() ? "" : ResolveAssetPath(vertPath, AssetKind::Shader);
    const std::string resolvedFrag = fragPath.empty() ? "" : ResolveAssetPath(fragPath, AssetKind::Shader);
    std::string key = resolvedVert + "|" + resolvedFrag;
    auto it = m_customPrograms.find(key);
    if (it != m_customPrograms.end()) {
        return (it->second != 0) ? it->second : m_celProgram;
    }

    std::string vertCode = kCelVertSrc;
    std::string fragCode = kCelFragSrc;
    bool ok = true;

    if (!resolvedVert.empty() && !ReadTextFile(resolvedVert, vertCode)) {
        Logger::Error("Custom vertex shader not found: " + vertPath);
        ok = false;
    }
    if (!resolvedFrag.empty() && !ReadTextFile(resolvedFrag, fragCode)) {
        Logger::Error("Custom fragment shader not found: " + fragPath);
        ok = false;
    }

    GLuint prog = ok ? CompileShader(vertCode.c_str(), fragCode.c_str(), key) : 0;
    m_customPrograms[key] = prog;
    if (prog != 0) Logger::Info("Loaded custom GLSL shader: " + key);
    return (prog != 0) ? prog : m_celProgram;
}

void SceneRenderer::UploadSkinningUniforms(GLuint program, const CustomMeshDraw& mesh, bool isCustomMesh) const {
    GLint locSkinned = glGetUniformLocation(program, "uIsSkinned");
    if (locSkinned < 0) return;

    if (isCustomMesh && mesh.isSkinned && mesh.boneMatrices && mesh.boneCount > 0) {
        glUniform1i(locSkinned, 1);
        GLint locBones = glGetUniformLocation(program, "uBones");
        if (locBones >= 0) {
            int count = std::min(mesh.boneCount, kMaxBones);
            glUniformMatrix4fv(locBones, count, GL_FALSE, glm::value_ptr(mesh.boneMatrices[0]));
        }
    } else {
        glUniform1i(locSkinned, 0);
    }
}

glm::mat4 SceneRenderer::ComputeLightSpaceMatrix(const LightingComponent& lighting, const glm::vec3& cameraPos) const {
    glm::vec3 sunDir = (glm::length(lighting.sunDirection) > 1e-4f)
        ? glm::normalize(lighting.sunDirection)
        : glm::normalize(glm::vec3(0.55f, 0.85f, 0.40f));

    glm::vec3 center(
        std::floor(cameraPos.x / 2.0f) * 2.0f,
        0.0f,
        std::floor(cameraPos.z / 2.0f) * 2.0f
    );
    glm::vec3 lightPos = center + sunDir * 55.0f;
    glm::vec3 up = (std::abs(sunDir.y) > 0.98f) ? glm::vec3(0.0f, 0.0f, 1.0f) : glm::vec3(0.0f, 1.0f, 0.0f);

    glm::mat4 lightView = glm::lookAt(lightPos, center, up);
    constexpr float kOrthoRadius = 36.0f;
    glm::mat4 lightProj = glm::ortho(-kOrthoRadius, kOrthoRadius, -kOrthoRadius, kOrthoRadius, 1.0f, 140.0f);
    return lightProj * lightView;
}

void SceneRenderer::RenderShadowPass(World& world, const glm::mat4& lightSpace) {
    GLint prevFbo = 0;
    GLint prevViewport[4] = {0, 0, 1, 1};
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &prevFbo);
    glGetIntegerv(GL_VIEWPORT, prevViewport);

    glBindFramebuffer(GL_FRAMEBUFFER, m_shadowFbo);
    glViewport(0, 0, kShadowMapSize, kShadowMapSize);
    glClear(GL_DEPTH_BUFFER_BIT);

    glEnable(GL_DEPTH_TEST);
    glEnable(GL_CULL_FACE);
    glCullFace(GL_BACK);
    glEnable(GL_POLYGON_OFFSET_FILL);
    glPolygonOffset(2.0f, 4.0f);

    glUseProgram(m_shadowProgram);
    GLint locLightSpace = glGetUniformLocation(m_shadowProgram, "uLightSpace");
    GLint locModel      = glGetUniformLocation(m_shadowProgram, "uModel");
    glUniformMatrix4fv(locLightSpace, 1, GL_FALSE, glm::value_ptr(lightSpace));

    auto partView = world.Registry().view<TransformComponent, PartComponent>();
    for (entt::entity e : partView) {
        if (!world.IsDescendantOf(e, world.GetWorkspace())) continue;
        if (partView.get<PartComponent>(e).transparency >= 0.999f) continue;

        const auto& tr = partView.get<TransformComponent>(e);
        glm::mat4 model = tr.worldMatrix * glm::scale(glm::mat4(1.0f), tr.size);
        glUniformMatrix4fv(locModel, 1, GL_FALSE, glm::value_ptr(model));

        CustomMeshDraw customMesh;
        bool isCustomMesh = m_meshDrawProvider && m_meshDrawProvider(world, e, customMesh) && customMesh.vao != 0;
        UploadSkinningUniforms(m_shadowProgram, customMesh, isCustomMesh);

        if (isCustomMesh) {
            glBindVertexArray(customMesh.vao);
            if (customMesh.indexed) {
                glDrawElements(GL_TRIANGLES, customMesh.count, customMesh.indexType, nullptr);
            } else {
                glDrawArrays(GL_TRIANGLES, 0, customMesh.count);
            }
        } else {
            DrawPartShape(partView.get<PartComponent>(e).shape);
        }
    }

    glDisable(GL_POLYGON_OFFSET_FILL);
    glBindVertexArray(0);
    glUseProgram(0);

    glBindFramebuffer(GL_FRAMEBUFFER, static_cast<GLuint>(prevFbo));
    glViewport(prevViewport[0], prevViewport[1], prevViewport[2], prevViewport[3]);
}

void SceneRenderer::ApplyLightingUniforms(
    GLuint program,
    const LightingComponent& lighting,
    const glm::mat4& viewProj,
    const glm::mat4& lightSpace,
    const glm::vec3& cameraPos,
    float elapsedTime
) const {
    auto setMat4 = [&](const char* n, const glm::mat4& m) {
        GLint l = glGetUniformLocation(program, n);
        if (l >= 0) glUniformMatrix4fv(l, 1, GL_FALSE, glm::value_ptr(m));
    };
    auto setVec3 = [&](const char* n, const glm::vec3& v) {
        GLint l = glGetUniformLocation(program, n);
        if (l >= 0) glUniform3fv(l, 1, glm::value_ptr(v));
    };
    auto setFloat = [&](const char* n, float v) {
        GLint l = glGetUniformLocation(program, n);
        if (l >= 0) glUniform1f(l, v);
    };
    auto setInt = [&](const char* n, int v) {
        GLint l = glGetUniformLocation(program, n);
        if (l >= 0) glUniform1i(l, v);
    };

    glm::vec3 sunDir = (glm::length(lighting.sunDirection) > 1e-4f)
        ? glm::normalize(lighting.sunDirection)
        : glm::normalize(glm::vec3(0.55f, 0.85f, 0.40f));

    setMat4("uViewProj", viewProj);
    setMat4("uLightSpace", lightSpace);
    setVec3("uCamPos", cameraPos);
    setFloat("uTime", elapsedTime);

    setInt("uAlbedoMap", 0);
    setInt("uShadowMap", 1);

    setVec3("uSunDir", sunDir);
    setVec3("uSunColor", lighting.sunColor);
    setVec3("uShadowColor", lighting.shadowColor);
    setVec3("uAmbientColor", lighting.ambientColor);
    setInt("uCelSteps", std::clamp(lighting.celSteps, 2, 4));
    setFloat("uCelSmoothness", lighting.celSmoothness);
    setVec3("uRimColor", lighting.rimColor);
    setFloat("uRimStrength", lighting.rimStrength);
    setInt("uShadowsEnabled", lighting.shadowsEnabled ? 1 : 0);
    setInt("uFogEnabled", lighting.fogEnabled ? 1 : 0);
    setFloat("uFogStart", lighting.fogStart);
    setFloat("uFogEnd", lighting.fogEnd);
    setVec3("uFogColor", lighting.fogColor);
}

glm::vec3 SceneRenderer::GetSkyColor(const World& world) const {
    return world.GetLightingSettings().fogColor;
}

void SceneRenderer::Render(
    World& world,
    const glm::mat4& view,
    const glm::mat4& projection,
    const glm::vec3& cameraPos,
    const std::vector<entt::entity>& selected,
    bool drawGrid,
    float elapsedTime
) {
    world.UpdateTransforms();

    LightingComponent lighting = world.GetLightingSettings();
    lighting.shadowsEnabled = lighting.shadowsEnabled && m_graphics.shadowsEnabled;
    lighting.outlineEnabled = lighting.outlineEnabled && m_graphics.outlinesEnabled;
    const glm::mat4 viewProj = projection * view;
    const glm::mat4 lightSpace = ComputeLightSpaceMatrix(lighting, cameraPos);

    // Pass 1: Directional Shadow Map (skinned + static)
    if (lighting.shadowsEnabled) {
        RenderShadowPass(world, lightSpace);
    }

    GLint activeFbo = 0;
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &activeFbo);
    const bool hasPickingTarget = (activeFbo != 0);

    glEnable(GL_DEPTH_TEST);
    glDisable(GL_BLEND);
    glEnable(GL_CULL_FACE);
    glCullFace(GL_BACK);

    glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, m_shadowTex);
    glActiveTexture(GL_TEXTURE0);

    // Pass 2: Main Anime Cel-Shader Pass (opaque first, translucent sorted back-to-front after outlines)
    GLuint boundProgram = 0;
    auto partView = world.Registry().view<TransformComponent, PartComponent>();
    std::vector<std::pair<float, entt::entity>> transparentParts;

    auto drawPart = [&](entt::entity e, float alpha) {
        const auto& tr = partView.get<TransformComponent>(e);
        const auto& part = partView.get<PartComponent>(e);

        GLuint program = GetOrLoadCustomProgram(part.customVertPath, part.customFragPath);
        if (program != boundProgram) {
            glUseProgram(program);
            ApplyLightingUniforms(program, lighting, viewProj, lightSpace, cameraPos, elapsedTime);
            boundProgram = program;
        }

        glm::mat4 model = tr.worldMatrix * glm::scale(glm::mat4(1.0f), tr.size);
        if (GLint l = glGetUniformLocation(program, "uModel"); l >= 0) {
            glUniformMatrix4fv(l, 1, GL_FALSE, glm::value_ptr(model));
        }
        if (GLint l = glGetUniformLocation(program, "uColor"); l >= 0) {
            glUniform3fv(l, 1, glm::value_ptr(part.color));
        }
        if (GLint l = glGetUniformLocation(program, "uAlpha"); l >= 0) {
            glUniform1f(l, alpha);
        }
        if (GLint l = glGetUniformLocation(program, "uEntityID"); l >= 0) {
            glUniform1ui(l, static_cast<GLuint>(static_cast<uint32_t>(e) + 1u));
        }
        if (GLint l = glGetUniformLocation(program, "uSelected"); l >= 0) {
            glUniform1i(l, std::binary_search(selected.begin(), selected.end(), e) ? 1 : 0);
        }

        CustomMeshDraw customMesh;
        bool isCustomMesh = m_meshDrawProvider && m_meshDrawProvider(world, e, customMesh) && customMesh.vao != 0;
        UploadSkinningUniforms(program, customMesh, isCustomMesh);

        GLuint albedo = (isCustomMesh && customMesh.albedoTex != 0)
            ? customMesh.albedoTex
            : (part.albedoTexture != 0 ? static_cast<GLuint>(part.albedoTexture) : m_whiteTex);

        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, albedo);

        if (isCustomMesh) {
            glBindVertexArray(customMesh.vao);
            if (customMesh.indexed) {
                glDrawElements(GL_TRIANGLES, customMesh.count, customMesh.indexType, nullptr);
            } else {
                glDrawArrays(GL_TRIANGLES, 0, customMesh.count);
            }
        } else {
            DrawPartShape(part.shape);
        }
    };

    for (entt::entity e : partView) {
        if (!world.IsDescendantOf(e, world.GetWorkspace())) continue;
        const auto& part = partView.get<PartComponent>(e);
        if (part.transparency >= 0.999f) continue;
        if (part.transparency > 0.001f) {
            const glm::vec3 p = glm::vec3(partView.get<TransformComponent>(e).worldMatrix[3]);
            const glm::vec3 d = p - cameraPos;
            transparentParts.emplace_back(glm::dot(d, d), e);
            continue;
        }
        drawPart(e, 1.0f);
    }

    // Pass 3: Inverted-Hull Backface Anime Outlines (with GPU skinning!)
    if (lighting.outlineEnabled && lighting.outlineThickness > 0.0005f) {
        if (hasPickingTarget) {
            glColorMaski(1, GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
        }
        glEnable(GL_CULL_FACE);
        glCullFace(GL_FRONT);

        glUseProgram(m_outlineProgram);
        glUniformMatrix4fv(glGetUniformLocation(m_outlineProgram, "uViewProj"), 1, GL_FALSE, glm::value_ptr(viewProj));
        glUniform3fv(glGetUniformLocation(m_outlineProgram, "uCamPos"), 1, glm::value_ptr(cameraPos));
        glUniform1f(glGetUniformLocation(m_outlineProgram, "uOutlineThickness"), lighting.outlineThickness);
        glUniform3fv(glGetUniformLocation(m_outlineProgram, "uOutlineColor"), 1, glm::value_ptr(lighting.outlineColor));
        glUniform1i(glGetUniformLocation(m_outlineProgram, "uFogEnabled"), lighting.fogEnabled ? 1 : 0);
        glUniform1f(glGetUniformLocation(m_outlineProgram, "uFogStart"), lighting.fogStart);
        glUniform1f(glGetUniformLocation(m_outlineProgram, "uFogEnd"), lighting.fogEnd);
        glUniform3fv(glGetUniformLocation(m_outlineProgram, "uFogColor"), 1, glm::value_ptr(lighting.fogColor));

        GLint locWorldRigid = glGetUniformLocation(m_outlineProgram, "uWorldRigid");
        GLint locModel      = glGetUniformLocation(m_outlineProgram, "uModel");
        GLint locPartSize   = glGetUniformLocation(m_outlineProgram, "uPartSize");
        GLint locIsBox      = glGetUniformLocation(m_outlineProgram, "uIsBox");

        for (entt::entity e : partView) {
            if (!world.IsDescendantOf(e, world.GetWorkspace())) continue;
            if (partView.get<PartComponent>(e).transparency > 0.001f) continue;

            const auto& tr = partView.get<TransformComponent>(e);
            glm::mat4 model = tr.worldMatrix * glm::scale(glm::mat4(1.0f), tr.size);

            glUniformMatrix4fv(locWorldRigid, 1, GL_FALSE, glm::value_ptr(tr.worldMatrix));
            glUniformMatrix4fv(locModel, 1, GL_FALSE, glm::value_ptr(model));
            glUniform3fv(locPartSize, 1, glm::value_ptr(tr.size));

            CustomMeshDraw customMesh;
            bool isCustomMesh = m_meshDrawProvider && m_meshDrawProvider(world, e, customMesh) && customMesh.vao != 0;
            const int shape = partView.get<PartComponent>(e).shape;
            glUniform1i(locIsBox, (!isCustomMesh && shape == 1) ? 1 : 0);
            UploadSkinningUniforms(m_outlineProgram, customMesh, isCustomMesh);

            if (isCustomMesh) {
                glBindVertexArray(customMesh.vao);
                if (customMesh.indexed) {
                    glDrawElements(GL_TRIANGLES, customMesh.count, customMesh.indexType, nullptr);
                } else {
                    glDrawArrays(GL_TRIANGLES, 0, customMesh.count);
                }
            } else {
                DrawPartShape(shape);
            }
        }

        glCullFace(GL_BACK);
        if (hasPickingTarget) {
            glColorMaski(1, GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
        }
    }

    // Pass 4: Reference Grid Floor
    if (drawGrid) {
        glDisable(GL_CULL_FACE);
        glUseProgram(m_gridProgram);
        glUniformMatrix4fv(glGetUniformLocation(m_gridProgram, "uViewProj"), 1, GL_FALSE, glm::value_ptr(viewProj));
        glUniform3fv(glGetUniformLocation(m_gridProgram, "uCamPos"), 1, glm::value_ptr(cameraPos));
        glm::vec3 sky = GetSkyColor(world);
        glUniform3fv(glGetUniformLocation(m_gridProgram, "uSkyColor"), 1, glm::value_ptr(sky));
        glUniform1i(glGetUniformLocation(m_gridProgram, "uFogEnabled"), lighting.fogEnabled ? 1 : 0);
        glUniform1f(glGetUniformLocation(m_gridProgram, "uFogStart"), lighting.fogStart);
        glUniform1f(glGetUniformLocation(m_gridProgram, "uFogEnd"), lighting.fogEnd);

        glBindVertexArray(m_gridVao);
        glDrawArrays(GL_TRIANGLES, 0, 6);
        glEnable(GL_CULL_FACE);
    }

    // Pass 5: Translucent Parts (sorted back-to-front for smooth Transparency tweens & shockwave rings)
    if (!transparentParts.empty()) {
        std::sort(transparentParts.begin(), transparentParts.end(),
                  [](const auto& a, const auto& b) { return a.first > b.first; });
        boundProgram = 0;
        if (hasPickingTarget) {
            glColorMaski(1, GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
        }
        glEnable(GL_BLEND);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        glDepthMask(GL_FALSE);
        for (const auto& [distSq, e] : transparentParts) {
            const float alpha = std::clamp(1.0f - partView.get<PartComponent>(e).transparency, 0.0f, 1.0f);
            drawPart(e, alpha);
        }
        glDepthMask(GL_TRUE);
        glDisable(GL_BLEND);
        if (hasPickingTarget) {
            glColorMaski(1, GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
        }
    }

    glBindVertexArray(0);
    glUseProgram(0);
}

void SceneRenderer::RenderDebugColliders(
    const std::vector<DebugColliderBox>& boxes,
    const glm::mat4& view,
    const glm::mat4& projection
) {
    if (boxes.empty() || !m_lineProgram) return;

    GLint activeFbo = 0;
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &activeFbo);
    const bool hasPickingTarget = (activeFbo != 0);

    if (hasPickingTarget) {
        glColorMaski(1, GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
    }
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LEQUAL);

    glUseProgram(m_lineProgram);
    glBindVertexArray(m_wireCubeVao);

    GLint locMvp   = glGetUniformLocation(m_lineProgram, "uMVP");
    GLint locColor = glGetUniformLocation(m_lineProgram, "uColor");

    const glm::mat4 viewProj = projection * view;
    for (const auto& b : boxes) {
        glm::mat4 model = b.worldMatrix
            * glm::translate(glm::mat4(1.0f), b.localCenter)
            * glm::scale(glm::mat4(1.0f), b.halfExtents * 1.003f);
        glm::mat4 mvp = viewProj * model;

        glm::vec3 col = !b.canCollide
            ? glm::vec3(1.00f, 0.85f, 0.20f)
            : (b.anchored
                ? glm::vec3(0.25f, 0.78f, 1.00f)
                : glm::vec3(0.20f, 0.96f, 0.36f));

        glUniformMatrix4fv(locMvp, 1, GL_FALSE, glm::value_ptr(mvp));
        glUniform3fv(locColor, 1, glm::value_ptr(col));
        glDrawArrays(GL_LINES, 0, 24);
    }

    glBindVertexArray(0);
    glUseProgram(0);
    glDepthFunc(GL_LESS);
    if (hasPickingTarget) {
        glColorMaski(1, GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    }
}

} // namespace lego
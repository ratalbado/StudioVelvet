#include "engine/render/SceneRenderer.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstring>
#include <fstream>
#include <map>
#include <sstream>
#include <tuple>

#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp>

#include "engine/core/Log.hpp"
#include "engine/ecs/Materials.hpp"
#include "engine/project/Project.hpp"
#include "engine/render/NoiseTextures.hpp"
#include "engine/render/RenderStats.hpp"
#include "engine/vfx/DestructionSystem.hpp"

namespace velvet {

namespace {

#include "engine/render/SceneShaders.inl"

constexpr unsigned kBonesBlock = 3;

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

// `#include "velvet"` in a custom shader stands for the shared library
void ExpandInclude(std::string& code) {
    const size_t at = code.find("#include \"velvet\"");
    if (at != std::string::npos) code.replace(at, 17, shaderlib::Blocks() + shaderlib::Surface());
}

GLuint TinyTexture(GLint format, GLenum layout, GLenum type, const void* pixel) {
    GLuint texture = 0;
    glGenTextures(1, &texture);
    glBindTexture(GL_TEXTURE_2D, texture);
    glTexImage2D(GL_TEXTURE_2D, 0, format, 1, 1, 0, layout, type, pixel);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    return texture;
}

} // namespace

SceneRenderer::~SceneRenderer() { Shutdown(); }

void SceneRenderer::SetMeshDrawProvider(MeshDrawProvider provider) { m_meshDrawProvider = std::move(provider); }

const Shader& SceneRenderer::SurfaceShader(Pass pass, bool skinned) {
    Shader& shader = m_surfaces[static_cast<int>(pass) * 2 + (skinned ? 1 : 0)];
    if (shader) return shader;
    const std::string defines = std::string("#version 330 core\n") + (skinned ? "#define SKINNED\n" : "") +
        (pass == Pass::Water ? "#define WATER\n" : pass == Pass::SeeThrough ? "#define SEE_THROUGH\n" : "#define OPAQUE\n");
    const char* names[] = {"Surface", "Surface", "Water", "Glass"};
    shader.Start(defines + shaderlib::Blocks() + kInstanceInputs + kSurfaceVert, defines + shaderlib::Blocks() + shaderlib::Surface() + kSurfaceFrag,
                   std::string(names[static_cast<int>(pass)]) + (skinned ? "Skinned" : ""), [skinned](const Shader& s) {
        shaderlib::Attach(s);
        s.Set("uAlbedoMap", 0);
        s.Set("uGrassBlades", 1);
        s.Set("uRelief", 2);
        s.Set("uFine", 3);
        s.Set("uSceneColor", 6);
        s.Set("uSceneDepth", 7);
        if (skinned) glUniformBlockBinding(s.Id(), glGetUniformBlockIndex(s.Id(), "BonesBlock"), kBonesBlock);
    });
    return shader;
}

bool SceneRenderer::Init() {
    const auto simple = [](Shader& shader, const char* defines, const std::string& vert, const std::string& frag, const char* name) {
        const std::string head = std::string("#version 330 core\n") + defines + shaderlib::Blocks();
        shader.Start(head + vert, frag.starts_with("#version") ? frag : head + frag, name, [](const Shader& s) {
            shaderlib::Attach(s);
            const GLuint bones = glGetUniformBlockIndex(s.Id(), "BonesBlock");
            if (bones != GL_INVALID_INDEX) glUniformBlockBinding(s.Id(), bones, kBonesBlock);
        });
    };
    const std::string instance = kInstanceInputs, outlineFrag = shaderlib::Surface() + kOutlineFrag;
    // All of them are started here and waited for at the end
    SurfaceShader(Pass::Opaque, false);
    SurfaceShader(Pass::Opaque, true);
    SurfaceShader(Pass::Water, false);
    SurfaceShader(Pass::SeeThrough, false);
    simple(m_depth, "", instance + kDepthVert, kEmptyFrag, "Depth");
    simple(m_depthSkinned, "#define SKINNED\n", instance + kDepthVert, kEmptyFrag, "DepthSkinned");
    simple(m_outline, "", instance + kOutlineVert, outlineFrag, "Outline");
    simple(m_outlineSkinned, "#define SKINNED\n", instance + kOutlineVert, outlineFrag, "OutlineSkinned");
    simple(m_grid, "", kGridVert, kGridFrag, "Grid");
    m_line.Start(kLineVert, kLineFrag, "Line");
    if (!m_environment.Init() || !m_occlusion.Init() || !m_clouds.Init() || !m_underwater.Init() || !m_vegetation.Init() || !m_terrain.Init()) return false;

    const uint32_t white = 0xFFFFFFFFu;
    const float farthest = 1.0f;
    m_white = TinyTexture(GL_RGBA8, GL_RGBA, GL_UNSIGNED_BYTE, &white);
    m_litDepth = TinyTexture(GL_DEPTH_COMPONENT24, GL_DEPTH_COMPONENT, GL_FLOAT, &farthest);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_COMPARE_MODE, GL_COMPARE_REF_TO_TEXTURE);
    m_waterNoise = CreateWaterNoise();
    m_cloudNoise = BuildCloudVolume();
    m_detail = BuildDetailNoise();
    m_grass = BuildGrassBlades();
    glGenBuffers(1, &m_stream);
    glGenBuffers(1, &m_bones);
    glGetIntegerv(GL_UNIFORM_BUFFER_OFFSET_ALIGNMENT, &m_uniformAlignment);
    if (!InitShadowMap()) return false;
    InitPrimitiveShapes();

    const auto positions = [](GLuint& vao, GLuint& vbo, const void* data, size_t size) {
        glGenVertexArrays(1, &vao);
        glGenBuffers(1, &vbo);
        glBindVertexArray(vao);
        glBindBuffer(GL_ARRAY_BUFFER, vbo);
        glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(size), data, GL_STATIC_DRAW);
        glEnableVertexAttribArray(0);
        glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 3 * sizeof(float), nullptr);
    };
    positions(m_gridVao, m_gridVbo, kGridQuad, sizeof(kGridQuad));
    positions(m_wireCubeVao, m_wireCubeVbo, kWireCubeVertices, sizeof(kWireCubeVertices));
    glBindVertexArray(0);
    return Shader::FinishAll();
}

// Position, normal and UV of loose triangles. Shares equal vertices, so the GPU transforms each once.
SceneRenderer::Mesh SceneRenderer::MakeMesh(const std::vector<float>& loose) {
    std::vector<float> vertices;
    std::vector<uint16_t> indices;
    std::map<std::array<int, 8>, uint16_t> known;
    for (size_t i = 0; i + 8 <= loose.size(); i += 8) {
        std::array<int, 8> key;
        for (int k = 0; k < 8; ++k) key[k] = static_cast<int>(std::lround(loose[i + k] * 20000.0f));
        const auto [it, added] = known.try_emplace(key, static_cast<uint16_t>(vertices.size() / 8));
        if (added) vertices.insert(vertices.end(), loose.begin() + static_cast<std::ptrdiff_t>(i), loose.begin() + static_cast<std::ptrdiff_t>(i) + 8);
        indices.push_back(it->second);
    }
    Mesh mesh;
    mesh.count = static_cast<GLsizei>(indices.size());
    glGenVertexArrays(1, &mesh.vao);
    glGenBuffers(1, &mesh.vertices);
    glGenBuffers(1, &mesh.indices);
    glBindVertexArray(mesh.vao);
    glBindBuffer(GL_ARRAY_BUFFER, mesh.vertices);
    glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(vertices.size() * sizeof(float)), vertices.data(), GL_STATIC_DRAW);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, mesh.indices);
    glBufferData(GL_ELEMENT_ARRAY_BUFFER, static_cast<GLsizeiptr>(indices.size() * sizeof(uint16_t)), indices.data(), GL_STATIC_DRAW);
    constexpr GLsizei stride = 8 * sizeof(float);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, stride, nullptr);
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<void*>(3 * sizeof(float)));
    glEnableVertexAttribArray(2);
    glVertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<void*>(6 * sizeof(float)));
    glBindVertexArray(0);
    return mesh;
}

void SceneRenderer::InitPrimitiveShapes() {
    constexpr float kPi = 3.14159265358979323846f;
    auto pushV = [](std::vector<float>& dst, const glm::vec3& p, const glm::vec3& n, float u, float v) {
        dst.insert(dst.end(), {p.x, p.y, p.z, n.x, n.y, n.z, u, v});
    };
    m_shapes[1] = MakeMesh({std::begin(kCubeVertices), std::end(kCubeVertices)});
    m_plane = MakeMesh({-0.5f, 0, 0.5f, 0, 1, 0, 0, 0,  0.5f, 0, 0.5f, 0, 1, 0, 1, 0,   0.5f, 0, -0.5f, 0, 1, 0, 1, 1,
                         0.5f, 0, -0.5f, 0, 1, 0, 1, 1, -0.5f, 0, -0.5f, 0, 1, 0, 0, 1, -0.5f, 0, 0.5f, 0, 1, 0, 0, 0});

    // 1. UV Sphere (PartType::Ball = 0), radius 0.5
    for (const bool isFar : {false, true}) {
        std::vector<float> verts;
        const int kSlices = isFar ? 16 : 48;
        const int kStacks = isFar ? 10 : 28;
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
        (isFar ? m_farShapes : m_shapes)[0] = MakeMesh(verts);
    }

    // 2. Upright Y-Axis Cylinder (PartType::Cylinder = 2), radius 0.5, height 1.0
    for (const bool isFar : {false, true}) {
        std::vector<float> verts;
        const int kSegs = isFar ? 14 : 40;
        verts.reserve(static_cast<size_t>(kSegs) * 96);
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
        (isFar ? m_farShapes : m_shapes)[2] = MakeMesh(verts);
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
        m_shapes[3] = MakeMesh(verts);
    }
}

bool SceneRenderer::InitShadowMap() {
    glGenFramebuffers(1, &m_shadowFbo);
    glGenTextures(1, &m_shadowTex);
    glBindTexture(GL_TEXTURE_2D_ARRAY, m_shadowTex);
    glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_COMPARE_MODE, GL_COMPARE_REF_TO_TEXTURE);
    glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_COMPARE_FUNC, GL_LEQUAL);
    glGenSamplers(1, &m_plainDepth);
    glSamplerParameteri(m_plainDepth, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glSamplerParameteri(m_plainDepth, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glSamplerParameteri(m_plainDepth, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glSamplerParameteri(m_plainDepth, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glSamplerParameteri(m_plainDepth, GL_TEXTURE_COMPARE_MODE, GL_NONE);
    m_shadowSize = 256;
    glTexImage3D(GL_TEXTURE_2D_ARRAY, 0, GL_DEPTH_COMPONENT24, m_shadowSize, m_shadowSize, 2, 0, GL_DEPTH_COMPONENT, GL_FLOAT, nullptr);

    glBindFramebuffer(GL_FRAMEBUFFER, m_shadowFbo);
    glFramebufferTextureLayer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, m_shadowTex, 0, 0);
    glDrawBuffer(GL_NONE);
    glReadBuffer(GL_NONE);
    const bool ok = glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
    if (!ok) Logger::Error("The shadow map framebuffer is incomplete.");
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    return ok;
}

void SceneRenderer::ReloadShaders() {
    m_customShaders.clear();
    m_environment.ForgetPanorama();
    Logger::Info("Reloaded custom GLSL shaders.");
}

void SceneRenderer::Shutdown() {
    if (!m_stream) return;
    m_customShaders.clear();
    m_surfaces.clear();
    for (Shader* s : {&m_depth, &m_depthSkinned, &m_outline, &m_outlineSkinned, &m_grid, &m_line}) s->Destroy();
    m_environment.Shutdown();
    m_materials.Shutdown();
    m_vegetation.Shutdown();
    m_occlusion.Shutdown();
    m_clouds.Shutdown();
    m_underwater.Shutdown();
    m_terrain.Shutdown();
    shaderlib::DestroyBuffers();
    for (Mesh* m : {&m_shapes[0], &m_shapes[1], &m_shapes[2], &m_shapes[3], &m_farShapes[0], &m_farShapes[2], &m_plane}) {
        glDeleteVertexArrays(1, &m->vao);
        glDeleteBuffers(1, &m->vertices);
        glDeleteBuffers(1, &m->indices);
        *m = {};
    }
    for (GLuint* v : {&m_gridVao, &m_wireCubeVao}) { glDeleteVertexArrays(1, v); *v = 0; }
    for (GLuint* b : {&m_gridVbo, &m_wireCubeVbo, &m_stream, &m_bones}) { glDeleteBuffers(1, b); *b = 0; }
    for (GLuint* t : {&m_white, &m_litDepth, &m_waterNoise, &m_cloudNoise, &m_detail, &m_grass, &m_opaqueColor, &m_opaqueDepth, &m_shadowTex}) { glDeleteTextures(1, t); *t = 0; }
    glDeleteFramebuffers(1, &m_shadowFbo);
    glDeleteSamplers(1, &m_plainDepth);
    m_shadowFbo = m_plainDepth = 0;
    m_hasCopy = false;
    m_copyW = m_copyH = m_shadowSize = 0;
}

const Shader* SceneRenderer::CustomShader(const std::string& vertPath, const std::string& fragPath) {
    const std::string vert = vertPath.empty() ? "" : ResolveAssetPath(vertPath, AssetKind::Shader);
    const std::string frag = fragPath.empty() ? "" : ResolveAssetPath(fragPath, AssetKind::Shader);
    const std::string key = vert + "|" + frag;
    if (const auto it = m_customShaders.find(key); it != m_customShaders.end()) return it->second.get();

    std::unique_ptr<Shader>& shader = m_customShaders[key];
    std::string vertCode = kCustomVert;
    std::string fragCode = "#version 330 core\n" + shaderlib::Blocks() + shaderlib::Surface() + kCustomFrag;
    if (!vert.empty() && !ReadTextFile(vert, vertCode)) { Logger::Error("Vertex shader not found: " + vertPath); return nullptr; }
    if (!frag.empty() && !ReadTextFile(frag, fragCode)) { Logger::Error("Fragment shader not found: " + fragPath); return nullptr; }
    ExpandInclude(vertCode);
    ExpandInclude(fragCode);
    auto made = std::make_unique<Shader>();
    if (!made->Compile(vertCode, fragCode, key)) return nullptr;
    const bool usesLibrary = made->Has("uEnvCube") || glGetUniformBlockIndex(made->Id(), "LightingBlock") != GL_INVALID_INDEX;
    shaderlib::Attach(*made);
    made->Set("uAlbedoMap", 0);
    made->Set("uSceneColor", 6);
    made->Set("uSceneDepth", 7);
    if (!usesLibrary) made->Set("uShadowMap", 5); // One map without layers, always lit
    Logger::Info("Loaded custom GLSL shader: " + key);
    shader = std::move(made);
    return shader.get();
}

glm::vec3 SceneRenderer::GetSkyColor(const World& world) const { return shaderlib::Lin(world.GetLightingSettings().fogColor); }

// ---------------------------------------------------------------- what to draw ---

void SceneRenderer::GatherItems(World& world, const glm::mat4& view, const Frustum& frustum, const std::vector<entt::entity>& selected, float time) {
    m_items.clear();
    m_boneData.clear();
    m_grassParts.clear();
    m_leafParts.clear();
    m_solidParts.clear();
    const int quality = static_cast<int>(m_graphics.quality);
    const bool plants = quality >= 2;
    auto& reg = world.Registry();
    const entt::entity workspace = world.GetWorkspace();
    const auto view3 = reg.view<TransformComponent, PartComponent>();
    // A Part without a mesh of its own is common, so its material is only looked up when it changes
    const MaterialInfo* material = &Materials().front();
    std::string_view materialName = material->name;

    for (const entt::entity e : view3) {
        const auto& part = view3.get<PartComponent>(e);
        if (part.transparency >= 1.0f || !world.IsDescendantOf(e, workspace)) continue;
        const auto& tr = view3.get<TransformComponent>(e);
        if (part.material != materialName) { material = &FindMaterial(part.material); materialName = part.material; }

        Item item{};
        item.entity = e;
        item.part = &part;
        item.pattern = material->pattern;
        item.isBubble = material->pattern == MaterialPattern::Bubble;
        CustomMeshDraw mesh;
        glm::vec3 center(0.0f), half(0.5f);
        if (m_meshDrawProvider && m_meshDrawProvider(world, e, mesh) && mesh.vao != 0) {
            item.vao = mesh.vao;
            item.count = mesh.count;
            item.indexType = mesh.indexed ? mesh.indexType : 0;
            item.texture = mesh.albedoTex;
            center = mesh.boundsCenter;
            half = mesh.boundsHalf;
            if (mesh.isSkinned && mesh.boneMatrices && mesh.boneCount > 0) {
                item.boneMatrices = mesh.boneMatrices;
                item.boneCount = std::min(mesh.boneCount, kMaxBones);
                half = glm::vec3(std::max({half.x, half.y, half.z}) * 1.6f); // Arms and jumps leave the resting box
            }
        } else {
            const int kind = item.isBubble && part.shape == 1 ? 0 : std::clamp(part.shape, 0, 3);
            const float away = glm::distance(glm::vec3(tr.worldMatrix[3]), m_camera.position), radius = 0.5f * std::max({tr.size.x, tr.size.y, tr.size.z});
            const Mesh& shape = m_farShapes[kind].vao && radius < away * 0.022f ? m_farShapes[kind] : m_shapes[kind];
            item.vao = shape.vao;
            item.count = shape.count;
            item.indexType = shape.indexType;
            item.isBox = kind == 1;
            item.isBall = kind == 0;
            item.isRound = kind == 2;
        }
        if (item.texture == 0) item.texture = part.albedoTexture ? part.albedoTexture : m_white;

        glm::mat4 model = tr.worldMatrix;
        for (int i = 0; i < 3; ++i) model[i] *= tr.size[i];
        if (item.isBubble && part.bubbleMotion) {
            const float phase = time * 1.26f + model[3].x + model[3].z * 0.73f, drift = m_lighting.bubbleDrift;
            model[3].y += drift * std::sin(phase);
            model[3].x += drift * 0.48f * std::sin(phase * 0.64f);
            const float wobble = 1.0f + drift * 0.095f * std::sin(phase * 1.43f);
            model[0] *= wobble; model[1] /= wobble * wobble; model[2] *= wobble;
        }

        const glm::vec3 middle = glm::vec3(model * glm::vec4(center, 1.0f));
        const glm::vec3 reach = glm::abs(glm::vec3(model[0])) * half.x + glm::abs(glm::vec3(model[1])) * half.y + glm::abs(glm::vec3(model[2])) * half.z;
        item.min = middle - reach;
        item.max = middle + reach;
        item.visible = frustum.BoxVisible(item.min, item.max);
        item.distance = -(view * glm::vec4(middle, 1.0f)).z;
        ++(item.visible ? FrameStats().visibleObjects : FrameStats().culledObjects);

        const bool water = material->pattern == MaterialPattern::Water;
        if (!part.customVertPath.empty() || !part.customFragPath.empty()) item.custom = CustomShader(part.customVertPath, part.customFragPath);
        item.pass = part.transparency > 0.0f || item.isBubble ? Pass::SeeThrough : water ? Pass::Water : item.custom ? Pass::Custom : Pass::Opaque;
        if (water && !item.isBubble) item.pass = Pass::Water;

        glm::vec3 color = shaderlib::Lin(part.color);
        const glm::uvec2 ids(static_cast<uint32_t>(e) + 1u, std::binary_search(selected.begin(), selected.end(), e) ? 1u : 0u);
        if (plants && !item.boneMatrices) {
            const int shape = mesh.vao ? -1 : std::clamp(part.shape, 0, 3);
            Vegetation::Part plant{model, item.min, item.max, color, part.macroVariation, shape, ids, frustum.BoxVisible(item.min - 0.4f, item.max + 0.4f)};
            if (item.pass == Pass::Opaque && item.pattern == MaterialPattern::Foliage && shape >= 0) {
                const float away = glm::distance(m_camera.position, glm::clamp(m_camera.position, item.min, item.max));
                const float leaf = Vegetation::LeafLength(tr.size, away, quality);
                if (leaf > 0.0f) { // The Part itself becomes the dark inside of the bush
                    const float near = 1.0f - glm::smoothstep(0.12f, 0.22f, leaf / std::max({tr.size.x, tr.size.y, tr.size.z}));
                    m_leafParts.push_back(plant);
                    item.isBush = near > 0.5f;
                    color *= 1.0f - 0.58f * near;
                    for (int i = 0; i < 3; ++i) model[i] *= 1.0f - 0.12f * near;
                }
            } else if (item.pattern == MaterialPattern::Grass && item.pass == Pass::Opaque && (shape == 0 || shape == 1)) {
                m_grassParts.push_back(plant);
            }
            if (!item.isBubble) m_solidParts.push_back(plant);
        }

        Instance& d = item.data;
        const glm::mat4 rows = glm::transpose(model);
        d.transform = {{rows[0], rows[1], rows[2]}};
        const bool neon = part.material == "Neon"; // Glows in its own color
        d.color = glm::vec4(color, 1.0f - part.transparency);
        d.pbr = {part.roughness, part.metallic, part.clearcoat, part.clearcoatRoughness};
        d.extra = {part.ior, part.iridescence, item.isBush ? 0.0f : part.specularStrength, part.normalStrength};
        d.emissive = glm::vec4((neon ? color * shaderlib::Lin(part.emissiveColor) : shaderlib::Lin(part.emissiveColor)) * part.emissiveIntensity, part.macroVariation);
        d.pattern = {part.worldUV ? -part.uvScale : part.uvScale, static_cast<float>(material->pattern), part.receiveCaustics || m_lighting.underwater ? 1.0f : 0.0f,
                     (material->worldSpace ? 1.0f : 0.0f) + (item.isBox ? 2.0f : item.isRound ? 4.0f : 0.0f) + (item.isBall ? 8.0f : 0.0f)};
        d.ids = ids;

        if (item.boneMatrices) {
            // The shader sees a block of 128 bones, so every mesh gets that much room
            const size_t align = static_cast<size_t>(std::max(m_uniformAlignment, 16));
            const size_t room = (kMaxBones * sizeof(glm::mat4) + align - 1) / align * align;
            item.bones = static_cast<int>(m_boneData.size());
            m_boneData.resize(m_boneData.size() + room);
            std::memcpy(m_boneData.data() + item.bones, item.boneMatrices, static_cast<size_t>(item.boneCount) * sizeof(glm::mat4));
        }
        m_items.push_back(item);
    }

    // Opaque: few state changes first, then front to back. See-through: back to front.
    std::sort(m_items.begin(), m_items.end(), [](const Item& a, const Item& b) {
        if (a.pass != b.pass) return a.pass < b.pass;
        if (a.pass == Pass::SeeThrough) return a.distance > b.distance;
        return std::tie(a.custom, a.bones, a.pattern, a.vao, a.texture, a.distance) < std::tie(b.custom, b.bones, b.pattern, b.vao, b.texture, b.distance);
    });
    if (!m_boneData.empty()) {
        glBindBuffer(GL_UNIFORM_BUFFER, m_bones);
        glBufferData(GL_UNIFORM_BUFFER, static_cast<GLsizeiptr>(m_boneData.size()), nullptr, GL_STREAM_DRAW);
        glBufferSubData(GL_UNIFORM_BUFFER, 0, static_cast<GLsizeiptr>(m_boneData.size()), m_boneData.data());
    }
}

void SceneRenderer::GatherLights(World& world, const glm::vec3& cameraPos, const Frustum& frustum) {
    struct Candidate { shaderlib::LightData data; float score; };
    static thread_local std::vector<Candidate> found;
    found.clear();
    auto& reg = world.Registry();
    for (const entt::entity e : reg.view<LightComponent, TransformComponent>()) {
        const auto& lamp = reg.get<LightComponent>(e);
        if (!lamp.enabled || lamp.range <= 0.0f || lamp.brightness <= 0.0f || !world.IsDescendantOf(e, world.GetWorkspace())) continue;
        const glm::mat4& m = reg.get<TransformComponent>(e).worldMatrix;
        const glm::vec3 position(m[3]);
        const ClassType kind = reg.get<InstanceComponent>(e).classType;
        const float reach = lamp.range + (kind == ClassType::AreaLight ? 0.5f * (lamp.width + lamp.height) : 0.0f);
        if (!frustum.SphereVisible(position, reach)) continue;
        const float type = kind == ClassType::SpotLight ? 1.0f : kind == ClassType::AreaLight ? 2.0f : kind == ClassType::EmissiveLight ? 3.0f : 0.0f;
        const float outer = glm::radians(0.5f * lamp.spotAngle), inner = glm::radians(0.5f * std::min(lamp.innerAngle, lamp.spotAngle));
        found.push_back({{glm::vec4(position, lamp.range), glm::vec4(shaderlib::Lin(lamp.color) * lamp.brightness, type),
                          glm::vec4(-glm::normalize(glm::vec3(m[2])), std::cos(outer)),
                          glm::vec4(glm::normalize(glm::vec3(m[0])), lamp.width * 0.5f), glm::vec4(glm::normalize(glm::vec3(m[1])), lamp.height * 0.5f),
                          {std::cos(inner), lamp.falloff, lamp.castShadows && m_graphics.shadowsEnabled ? 1.0f : 0.0f, 0.0f}},
                         lamp.brightness * lamp.range / (1.0f + glm::distance(position, cameraPos))});
    }
    // With more than 16 in view, those that matter most
    std::sort(found.begin(), found.end(), [](const Candidate& a, const Candidate& b) { return a.score > b.score; });
    shaderlib::LightData lights[shaderlib::kMaxLights];
    const int count = std::min(static_cast<int>(found.size()), shaderlib::kMaxLights);
    bool casts = false;
    glm::vec3 min(1e9f), max(-1e9f);
    for (int i = 0; i < count; ++i) {
        lights[i] = found[i].data;
        if (lights[i].params.z <= 0.0f) continue;
        casts = true;
        min = glm::min(min, glm::vec3(lights[i].position) - lights[i].position.w);
        max = glm::max(max, glm::vec3(lights[i].position) + lights[i].position.w);
    }

    // Lamps with CastShadows are blocked by the 12 largest solid Parts near them, as boxes
    glm::mat4 blockers[shaderlib::kMaxBlockers];
    int blockerCount = 0;
    if (casts) {
        std::vector<std::pair<float, const Item*>> boxes;
        for (const Item& item : m_items) {
            if ((item.pass != Pass::Opaque && item.pass != Pass::Custom) || glm::any(glm::greaterThan(item.min, max)) || glm::any(glm::lessThan(item.max, min))) continue;
            const glm::vec3 size = item.max - item.min;
            boxes.push_back({size.x * size.y + size.y * size.z + size.z * size.x, &item});
        }
        const size_t keep = std::min<size_t>(boxes.size(), shaderlib::kMaxBlockers);
        std::partial_sort(boxes.begin(), boxes.begin() + static_cast<std::ptrdiff_t>(keep), boxes.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
        for (size_t i = 0; i < keep; ++i) {
            const auto& rows = boxes[i].second->data.transform.rows;
            const glm::mat4 model = glm::transpose(glm::mat4(rows[0], rows[1], rows[2], glm::vec4(0, 0, 0, 1)));
            if (std::abs(glm::determinant(model)) > 1e-10f) blockers[blockerCount++] = glm::inverse(model);
        }
    }
    FrameStats().activeLights = count + (m_lighting.sunIntensity > 0.0f ? 1 : 0);
    shaderlib::UploadLights(lights, count, blockers, blockerCount);
}

// ------------------------------------------------------------- shadows of the sun ---

// Each cascade is a sphere around its part of the view. The sphere never changes size and only
// moves by whole shadow texels, so edges do not crawl when the camera turns or walks.
void SceneRenderer::ComputeCascades(const glm::mat4& view, const glm::mat4& projection) {
    m_frame.cascades = 0;
    if (!m_lighting.shadowsEnabled) return;
    const int quality = static_cast<int>(m_graphics.quality);
    m_frame.cascades = quality <= 1 ? 1.0f : 2.0f;
    const float end = std::max(5.0f, m_lighting.shadowDistance);
    m_frame.cascadeSplit = quality <= 1 ? std::min(end, 60.0f) : std::min(35.0f, end * 0.5f);
    m_frame.shadowEnd = end;

    const int size = quality >= 3 ? 2048 : quality == 2 ? 1536 : 1024;
    if (size != m_shadowSize) {
        m_shadowSize = size;
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D_ARRAY, m_shadowTex);
        glTexImage3D(GL_TEXTURE_2D_ARRAY, 0, GL_DEPTH_COMPONENT24, size, size, 2, 0, GL_DEPTH_COMPONENT, GL_FLOAT, nullptr);
    }

    const glm::vec3 sun = glm::dot(m_lighting.sunDirection, m_lighting.sunDirection) > 1e-8f ? glm::normalize(m_lighting.sunDirection) : glm::vec3(0, 1, 0);
    const glm::vec3 up = std::abs(sun.y) > 0.98f ? glm::vec3(0, 0, 1) : glm::vec3(0, 1, 0);
    const glm::mat3 toLight = glm::mat3(glm::lookAt(glm::vec3(0.0f), -sun, up));
    const glm::mat4 toWorld = glm::inverse(view);
    const glm::vec2 slope(1.0f / projection[0][0], 1.0f / projection[1][1]);
    for (int i = 0; i < static_cast<int>(m_frame.cascades); ++i) {
        const float a = i == 0 ? 0.1f : m_frame.cascadeSplit * 0.84f, b = i == 0 ? m_frame.cascadeSplit : end;
        // Smallest sphere through the corners of the slice, on the view axis
        const float k = glm::dot(slope, slope);
        const float middle = std::min(0.5f * (a + b) * (1.0f + k), b);
        const float radius = std::ceil(std::sqrt((b - middle) * (b - middle) + b * b * k) * 4.0f) / 4.0f;
        const float texel = 2.0f * radius / static_cast<float>(size);
        glm::vec3 center = toLight * glm::vec3(toWorld * glm::vec4(0.0f, 0.0f, -middle, 1.0f));
        center.x = std::floor(center.x / texel) * texel;
        center.y = std::floor(center.y / texel) * texel;
        const float depth = std::max(radius, 60.0f); // Casters farther towards the sun are clamped to the front
        const glm::mat4 box = glm::ortho(center.x - radius, center.x + radius, center.y - radius, center.y + radius, -center.z - depth, -center.z + depth);
        m_frame.cascadeMatrix[i] = box * glm::mat4(toLight);
        m_frame.cascadeTexel[i] = texel;
    }
}

void SceneRenderer::DrawShadows() {
    if (m_frame.cascades <= 0.0f) return;
    GLint fbo = 0, viewport[4];
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &fbo);
    glGetIntegerv(GL_VIEWPORT, viewport);
    glBindFramebuffer(GL_FRAMEBUFFER, m_shadowFbo);
    glViewport(0, 0, m_shadowSize, m_shadowSize);
    glActiveTexture(GL_TEXTURE0 + shaderlib::kDetailNoise); // Leaves move in the wind
    glBindTexture(GL_TEXTURE_2D, m_detail);
    glActiveTexture(GL_TEXTURE0);
    glEnable(GL_DEPTH_CLAMP);
    glEnable(GL_POLYGON_OFFSET_FILL);
    glPolygonOffset(1.5f, 2.0f);
    for (int i = 0; i < static_cast<int>(m_frame.cascades); ++i) {
        glFramebufferTextureLayer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, m_shadowTex, 0, i);
        glClear(GL_DEPTH_BUFFER_BIT);
        DrawDepth(m_shadowDraws[i], m_frame.cascadeMatrix[i]);
        m_vegetation.DrawShadows(m_frame.cascadeMatrix[i]);
        if (m_terrain.HasTerrain()) m_terrain.DrawDepth(m_frame.cascadeMatrix[i], Frustum::FromMatrix(m_frame.cascadeMatrix[i]).WithoutNear());
        if (m_destruction) m_destruction->RenderShadows(m_frame.cascadeMatrix[i]);
    }
    glDisable(GL_POLYGON_OFFSET_FILL);
    glDisable(GL_DEPTH_CLAMP);
    glBindFramebuffer(GL_FRAMEBUFFER, static_cast<GLuint>(fbo));
    glViewport(viewport[0], viewport[1], viewport[2], viewport[3]);
}

// ------------------------------------------------------------------ instancing ---

// Neighbors in m_items that share mesh and texture become one draw. Skinned meshes stay alone.
template <typename Keep> void SceneRenderer::AddTransforms(std::vector<Draw>& draws, Keep&& keep) {
    draws.clear();
    for (const Item& item : m_items) {
        if ((item.pass != Pass::Opaque && item.pass != Pass::Custom) || !keep(item)) continue;
        if (draws.empty() || draws.back().item->vao != item.vao || draws.back().item->isBush != item.isBush || item.bones >= 0) draws.push_back({&item, m_streamData.size(), 0});
        ++draws.back().count;
        const auto* bytes = reinterpret_cast<const std::byte*>(&item.data.transform);
        m_streamData.insert(m_streamData.end(), bytes, bytes + sizeof(Transform));
    }
}

void SceneRenderer::AddInstances(std::vector<Draw>& draws, Pass pass) {
    draws.clear();
    for (const Item& item : m_items) {
        if (item.pass != pass || !item.visible) continue;
        const Item* last = draws.empty() ? nullptr : draws.back().item;
        if (!last || last->vao != item.vao || last->texture != item.texture || last->pattern != item.pattern || last->custom != item.custom || item.custom || item.bones >= 0)
            draws.push_back({&item, m_streamData.size(), 0});
        ++draws.back().count;
        const auto* bytes = reinterpret_cast<const std::byte*>(&item.data);
        m_streamData.insert(m_streamData.end(), bytes, bytes + sizeof(Instance));
    }
}

void SceneRenderer::UploadStream() {
    glBindBuffer(GL_ARRAY_BUFFER, m_stream);
    const auto size = static_cast<GLsizeiptr>(std::max<size_t>(m_streamData.size(), 1));
    glBufferData(GL_ARRAY_BUFFER, size, nullptr, GL_STREAM_DRAW); // Fresh memory: never waits for the last frame
    if (!m_streamData.empty()) glBufferSubData(GL_ARRAY_BUFFER, 0, size, m_streamData.data());
}

void SceneRenderer::DrawBatch(const Draw& draw, bool transformsOnly) {
    const Item& item = *draw.item;
    glBindVertexArray(item.vao);
    glBindBuffer(GL_ARRAY_BUFFER, m_stream);
    const GLsizei stride = transformsOnly ? sizeof(Transform) : sizeof(Instance);
    const int rows = transformsOnly ? 3 : 8;
    for (int i = 0; i < 9; ++i) {
        const GLuint slot = 5 + static_cast<GLuint>(i);
        if (transformsOnly && i >= rows) { glDisableVertexAttribArray(slot); continue; }
        const auto* at = reinterpret_cast<void*>(draw.offset + static_cast<size_t>(i) * sizeof(glm::vec4));
        glEnableVertexAttribArray(slot);
        glVertexAttribDivisor(slot, 1);
        if (i < rows) glVertexAttribPointer(slot, 4, GL_FLOAT, GL_FALSE, stride, at);
        else glVertexAttribIPointer(slot, 2, GL_UNSIGNED_INT, stride, at);
    }
    if (item.bones >= 0) glBindBufferRange(GL_UNIFORM_BUFFER, kBonesBlock, m_bones, item.bones, kMaxBones * sizeof(glm::mat4));
    if (item.indexType) glDrawElementsInstanced(GL_TRIANGLES, item.count, item.indexType, nullptr, draw.count);
    else glDrawArraysInstanced(GL_TRIANGLES, 0, item.count, draw.count);
    FrameStats().Draw(item.count / 3, draw.count);
}

void SceneRenderer::DrawDepth(const std::vector<Draw>& draws, const glm::mat4& target) {
    const Shader* bound = nullptr;
    for (const Draw& draw : draws) {
        const Shader* shader = draw.item->bones >= 0 ? &m_depthSkinned : &m_depth;
        if (shader != bound) { shader->Use(); shader->Set("uTarget", target); bound = shader; }
        DrawBatch(draw, true);
    }
}

// ---------------------------------------------------------------------- passes ---

// Textures that every lit surface reads, on units 8 and up. They stay bound for the passes after this.
void SceneRenderer::BindShared() {
    const auto bind = [](int unit, GLenum target, GLuint texture) { glActiveTexture(GL_TEXTURE0 + static_cast<GLenum>(unit)); glBindTexture(target, texture); };
    bind(1, GL_TEXTURE_2D, m_grass);
    bind(5, GL_TEXTURE_2D, m_litDepth);
    bind(shaderlib::kShadowMap, GL_TEXTURE_2D_ARRAY, m_shadowTex);
    bind(shaderlib::kShadowDepth, GL_TEXTURE_2D_ARRAY, m_shadowTex);
    glBindSampler(shaderlib::kShadowDepth, m_plainDepth);
    bind(6, GL_TEXTURE_2D, m_opaqueColor ? m_opaqueColor : m_white);
    bind(7, GL_TEXTURE_2D, m_opaqueDepth ? m_opaqueDepth : m_white);
    bind(shaderlib::kEnvironment, GL_TEXTURE_CUBE_MAP, m_environment.ReflectionCube());
    bind(shaderlib::kCloudNoise, GL_TEXTURE_3D, m_cloudNoise);
    bind(shaderlib::kDetailNoise, GL_TEXTURE_2D, m_detail);
    bind(shaderlib::kWaterNoise, GL_TEXTURE_2D, m_waterNoise);
    bind(shaderlib::kPanorama, GL_TEXTURE_2D, m_environment.Panorama() ? m_environment.Panorama() : m_white);
    bind(shaderlib::kAmbientOcclusion, GL_TEXTURE_2D, m_frame.aoReady ? m_occlusion.Texture() : m_white);
    glActiveTexture(GL_TEXTURE0);
}

void SceneRenderer::DrawCustom(const Item& item, float time) {
    const Shader& s = *item.custom;
    const LightingComponent& l = m_lighting;
    const PartComponent& part = *item.part;
    s.Use();
    s.Set("uViewProj", m_camera.viewProj);
    s.Set("uLightSpace", m_frame.cascadeMatrix[0]);
    s.Set("uCamPos", m_camera.position);
    s.Set("uTime", time);
    s.Set("uSunDir", glm::normalize(l.sunDirection));
    s.Set("uSunColor", shaderlib::KeyColor(l));
    s.Set("uSunIntensity", l.sunIntensity);
    s.Set("uShadowColor", l.shadowColor);
    s.Set("uAmbientColor", l.ambientColor);
    s.Set("uCelSteps", std::clamp(l.celSteps, 2, 8));
    s.Set("uCelSmoothness", l.celSmoothness);
    s.Set("uRimColor", l.rimColor);
    s.Set("uRimStrength", l.rimEnabled ? l.rimStrength : 0.0f);
    s.Set("uShadowsEnabled", l.shadowsEnabled);
    s.Set("uFogEnabled", l.fogEnabled);
    s.Set("uFogStart", l.fogStart);
    s.Set("uFogEnd", l.fogEnd);
    s.Set("uFogColor", l.fogColor);
    const auto& rows = item.data.transform.rows;
    s.Set("uModel", glm::transpose(glm::mat4(rows[0], rows[1], rows[2], glm::vec4(0, 0, 0, 1))));
    s.Set("uColor", part.color);
    s.Set("uAlpha", 1.0f - part.transparency);
    s.Set("uEntityID", item.data.ids.x);
    s.Set("uSelected", static_cast<int>(item.data.ids.y));
    s.Set("uIsSkinned", item.boneMatrices != nullptr);
    if (item.boneMatrices) s.Set("uBones", item.boneMatrices, item.boneCount);
    glBindTexture(GL_TEXTURE_2D, item.texture);
    glBindVertexArray(item.vao);
    for (GLuint slot = 5; slot < 14; ++slot) glDisableVertexAttribArray(slot); // Left over from instancing
    if (item.indexType) glDrawElements(GL_TRIANGLES, item.count, item.indexType, nullptr);
    else glDrawArrays(GL_TRIANGLES, 0, item.count);
    FrameStats().Draw(item.count / 3);
}

void SceneRenderer::DrawOutlines() {
    if (!m_lighting.outlineEnabled || m_lighting.outlineThickness <= 0.0005f) return;
    if (m_hasEntityIds) glColorMaski(1, GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
    glCullFace(GL_FRONT);
    const Shader* bound = nullptr;
    for (const Draw& draw : m_depthDraws) {
        if (draw.item->isBush) continue;
        const Shader* shader = draw.item->bones >= 0 ? &m_outlineSkinned : &m_outline;
        if (shader != bound) {
            shader->Use();
            shader->Set("uThickness", m_lighting.outlineThickness);
            shader->Set("uOutlineColor", shaderlib::Lin(m_lighting.outlineColor));
            bound = shader;
        }
        shader->Set("uIsBox", draw.item->isBox);
        DrawBatch(draw, true);
    }
    glCullFace(GL_BACK);
    if (m_hasEntityIds) glColorMaski(1, GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
}

void SceneRenderer::DrawGrid() {
    if (m_hasEntityIds) glColorMaski(1, GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
    glDisable(GL_CULL_FACE);
    glEnablei(GL_BLEND, 0);
    glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ZERO, GL_ONE);
    glDepthMask(GL_FALSE);
    m_grid.Use();
    glBindVertexArray(m_gridVao);
    glDrawArrays(GL_TRIANGLES, 0, 6);
    FrameStats().Draw(2);
    glDepthMask(GL_TRUE);
    glDisablei(GL_BLEND, 0);
    glEnable(GL_CULL_FACE);
    if (m_hasEntityIds) glColorMaski(1, GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
}

// The lake of the Terrain: one flat piece the shader turns into waves. Clicks go through it.
void SceneRenderer::UseMaterial(const Shader& shader, MaterialPattern pattern) {
    const MaterialTextures::Set& set = m_materials.Get(pattern, 0);
    glActiveTexture(GL_TEXTURE2);
    glBindTexture(GL_TEXTURE_2D, set.relief ? set.relief : m_white);
    glActiveTexture(GL_TEXTURE3);
    glBindTexture(GL_TEXTURE_2D, set.detail ? set.detail : m_white);
    glActiveTexture(GL_TEXTURE0);
    shader.Set("uPerMeter", 1.0f / set.tile);
    shader.Set("uReliefDepth", set.depth);
}

// Is the camera below the water of the Terrain or inside a Part made of water? Then `surface` is the height above it.
bool SceneRenderer::FindWaterAbove(const World& world, const glm::vec3& camera, float& surface) const {
    const TerrainRenderer::Water lake = m_terrain.GetWater();
    const auto& reg = world.Registry();
    const auto over = [&](const glm::vec3& at, float& height) {
        bool found = lake.enabled && at.y < lake.level && at.x > lake.min.x && at.x < lake.max.x && at.z > lake.min.z && at.z < lake.max.z;
        if (found) height = lake.level;
        for (const entt::entity e : reg.view<const PartComponent, const TransformComponent>()) {
            const PartComponent& part = reg.get<const PartComponent>(e);
            const TransformComponent& tr = reg.get<const TransformComponent>(e);
            const glm::vec3 center(tr.worldMatrix[3]), away = at - center;
            if (part.shape != 1 || part.transparency >= 1.0f || glm::dot(away, away) > glm::dot(tr.size, tr.size) * 0.25f) continue;
            if (FindMaterial(part.material).pattern != MaterialPattern::Water) continue;
            // Whichever side looks up is the surface. It may be a little tilted.
            int axis = 0;
            for (int i = 1; i < 3; ++i) if (std::abs(tr.worldMatrix[i].y) > std::abs(tr.worldMatrix[axis].y)) axis = i;
            const glm::vec3 up = glm::vec3(tr.worldMatrix[axis]) * (tr.worldMatrix[axis].y < 0.0f ? -1.0f : 1.0f);
            if (up.y < 0.9f || tr.size[axis] < 0.5f) continue;
            const glm::vec3 p = glm::vec3(glm::inverse(tr.worldMatrix) * glm::vec4(at, 1.0f)) / glm::max(tr.size, glm::vec3(0.001f));
            if (std::max({std::abs(p.x), std::abs(p.y), std::abs(p.z)}) >= 0.5f || !world.IsDescendantOf(e, world.GetWorkspace())) continue;
            const glm::vec3 top = center + up * (tr.size[axis] * 0.5f);
            const float here = top.y - (up.x * (at.x - top.x) + up.z * (at.z - top.z)) / up.y;
            height = found ? std::max(height, here) : here;
            found = true;
        }
        return found;
    };
    if (!over(camera, surface)) return false;
    // More water may stand on top of this one
    for (int i = 0; i < 8; ++i) if (float next = surface; over({camera.x, surface + 0.02f, camera.z}, next) && next > surface) surface = next; else break;
    surface = std::max(surface, camera.y + 0.01f);
    return true;
}

void SceneRenderer::AddLake(const TerrainRenderer::Water& water) {
    static const PartComponent kNone;
    m_lake = Item{};
    m_lake.part = &kNone;
    m_lake.vao = m_plane.vao;
    m_lake.count = m_plane.count;
    m_lake.indexType = m_plane.indexType;
    m_lake.pass = Pass::Water;
    const MaterialInfo& look = FindMaterial("Water");
    const glm::vec3 size = water.max - water.min, center = (water.min + water.max) * 0.5f;
    Instance& d = m_lake.data;
    d.transform = {{glm::vec4(size.x, 0, 0, center.x), glm::vec4(0, 1, 0, water.level), glm::vec4(0, 0, size.z, center.z)}};
    d.color = glm::vec4(1.0f);
    d.pbr = {look.roughness, 0.0f, 0.0f, 0.1f};
    d.extra = {look.ior, 0.0f, 1.0f, 1.0f};
    d.pattern = {1.0f, static_cast<float>(look.pattern), 0.0f, 1.0f};
    m_lakeOffset = m_streamData.size();
    const auto* bytes = reinterpret_cast<const std::byte*>(&d);
    m_streamData.insert(m_streamData.end(), bytes, bytes + sizeof(d));
}

void SceneRenderer::DrawLake() {
    if (m_hasEntityIds) glColorMaski(1, GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
    glDisable(GL_CULL_FACE);
    SurfaceShader(Pass::Water, false).Use();
    glBindTexture(GL_TEXTURE_2D, m_white);
    DrawBatch({&m_lake, m_lakeOffset, 1}, false);
    glEnable(GL_CULL_FACE);
    if (m_hasEntityIds) glColorMaski(1, GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
}

// Copies of what is drawn so far, for surfaces that bend what is behind them. The scene's own
// depth stays attached for picking and particles.
void SceneRenderer::CaptureOpaque() {
    GLint viewport[4], readFbo = 0, drawFbo = 0;
    glGetIntegerv(GL_VIEWPORT, viewport);
    glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &readFbo);
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &drawFbo);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, static_cast<GLuint>(drawFbo));
    const int w = viewport[2], h = viewport[3];
    const auto capture = [&](GLenum unit, GLuint& texture, bool depth) {
        glActiveTexture(unit);
        if (!texture) glGenTextures(1, &texture);
        glBindTexture(GL_TEXTURE_2D, texture);
        if (w != m_copyW || h != m_copyH) {
            glTexImage2D(GL_TEXTURE_2D, 0, depth ? GL_DEPTH_COMPONENT24 : GL_RGBA16F, w, h, 0, depth ? GL_DEPTH_COMPONENT : GL_RGBA, depth ? GL_UNSIGNED_INT : GL_HALF_FLOAT, nullptr);
            for (const GLenum f : {GL_TEXTURE_MIN_FILTER, GL_TEXTURE_MAG_FILTER}) glTexParameteri(GL_TEXTURE_2D, f, depth ? GL_NEAREST : GL_LINEAR);
            for (const GLenum a : {GL_TEXTURE_WRAP_S, GL_TEXTURE_WRAP_T}) glTexParameteri(GL_TEXTURE_2D, a, GL_CLAMP_TO_EDGE);
        }
        glCopyTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, viewport[0], viewport[1], w, h);
    };
    capture(GL_TEXTURE6, m_opaqueColor, false);
    capture(GL_TEXTURE7, m_opaqueDepth, true);
    m_hasCopy = true;
    m_copyViewProj = m_camera.viewProj;
    m_copyW = w;
    m_copyH = h;
    glActiveTexture(GL_TEXTURE0);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, static_cast<GLuint>(readFbo));
}

void SceneRenderer::Render(World& world, const glm::mat4& view, const glm::mat4& projection, const glm::vec3& cameraPos,
                           const std::vector<entt::entity>& selected, bool drawGrid, float time) {
    using Clock = std::chrono::steady_clock;
    FrameStats().Reset();
    world.UpdateTransforms();
    const int quality = static_cast<int>(m_graphics.quality);

    m_lighting = world.GetLightingSettings();
    LightingComponent& l = m_lighting;
    if (!l.sunEnabled) l.sunIntensity = 0.0f;
    l.shadowsEnabled = l.sunIntensity > 0.0f && l.shadowsEnabled && m_graphics.shadowsEnabled && quality > 0;
    if (l.fogMode == "Height") { l.heightFogEnabled = l.fogEnabled; l.fogEnabled = false; }
    l.outlineEnabled = l.outlineEnabled && m_graphics.outlinesEnabled;
    if (!l.grassEnabled) l.grassHeight = 0.0f;
    m_terrain.Prepare(world, cameraPos, quality);
    m_frame.waterLine = std::max(l.waterSurfaceY, cameraPos.y + 3.0f); // A whole world under water has no end above
    const bool isAllWater = l.underwater;
    if (!isAllWater && FindWaterAbove(world, cameraPos, m_frame.waterLine)) {
        l.underwater = true;
        l.godRaysEnabled = false;
    }

    GLint fbo = 0, viewport[4];
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &fbo);
    glGetIntegerv(GL_VIEWPORT, viewport);
    m_hasEntityIds = fbo != 0;

    const glm::mat4 viewProj = projection * view;
    m_camera = {viewProj, view, projection, glm::inverse(viewProj), cameraPos, time, {viewport[2], viewport[3]},
                projection[3][2] / (projection[2][2] - 1.0f), projection[3][2] / (projection[2][2] + 1.0f), m_copyViewProj};
    // Framebuffer::NextProjection moves the picture by part of a pixel when it adds frames up
    const bool temporal = projection[2][0] != 0.0f || projection[2][1] != 0.0f;
    m_frameNumber = (m_frameNumber + 1) % 64;
    m_camera.temporal = temporal ? glm::vec4(static_cast<float>(m_frameNumber + 1), 1.0f, 0.0f, 0.0f) : glm::vec4(0.0f);
    if (viewport[2] != m_copyW || viewport[3] != m_copyH) m_hasCopy = false;

    // 1. What is in view, on the CPU
    const auto cullStart = Clock::now();
    const Frustum frustum = Frustum::FromMatrix(viewProj);
    GatherItems(world, view, frustum, selected, time);
    Vegetation::Hills hills;
    if (m_terrain.HasTerrain()) {
        const entt::entity terrain = FindTerrain(world);
        const TerrainRenderer::Water water = m_terrain.GetWater();
        hills = {GetTerrainSurface(world), &m_terrain, water.enabled ? water.level : -1e9f, glm::uvec2(static_cast<uint32_t>(terrain) + 1u, 0u)};
    }
    m_vegetation.Prepare(m_grassParts, hills, m_leafParts, m_solidParts, cameraPos, frustum, l.grassHeight, glm::vec2(l.windDirection.x, l.windDirection.z), quality);
    for (const Item& item : m_items) if (item.pass == Pass::Opaque) m_materials.Get(item.pattern, quality >= 3 ? 1024 : quality >= 1 ? 512 : 256);
    glBindFramebuffer(GL_FRAMEBUFFER, static_cast<GLuint>(fbo)); // Making a texture draws somewhere else
    glViewport(viewport[0], viewport[1], viewport[2], viewport[3]);
    m_frame.quality = static_cast<float>(quality);
    ComputeCascades(view, projection);
    m_streamData.clear();
    for (int i = 0; i < 2; ++i) {
        m_shadowDraws[i].clear();
        if (static_cast<float>(i) >= m_frame.cascades) continue;
        const Frustum sun = Frustum::FromMatrix(m_frame.cascadeMatrix[i]).WithoutNear();
        AddTransforms(m_shadowDraws[i], [&](const Item& item) { return sun.BoxVisible(item.min, item.max); });
    }
    AddTransforms(m_depthDraws, [](const Item& item) { return item.visible && item.pass == Pass::Opaque; });
    AddInstances(m_opaqueDraws, Pass::Opaque);
    AddInstances(m_waterDraws, Pass::Water);
    AddInstances(m_clearDraws, Pass::SeeThrough);
    TerrainRenderer::Water lake = m_terrain.GetWater();
    if (isAllWater) lake.enabled = false; // No second surface in the middle of the water
    if (lake.enabled) AddLake(lake);
    FrameStats().cullMs = std::chrono::duration<float, std::milli>(Clock::now() - cullStart).count();

    // 2. Shared data for every shader of the frame
    m_frame.causticsTop = lake.enabled ? std::max(l.causticsMaxHeight, lake.level) : l.causticsMaxHeight;
    if (l.underwater) m_frame.causticsTop = std::max(m_frame.causticsTop, m_frame.waterLine);
    m_frame.wetEnabled = lake.enabled;
    m_frame.wetLevel = lake.level;
    m_frame.cloudSteps = quality >= 3 ? 32.0f : quality == 2 ? 24.0f : quality == 1 ? 16.0f : 10.0f;
    m_environment.LoadPanorama(l);
    m_frame.panorama = m_environment.Panorama() != 0;
    const bool occlusion = l.aoEnabled && l.aoStrength > 0.0f && quality >= 2 && m_hasEntityIds;
    m_frame.aoReady = occlusion;
    const bool bounces = occlusion && quality >= 3 && l.colorBleeding > 0.0f;
    UploadStream();
    shaderlib::AdvanceClouds(l, time);
    shaderlib::UploadCamera(m_camera);
    shaderlib::UploadLighting(l, m_frame);
    GatherLights(world, cameraPos, frustum);
    shaderlib::DestructionData destrData{};
    if (m_destruction) m_destruction->FillShaderData(destrData);
    shaderlib::UploadDestruction(destrData);

    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LESS);
    glDepthMask(GL_TRUE);
    glDisable(GL_BLEND);
    glEnable(GL_CULL_FACE);
    glCullFace(GL_BACK);
    glEnable(GL_TEXTURE_CUBE_MAP_SEAMLESS);
    DrawShadows();
    BindShared();
    m_environment.UpdateReflections(l);
    glEnable(GL_CULL_FACE);

    // 3. Depth first: contact shadows need it, and hidden pixels are never lit
    if (occlusion) {
        glColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
        DrawDepth(m_depthDraws, viewProj);
        if (m_terrain.HasTerrain()) m_terrain.DrawDepth(viewProj, frustum);
        if (m_destruction) m_destruction->RenderShadows(viewProj);
        glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
        m_occlusion.Render(l, viewport[2], viewport[3], quality >= 3 ? 14 : 8, bounces && m_hasCopy ? m_opaqueColor : 0, 3.0f);
        glEnable(GL_CULL_FACE);
    }
    BindShared();

    // 4. Solid surfaces
    glDepthFunc(GL_LEQUAL);
    const Shader* bound = nullptr;
    const auto drawSurface = [&](const Draw& draw) {
        const Item& item = *draw.item;
        if (item.custom) { DrawCustom(item, time); bound = nullptr; return; }
        const Shader& shader = SurfaceShader(item.pass == Pass::Custom ? Pass::Opaque : item.pass, item.bones >= 0);
        if (&shader != bound) { shader.Use(); shader.Set("uHasLast", m_hasCopy ? 1 : 0); bound = &shader; }
        if (item.pass == Pass::Opaque) UseMaterial(shader, item.pattern);
        glBindTexture(GL_TEXTURE_2D, item.texture);
        DrawBatch(draw, false);
    };
    for (const Draw& draw : m_opaqueDraws) drawSurface(draw);
    if (m_terrain.HasTerrain()) { m_terrain.DrawColor(frustum, false); glActiveTexture(GL_TEXTURE0); }
    m_vegetation.Draw();
    bound = nullptr;
    for (const Item& item : m_items) if (item.pass == Pass::Custom && item.visible) DrawCustom(item, time);
    if (m_destruction) {
        if (m_hasEntityIds) glColorMaski(1, GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
        m_destruction->RenderOpaque();
        if (m_hasEntityIds) glColorMaski(1, GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    }
    DrawOutlines();

    // 5. Sky behind it, then water, then see-through Parts from back to front
    m_clouds.Render(l, view, projection, viewport[2], viewport[3], static_cast<int>(m_frame.cloudSteps));
    glEnable(GL_CULL_FACE);
    m_environment.DrawSky(m_clouds.Texture());
    if (drawGrid) DrawGrid();
    glDepthFunc(GL_LEQUAL);
    const bool bends = std::any_of(m_clearDraws.begin(), m_clearDraws.end(), [](const Draw& d) { return d.item->isBubble; });
    const bool hasWater = !m_waterDraws.empty() || lake.enabled;
    // Smooth surfaces mirror their surroundings out of this picture in the next frame, and light bounces from it
    const bool mirrors = bounces || quality >= 2 && std::any_of(m_opaqueDraws.begin(), m_opaqueDraws.end(), [](const Draw& d) {
        for (const Item* i = d.item; i < d.item + d.count; ++i) if (i->part->roughness < 0.34f || i->part->clearcoat > 0.05f) return true;
        return false;
    });
    if (hasWater || l.underwater || (mirrors && !bends)) CaptureOpaque();
    else if (!bends) m_hasCopy = false;
    if (hasWater) {
        if (lake.enabled) DrawLake();
        bound = nullptr;
        for (const Draw& draw : m_waterDraws) drawSurface(draw);
    }
    if (m_destruction) {
        if (m_hasEntityIds) glColorMaski(1, GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
        m_destruction->RenderTransparent();
        if (m_hasEntityIds) glColorMaski(1, GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    }
    if (bends) CaptureOpaque();
    if (!m_clearDraws.empty()) {
        glEnablei(GL_BLEND, 0);
        glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
        glDepthMask(GL_FALSE);
        bound = nullptr;
        for (const Draw& draw : m_clearDraws) drawSurface(draw);
        glDepthMask(GL_TRUE);
        glDisablei(GL_BLEND, 0);
    }

    if (l.underwater && l.sunbeams > 0.0f && l.sunIntensity > 0.0f && m_hasEntityIds) m_underwater.Render(m_opaqueDepth, viewport[2], viewport[3], quality, m_hasEntityIds);

    glDepthFunc(GL_LESS);
    glBindSampler(shaderlib::kShadowDepth, 0);
    glActiveTexture(GL_TEXTURE0);
    glBindVertexArray(0);
    glUseProgram(0);
}

void SceneRenderer::RenderDebugColliders(
    const std::vector<DebugColliderBox>& boxes,
    const glm::mat4& view,
    const glm::mat4& projection
) {
    if (boxes.empty() || !m_line) return;

    if (m_hasEntityIds) glColorMaski(1, GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LEQUAL);

    m_line.Use();
    glBindVertexArray(m_wireCubeVao);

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

        m_line.Set("uMVP", mvp);
        m_line.Set("uColor", shaderlib::Lin(col));
        glDrawArrays(GL_LINES, 0, 24);
        FrameStats().Draw(0);
    }

    glBindVertexArray(0);
    glUseProgram(0);
    glDepthFunc(GL_LESS);
    if (m_hasEntityIds) glColorMaski(1, GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
}

} // namespace velvet

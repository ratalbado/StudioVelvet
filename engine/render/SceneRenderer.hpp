#pragma once

#include <functional>
#include <string>
#include <unordered_map>
#include <vector>

#include <glad/gl.h>
#include <entt/entt.hpp>
#include <glm/glm.hpp>

#include "engine/core/GraphicsSettings.hpp"
#include "engine/ecs/World.hpp"
#include "engine/physics/PhysicsWorld.hpp"

namespace velvet {

// Draw info provided by AnimationManager for .glb / procedural skinned MeshParts.
struct CustomMeshDraw {
    GLuint           vao          = 0;
    GLsizei          count        = 0;
    bool             indexed      = false;
    GLenum           indexType    = GL_UNSIGNED_INT;
    GLuint           albedoTex    = 0;
    bool             isSkinned    = false;
    const glm::mat4* boneMatrices = nullptr;
    int              boneCount    = 0;
};

using MeshDrawProvider = std::function<bool(const World&, entt::entity, CustomMeshDraw& out)>;

class SceneRenderer {
public:
    SceneRenderer() = default;
    ~SceneRenderer();

    bool Init();
    void Shutdown();

    void SetMeshDrawProvider(MeshDrawProvider provider);
    void ReloadShaders();

    // Limits shadows & outlines without touching the scene's own Lighting properties.
    void SetGraphicsSettings(const GraphicsSettings& settings) { m_graphics = settings; }

    void Render(
        World& world,
        const glm::mat4& view,
        const glm::mat4& projection,
        const glm::vec3& cameraPos,
        const std::vector<entt::entity>& selected = {}, // Highlighted. Must be sorted.
        bool drawGrid = true,
        float elapsedTime = 0.0f
    );

    void RenderDebugColliders(
        const std::vector<DebugColliderBox>& boxes,
        const glm::mat4& view,
        const glm::mat4& projection
    );

    glm::vec3 GetSkyColor(const World& world) const;

private:
    static constexpr int kShadowMapSize = 1024;
    static constexpr int kMaxBones = 128;

    GLuint CompileShader(const char* vertSrc, const char* fragSrc, const std::string& label = "");
    GLuint GetOrLoadCustomProgram(const std::string& vertPath, const std::string& fragPath);

    void InitShadowMap();
    void InitPrimitiveShapes();
    void DrawPartShape(int shape) const;
    glm::mat4 ComputeLightSpaceMatrix(const LightingComponent& lighting, const glm::vec3& cameraPos) const;
    void UploadSkinningUniforms(GLuint program, const CustomMeshDraw& mesh, bool isCustomMesh) const;
    void RenderShadowPass(World& world, const glm::mat4& lightSpace);
    void ApplyLightingUniforms(
        GLuint program,
        const LightingComponent& lighting,
        const glm::mat4& viewProj,
        const glm::mat4& lightSpace,
        const glm::vec3& cameraPos,
        float elapsedTime
    ) const;

    GLuint m_sky=0, m_lights=0, m_panorama=0;
    int m_lightCount=0;
    GLuint m_waterNoise=0, m_cloudAtlas=0, m_detail=0;
    GLuint m_opaqueColor=0, m_opaqueDepth=0;
    int m_copyW=0, m_copyH=0;
    glm::mat4 m_projection{1.f};
    glm::mat3 m_viewRotation{1.f};
    void CaptureOpaque();
    std::string m_skyPath;
    void PrepareEnvironment(World&,const LightingComponent&,const glm::mat4&,const glm::vec3&,float);
    GLuint m_celProgram     = 0;
    GLuint m_outlineProgram = 0;
    GLuint m_shadowProgram  = 0;
    GLuint m_gridProgram    = 0;
    GLuint m_lineProgram    = 0;

    GLuint  m_cubeVao        = 0;
    GLuint  m_cubeVbo        = 0;
    GLuint  m_sphereVao      = 0;
    GLuint  m_sphereVbo      = 0;
    GLsizei m_sphereVerts    = 0;
    GLuint  m_cylinderVao    = 0;
    GLuint  m_cylinderVbo    = 0;
    GLsizei m_cylinderVerts  = 0;
    GLuint  m_wedgeVao       = 0;
    GLuint  m_wedgeVbo       = 0;
    GLsizei m_wedgeVerts     = 0;
    GLuint  m_gridVao        = 0;
    GLuint  m_gridVbo        = 0;
    GLuint  m_wireCubeVao    = 0;
    GLuint  m_wireCubeVbo    = 0;

    GLuint m_whiteTex  = 0;
    GLuint m_shadowFbo = 0;
    GLuint m_shadowTex = 0;

    std::unordered_map<std::string, GLuint> m_customPrograms;
    MeshDrawProvider m_meshDrawProvider;
    GraphicsSettings m_graphics;
};

} // namespace velvet
#pragma once

#include <functional>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

#include <glad/gl.h>
#include <entt/entt.hpp>
#include <glm/glm.hpp>

#include "engine/core/GraphicsSettings.hpp"
#include "engine/ecs/World.hpp"
#include "engine/physics/PhysicsWorld.hpp"
#include "engine/render/AmbientOcclusion.hpp"
#include "engine/render/Frustum.hpp"
#include "engine/render/Shader.hpp"
#include "engine/render/ShaderLib.hpp"
#include "engine/render/SkyEnvironment.hpp"
#include "engine/render/CloudLayer.hpp"
#include "engine/render/UnderwaterLight.hpp"
#include "engine/render/MaterialTextures.hpp"
#include "engine/render/Vegetation.hpp"
#include "engine/terrain/TerrainRenderer.hpp"

namespace velvet {

class DestructionManager;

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
    glm::vec3        boundsCenter{0.0f}, boundsHalf{0.5f}; // Of the mesh as it is in the file
};

using MeshDrawProvider = std::function<bool(const World&, entt::entity, CustomMeshDraw& out)>;

// Draws the 3D world into the bound framebuffer: sun shadows, depth, contact shadows, lit
// surfaces, sky, water, then see-through Parts. Equal objects become one instanced draw call.
class SceneRenderer {
public:
    SceneRenderer() = default;
    ~SceneRenderer();

    bool Init();
    void Shutdown();

    void SetMeshDrawProvider(MeshDrawProvider provider);
    void SetDestructionManager(DestructionManager* destruction) { m_destruction = destruction; }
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
    // The Lighting of the last frame as it was used, e.g. under water because the camera dived into a lake
    const LightingComponent& UsedLighting() const { return m_lighting; }
    GLuint SkyCube() const { return m_environment.ReflectionCube(); }
    TerrainRenderer& Terrain() { return m_terrain; }

private:
    static constexpr int kMaxBones = 128;

    struct Mesh { GLuint vao = 0, vertices = 0, indices = 0; GLsizei count = 0; GLenum indexType = GL_UNSIGNED_SHORT; };
    struct Transform { glm::vec4 rows[3]; };
    struct Instance { // Vertex attributes 5 to 13
        Transform transform;
        glm::vec4 color, pbr, extra, emissive, pattern;
        glm::uvec2 ids;
    };
    enum class Pass : uint8_t { Opaque, Custom, Water, SeeThrough };
    struct Item {
        entt::entity entity;
        const PartComponent* part;
        const Shader* custom = nullptr;
        GLuint vao, texture;
        GLsizei count;
        GLenum indexType;
        MaterialPattern pattern = MaterialPattern::Smooth;
        int bones = -1;          // Offset in the bones buffer
        const glm::mat4* boneMatrices = nullptr;
        int boneCount = 0;
        float distance = 0.0f;
        glm::vec3 min, max;
        Instance data;
        Pass pass;
        bool isBox, isRound, isBall, isBubble, isBush, visible; // Bush: covered in leaves by Vegetation
    };
    struct Draw { const Item* item; size_t offset; int count; }; // `offset` in the stream, in bytes

    bool InitShadowMap();
    void InitPrimitiveShapes();
    Mesh MakeMesh(const std::vector<float>& vertices);
    const Shader* CustomShader(const std::string& vertPath, const std::string& fragPath);
    const Shader& SurfaceShader(Pass pass, bool skinned);

    void GatherItems(World& world, const glm::mat4& view, const Frustum& frustum, const std::vector<entt::entity>& selected, float time);
    void GatherLights(World& world, const glm::vec3& cameraPos, const Frustum& frustum);
    void ComputeCascades(const glm::mat4& view, const glm::mat4& projection);
    template <typename Keep> void AddTransforms(std::vector<Draw>& draws, Keep&& keep);
    void AddInstances(std::vector<Draw>& draws, Pass pass);
    void UploadStream();
    void DrawBatch(const Draw& draw, bool transformsOnly);
    void DrawDepth(const std::vector<Draw>& draws, const glm::mat4& target);
    void DrawShadows();
    void DrawCustom(const Item& item, float time);
    void DrawOutlines();
    void DrawGrid();
    void UseMaterial(const Shader& shader, MaterialPattern pattern);
    bool FindWaterAbove(const World& world, const glm::vec3& camera, float& surface) const;
    void AddLake(const TerrainRenderer::Water& water);
    void DrawLake();
    void CaptureOpaque();
    void BindShared();

    std::unordered_map<int, Shader> m_surfaces; // By pass and skinning
    Shader m_depth, m_depthSkinned, m_outline, m_outlineSkinned, m_grid, m_line;
    std::unordered_map<std::string, std::unique_ptr<Shader>> m_customShaders; // Null = could not be compiled

    Mesh m_shapes[4]; // As Enum.PartType: ball, block, cylinder, wedge
    Mesh m_farShapes[4]; // Ball and cylinder with fewer triangles, for when they look small
    Mesh m_plane;
    GLuint m_gridVao = 0, m_gridVbo = 0, m_wireCubeVao = 0, m_wireCubeVbo = 0;

    GLuint m_white = 0, m_litDepth = 0; // For custom shaders that sample one shadow map
    GLuint m_waterNoise = 0, m_cloudNoise = 0, m_detail = 0, m_grass = 0;
    GLuint m_opaqueColor = 0, m_opaqueDepth = 0;
    int m_copyW = 0, m_copyH = 0;

    GLuint m_shadowFbo = 0, m_shadowTex = 0, m_plainDepth = 0; // The last is a sampler that reads depths instead of comparing
    int m_shadowSize = 0;

    GLuint m_stream = 0, m_bones = 0;
    GLint m_uniformAlignment = 256;
    std::vector<std::byte> m_streamData, m_boneData;

    SkyEnvironment m_environment;
    AmbientOcclusion m_occlusion;
    CloudLayer m_clouds;
    UnderwaterLight m_underwater;
    MaterialTextures m_materials;
    Vegetation m_vegetation;
    std::vector<Vegetation::Part> m_grassParts, m_leafParts, m_solidParts;
    TerrainRenderer m_terrain;

    std::vector<Item> m_items; // Sorted by pass, shader, mesh, distance
    std::vector<Draw> m_shadowDraws[2], m_depthDraws, m_opaqueDraws, m_waterDraws, m_clearDraws;
    Item m_lake{};
    size_t m_lakeOffset = 0;

    // Of the frame being drawn
    LightingComponent m_lighting;
    shaderlib::CameraData m_camera{};
    shaderlib::FrameData m_frame{};
    bool m_hasEntityIds = false;
    bool m_hasCopy = false; // m_opaqueColor holds the last frame, seen with m_copyViewProj
    glm::mat4 m_copyViewProj{1.0f};
    unsigned m_frameNumber = 0;

    MeshDrawProvider m_meshDrawProvider;
    DestructionManager* m_destruction = nullptr;
    GraphicsSettings m_graphics;
};

} // namespace velvet

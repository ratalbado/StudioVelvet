#pragma once

#include <cstdint>
#include <vector>

#include <entt/entt.hpp>
#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include "engine/render/Shader.hpp"
#include "engine/render/ShaderLib.hpp"

namespace velvet {

class World;
class PhysicsWorld;

struct CraterConfig {
    glm::vec3 start{0.0f};
    glm::vec3 end{0.0f, -8.0f, 0.0f};
    float size = 1.0f;
    bool noDebris = false;
    float disperseFast = 0.0f; // <= 0 uses hold default (5.5s)
    float hold = 5.5f;
    float closeDuration = 0.75f;
    float caveIn = 0.18f;
    float radiusOverride = 0.0f;
    bool hasShatterOptions = false;
};

struct ShatterConfig {
    glm::vec3 center{0.0f};
    float radius = 2.6f;
    float hold = 5.5f;
    float closeDuration = 0.75f;
    float caveIn = 0.18f;
    float depth = 1.05f;
    float jag = 0.19f;
    bool spawnDebris = true;
};

struct DashRockConfig {
    entt::entity character = entt::null;
    glm::vec3 origin{0.0f};
    glm::vec3 moveDirection{0.0f, 0.0f, 1.0f};
    float duration = 0.6f;
    float spawnRate = 0.08f;
    float sizeMulti = 1.0f;
    bool hasOrigin = false;
};

struct TrailConfig {
    entt::entity targetPart = entt::null;
    float duration = 0.5f;
    float spawnRate = 0.06f;
    float rockLifetime = 1.8f;
    float sizeMulti = 1.0f;
};

struct WaterSplashConfig {
    glm::vec3 position{0.0f};
    float radius = 2.4f;
    float intensity = 1.0f;
    float waterLevel = 0.0f;
    bool hasWaterLevel = false;
    bool spawnJet = true;
    bool spawnDroplets = true;
};

struct DestructionStats {
    int activeCraters = 0;
    int activeWaterImpacts = 0;
    int solidInstances = 0;
    int transInstances = 0;
    int ballisticRocks = 0;
    int waterPlumes = 0;
    int dustPuffs = 0;
    int terrainSlabInstances = 0;
};

// Native C++20 GPU-instanced Terrain Destruction subsystem.
// Preserves the classic Knights Battlegrounds blocky rock ring + hinged shatter-slab look
// across Terrain hills, concrete/Parts, and Ocean Water with zero EnTT entity spawns and zero Jolt bodies.
class DestructionManager {
public:
    DestructionManager() = default;
    ~DestructionManager();

    DestructionManager(const DestructionManager&) = delete;
    DestructionManager& operator=(const DestructionManager&) = delete;

    bool Init();
    void Shutdown();

    void Clear();
    void ClearWorld(const World* world);
    void SetIgnoreList(const std::vector<entt::entity>& entities);

    void CreateCrater(World& world, const PhysicsWorld* physics, const CraterConfig& cfg);
    void CreateShatter(World& world, const PhysicsWorld* physics, const ShatterConfig& cfg);
    void CreateDashRock(World& world, const DashRockConfig& cfg);
    void CreateTrail(World& world, const TrailConfig& cfg);
    void CreateWaterSplash(World& world, const WaterSplashConfig& cfg);

    void Update(World& world, float dt, const PhysicsWorld* physics);
    void FillShaderData(shaderlib::DestructionData& out) const;

    void RenderShadows(const glm::mat4& lightViewProj);
    void RenderOpaque();
    void RenderTransparent();

    int ActiveCraterCount() const { return static_cast<int>(m_craters.size()); }
    int ActiveWaterImpactCount() const { return static_cast<int>(m_waterImpacts.size()); }
    int ActiveSolidInstanceCount() const {
        return static_cast<int>(m_boxInstances.size() + m_wedgeInstances.size());
    }
    int ActiveWaterInstanceCount() const { return m_activeWaterInstances; }
    int ActiveTerrainSlabInstanceCount() const { return m_terrainSlabInstances; }
    DestructionStats GetStats() const;

private:
    struct SolidInstance {
        glm::vec4 row0;
        glm::vec4 row1;
        glm::vec4 row2;
        glm::vec4 colorRough; // rgb linear color, a = roughness
        glm::vec4 params;     // x = surfaceMode (0 rock/part, 1 baseplate grid, 2 terrain turf), y = clearcoat, z = rimDarken, w = 0
    };
    static_assert(sizeof(SolidInstance) == 80);

    struct TransInstance {
        glm::vec4 row0;
        glm::vec4 row1;
        glm::vec4 row2;
        glm::vec4 colorAlpha; // rgb linear color, a = alpha
        glm::vec4 params;     // x = kind (0 dust, >=1 water), y = foamAmt, z = wetReflect, w = 0
    };
    static_assert(sizeof(TransInstance) == 80);

    struct MeshGpu {
        unsigned vao = 0;
        unsigned vbo = 0;
        unsigned ebo = 0;
        int indexCount = 0;
    };

    struct SlabWedge {
        glm::mat4 localFrame{1.0f};
        glm::vec3 size{1.0f};
    };

    struct HingedSlab {
        std::vector<SlabWedge> wedges;
        glm::vec3 pivot{0.0f};
        glm::vec3 axis{1.0f, 0.0f, 0.0f};
        float angle = 0.0f;
        float drop = 0.0f;
        glm::vec3 middle{0.0f};
        glm::vec3 rollAxis{1.0f, 0.0f, 0.0f};
        float roll = 0.0f;
    };

    enum class PieceEase : uint8_t { QuadOut = 0, BackOut = 1, CrackGrow = 2 };

    struct ActiveCrater {
        glm::vec3 center{0.0f};
        glm::vec3 normal{0.0f, 1.0f, 0.0f};
        glm::mat4 craterFrame{1.0f};
        glm::vec3 surfaceColor{0.50f, 0.52f, 0.55f};
        glm::vec3 bedColor{0.22f, 0.21f, 0.20f};
        float radius = 2.6f;
        float depth = 1.05f;
        float jag = 0.19f;
        float seed = 0.0f;
        float surfaceMode = 0.0f; // 0 = rock/part, 1 = baseplate grid, 2 = terrain turf
        float roughness = 0.65f;
        float clearcoat = 0.08f;
        float age = 0.0f;
        float caveIn = 0.18f;
        float hold = 5.5f;
        float closeDuration = 0.75f;
        float fade = 1.0f;
        float slabAlpha = 0.0f;
        std::vector<SlabWedge> bedWedges;
        std::vector<HingedSlab> slabs;
    };

    struct TweenPiece {
        glm::vec3 pos{0.0f};
        glm::vec3 startOffset{0.0f};
        glm::vec3 endPosOffset{0.0f};
        glm::quat rot{1.0f, 0.0f, 0.0f, 0.0f};
        glm::quat startRotOffset{1.0f, 0.0f, 0.0f, 0.0f};
        glm::vec3 startScale{0.0f};
        glm::vec3 targetScale{1.0f};
        glm::vec3 endScaleFactor{0.66f};
        glm::vec3 color{0.45f};
        float roughness = 0.72f;
        float clearcoat = 0.05f;
        float surfaceMode = 0.0f;
        float age = 0.0f;
        float riseTime = 0.14f;
        float holdTime = 5.0f;
        float fadeTime = 0.75f;
        float sinkDrop = 0.0f;
        PieceEase ease = PieceEase::QuadOut;
    };

    struct BallisticRock {
        glm::vec3 pos{0.0f};
        glm::vec3 vel{0.0f};
        glm::quat rot{1.0f, 0.0f, 0.0f, 0.0f};
        glm::vec3 angVel{0.0f};
        glm::vec3 scale{0.3f};
        glm::vec3 color{0.45f};
        float roughness = 0.75f;
        float clearcoat = 0.05f;
        float surfaceMode = 0.0f;
        float age = 0.0f;
        float lifetime = 3.0f;
        bool bounced = false;
        bool splashedWater = false;
    };

    struct ActiveWaterImpact {
        glm::vec3 center{0.0f};
        float radius = 2.4f;
        float strength = 1.0f;
        float speed = 9.5f;
        float seed = 0.0f;
        float age = 0.0f;
        float lifetime = 4.0f;
        bool jetSpawned = false;
        bool spawnJet = true;
    };

    struct WaterPlume {
        glm::vec3 pos{0.0f};
        glm::vec3 vel{0.0f};
        glm::vec3 baseScale{0.35f};
        glm::vec3 color{0.72f, 0.91f, 0.98f};
        float alpha = 0.85f;
        float foamAmt = 0.5f;
        float wetReflect = 0.8f;
        float gravityScale = 1.0f;
        float drag = 0.35f;
        float age = 0.0f;
        float lifetime = 0.9f;
        float kind = 1.0f; // 1 = crown, 2 = jet, 3 = droplet, 4 = mist
        bool stretchByVel = false;
        bool canRipple = false;
    };

    struct DustPuff {
        glm::vec3 pos{0.0f};
        glm::vec3 vel{0.0f};
        glm::vec3 color{0.62f, 0.59f, 0.55f};
        float startRadius = 0.45f;
        float endRadius = 1.8f;
        float alpha = 0.55f;
        float age = 0.0f;
        float lifetime = 0.95f;
    };

    struct ActiveDashEmitter {
        entt::entity character = entt::null;
        glm::vec3 lastPos{0.0f};
        glm::vec3 moveDir{0.0f, 0.0f, 1.0f};
        float remaining = 0.0f;
        float spawnRate = 0.08f;
        float accum = 0.0f;
        float sizeMulti = 1.0f;
        int stepIndex = 0;
    };

    struct ActiveTrailEmitter {
        entt::entity targetPart = entt::null;
        glm::vec3 lastPos{0.0f};
        float remaining = 0.0f;
        float spawnRate = 0.06f;
        float accum = 0.0f;
        float rockLifetime = 1.8f;
        float sizeMulti = 1.0f;
        bool hasLastPos = false;
    };

    struct SurfaceSample {
        bool hitSolid = false;
        bool hitWater = false;
        bool hitTerrain = false;
        bool isBaseplate = false;
        bool waterEnabled = false;
        float waterLevel = -0.35f;
        glm::vec3 pos{0.0f};
        glm::vec3 normal{0.0f, 1.0f, 0.0f};
        glm::vec3 color{0.50f, 0.52f, 0.55f};
        glm::vec3 pitColor{0.24f, 0.23f, 0.22f};
        float roughness = 0.65f;
        float clearcoat = 0.08f;
        float surfaceMode = 0.0f;
    };

    SurfaceSample SampleSurface(World& world, const PhysicsWorld* physics, const glm::vec3& origin, const glm::vec3& dir) const;
    void SpawnShatterAt(World& world, const SurfaceSample& surf, const ShatterConfig& cfg);
    void SpawnRaisedRockRing(const SurfaceSample& surf, float sizeScale, float holdDelay);
    void SpawnFlyingDebris(const SurfaceSample& surf, float sizeScale);
    void SpawnWaterJet(const glm::vec3& center, float radius, float intensity);
    void SpawnSplashBurst(const glm::vec3& center, float radius, float intensity, bool spawnDroplets, bool withMist);
    void SpawnDustBurst(const glm::vec3& center, const glm::vec3& normal, float radius, const glm::vec3& tint, int count);
    void SpawnRockChunk(const glm::vec3& pos, const glm::vec3& vel, const glm::vec3& scale, const glm::vec3& color, float roughness, float clearcoat, float surfaceMode, float lifetime);
    void EmitTerrainStepRock(World& world, const PhysicsWorld* physics, const glm::vec3& pos, const glm::vec3& fwd, const glm::vec3& right, float side, float sizeMulti, float lifetime);
    void BuildInstances();
    void UploadSolidVbo(unsigned vbo, const std::vector<SolidInstance>& data);
    void UploadTransVbo(unsigned vbo, const std::vector<TransInstance>& data);
    void DrawMeshInstanced(const MeshGpu& mesh, unsigned instanceVbo, int count);
    void CreateStaticMeshes();
    void DestroyGpuResources();

    float Rand01();
    float RandRange(float lo, float hi);
    int RandInt(int lo, int hi);

    uint32_t m_rngState = 0x9E3779B9u;
    const World* m_lastWorld = nullptr;
    std::vector<entt::entity> m_ignoreEntities;

    std::vector<ActiveCrater> m_craters;
    std::vector<TweenPiece> m_tweens;
    std::vector<BallisticRock> m_rocks;
    std::vector<ActiveWaterImpact> m_waterImpacts;
    std::vector<WaterPlume> m_plumes;
    std::vector<DustPuff> m_dust;
    std::vector<ActiveDashEmitter> m_dashEmitters;
    std::vector<ActiveTrailEmitter> m_trailEmitters;

    std::vector<SolidInstance> m_boxInstances;
    std::vector<SolidInstance> m_wedgeInstances;
    std::vector<TransInstance> m_transInstances;

    int m_activeWaterInstances = 0;
    int m_terrainSlabInstances = 0;
    float m_secondaryRippleCooldown = 0.0f;
    bool m_glInitialized = false;

    Shader m_shadowShader;
    Shader m_solidShader;
    Shader m_transShader;
    MeshGpu m_boxMesh;
    MeshGpu m_wedgeMesh;
    MeshGpu m_waterMesh;
    unsigned m_boxVbo = 0;
    unsigned m_wedgeVbo = 0;
    unsigned m_transVbo = 0;
};

} // namespace velvet

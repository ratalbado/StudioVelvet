#pragma once

#include <algorithm>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

#include <glm/glm.hpp>

namespace velvet {

enum class VfxRendererType : uint8_t {
    Sprite = 0, // Camera-facing or velocity-aligned stretched billboard / flipbook
    Mesh   = 1, // Instanced 3D mesh (.glb or built-in __slash_arc__ / __shard__ / __rune__ / __sphere__)
    Ribbon = 2, // Dynamic sword trail / beam strip with width & alpha taper + UV scrolling
    Ring   = 3  // Procedural expanding shockwave / ground-slam annulus mesh
};

enum class VfxBlendMode : uint8_t {
    Additive      = 0,
    Alpha         = 1,
    Premultiplied = 2
};

enum class VfxSpawnShape : uint8_t {
    Point       = 0,
    Sphere      = 1,
    Box         = 2,
    Cone        = 3,
    Torus       = 4,
    MeshSurface = 5
};

enum class VfxSubEmitterTrigger : uint8_t {
    None        = 0,
    OnSpawn     = 1,
    OnDeath     = 2,
    OnCollision = 3
};

enum class VfxParamType : uint8_t {
    Float   = 0,
    Vector3 = 1,
    Color3  = 2
};

struct VfxParamValue {
    VfxParamType type = VfxParamType::Float;
    float        f    = 0.0f;
    glm::vec3    v    {0.0f};

    static VfxParamValue MakeFloat(float val) {
        VfxParamValue p; p.type = VfxParamType::Float; p.f = val; return p;
    }
    static VfxParamValue MakeVector3(const glm::vec3& val) {
        VfxParamValue p; p.type = VfxParamType::Vector3; p.v = val; return p;
    }
    static VfxParamValue MakeColor3(const glm::vec3& val) {
        VfxParamValue p; p.type = VfxParamType::Color3; p.v = val; return p;
    }
};

struct VfxBurst {
    float time     = 0.0f;
    int   count    = 16;
    int   cycles   = 1;    // 0 = infinite repeating every `interval` seconds
    float interval = 1.0f;
};

struct VfxCurveKey {
    float t     = 0.0f; // Normalized life [0..1]
    float value = 1.0f;
};

struct VfxColorStop {
    float     t    = 0.0f;
    glm::vec4 rgba {1.0f, 1.0f, 1.0f, 1.0f}; // RGB supports HDR values > 1.0 for Bloom
};

inline float EvaluateCurve(const std::vector<VfxCurveKey>& keys, float t, float fallback = 1.0f) {
    if (keys.empty()) return fallback;
    if (keys.size() == 1 || t <= keys.front().t) return keys.front().value;
    if (t >= keys.back().t) return keys.back().value;
    for (size_t i = 0; i + 1 < keys.size(); ++i) {
        if (t >= keys[i].t && t <= keys[i + 1].t) {
            float span = std::max(keys[i + 1].t - keys[i].t, 1e-5f);
            float a = (t - keys[i].t) / span;
            return glm::mix(keys[i].value, keys[i + 1].value, a);
        }
    }
    return keys.back().value;
}

inline glm::vec4 EvaluateGradient(const std::vector<VfxColorStop>& stops, float t) {
    if (stops.empty()) return glm::vec4(1.0f);
    if (stops.size() == 1 || t <= stops.front().t) return stops.front().rgba;
    if (t >= stops.back().t) return stops.back().rgba;
    for (size_t i = 0; i + 1 < stops.size(); ++i) {
        if (t >= stops[i].t && t <= stops[i + 1].t) {
            float span = std::max(stops[i + 1].t - stops[i].t, 1e-5f);
            float a = (t - stops[i].t) / span;
            return glm::mix(stops[i].rgba, stops[i + 1].rgba, a);
        }
    }
    return stops.back().rgba;
}

// Single modular Niagara-style emitter layer inside a VfxSystem
struct VfxEmitterConfig {
    std::string     name         = "Emitter";
    bool            enabled      = true;
    VfxRendererType rendererType = VfxRendererType::Sprite;
    VfxBlendMode    blendMode    = VfxBlendMode::Additive;
    int             maxParticles = 512;

    // 1. Spawn Module
    float                 spawnRate        = 24.0f;
    std::vector<VfxBurst> bursts;
    VfxSpawnShape         shape            = VfxSpawnShape::Point;
    float                 shapeRadius      = 0.5f;
    float                 shapeInnerRadius = 0.25f; // Torus inner radius
    glm::vec3             shapeBoxExtents  {0.5f, 0.5f, 0.5f};
    float                 coneAngleDeg     = 30.0f;
    std::string           shapeMeshPath;            // Optional .glb for MeshSurface spawns

    // 2. Initial Particle State
    float     lifetimeMin   = 0.5f;
    float     lifetimeMax   = 1.0f;
    float     speedMin      = 1.5f;
    float     speedMax      = 4.0f;
    float     sizeMin       = 0.25f;
    float     sizeMax       = 0.55f;
    glm::vec3 rotationMin   {0.0f};
    glm::vec3 rotationMax   {0.0f};
    glm::vec3 angVelMin     {0.0f};
    glm::vec3 angVelMax     {0.0f};
    glm::vec3 baseDirection {0.0f, 1.0f, 0.0f};
    float     dirSpreadDeg  = 35.0f;

    // 3. Renderer-Specific Settings
    // Sprite / Flipbook
    bool      velocityAligned  = false;
    float     stretchFactor    = 0.35f;
    int       flipbookRows     = 1;
    int       flipbookCols     = 1;
    float     flipbookFps      = 12.0f;
    glm::vec2 uvScroll         {0.0f, 0.0f};
    float     softFadeDistance = 0.45f;
    int       proceduralShape  = 0; // 0=SoftGlow, 1=AnimeSpark, 2=RingPulse, 3=SmokePuff

    // 3D Mesh Particle
    std::string meshPath = "__slash_arc__"; // .glb or __slash_arc__ / __shard__ / __rune__ / __sphere__

    // Ribbon / Trail
    bool      ribbonUseCustomAxis  = false;
    glm::vec3 ribbonCustomAxis     {0.0f, 1.0f, 0.0f};
    float     ribbonWidth          = 0.45f;
    int       ribbonMaxPoints      = 48;
    float     ribbonMinSegmentDist = 0.06f;
    float     ribbonUvTile         = 1.5f;

    // Ring / Shockwave
    float ringInnerRatio = 0.65f;

    // Anime Stylized Shader Controls
    std::string texturePath;
    std::string customFragPath;
    float       emissiveBoost     = 2.2f;
    bool        dissolveEnabled   = true;
    float       dissolveEdgeWidth = 0.14f;
    glm::vec3   dissolveEdgeColor {1.0f, 0.92f, 0.65f};

    // 4. Composable Force & Behavior Modules
    bool      useGravity = false;
    glm::vec3 gravity    {0.0f, -19.62f, 0.0f};

    bool  useDrag = false;
    float drag    = 1.5f;

    bool  useCurlNoise    = false;
    float curlStrength    = 3.0f;
    float curlFrequency   = 0.9f;
    float curlScrollSpeed = 0.8f;

    bool        useAttractor       = false;
    glm::vec3   attractorPos       {0.0f, 2.0f, 0.0f};
    float       attractorStrength  = 12.0f;
    float       attractorRadius    = 12.0f;
    std::string attractorParamName; // Optional SetParam(name, Vector3) override

    bool        useVortex       = false;
    glm::vec3   vortexAxis      {0.0f, 1.0f, 0.0f};
    float       vortexStrength  = 8.0f;
    float       vortexPull      = 2.0f;
    std::string vortexParamName; // Optional SetParam(name, float) override

    // Curves & Gradient over Normalized Life [0..1]
    std::vector<VfxCurveKey>  sizeOverLife     = {{0.0f, 0.8f}, {0.2f, 1.0f}, {1.0f, 0.0f}};
    std::vector<VfxColorStop> colorOverLife    = {{0.0f, {1.0f, 0.95f, 0.85f, 1.0f}}, {1.0f, {0.25f, 0.70f, 1.0f, 0.0f}}};
    std::vector<VfxCurveKey>  dissolveOverLife = {{0.0f, 0.0f}, {0.55f, 0.12f}, {1.0f, 1.0f}};

    // 5. Jolt Physics Collision Module
    bool  usePhysicsCollision = false;
    float bounce              = 0.55f;
    float friction            = 0.25f;
    bool  killOnHit           = false;

    // 6. Sub-Emitter Module
    VfxSubEmitterTrigger subEmitterTrigger = VfxSubEmitterTrigger::None;
    std::string          subEmitterTarget;
    int                  subEmitterCount   = 10;

    // 7. Dynamic Runtime Parameter Bindings (via vfx:SetParam)
    std::string colorParamName;      // Color3 multiplies emitter color
    std::string emissiveParamName;   // Float overrides emissiveBoost
    std::string burstScaleParamName; // Float scales burst counts
};

// EnTT Component attached to ClassType::VfxSystem entities (snapshot-safe for Play/Stop!)
struct VfxSystemComponent {
    std::string presetPath; // Optional .vfx.json path
    std::string attachBone; // Optional ozz bone name on parent MeshPart (e.g. "WeaponTip")
    glm::vec3   localOffset {0.0f, 0.0f, 0.0f};

    bool  playing     = true;
    bool  looping     = true;
    bool  autoDestroy = false; // True for VfxService:SpawnPreset one-shot combat effects
    float duration    = 3.0f;

    std::vector<VfxEmitterConfig> emitters;
    std::unordered_map<std::string, VfxParamValue> params;
};

// -----------------------------------------------------------------------------
// Built-In Presets (Ready Out-Of-The-Box, Zero External Assets Required)
// -----------------------------------------------------------------------------

// Preset 1: Anime Energy Slash + Impact Explosion
// Showcases ALL 4 renderer types, Curl Noise embers, Ribbon sword trail,
// 3D crescent slash mesh, procedural Shockwave Ring, Sub-Emitters, and Jolt-bouncing sparks!
inline VfxSystemComponent CreateAnimeSlashExplosionPreset() {
    VfxSystemComponent sys;
    sys.presetPath = "__preset_anime_slash__";
    sys.playing    = true;
    sys.looping    = true;
    sys.duration   = 2.6f;

    // Layer 1: Glowing Anime Weapon Ribbon Trail (follows WeaponTip or emitter movement)
    {
        VfxEmitterConfig e;
        e.name = "SwordRibbon";
        e.rendererType = VfxRendererType::Ribbon;
        e.blendMode = VfxBlendMode::Additive;
        e.spawnRate = 0.0f;
        e.lifetimeMin = 0.30f;
        e.lifetimeMax = 0.30f;
        e.ribbonWidth = 0.42f;
        e.ribbonMaxPoints = 56;
        e.ribbonMinSegmentDist = 0.04f;
        e.ribbonUvTile = 1.8f;
        e.uvScroll = glm::vec2(-2.2f, 0.0f);
        e.emissiveBoost = 3.2f;
        e.dissolveEnabled = true;
        e.dissolveEdgeWidth = 0.16f;
        e.dissolveEdgeColor = glm::vec3(1.0f, 1.0f, 1.0f);
        e.colorParamName = "SlashColor";
        e.emissiveParamName = "GlowPower";
        e.sizeOverLife = {{0.0f, 1.0f}, {0.65f, 0.55f}, {1.0f, 0.0f}};
        e.colorOverLife = {
            {0.0f, {0.75f, 0.96f, 1.00f, 1.0f}},
            {0.45f, {0.15f, 0.72f, 1.00f, 0.85f}},
            {1.0f, {0.35f, 0.20f, 1.00f, 0.0f}}
        };
        e.dissolveOverLife = {{0.0f, 0.0f}, {0.5f, 0.20f}, {1.0f, 1.0f}};
        sys.emitters.push_back(std::move(e));
    }

    // Layer 2: 3D Mesh Crescent Energy Slash Arc
    {
        VfxEmitterConfig e;
        e.name = "EnergySlashArc";
        e.rendererType = VfxRendererType::Mesh;
        e.blendMode = VfxBlendMode::Additive;
        e.meshPath = "__slash_arc__";
        e.maxParticles = 32;
        e.spawnRate = 0.0f;
        e.bursts = {{0.0f, 1, 1, 1.0f}};
        e.shape = VfxSpawnShape::Point;
        e.lifetimeMin = 0.48f;
        e.lifetimeMax = 0.48f;
        e.speedMin = 0.2f;
        e.speedMax = 0.4f;
        e.sizeMin = 1.6f;
        e.sizeMax = 1.9f;
        e.rotationMin = glm::vec3(-12.0f, 0.0f, -20.0f);
        e.rotationMax = glm::vec3( 12.0f, 360.0f, 20.0f);
        e.angVelMin = glm::vec3(0.0f, 220.0f, 0.0f);
        e.angVelMax = glm::vec3(0.0f, 300.0f, 0.0f);
        e.uvScroll = glm::vec2(1.8f, 0.0f);
        e.emissiveBoost = 3.8f;
        e.dissolveEnabled = true;
        e.dissolveEdgeWidth = 0.18f;
        e.dissolveEdgeColor = glm::vec3(1.0f, 0.98f, 0.85f);
        e.colorParamName = "SlashColor";
        e.emissiveParamName = "GlowPower";
        e.sizeOverLife = {{0.0f, 0.55f}, {0.20f, 1.15f}, {1.0f, 1.45f}};
        e.colorOverLife = {
            {0.0f, {0.95f, 0.99f, 1.00f, 1.0f}},
            {0.35f, {0.20f, 0.82f, 1.00f, 0.95f}},
            {1.0f, {0.42f, 0.18f, 0.98f, 0.0f}}
        };
        e.dissolveOverLife = {{0.0f, 0.05f}, {0.45f, 0.20f}, {1.0f, 1.0f}};
        sys.emitters.push_back(std::move(e));
    }

    // Layer 3: Expanding Procedural Shockwave Ring
    {
        VfxEmitterConfig e;
        e.name = "ShockwaveRing";
        e.rendererType = VfxRendererType::Ring;
        e.blendMode = VfxBlendMode::Additive;
        e.maxParticles = 32;
        e.spawnRate = 0.0f;
        e.bursts = {{0.02f, 1, 1, 1.0f}};
        e.lifetimeMin = 0.62f;
        e.lifetimeMax = 0.62f;
        e.speedMin = 0.0f;
        e.speedMax = 0.0f;
        e.sizeMin = 3.6f;
        e.sizeMax = 3.6f;
        e.ringInnerRatio = 0.68f;
        e.uvScroll = glm::vec2(0.8f, -1.5f);
        e.emissiveBoost = 3.4f;
        e.dissolveEnabled = true;
        e.dissolveEdgeWidth = 0.15f;
        e.dissolveEdgeColor = glm::vec3(1.0f, 0.90f, 0.55f);
        e.colorParamName = "SlashColor";
        e.emissiveParamName = "GlowPower";
        e.sizeOverLife = {{0.0f, 0.12f}, {0.35f, 0.85f}, {1.0f, 1.45f}};
        e.colorOverLife = {
            {0.0f, {1.0f, 0.96f, 0.80f, 1.0f}},
            {0.40f, {1.0f, 0.52f, 0.14f, 0.90f}},
            {1.0f, {0.85f, 0.18f, 0.35f, 0.0f}}
        };
        e.dissolveOverLife = {{0.0f, 0.0f}, {0.55f, 0.25f}, {1.0f, 1.0f}};
        sys.emitters.push_back(std::move(e));
    }

    // Layer 4: Jolt-Bouncing Stretched Sparks (plus Sub-Emitter trigger on collision!)
    {
        VfxEmitterConfig e;
        e.name = "BouncingSparks";
        e.rendererType = VfxRendererType::Sprite;
        e.blendMode = VfxBlendMode::Additive;
        e.proceduralShape = 1; // Sharp anime spark streak
        e.velocityAligned = true;
        e.stretchFactor = 0.24f;
        e.maxParticles = 512;
        e.spawnRate = 0.0f;
        e.bursts = {{0.0f, 42, 1, 1.0f}};
        e.shape = VfxSpawnShape::Sphere;
        e.shapeRadius = 0.35f;
        e.lifetimeMin = 0.75f;
        e.lifetimeMax = 1.45f;
        e.speedMin = 5.5f;
        e.speedMax = 12.5f;
        e.sizeMin = 0.16f;
        e.sizeMax = 0.32f;
        e.baseDirection = glm::vec3(0.0f, 1.0f, 0.0f);
        e.dirSpreadDeg = 75.0f;
        e.useGravity = true;
        e.gravity = glm::vec3(0.0f, -22.0f, 0.0f);
        e.useDrag = true;
        e.drag = 0.45f;
        e.usePhysicsCollision = true;
        e.bounce = 0.62f;
        e.friction = 0.20f;
        e.killOnHit = false;
        e.subEmitterTrigger = VfxSubEmitterTrigger::OnCollision;
        e.subEmitterTarget = "ImpactMicroFlash";
        e.subEmitterCount = 2;
        e.emissiveBoost = 4.2f;
        e.dissolveEnabled = false;
        e.burstScaleParamName = "BurstScale";
        e.emissiveParamName = "GlowPower";
        e.sizeOverLife = {{0.0f, 1.0f}, {0.75f, 0.75f}, {1.0f, 0.0f}};
        e.colorOverLife = {
            {0.0f, {1.00f, 0.98f, 0.78f, 1.0f}},
            {0.40f, {1.00f, 0.56f, 0.14f, 1.0f}},
            {1.0f, {0.95f, 0.16f, 0.08f, 0.0f}}
        };
        sys.emitters.push_back(std::move(e));
    }

    // Layer 5: Curl-Noise Swirling Embers (Continuous organic anime aura)
    {
        VfxEmitterConfig e;
        e.name = "CurlEmbers";
        e.rendererType = VfxRendererType::Sprite;
        e.blendMode = VfxBlendMode::Additive;
        e.proceduralShape = 0; // Soft glowing orb
        e.maxParticles = 384;
        e.spawnRate = 48.0f;
        e.shape = VfxSpawnShape::Torus;
        e.shapeRadius = 1.15f;
        e.shapeInnerRadius = 0.25f;
        e.lifetimeMin = 1.1f;
        e.lifetimeMax = 2.1f;
        e.speedMin = 0.6f;
        e.speedMax = 1.6f;
        e.sizeMin = 0.14f;
        e.sizeMax = 0.34f;
        e.baseDirection = glm::vec3(0.0f, 1.0f, 0.0f);
        e.dirSpreadDeg = 35.0f;
        e.useDrag = true;
        e.drag = 0.8f;
        e.useCurlNoise = true;
        e.curlStrength = 5.5f;
        e.curlFrequency = 0.85f;
        e.curlScrollSpeed = 0.9f;
        e.useVortex = true;
        e.vortexAxis = glm::vec3(0.0f, 1.0f, 0.0f);
        e.vortexStrength = 4.0f;
        e.vortexPull = 0.6f;
        e.vortexParamName = "VortexSpeed";
        e.attractorParamName = "AttractorPos";
        e.emissiveBoost = 2.8f;
        e.dissolveEnabled = true;
        e.dissolveEdgeWidth = 0.12f;
        e.dissolveEdgeColor = glm::vec3(0.95f, 0.98f, 1.0f);
        e.colorParamName = "SlashColor";
        e.emissiveParamName = "GlowPower";
        e.sizeOverLife = {{0.0f, 0.0f}, {0.20f, 1.0f}, {0.80f, 0.75f}, {1.0f, 0.0f}};
        e.colorOverLife = {
            {0.0f, {0.55f, 0.92f, 1.00f, 0.95f}},
            {0.55f, {1.00f, 0.62f, 0.20f, 0.85f}},
            {1.0f, {0.95f, 0.20f, 0.45f, 0.0f}}
        };
        e.dissolveOverLife = {{0.0f, 0.0f}, {0.65f, 0.15f}, {1.0f, 1.0f}};
        sys.emitters.push_back(std::move(e));
    }

    // Layer 6: Sub-Emitter Target (triggered when BouncingSparks hit the floor!)
    {
        VfxEmitterConfig e;
        e.name = "ImpactMicroFlash";
        e.rendererType = VfxRendererType::Sprite;
        e.blendMode = VfxBlendMode::Additive;
        e.proceduralShape = 2; // Crisp anime ring flash
        e.maxParticles = 256;
        e.spawnRate = 0.0f; // Triggered strictly via Sub-Emitter OnCollision!
        e.lifetimeMin = 0.18f;
        e.lifetimeMax = 0.30f;
        e.speedMin = 0.4f;
        e.speedMax = 1.4f;
        e.sizeMin = 0.25f;
        e.sizeMax = 0.48f;
        e.emissiveBoost = 3.6f;
        e.dissolveEnabled = false;
        e.sizeOverLife = {{0.0f, 0.4f}, {0.4f, 1.2f}, {1.0f, 0.0f}};
        e.colorOverLife = {
            {0.0f, {1.0f, 0.95f, 0.70f, 1.0f}},
            {1.0f, {1.0f, 0.42f, 0.10f, 0.0f}}
        };
        sys.emitters.push_back(std::move(e));
    }

    return sys;
}

// Preset 2: Instant One-Shot Combat Impact Explosion (used by VfxService:SpawnPreset)
inline VfxSystemComponent CreateImpactExplosionPreset() {
    VfxSystemComponent sys = CreateAnimeSlashExplosionPreset();
    sys.presetPath = "__preset_impact_explosion__";
    sys.looping = false;
    sys.autoDestroy = true;
    sys.duration = 1.8f;

    // Disable continuous ribbon & ember streams for crisp one-shot explosion + add debris shards!
    for (auto& e : sys.emitters) {
        if (e.name == "SwordRibbon" || e.name == "CurlEmbers") {
            e.enabled = false;
        }
    }

    VfxEmitterConfig shards;
    shards.name = "DebrisShards";
    shards.rendererType = VfxRendererType::Mesh;
    shards.blendMode = VfxBlendMode::Alpha;
    shards.meshPath = "__shard__";
    shards.maxParticles = 64;
    shards.spawnRate = 0.0f;
    shards.bursts = {{0.0f, 14, 1, 1.0f}};
    shards.shape = VfxSpawnShape::Sphere;
    shards.shapeRadius = 0.3f;
    shards.lifetimeMin = 0.9f;
    shards.lifetimeMax = 1.5f;
    shards.speedMin = 6.0f;
    shards.speedMax = 13.0f;
    shards.sizeMin = 0.20f;
    shards.sizeMax = 0.42f;
    shards.angVelMin = glm::vec3(-360.0f);
    shards.angVelMax = glm::vec3( 360.0f);
    shards.dirSpreadDeg = 80.0f;
    shards.useGravity = true;
    shards.gravity = glm::vec3(0.0f, -24.0f, 0.0f);
    shards.usePhysicsCollision = true;
    shards.bounce = 0.48f;
    shards.friction = 0.35f;
    shards.emissiveBoost = 1.8f;
    shards.dissolveEnabled = true;
    shards.dissolveEdgeColor = glm::vec3(1.0f, 0.65f, 0.20f);
    shards.sizeOverLife = {{0.0f, 1.0f}, {0.75f, 0.9f}, {1.0f, 0.0f}};
    shards.colorOverLife = {
        {0.0f, {1.0f, 0.68f, 0.30f, 1.0f}},
        {0.5f, {0.42f, 0.36f, 0.48f, 1.0f}},
        {1.0f, {0.20f, 0.18f, 0.24f, 0.0f}}
    };
    shards.dissolveOverLife = {{0.0f, 0.0f}, {0.75f, 0.05f}, {1.0f, 1.0f}};
    sys.emitters.push_back(std::move(shards));

    return sys;
}

} // namespace velvet
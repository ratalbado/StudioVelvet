#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

#include <glm/glm.hpp>

namespace velvet {

// The numbers of all enums below are what .vfx.json files hold: only add at the end.

enum class VfxRendererType : uint8_t {
    Sprite = 0, // Billboard, velocity-stretched streak or flipbook
    Mesh   = 1, // Instanced 3D mesh (.glb or built-in __slash_arc__ / __shard__ / __rune__ / __sphere__ / __cube__ / __leaf__)
    Ribbon = 2, // Trail behind the emitter or a bone
    Ring   = 3, // Expanding shockwave, cylinder or cone
    Beam   = 4  // Lightning or energy beam between two points
};

enum class VfxBlendMode : uint8_t {
    Additive      = 0,
    Alpha         = 1,
    Premultiplied = 2,
    SoftAdditive  = 3, // Never burns out to white
    Multiply      = 4, // Darkens
    Distortion    = 5  // Heat haze: bends what is behind it
};

enum class VfxSpawnShape : uint8_t {
    Point          = 0,
    Sphere         = 1,
    Box            = 2,
    Cone           = 3,
    Torus          = 4,
    MeshSurface    = 5,
    Hemisphere     = 6,
    SkinnedBone    = 7, // Along the skeleton of the parent MeshPart
    TerrainSurface = 8  // On the ground below, within shapeRadius
};

enum class VfxSubEmitterTrigger : uint8_t {
    None        = 0,
    OnSpawn     = 1,
    OnDeath     = 2,
    OnCollision = 3,
    OnInterval  = 4
};

enum class VfxFacing : uint8_t { Camera = 0, Fixed = 1 }; // Fixed: lies flat, turned by its rotation
enum class VfxPath : uint8_t { None = 0, Swing = 1, Spiral = 2, Waves = 3 }; // Moves where a layer spawns
enum class VfxLitStyle : uint8_t { Scene = 0, Pbr = 1, Cel = 2, Iridescent = 3 }; // Scene = as Lighting.ShadingBlend says

// ------------------------------------------------------------- parameters ---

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
    bool operator==(const VfxParamValue&) const = default;
};

// ------------------------------------------------------ curves and colors ---

enum class VfxKeyMode : uint8_t {
    Linear = 0,
    Smooth = 1, // Tangents follow the neighbors, never overshooting
    Free   = 2, // Own tangents
    Step   = 3  // Holds until the next key
};

struct VfxCurveKey {
    float      t     = 0.0f; // Normalized life [0..1]
    float      value = 1.0f;
    VfxKeyMode mode  = VfxKeyMode::Linear;
    float      in    = 0.0f; // Slopes in value per life, for Free
    float      out   = 0.0f;
    bool operator==(const VfxCurveKey&) const = default;
};
using VfxCurve = std::vector<VfxCurveKey>; // Sorted by t

struct VfxColorStop {
    float     t    = 0.0f;
    glm::vec4 rgba {1.0f, 1.0f, 1.0f, 1.0f}; // sRGB as typed. RGB above 1.0 is brighter than white and feeds Bloom
    bool operator==(const VfxColorStop&) const = default;
};

float     EvaluateCurve(const VfxCurve& keys, float t, float fallback = 1.0f);
glm::vec4 EvaluateGradient(const std::vector<VfxColorStop>& stops, float t);

enum class VfxCurvePreset { Bell, EaseOut, Spike, Wave, RampUp, RampDown, Flat };
VfxCurve MakeVfxCurve(VfxCurvePreset preset, float low = 0.0f, float high = 1.0f);

enum class VfxValueMode : uint8_t { Constant = 0, Random = 1, Curve = 2 };

// A number that is fixed, random per particle, or changes over its life
struct VfxValue {
    VfxValueMode mode = VfxValueMode::Constant;
    float        a    = 0.0f; // The constant, or the lowest random value
    float        b    = 0.0f; // The highest random value
    VfxCurve     curve;

    VfxValue() = default;
    VfxValue(float constant) : a(constant), b(constant) {}
    static VfxValue Between(float low, float high) { VfxValue v(low); v.mode = VfxValueMode::Random; v.b = high; return v; }
    static VfxValue Over(VfxCurve keys) { VfxValue v(1.0f); v.mode = VfxValueMode::Curve; v.curve = std::move(keys); return v; }

    float At(float age01, float random01) const;
    bool operator==(const VfxValue&) const = default;
};

// Every emitter has all of these. X(name, default, lowest and highest in Studio, what it does)
#define VFX_PROPERTIES(X) \
    X(ScaleX, 1.0f, 0.0f, 4.0f, "Width of each particle, times its size") \
    X(ScaleY, 1.0f, 0.0f, 4.0f, "Height of each particle, times its size") \
    X(ScaleZ, 1.0f, 0.0f, 4.0f, "Depth of each 3D mesh particle, times its size") \
    X(VelocityMultiplier, 1.0f, 0.0f, 4.0f, "How much of its velocity a particle really moves with") \
    X(Drag, 0.0f, 0.0f, 10.0f, "Air resistance per second, on top of Drag forces") \
    X(GravityScale, 1.0f, -2.0f, 4.0f, "Multiplies Gravity forces") \
    X(CurlNoiseStrength, 1.0f, 0.0f, 4.0f, "Multiplies Curl Noise forces") \
    X(VortexStrength, 1.0f, -4.0f, 4.0f, "Multiplies Vortex and Orbit forces") \
    X(AttractorStrength, 1.0f, -4.0f, 4.0f, "Multiplies Attractor forces") \
    X(Opacity, 1.0f, 0.0f, 1.0f, "Multiplies the alpha of the color gradient") \
    X(ErosionThreshold, 0.0f, 0.0f, 1.0f, "Dissolves the particle, added to Dissolve over Life") \
    X(EmissiveMultiplier, 1.0f, 0.0f, 8.0f, "Multiplies the brightness. Above 1 feeds Bloom") \
    X(RotationSpeed, 0.0f, -720.0f, 720.0f, "Extra turning, in degrees per second") \
    X(FlipbookFrame, 0.0f, 0.0f, 64.0f, "Flipbook picture to show, added to the one from FPS")

enum class VfxProperty : uint8_t {
#define X(name, standard, low, high, help) name,
    VFX_PROPERTIES(X)
#undef X
    Count
};
inline constexpr size_t kVfxPropertyCount = static_cast<size_t>(VfxProperty::Count);

struct VfxPropertyInfo { const char* name; float standard, low, high; const char* help; };
const VfxPropertyInfo& GetVfxPropertyInfo(VfxProperty property);

struct VfxProperties {
    std::array<VfxValue, kVfxPropertyCount> values{
#define X(name, standard, low, high, help) VfxValue(standard),
        VFX_PROPERTIES(X)
#undef X
    };
    VfxValue& operator[](VfxProperty p) { return values[static_cast<size_t>(p)]; }
    const VfxValue& operator[](VfxProperty p) const { return values[static_cast<size_t>(p)]; }
    bool operator==(const VfxProperties&) const = default;
};

// ------------------------------------------------------------ building blocks ---

enum class VfxAnchorKind : uint8_t {
    Emitter  = 0, // `offset` in the space of the VfxSystem
    Target   = 1, // What vfx:SetTarget gave. Without a target: like Emitter
    Point    = 2, // `offset` in the world
    Instance = 3  // An Instance or one of its bones, `offset` in its space. If it is gone: like Emitter
};

// A place that can move
struct VfxAnchor {
    VfxAnchorKind kind = VfxAnchorKind::Emitter;
    glm::vec3     offset{0.0f};
    uint64_t      instance = 0; // UUID
    std::string   bone;         // Of that Instance, if it is a MeshPart with a skeleton
    bool operator==(const VfxAnchor&) const = default;
};

struct VfxBurst {
    float time     = 0.0f;
    int   count    = 16;
    int   cycles   = 1;    // 0 = infinite repeating every `interval` seconds
    float interval = 1.0f;
    bool operator==(const VfxBurst&) const = default;
};

enum class VfxForceType : uint8_t {
    Gravity   = 0, // vector = acceleration
    Wind      = 1, // vector = speed of the air, strength = how fast particles follow it
    Drag      = 2, // strength = part of the speed lost per second
    CurlNoise = 3, // Swirls without sinks: strength, frequency, octaves, scrollSpeed
    Vortex    = 4, // Tornado around `vector` through `anchor`: strength = spin, pull = inwards, lift = along the axis
    Attractor = 5, // To `anchor`. Negative strength pushes away
    Orbit     = 6, // Turns around `vector` through `anchor`: strength = degrees per second, radius = wanted distance, pull = how fast it gets there
    Collision = 7  // Parts, MeshParts and Terrain, while physics runs
};
enum class VfxCollisionMode : uint8_t { Bounce = 0, Slide = 1, Stick = 2 };

struct VfxForce {
    VfxForceType type    = VfxForceType::Gravity;
    bool         enabled = true;
    VfxValue     strength{1.0f};
    glm::vec3    vector{0.0f, -19.62f, 0.0f};
    bool         localAxis   = false; // `vector` turns with the VfxSystem
    bool         syncWind    = false; // Wind: direction from Lighting.WindDirection, `vector` only gives the speed
    float        frequency   = 0.9f;  // Curl noise: swirls per stud. Wind: gusts per second
    int          octaves     = 1;
    float        scrollSpeed = 0.8f;
    float        radius      = 0.0f;  // Reach of a vortex or attractor, 0 = everywhere
    float        pull        = 0.0f;
    float        lift        = 0.0f;
    float        killRadius  = 0.0f;  // Attractor: particles this close are gone
    VfxAnchor    anchor;
    // Collision
    VfxCollisionMode collision = VfxCollisionMode::Bounce;
    float bounce        = 0.55f;
    float friction      = 0.25f;
    bool  killOnHit     = false;
    bool  alignToNormal = false;
    // vfx:SetParam names: a number replaces the strength; a Vector3 replaces the place and also turns the force on
    std::string strengthParam, positionParam;

    static VfxForce Make(VfxForceType type); // With useful numbers
    bool operator==(const VfxForce&) const = default;
};
const char* VfxForceName(VfxForceType type);

struct VfxSubEmitter {
    VfxSubEmitterTrigger trigger = VfxSubEmitterTrigger::OnDeath;
    std::string target;                // Name of another layer
    int         count           = 10;
    float       chance          = 1.0f;
    float       interval        = 0.05f; // Seconds, for OnInterval
    float       inheritVelocity = 0.0f;  // Part of the parent's velocity
    bool operator==(const VfxSubEmitter&) const = default;
};

// One layer of a VfxSystem
struct VfxEmitterConfig {
    std::string     name         = "Emitter";
    bool            enabled      = true;
    VfxRendererType rendererType = VfxRendererType::Sprite;
    VfxBlendMode    blendMode    = VfxBlendMode::Additive;
    int             maxParticles = 512;

    // Spawning
    float                 spawnRate        = 24.0f; // Per second
    float                 spawnPerMeter    = 0.0f;  // Per stud the emitter moves
    std::vector<VfxBurst> bursts;
    float                 startDelay       = 0.0f;
    float                 emitTime         = 0.0f;  // Seconds after startDelay, 0 = as long as the system plays
    VfxAnchor             origin;                   // Where the shape is
    VfxSpawnShape         shape            = VfxSpawnShape::Point;
    float                 shapeRadius      = 0.5f;  // MeshSurface: scale
    float                 shapeInnerRadius = 0.25f; // Thickness of the torus tube
    glm::vec3             shapeBoxExtents  {0.5f, 0.5f, 0.5f};
    float                 coneAngleDeg     = 30.0f;
    bool                  shapeShell       = false; // Only the surface of a sphere, hemisphere or box
    bool                  shapeNormalDir   = false; // Fly away from the surface instead of along baseDirection
    std::string           shapeMeshPath;            // .glb for MeshSurface
    std::string           shapeBone;                // For SkinnedBone. Empty = the whole skeleton

    // Moving origin, so trails also work on a system that stands still
    VfxPath   path       = VfxPath::None;
    float     pathRadius = 2.0f;
    float     pathAngle  = 200.0f; // Degrees of a swing, or per second of a spiral
    float     pathTime   = 0.25f;  // Seconds a swing takes
    float     pathRise   = 0.0f;   // Studs per second a spiral climbs
    glm::vec3 pathTilt   {0.0f};   // Degrees
    int       strands    = 1;      // Ribbons side by side

    // Start of each particle
    float     lifetimeMin     = 0.5f;
    float     lifetimeMax     = 1.0f;
    float     speedMin        = 1.5f;
    float     speedMax        = 4.0f;
    float     sizeMin         = 0.25f;
    float     sizeMax         = 0.55f;
    glm::vec3 rotationMin     {0.0f};
    glm::vec3 rotationMax     {0.0f};
    glm::vec3 angVelMin       {0.0f};
    glm::vec3 angVelMax       {0.0f};
    glm::vec3 baseDirection   {0.0f, 1.0f, 0.0f};
    float     dirSpreadDeg    = 35.0f;
    float     inheritVelocity = 0.0f;  // Part of the emitter's velocity
    bool      localSpace      = false; // Particles move along with the emitter
    bool      alignToNormal   = false; // Lie on the surface they spawn on

    // Sprite
    VfxFacing facing           = VfxFacing::Camera;
    bool      velocityAligned  = false;
    float     stretchFactor    = 0.35f;
    int       flipbookRows     = 1;
    int       flipbookCols     = 1;
    float     flipbookFps      = 12.0f;
    bool      flipbookBlend    = false; // Fades between the pictures
    float     softFadeDistance = 0.45f;
    int       proceduralShape  = 0;     // Without MainTex. See kVfxShapeNames

    // Mesh
    std::string meshPath = "__slash_arc__";

    // Ribbon, and the width of beams
    bool      ribbonUseCustomAxis  = false;
    glm::vec3 ribbonCustomAxis     {0.0f, 1.0f, 0.0f};
    float     ribbonWidth          = 0.45f;
    int       ribbonMaxPoints      = 48;
    float     ribbonMinSegmentDist = 0.06f;
    float     ribbonUvTile         = 1.5f; // Repeats per stud
    float     ribbonTaper          = 0.0f; // Part of its length that is pointed at each end

    // Ring
    float ringInnerRatio = 0.65f;
    float ringHeight     = 0.0f; // Times the radius. With ringInnerRatio 1 a cylinder, below a cone

    // Beam
    VfxAnchor beamStart;
    VfxAnchor beamEnd{VfxAnchorKind::Target, {0.0f, 0.0f, -8.0f}, 0, {}};
    bool      beamContinuous    = true;  // Always there. False: only one bolt per spawned particle
    int       beamSegments      = 32;
    float     beamNoise         = 0.5f;  // Studs it strays from the straight line
    float     beamNoiseFrequency= 0.6f;  // Bends per stud
    float     beamJagged        = 0.8f;  // 0 = flowing, 1 = lightning
    float     beamFlicker       = 18.0f; // New shapes per second
    float     beamArc           = 0.0f;  // Studs the middle is lifted
    int       beamBranches      = 0;
    float     beamBranchLength  = 0.35f; // Part of the whole length

    // Material
    std::string texturePath;     // MainTex
    std::string noiseTexPath;    // NoiseDissolveTex
    std::string distortionTexPath;
    std::string rampTexPath;     // ColorRampTex: brightness from left to right, life from bottom to top
    std::string customFragPath;
    bool        polarUv            = false;
    glm::vec2   uvTile             {1.0f, 1.0f};
    glm::vec2   uvScroll           {0.0f, 0.0f};
    float       noiseScale         = 1.0f;
    glm::vec2   noiseScroll        {0.0f, 0.0f};
    float       distortionStrength = 0.0f;
    float       emissiveBoost      = 2.2f;
    bool        dissolveEnabled    = true;
    float       dissolveEdgeWidth  = 0.14f;
    glm::vec3   dissolveEdgeColor  {1.0f, 0.92f, 0.65f};
    bool        depthWrite         = false; // For solid meshes
    bool        sortParticles      = true;  // Far to near, where the order matters

    bool        litParticles = false;
    VfxLitStyle litStyle     = VfxLitStyle::Scene;
    float       roughness    = 0.5f;
    float       metallic     = 0.0f;
    float       iridescence  = 0.0f;

    // Over normalized life [0..1]
    VfxCurve                  sizeOverLife     = {{0.0f, 0.8f}, {0.2f, 1.0f}, {1.0f, 0.0f}};
    std::vector<VfxColorStop> colorOverLife    = {{0.0f, {1.0f, 0.95f, 0.85f, 1.0f}}, {1.0f, {0.25f, 0.70f, 1.0f, 0.0f}}};
    VfxCurve                  dissolveOverLife = {{0.0f, 0.0f}, {0.55f, 0.12f}, {1.0f, 1.0f}};
    VfxProperties             properties;

    std::vector<VfxForce>      forces;      // Applied from first to last
    std::vector<VfxSubEmitter> subEmitters;

    // vfx:SetParam names
    std::string colorParamName;      // Color3 multiplies the color
    std::string emissiveParamName;   // Number replaces emissiveBoost
    std::string burstScaleParamName; // Number multiplies burst counts
    std::string rateParamName;       // Number multiplies spawnRate
    std::string sizeParamName;       // Number multiplies the size

    VfxForce& AddForce(VfxForceType type) { return forces.emplace_back(VfxForce::Make(type)); }
    bool operator==(const VfxEmitterConfig&) const = default;
};

inline constexpr const char* kVfxShapeNames[] = {"Soft Glow", "Spark", "Ring Pulse", "Smoke Puff", "Star", "Sphere / Bubble", "Fire", "Magic Circle", "Swirl", "Solid", "Lens Disc", "Flame"};
inline constexpr int kVfxMaxLayerParticles = 32768;

// EnTT Component attached to ClassType::VfxSystem entities (snapshot-safe for Play/Stop!)
struct VfxSystemComponent {
    std::string presetPath; // Optional .vfx.json path
    std::string attachBone; // Optional ozz bone name on parent MeshPart (e.g. "WeaponTip")
    glm::vec3   localOffset {0.0f, 0.0f, 0.0f};

    bool  playing     = true;
    bool  looping     = true;
    bool  autoDestroy = false; // True for VfxService:SpawnPreset one-shot combat effects
    float duration    = 3.0f;
    float prewarm     = 0.0f;  // Seconds already simulated when it first appears
    uint32_t seed     = 0;     // 0 = different for every Instance

    // Change the whole effect at once, whatever its layers are. 1 = as it was made
    float     sizeScale    = 1.0f; // Everything about it, also how far and how fast it flies
    float     speedScale   = 1.0f; // How fast its time runs
    float     amountScale  = 1.0f; // How many particles, ribbons and lightning bolts
    float     brightness   = 1.0f;
    glm::vec3 tint         {1.0f}; // sRGB. Colors turn into this one, white-hot and gray parts stay as they are
    float     tintStrength = 0.0f; // 0 = the original colors, 1 = all of them changed
    float     placeHeight  = 0.0f; // Studs above the ground where Studio puts it. 0 = like the built-in effect it comes from

    // Farther than lodNear, fewer particles spawn, down to lodMinRate at lodFar
    float lodNear     = 60.0f;
    float lodFar      = 220.0f;
    float lodMinRate  = 0.3f;

    bool      hasTarget = false; // vfx:SetTarget
    VfxAnchor target{VfxAnchorKind::Point, {}, 0, {}};

    std::vector<VfxEmitterConfig> emitters;
    std::unordered_map<std::string, VfxParamValue> params;

    bool operator==(const VfxSystemComponent&) const = default;
};

// -----------------------------------------------------------------------------
// Built-in presets (VfxPresets.cpp), usable by name without any file
// -----------------------------------------------------------------------------

enum class VfxCategory : uint8_t { Fire, Magic, Combat, Water, Nature, Light, Count };
inline constexpr const char* kVfxCategoryNames[] = {"Fire & Explosions", "Magic", "Combat", "Water & Bubbles", "Nature & Weather", "Light & Glow"};

struct VfxBuiltinPreset {
    const char* name;        // "SoapBubbles". In a project, assets/vfx/SoapBubbles.vfx.json replaces it
    const char* title;       // "Soap Bubbles"
    VfxCategory category;
    float height;            // Studs above the ground where it looks right
    VfxSystemComponent (*create)();
};
const std::vector<VfxBuiltinPreset>& VfxBuiltinPresets();
const VfxBuiltinPreset* FindVfxBuiltinPreset(const std::string& nameOrPath); // Any case, also by title and "__preset_..." names. Null if there is none

VfxSystemComponent CreateAnimeSlashExplosionPreset(); // "AnimeSlash"
VfxSystemComponent CreateImpactExplosionPreset();     // "ImpactExplosion"

} // namespace velvet

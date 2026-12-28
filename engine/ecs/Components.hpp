#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include <entt/entt.hpp>
#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include "engine/vfx/VfxTypes.hpp"

namespace velvet {

class TerrainGrid;

enum class ClassType : uint8_t {
    DataModel,
    Workspace,
    Lighting,
    SoundService,
    StarterGui,
    ReplicatedStorage,
    ServerStorage,
    Folder,
    Part,
    MeshPart,
    VfxSystem,
    Sound,
    ScreenGui,
    Script, ModuleScript, PointLight, SpotLight, AreaLight, EmissiveLight,
    Terrain
};

inline const char* ClassTypeToString(ClassType type) {
    switch (type) {
        case ClassType::DataModel:    return "DataModel";
        case ClassType::Workspace:    return "Workspace";
        case ClassType::Lighting:     return "Lighting";
        case ClassType::SoundService:      return "SoundService";
        case ClassType::StarterGui:        return "StarterGui";
        case ClassType::ReplicatedStorage: return "ReplicatedStorage";
        case ClassType::ServerStorage:     return "ServerStorage";
        case ClassType::Folder:            return "Folder";
        case ClassType::Part:         return "Part";
        case ClassType::MeshPart:     return "MeshPart";
        case ClassType::VfxSystem:    return "VfxSystem";
        case ClassType::Sound:        return "Sound";
        case ClassType::ScreenGui:    return "ScreenGui";
        case ClassType::PointLight: return "PointLight";
        case ClassType::AreaLight: return "AreaLight";
        case ClassType::EmissiveLight: return "EmissiveLight";
        case ClassType::SpotLight: return "SpotLight";
        case ClassType::Script:       return "Script";
        case ClassType::ModuleScript: return "ModuleScript";
        case ClassType::Terrain:      return "Terrain";
    }
    return "Instance";
}

inline bool IsClassA(ClassType type, std::string_view target) {
    if (target == "Instance") return true;
    if (target == ClassTypeToString(type)) return true;
    if (target == "BasePart" || target == "PVInstance") {
        return type == ClassType::Part || type == ClassType::MeshPart;
    }
    if (target == "LuaSourceContainer") {
        return type == ClassType::Script || type == ClassType::ModuleScript;
    }
    if (target == "BaseScript") {
        return type == ClassType::Script;
    }
    if (target == "LayerCollector" || target == "GuiBase2d" || target == "GuiBase") {
        return type == ClassType::ScreenGui;
    }
    if (target == "ServiceProvider") {
        return type == ClassType::DataModel;
    }
    if (target == "WorldRoot" || target == "Model") {
        return type == ClassType::Workspace;
    }
    return false;
}

struct InstanceComponent {
    std::string name = "Instance";
    ClassType classType = ClassType::Part;
};

// Permanent identity of an Instance: the same on every PC, in saved scenes and across Play/Stop
// (entt::entity numbers are not). Change it only through World::SetUuid.
struct UuidComponent {
    uint64_t value = 0;
};

struct HierarchyComponent {
    entt::entity parent      = entt::null;
    entt::entity firstChild  = entt::null;
    entt::entity prevSibling = entt::null;
    entt::entity nextSibling = entt::null;
    uint32_t     childCount  = 0;
};

struct TransformComponent {
    glm::vec3 position{0.0f, 0.0f, 0.0f};
    glm::quat rotation{1.0f, 0.0f, 0.0f, 0.0f};
    glm::vec3 size{4.0f, 1.0f, 2.0f};
    glm::mat4 worldMatrix{1.0f};

    glm::vec3 GetEulerDegrees() const {
        return glm::degrees(glm::eulerAngles(rotation));
    }

    void SetEulerDegrees(const glm::vec3& degrees) {
        rotation = glm::normalize(glm::quat(glm::radians(degrees)));
    }
};

inline glm::vec3 Rgb(unsigned hex) {
    return glm::vec3(hex >> 16, (hex >> 8) & 255, hex & 255) / 255.f;
}
// Color fields hold 0..1 values; fields called ...Direction hold vectors.
inline bool IsDirectionField(std::string_view name) { return name.ends_with("irection"); }

struct LightComponent {
#define FIELD(T,m,N,g,l,h,d) T m = d;
#include "engine/ecs/Light.inc"
#undef FIELD
};
struct PartComponent {
    glm::vec3   color{0.64f, 0.64f, 0.66f};
    std::string customVertPath;
    std::string customFragPath;
    uint32_t    albedoTexture = 0;
    bool        locked = false; // Studio: cannot be clicked or dragged in the 3D view, like a baseplate
#define FIELD(T,m,N,g,l,h,d) T m = d;
#include "engine/ecs/Surface.inc"
#undef FIELD
    int         shape  = 1;     // Enum.PartType: 0=Ball, 1=Block, 2=Cylinder, 3=Wedge. Transparency is in Surface.inc
};

// The ground of a Workspace, at most one. Centered on the Position of the Instance along x and z,
// its lowest possible point is Position.Y. Never rotated or scaled. See engine/terrain/TerrainData.hpp.
struct TerrainComponent {
    float worldSize    = 512.0f;
    float maxHeight    = 100.0f;
    bool  waterEnabled = false;
    float waterLevel   = -4.0f; // World Y
    std::shared_ptr<const TerrainGrid> grid; // Shared between worlds, change it only through EditTerrainGrid
};

struct MeshPartComponent {
    std::string meshPath = "__procedural_hero__";
};

struct AnimatorComponent {
    std::string currentClip;
    float       speed   = 1.0f;
    bool        looped  = true;
    bool        playing = true;

    float       currentTime  = 0.0f;
    std::string prevClip;
    float       prevTime     = 0.0f;
    bool        prevLooped   = true;
    float       fadeElapsed  = 0.0f;
    float       fadeDuration = 0.0f;
    bool        fadingToRest = false;
};

struct PhysicsBodyComponent {
    bool      anchored        = true;
    bool      canCollide      = true;
    float     friction        = 0.5f;
    float     restitution     = 0.15f;
    glm::vec3 linearVelocity  {0.0f, 0.0f, 0.0f};
    glm::vec3 angularVelocity {0.0f, 0.0f, 0.0f};
};

struct LightingComponent {
#define FIELD(T,m,N,g,l,h,d) T m = d;
#include "engine/ecs/Lighting.inc"
#undef FIELD
    void UpdateSun() {
        float angle = glm::radians((clockTime - 12.f) * 15.f), az = glm::radians(sunAzimuth);
        sunDirection = {std::sin(angle)*std::cos(az), std::cos(angle), std::sin(angle)*std::sin(az)};
    }
};

using LightingConfig = LightingComponent;

struct SoundServiceComponent {
    float masterVolume = 1.0f;
    float bgmVolume    = 0.75f;
    float sfxVolume    = 1.0f;
    float voiceVolume  = 1.0f;
};

struct SoundComponent {
    std::string audioPath   = "assets/audio/anime_slash.wav";
    float       volume      = 1.0f;
    float       pitch       = 1.0f;
    bool        looped      = false;
    bool        playing     = false;
    bool        playOnStart = false;
    bool        spatial3D   = true;
    float       minDistance = 2.0f;
    float       maxDistance = 45.0f;
    std::string group       = "SFX";
};

// Phase 5B: RmlUi ScreenGui document living under game.StarterGui
struct ScreenGuiComponent {
    std::string documentPath = "assets/ui/hud.rml";
    bool        enabled      = true;
    int         zIndex       = 0;
};

struct ScriptComponent {
    std::string source;
    std::string filePath;
    bool enabled = true;
};

enum class AttributeType : uint8_t {
    Bool    = 0,
    Number  = 1,
    String  = 2,
    Vector2 = 3,
    Vector3 = 4,
    Color3  = 5,
    CFrame  = 6
};

struct AttributeValue {
    AttributeType type = AttributeType::Number;
    bool          b    = false;
    double        n    = 0.0;
    std::string   s;
    glm::vec2     v2{0.0f};
    glm::vec3     v3{0.0f};
    glm::mat4     cf{1.0f};

    static AttributeValue MakeBool(bool v)          { AttributeValue a; a.type = AttributeType::Bool;    a.b  = v; return a; }
    static AttributeValue MakeNumber(double v)      { AttributeValue a; a.type = AttributeType::Number;  a.n  = v; return a; }
    static AttributeValue MakeString(std::string v) { AttributeValue a; a.type = AttributeType::String;  a.s  = std::move(v); return a; }
    static AttributeValue MakeVector2(glm::vec2 v)  { AttributeValue a; a.type = AttributeType::Vector2; a.v2 = v; return a; }
    static AttributeValue MakeVector3(glm::vec3 v)  { AttributeValue a; a.type = AttributeType::Vector3; a.v3 = v; return a; }
    static AttributeValue MakeColor3(glm::vec3 c)   { AttributeValue a; a.type = AttributeType::Color3;  a.v3 = c; return a; }
    static AttributeValue MakeCFrame(glm::mat4 m)   { AttributeValue a; a.type = AttributeType::CFrame;  a.cf = m; return a; }
};

struct AttributesComponent {
    std::unordered_map<std::string, AttributeValue> values;
};

struct TagsComponent {
    std::vector<std::string> tags;
};

struct DirtyTransformTag {};

} // namespace velvet

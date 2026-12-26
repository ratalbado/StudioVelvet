#pragma once

#include <cstdint>
#include <string>

#include <entt/entt.hpp>
#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include "engine/vfx/VfxTypes.hpp"

namespace lego {

enum class ClassType : uint8_t {
    DataModel,
    Workspace,
    Lighting,
    SoundService,
    StarterGui,
    Folder,
    Part,
    MeshPart,
    VfxSystem,
    Sound,
    ScreenGui,
    Script, PointLight, SpotLight, AreaLight, EmissiveLight
};

inline const char* ClassTypeToString(ClassType type) {
    switch (type) {
        case ClassType::DataModel:    return "DataModel";
        case ClassType::Workspace:    return "Workspace";
        case ClassType::Lighting:     return "Lighting";
        case ClassType::SoundService: return "SoundService";
        case ClassType::StarterGui:   return "StarterGui";
        case ClassType::Folder:       return "Folder";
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
    }
    return "Instance";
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

struct DirtyTransformTag {};

} // namespace lego

#pragma once

#include <optional>
#include <string>
#include <utility>
#include <vector>

#include <glm/glm.hpp>

#include "engine/ecs/World.hpp"

namespace velvet {

struct JsonValue;
bool DecodeLightingPreset(const std::string& json, LightingConfig& result);
std::string EncodeLightingPreset(const LightingConfig& config);
// Leaves only the settings that differ in both, for an undo step that does not touch the others
void KeepLightingChanges(std::string& before, std::string& after);
LightingConfig BlendLighting(const LightingConfig& from, const LightingConfig& to, float amount);
LightingConfig BuiltinLighting(int index);
// The looks have fog for a small baseplate, which would hide a whole terrain. Moves it back if there is one.
bool FitFogToTerrain(const World& world, LightingConfig& lighting);
// If and how high 3D grass grows is up to the scene. A look never changes it.
void KeepGrass(const LightingConfig& scene, LightingConfig& look);
inline constexpr const char* kPresetNames[]{"FrutigerAero","Aqua","Anime","Cyber","Sunset","Noir","Studio","Natural"};

inline constexpr float kNearPlane = 0.1f, kFarPlane = 1500.0f; // Of the camera, in Studio and in games

// Where the game looks from. Stored in the scene file so an exported game opens on
// the same view the Studio camera had when the scene was saved.
struct SceneCamera {
    glm::vec3 position{5.8f, 4.4f, 8.2f};
    float yawDeg   = -124.0f;
    float pitchDeg = -18.0f;
    float fovDeg   = 60.0f;
    float rollDeg  = 0.0f;

    bool operator==(const SceneCamera&) const = default;
    glm::vec3 GetForward() const;
    glm::vec3 GetUp() const;
    void LookAlong(const glm::vec3& direction); // Sets yaw and pitch
    void SetFromCFrame(const glm::mat4& m);     // Sets position, yaw, pitch, and roll
};

// Everything stored about one Instance except its id and children: "name", "position", "part",
// "script", ... each with its value as JSON text. Scene files and Team Create both use this list.
using InstanceProperties = std::vector<std::pair<std::string, std::string>>;
InstanceProperties SerializeInstanceProperties(const World& world, entt::entity entity);
void ApplyInstanceProperty(World& world, entt::entity entity, const std::string& key, const JsonValue& value);
bool IsInstanceProperty(const std::string& key);

// Classes that can be created, i.e. not services
std::optional<ClassType> InstanceClassFromString(const std::string& name);

// A Terrain keeps its heights and paint in a .terrain file of its own. Scene text has only a hash
// of them, or all of them with `embedTerrain` (auto-save, joining a Team Create session).
std::string SerializeScene(const World& world, const SceneCamera& camera, bool embedTerrain = false);

// Checks the whole file first, so `world` is left untouched when this returns false.
bool DeserializeScene(const std::string& json, World& world, SceneCamera& camera, std::string& error);

// `path` is relative to the project folder `root`, empty for the current directory.
bool SaveSceneFile(const std::string& path, const World& world, const SceneCamera& camera, const std::string& root = "");
bool LoadSceneFile(const std::string& path, World& world, SceneCamera& camera); // Terrain comes from the current directory
// Where SaveSceneFile puts the grid of `terrain`: "scenes/main.scene.json" -> "assets/terrain/main.terrain"
std::string TerrainFilePath(const World& world, entt::entity terrain, const std::string& scenePath);

} // namespace velvet

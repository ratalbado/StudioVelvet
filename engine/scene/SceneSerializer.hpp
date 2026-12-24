#pragma once

#include <string>

#include <glm/glm.hpp>

#include "engine/ecs/World.hpp"

namespace lego {

// Where the game looks from. Stored in the scene file so an exported game opens on
// the same view the Studio camera had when the scene was saved.
struct SceneCamera {
    glm::vec3 position{5.8f, 4.4f, 8.2f};
    float yawDeg   = -124.0f;
    float pitchDeg = -18.0f;
    float fovDeg   = 60.0f;

    glm::vec3 GetForward() const;
};

std::string SerializeScene(const World& world, const SceneCamera& camera);

// Checks the whole file first, so `world` is left untouched when this returns false.
bool DeserializeScene(const std::string& json, World& world, SceneCamera& camera, std::string& error);

bool SaveSceneFile(const std::string& path, const World& world, const SceneCamera& camera);
bool LoadSceneFile(const std::string& path, World& world, SceneCamera& camera);

} // namespace lego

#pragma once

#include <filesystem>
#include <string>

#include "engine/core/GraphicsSettings.hpp"

namespace velvet {

// game.manifest.json: sits next to an exported game's .exe and tells VelvetPlayer what to run.
struct GameManifest {
    static constexpr const char* kFileName = "game.manifest.json";

    std::string gameName     = "My Game";
    std::string startupScene = "assets/scenes/main.scene.json"; // Relative to the manifest
    int windowWidth  = 1280;
    int windowHeight = 720;
    GraphicsSettings graphics;
};

bool SaveGameManifest(const std::filesystem::path& path, const GameManifest& manifest);

// `graphics.quality` is applied first, then any individual setting that is present overrides it.
bool LoadGameManifest(const std::filesystem::path& path, GameManifest& out);

} // namespace velvet

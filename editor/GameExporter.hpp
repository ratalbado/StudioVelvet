#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

#include "engine/ecs/World.hpp"
#include "engine/game/GameManifest.hpp"
#include "engine/scene/SceneSerializer.hpp"

namespace velvet {

struct GameExportOptions {
    GameManifest manifest;                // startupScene is where the scene is written in the export
    std::string  outputDir;               // UTF-8
    std::filesystem::path projectDir;     // Folder that asset paths are relative to
    std::filesystem::path playerExe;      // Compiled VelvetPlayer
    bool includeAllAssets = false;        // Copy all of assets/, not just what the scene refers to
};

struct GameExportResult {
    bool ok = false;
    std::string error;
    std::filesystem::path gameExe;
    std::uintmax_t totalBytes = 0;
    int fileCount = 0;
    std::vector<std::string> warnings;    // Missing files, unused assets that were left out, ...
};

// Turns a game name into a safe file name ("Boss: Rush?" -> "Boss_ Rush_").
std::string MakeSafeFileName(const std::string& name);
std::string FormatFileSize(std::uintmax_t bytes);

// Writes <outputDir>/<GameName>.exe, game.manifest.json, the scene and the assets it needs.
GameExportResult ExportGame(const World& scene, const SceneCamera& camera, const GameExportOptions& options);

bool LaunchExportedGame(const std::filesystem::path& gameExe);

} // namespace velvet

#pragma once

#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "engine/core/GraphicsSettings.hpp"
#include "engine/ecs/World.hpp"

namespace velvet {

#ifndef VELVET_ENGINE_VERSION
    #define VELVET_ENGINE_VERSION "0.0.0"
#endif

// Contents of project.velvet.json. Holds no machine-specific paths, so a project folder can
// be zipped, moved or synced to another PC.
struct ProjectConfig {
    std::string name;
    std::string projectId;                 // Same in every copy of the project
    std::string engineVersion = VELVET_ENGINE_VERSION;
    std::string startupScene  = "scenes/main.scene.json";
    int defaultWindowWidth    = 1280;
    int defaultWindowHeight   = 720;
    GraphicsQuality defaultQuality = GraphicsQuality::High;
    std::string createdAt;                 // ISO 8601, UTC
    std::string lastOpened;
    std::string templateName;
    // Always-On Cloud Team Create (GitHub-backed)
    std::string cloudRepo;
    std::string cloudRoomCode;
    std::string cloudBranch = "main";
    bool IsCloudProject() const { return !cloudRepo.empty() && !cloudRoomCode.empty(); }
};

std::string SerializeProjectConfig(const ProjectConfig& config);
bool ParseProjectConfig(const std::string& json, ProjectConfig& out, std::string& error);

std::string UtcTimestamp(); // "2026-12-24T18:30:00Z"

class Project {
public:
    static constexpr const char* kFileName       = "project.velvet.json";
    static constexpr const char* kSceneFolder    = "scenes";
    static constexpr const char* kSceneExtension = ".scene.json";
    static constexpr const char* kAutosaveFolder = ".autosave";

    // Name of the project file in `folder`, which may be an older one. Empty if it holds no project.
    static std::string FileNameIn(const std::filesystem::path& folder);

    // Accepts the project folder or its project.velvet.json. Creates missing standard folders.
    bool Open(const std::filesystem::path& folderOrFile, std::string& error);
    // Writes a new project.velvet.json and the standard folders into `folder`.
    bool Create(const std::filesystem::path& folder, ProjectConfig config, std::string& error);
    void Close() { m_root.clear(); config = ProjectConfig{}; }
    bool Save() const;

    bool IsOpen() const { return !m_root.empty(); }
    const std::filesystem::path& Root() const { return m_root; }

    // Full path of a project-relative file. Empty if `relPath` is absolute or leaves the project.
    std::optional<std::filesystem::path> ResolvePath(const std::string& relPath) const;
    // "C:\Games\MyGame\assets\a.png" -> "assets/a.png". Empty if the file is outside the project.
    std::optional<std::string> MakeRelative(const std::filesystem::path& path) const;

    std::vector<std::string> ListScenes() const; // Project-relative, sorted

    ProjectConfig config;

private:
    std::filesystem::path m_root; // Canonical
    std::string m_fileName = kFileName; // An older project keeps the file name it has
};

// Every file path stored on an Instance, with the project folder that kind of file lives in.
enum class AssetKind { Shader, Model, Audio, Ui, Script, Texture, VfxPreset };
const char* AssetFolder(AssetKind kind);
std::string AssetFolderForFile(const std::filesystem::path& file); // Picked by extension, for imports

// Resolves a bare asset name ("anime_slash", "mgr_sword_slash", "hero") or relative path
// inside the active working directory / project folder without requiring folder prefixes or extensions.
std::string ResolveAssetPath(const std::string& nameOrPath, AssetKind kind);

// Friendly short name for UI display ("assets/audio/anime_slash.wav" -> "anime_slash").
std::string AssetDisplayName(const std::string& path);

// Lists all matching project-relative assets of `kind` under `projectRoot`, sorted cleanly.
std::vector<std::string> ListProjectAssets(const std::filesystem::path& projectRoot, AssetKind kind);

using AssetPathVisitor = std::function<void(std::string& path, AssetKind kind)>;
void ForEachAssetPath(World& world, entt::entity entity, const AssetPathVisitor& visit);

inline bool IsBuiltInAsset(std::string_view path) { return path.starts_with("__"); } // e.g. "__procedural_hero__"

} // namespace velvet

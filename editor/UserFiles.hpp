#pragma once

// Files that belong to this user on this PC rather than to a project, plus native file pickers.

#include <filesystem>
#include <string>
#include <utility>
#include <vector>

#include "engine/project/Project.hpp"

namespace velvet {

// %APPDATA%/StudioVelvet on Windows, ~/.config/StudioVelvet elsewhere. Set VELVET_CONFIG_DIR to override.
std::filesystem::path GetStudioConfigDir();
// Copies the settings folder of an older version. Does nothing if `to` already exists.
bool CopyOldSettings(const std::filesystem::path& from, const std::filesystem::path& to);
std::filesystem::path GetDefaultProjectsDir(); // Documents/StudioVelvet Projects

struct RecentProject {
    std::string path; // Project folder
    std::string name;
    std::string lastOpened;
    bool missing = false; // Moved or deleted since
    bool isCloud = false; // GitHub-backed Always-On Cloud Team Create project
};

// recent.json, newest first
class RecentProjects {
public:
    void Load();
    void Add(const std::filesystem::path& folder, const std::string& name); // Moves it to the top and saves
    void Remove(const std::string& path);                                   // Never touches the project itself
    const std::vector<RecentProject>& Items() const { return m_items; }

private:
    void Save() const;
    std::vector<RecentProject> m_items;
};

// Held while a project is open, so a second Studio cannot open the same folder and overwrite
// its files. The operating system releases it if Studio crashes.
class ProjectLock {
public:
    ProjectLock() = default;
    ~ProjectLock() { Release(); }
    ProjectLock(const ProjectLock&) = delete;
    ProjectLock& operator=(const ProjectLock&) = delete;
    ProjectLock(ProjectLock&& other) noexcept : m_handle(std::exchange(other.m_handle, -1)) {}
    ProjectLock& operator=(ProjectLock&& other) noexcept {
        if (this != &other) { Release(); m_handle = std::exchange(other.m_handle, -1); }
        return *this;
    }

    bool Acquire(const std::filesystem::path& projectRoot); // False if another Studio has it
    void Release();

private:
    intptr_t m_handle = -1;
};

// Native pickers. Return an empty path / list when cancelled. Only on Windows for now;
// elsewhere HasFileDialogs() is false and the path is typed instead.
bool HasFileDialogs();
std::filesystem::path PickFolder(const char* title);
std::filesystem::path PickProjectFile();
std::vector<std::filesystem::path> PickFilesToImport();
std::vector<std::filesystem::path> PickAudioFilesToImport();
std::filesystem::path PickAssetFile(AssetKind kind);
std::filesystem::path PickPictureFile();
std::filesystem::path PickFontFile();
std::filesystem::path PickThemeFile();
std::filesystem::path PickThemeSaveFile(const std::string& name);

void ShowInFileManager(const std::filesystem::path& folder);

} // namespace velvet

#pragma once

#include <filesystem>
#include <string>

#include "engine/project/Project.hpp"
#include "engine/scene/SceneSerializer.hpp"

namespace velvet {

enum class ProjectTemplate { EmptyBaseplate, AnimeAction, PhysicsSandbox };

struct ProjectTemplateInfo {
    ProjectTemplate id;
    const char* name;
    const char* description;
};
inline constexpr ProjectTemplateInfo kProjectTemplates[] = {
    {ProjectTemplate::EmptyBaseplate, "Empty Baseplate",
     "A baseplate, lighting and a small starter script."},
    {ProjectTemplate::AnimeAction, "Anime Action Starter",
     "Cel-shaded hero with bloom, a clickable HUD, a sword-slash VFX, WASD movement and a mouse camera."},
    {ProjectTemplate::PhysicsSandbox, "Physics Sandbox",
     "An arena of stacked parts and a script that launches blocks at them. Shows colliders."}
};

// Fills `world` with a baseplate, lighting and a starter script. Also used for "New Scene".
void PopulateBaseplateScene(World& world);

// Creates the folder, project.velvet.json, the first scene and the template's assets, and leaves
// `project` open. Refuses a folder that already has files in it.
bool CreateProject(Project& project, const std::filesystem::path& folder, const std::string& name,
                   const ProjectTemplateInfo& info, std::string& error);

} // namespace velvet

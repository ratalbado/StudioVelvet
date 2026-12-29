#pragma once

// Building blocks of the Studio UI: fonts, vector icons and the buttons made from them.

#include <string>

#include <imgui.h>

#include "engine/ecs/Components.hpp"

namespace velvet {

// Windows display scale times the UI Scale setting. Multiply pixel sizes by this.
float UiScale();
void SetUiScale(float scale);
inline ImVec2 Scaled(float x, float y) { return {x * UiScale(), y * UiScale()}; }

struct UiFonts {
    ImFont* text = nullptr;
    ImFont* bold = nullptr;
    ImFont* code = nullptr; // Fixed width

    // Between frames only. An empty path means the usual font. Returns a message if it cannot be used.
    std::string Load(const std::string& customFont);
};

enum class Icon {
    None,
    Game, Workspace, Lighting, SoundService, StarterGui, ReplicatedStorage, ServerStorage, Folder, Part, MeshPart, Vfx, Sound, ScreenGui, Script, ModuleScript, // Instance classes
    Select, Move, Scale, Rotate, Collisions, Snap, World, Local,
    Undo, Redo, Cut, Copy, Paste, Duplicate, Delete, Group, Ungroup, Rename,
    Play, Stop, Pause, Save, Open, Export, Plus, Close, Search, Settings, Palette, Picture, Keyboard, People, Link, Leave,
    Focus, Refresh, Reset, Layout, Colliders, Lock, Tilt, Turn, Code, File, Check, More,
    Terrain, TerrainRaise, TerrainSmooth, TerrainFlatten, TerrainErode, TerrainTerrace, Paint, Water, Grass
};

Icon IconFor(ClassType type);
ImVec4 IconColor(ClassType type, bool lightTheme);
ImVec4 IconColorOnTheme(ImVec4 color); // Darker on light themes

void DrawIcon(ImDrawList* draw, Icon icon, ImVec2 center, float size, ImU32 color);
void IconText(Icon icon, ImU32 color); // In a line of text, followed by SameLine

// A button that is only an icon. Transparent until hovered.
bool IconButton(const char* id, Icon icon, const char* tooltip = nullptr, bool active = false, ImU32 color = 0);

// Ribbon: a wide one with the icon above the label, and a flat one with the icon beside it
bool RibbonButton(const char* label, Icon icon, const char* tooltip, bool active = false, ImU32 iconColor = 0, bool enabled = true);
bool RibbonRow(const char* label, Icon icon, const char* tooltip, float width, bool active = false, bool enabled = true);

bool PrimaryButton(const char* label, ImVec2 size = ImVec2(0.0f, 0.0f)); // The one most people will want
bool SearchField(const char* id, const char* hint, std::string& text, float width);
bool ToggleSwitch(const char* label, bool& value);
bool ContainsText(const std::string& text, const std::string& word); // Upper and lower case are the same

// Glides from 0 to 1 while `on`, for hover effects
float Animate(ImGuiID id, bool on, float speed = 14.0f);

} // namespace velvet

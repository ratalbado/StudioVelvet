#pragma once

#include <span>
#include <string_view>

#include "engine/ecs/Components.hpp"

namespace velvet {

// How a material's fine detail is drawn. Same numbers as PatternDetail() in SceneShaders.inl.
enum class MaterialPattern : int {
    Smooth = 0, Grass, Foliage, Sand, Dirt, Stone, Wood, Fabric, Brushed, Ice, Marble, Brick, Snow,
    Concrete, Rock, Planks, Cobble, Plate, Rust, Asphalt, Granite = 22,
    Water = 20, Bubble = 21, Gel = 23
};

// One Enum.Material item with the values a Part gets when the material is chosen.
struct MaterialInfo {
    const char* name;
    int value;                 // As in Roblox where Roblox has it
    MaterialPattern pattern;
    bool worldSpace;           // Ground continues from Part to Part. Everything else moves with its Part.
    float roughness, metallic = 0.0f, macroVariation = 0.0f;
    float clearcoat = 0.0f, clearcoatRoughness = 0.10f, ior = 1.5f;
    float iridescence = 0.0f, transparency = 0.0f, emissiveIntensity = 0.0f;
};

std::span<const MaterialInfo> Materials();

// Also knows the names older versions used ("Standard", "GlassBubble", "GlossyWater"). Plastic if unknown.
const MaterialInfo& FindMaterial(std::string_view name);
const MaterialInfo* FindMaterial(int enumValue);
bool IsMaterialName(std::string_view name);

// Changes the material and sets its look. Transparency stays if someone had changed it by hand.
void ApplyMaterial(PartComponent& part, const MaterialInfo& material);

} // namespace velvet

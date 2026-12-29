#include "engine/ecs/Materials.hpp"

#include <cmath>

namespace velvet {

namespace {

using P = MaterialPattern;

constexpr MaterialInfo kMaterials[] = {
    {.name = "Plastic",       .value = 256,  .pattern = P::Smooth,  .worldSpace = false, .roughness = 0.42f},
    {.name = "SmoothPlastic", .value = 272,  .pattern = P::Smooth,  .worldSpace = false, .roughness = 0.18f},
    {.name = "Neon",          .value = 288,  .pattern = P::Smooth,  .worldSpace = false, .roughness = 0.60f, .emissiveIntensity = 1.3f},
    {.name = "Wood",          .value = 512,  .pattern = P::Wood,    .worldSpace = false, .roughness = 0.75f, .macroVariation = 0.70f},
    {.name = "WoodPlanks",    .value = 528,  .pattern = P::Planks,  .worldSpace = false, .roughness = 0.68f, .macroVariation = 0.70f},
    {.name = "Marble",        .value = 784,  .pattern = P::Marble,  .worldSpace = false, .roughness = 0.16f, .macroVariation = 0.70f},
    {.name = "Slate",         .value = 800,  .pattern = P::Stone,   .worldSpace = false, .roughness = 0.72f, .macroVariation = 0.80f},
    {.name = "Concrete",      .value = 816,  .pattern = P::Concrete, .worldSpace = true, .roughness = 0.86f, .macroVariation = 0.60f},
    {.name = "Granite",       .value = 832,  .pattern = P::Granite, .worldSpace = false, .roughness = 0.34f, .macroVariation = 0.80f},
    {.name = "Brick",         .value = 848,  .pattern = P::Brick,   .worldSpace = false, .roughness = 0.86f, .macroVariation = 0.70f},
    {.name = "Cobblestone",   .value = 880,  .pattern = P::Cobble,  .worldSpace = true,  .roughness = 0.78f, .macroVariation = 0.70f},
    {.name = "Rock",          .value = 896,  .pattern = P::Rock,    .worldSpace = true,  .roughness = 0.84f, .macroVariation = 0.80f},
    {.name = "CorrodedMetal", .value = 1040, .pattern = P::Rust,    .worldSpace = false, .roughness = 0.40f, .metallic = 1.0f, .macroVariation = 0.70f},
    {.name = "DiamondPlate",  .value = 1056, .pattern = P::Plate,   .worldSpace = false, .roughness = 0.34f, .metallic = 1.0f, .macroVariation = 0.60f},
    {.name = "Metal",         .value = 1088, .pattern = P::Smooth,  .worldSpace = false, .roughness = 0.26f, .metallic = 1.0f},
    {.name = "Grass",         .value = 1280, .pattern = P::Grass,   .worldSpace = true,  .roughness = 0.90f, .macroVariation = 0.85f},
    {.name = "Sand",          .value = 1296, .pattern = P::Sand,    .worldSpace = true,  .roughness = 0.84f, .macroVariation = 0.60f},
    {.name = "Fabric",        .value = 1312, .pattern = P::Fabric,  .worldSpace = false, .roughness = 0.92f, .macroVariation = 0.35f},
    {.name = "Snow",          .value = 1328, .pattern = P::Snow,    .worldSpace = true,  .roughness = 0.55f, .macroVariation = 0.25f},
    {.name = "Dirt",          .value = 1360, .pattern = P::Dirt,    .worldSpace = true,  .roughness = 0.95f, .macroVariation = 0.80f},
    {.name = "Asphalt",       .value = 1376, .pattern = P::Asphalt, .worldSpace = true,  .roughness = 0.86f, .macroVariation = 0.70f},
    {.name = "Ice",           .value = 1536, .pattern = P::Ice,     .worldSpace = false, .roughness = 0.10f, .macroVariation = 0.50f, .clearcoat = 0.8f, .clearcoatRoughness = 0.05f, .ior = 1.31f},
    {.name = "Glass",         .value = 1568, .pattern = P::Smooth,  .worldSpace = false, .roughness = 0.04f, .ior = 1.5f, .transparency = 0.70f},
    {.name = "Water",         .value = 2048, .pattern = P::Water,   .worldSpace = true,  .roughness = 0.03f, .ior = 1.33f},
    // Not in Roblox
    {.name = "BrushedMetal",  .value = 9001, .pattern = P::Brushed, .worldSpace = false, .roughness = 0.35f, .metallic = 1.0f, .macroVariation = 0.40f},
    {.name = "Chrome",        .value = 9002, .pattern = P::Smooth,  .worldSpace = false, .roughness = 0.04f, .metallic = 1.0f},
    {.name = "GlossyAero",    .value = 9003, .pattern = P::Gel,     .worldSpace = false, .roughness = 0.08f, .clearcoat = 1.0f, .clearcoatRoughness = 0.05f},
    {.name = "SoapBubble",    .value = 9004, .pattern = P::Bubble,  .worldSpace = false, .roughness = 0.02f, .ior = 1.33f, .iridescence = 1.0f, .transparency = 0.80f},
    {.name = "Foliage",       .value = 9005, .pattern = P::Foliage, .worldSpace = false, .roughness = 0.80f, .macroVariation = 0.80f},
};

const MaterialInfo* Lookup(std::string_view name) {
    if (name == "Standard") name = "Plastic";
    else if (name == "GlassBubble") name = "SoapBubble";
    else if (name == "GlossyWater") name = "Water";
    for (const MaterialInfo& m : kMaterials) if (name == m.name) return &m;
    return nullptr;
}

} // namespace

std::span<const MaterialInfo> Materials() { return kMaterials; }

const MaterialInfo& FindMaterial(std::string_view name) {
    const MaterialInfo* m = Lookup(name);
    return m ? *m : kMaterials[0];
}

const MaterialInfo* FindMaterial(int enumValue) {
    for (const MaterialInfo& m : kMaterials) if (m.value == enumValue) return &m;
    return nullptr;
}

bool IsMaterialName(std::string_view name) { return Lookup(name) != nullptr; }

void ApplyMaterial(PartComponent& part, const MaterialInfo& m) {
    for (const MaterialInfo& any : kMaterials) { // Still the default of some material
        if (std::abs(part.transparency - any.transparency) < 0.001f) { part.transparency = m.transparency; break; }
    }
    part.material           = m.name;
    part.roughness          = m.roughness;
    part.metallic           = m.metallic;
    part.clearcoat          = m.clearcoat;
    part.clearcoatRoughness = m.clearcoatRoughness;
    part.ior                = m.ior;
    part.iridescence        = m.iridescence;
    part.emissiveIntensity  = m.emissiveIntensity;
    part.macroVariation     = m.macroVariation;
    part.normalStrength     = 1.0f;
    part.specularStrength   = 1.0f;
}

} // namespace velvet

#pragma once

#include <string>

#include "engine/vfx/VfxTypes.hpp"

namespace velvet {

struct JsonValue;

std::string SerializeVfxSystemToJson(const VfxSystemComponent& sys); // Without presetPath and params
std::string SerializeVfxEmitterToJson(const VfxEmitterConfig& emitter); // A system with this one layer, for the clipboard
bool DeserializeVfxSystemFromJson(const std::string& jsonText, VfxSystemComponent& outSys);
bool DeserializeVfxSystem(const JsonValue& root, VfxSystemComponent& outSys);

bool SaveVfxPresetFile(const std::string& path, const VfxSystemComponent& sys);
bool LoadVfxPresetFile(const std::string& path, VfxSystemComponent& outSys); // Also takes names of built-in presets

} // namespace velvet

#pragma once

#include <string>

#include "engine/vfx/VfxTypes.hpp"

namespace velvet {

struct JsonValue;

std::string SerializeVfxSystemToJson(const VfxSystemComponent& sys);
bool DeserializeVfxSystemFromJson(const std::string& jsonText, VfxSystemComponent& outSys);
bool DeserializeVfxSystem(const JsonValue& root, VfxSystemComponent& outSys);

bool SaveVfxPresetFile(const std::string& path, const VfxSystemComponent& sys);
bool LoadVfxPresetFile(const std::string& path, VfxSystemComponent& outSys);

} // namespace velvet
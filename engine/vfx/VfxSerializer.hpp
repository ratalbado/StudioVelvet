#pragma once

#include <string>

#include "engine/vfx/VfxTypes.hpp"

namespace lego {

std::string SerializeVfxSystemToJson(const VfxSystemComponent& sys);
bool DeserializeVfxSystemFromJson(const std::string& jsonText, VfxSystemComponent& outSys);

bool SaveVfxPresetFile(const std::string& path, const VfxSystemComponent& sys);
bool LoadVfxPresetFile(const std::string& path, VfxSystemComponent& outSys);

} // namespace lego
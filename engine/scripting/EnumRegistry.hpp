#pragma once

#include <cstdint>
#include <string_view>

#include <lua.h>

namespace velvet {

enum class EnumGroup : uint16_t {
    EasingStyle = 0,
    EasingDirection,
    KeyCode,
    UserInputType,
    RaycastFilterType,
    PartType,
    MouseBehavior,
    PlaybackState,
    Material,
    Count
};

// Registers metatables (`Velvet.Enums`, `Velvet.Enum`, `Velvet.EnumItem`) and the global `Enum` object.
void RegisterEnumRegistry(lua_State* L);

// Pushes an EnumItem userdata for (group, value). Falls back to first item in group if value not found.
void PushEnumItem(lua_State* L, EnumGroup group, int value);

// Pushes an EnumItem userdata by name (e.g. EnumGroup::KeyCode, "Space"). Falls back to `fallbackValue`.
void PushEnumItemByName(lua_State* L, EnumGroup group, std::string_view name, int fallbackValue = 0);

// Checks whether stack slot `idx` is an EnumItem belonging to `expectedGroup`.
bool TryGetEnumItem(lua_State* L, int idx, EnumGroup expectedGroup, int& outValue, const char** outName = nullptr);

// Checks whether stack slot `idx` is any EnumItem.
bool TryGetAnyEnumItem(lua_State* L, int idx, EnumGroup& outGroup, int& outValue, const char** outName = nullptr);

// Returns the canonical name of (group, value), or nullptr if unknown.
const char* EnumItemName(EnumGroup group, int value);

} // namespace velvet

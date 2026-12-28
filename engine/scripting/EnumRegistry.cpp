#include "engine/scripting/EnumRegistry.hpp"

#include <array>
#include <cstdio>
#include <cstring>
#include <vector>

#include <lualib.h>

#include "engine/ecs/Materials.hpp"

namespace velvet {

namespace {

constexpr const char* kMtEnums    = "Velvet.Enums";
constexpr const char* kMtEnum     = "Velvet.Enum";
constexpr const char* kMtEnumItem = "Velvet.EnumItem";

struct EnumItemDef {
    const char* name;
    int         value;
};

struct EnumGroupDef {
    EnumGroup          group;
    const char*        name;
    const EnumItemDef* items;
    size_t             count;
};

constexpr EnumItemDef kEasingStyleItems[] = {
    {"Linear",      0},
    {"Sine",        1},
    {"Back",        2},
    {"Quad",        3},
    {"Quart",       4},
    {"Quint",       5},
    {"Bounce",      6},
    {"Elastic",     7},
    {"Exponential", 8},
    {"Circular",    9},
    {"Cubic",      10},
};

constexpr EnumItemDef kEasingDirectionItems[] = {
    {"In",    0},
    {"Out",   1},
    {"InOut", 2},
};

constexpr EnumItemDef kKeyCodeItems[] = {
    {"Unknown",      0},
    {"Backspace",    8},
    {"Tab",          9},
    {"Return",      13},
    {"Escape",      27},
    {"Space",       32},
    {"Zero",        48},
    {"One",         49},
    {"Two",         50},
    {"Three",       51},
    {"Four",        52},
    {"Five",        53},
    {"Six",         54},
    {"Seven",       55},
    {"Eight",       56},
    {"Nine",        57},
    {"A",           97},
    {"B",           98},
    {"C",           99},
    {"D",          100},
    {"E",          101},
    {"F",          102},
    {"G",          103},
    {"H",          104},
    {"I",          105},
    {"J",          106},
    {"K",          107},
    {"L",          108},
    {"M",          109},
    {"N",          110},
    {"O",          111},
    {"P",          112},
    {"Q",          113},
    {"R",          114},
    {"S",          115},
    {"T",          116},
    {"U",          117},
    {"V",          118},
    {"W",          119},
    {"X",          120},
    {"Y",          121},
    {"Z",          122},
    {"Up",         273},
    {"Down",       274},
    {"Right",      275},
    {"Left",       276},
    {"F1",         282},
    {"F2",         283},
    {"F3",         284},
    {"F4",         285},
    {"F5",         286},
    {"F6",         287},
    {"F7",         288},
    {"F8",         289},
    {"F9",         290},
    {"F10",        291},
    {"F11",        292},
    {"F12",        293},
    {"RightShift", 303},
    {"LeftShift",  304},
    {"RightControl", 305},
    {"LeftControl",  306},
    {"RightAlt",   307},
    {"LeftAlt",    308},
};

constexpr EnumItemDef kUserInputTypeItems[] = {
    {"MouseButton1",  0},
    {"MouseButton2",  1},
    {"MouseButton3",  2},
    {"MouseWheel",    3},
    {"MouseMovement", 4},
    {"Keyboard",      8},
    {"None",         21},
};

constexpr EnumItemDef kRaycastFilterTypeItems[] = {
    {"Exclude",   0},
    {"Include",   1},
    {"Blacklist", 0}, // Legacy Roblox alias
    {"Whitelist", 1}, // Legacy Roblox alias
};

constexpr EnumItemDef kPartTypeItems[] = {
    {"Ball",     0},
    {"Block",    1},
    {"Cylinder", 2},
    {"Wedge",    3},
};

constexpr EnumItemDef kMouseBehaviorItems[] = {
    {"Default",             0},
    {"LockCenter",          1},
    {"LockCurrentPosition", 2},
};

constexpr EnumItemDef kPlaybackStateItems[] = {
    {"Begin",     0},
    {"Delayed",   1},
    {"Playing",   2},
    {"Paused",    3},
    {"Completed", 4},
    {"Cancelled", 5},
};

// Built from the material list, so the two always agree
struct MaterialItems {
    std::vector<EnumItemDef> list;
    MaterialItems() { for (const MaterialInfo& m : Materials()) list.push_back({m.name, m.value}); }
};
const MaterialItems kMaterialItems;

const std::array<EnumGroupDef, static_cast<size_t>(EnumGroup::Count)> kGroups = {{
    {EnumGroup::EasingStyle,       "EasingStyle",       kEasingStyleItems,       std::size(kEasingStyleItems)},
    {EnumGroup::EasingDirection,   "EasingDirection",   kEasingDirectionItems,   std::size(kEasingDirectionItems)},
    {EnumGroup::KeyCode,           "KeyCode",           kKeyCodeItems,           std::size(kKeyCodeItems)},
    {EnumGroup::UserInputType,     "UserInputType",     kUserInputTypeItems,     std::size(kUserInputTypeItems)},
    {EnumGroup::RaycastFilterType, "RaycastFilterType", kRaycastFilterTypeItems, std::size(kRaycastFilterTypeItems)},
    {EnumGroup::PartType,          "PartType",          kPartTypeItems,          std::size(kPartTypeItems)},
    {EnumGroup::MouseBehavior,     "MouseBehavior",     kMouseBehaviorItems,     std::size(kMouseBehaviorItems)},
    {EnumGroup::PlaybackState,     "PlaybackState",     kPlaybackStateItems,     std::size(kPlaybackStateItems)},
    {EnumGroup::Material,          "Material",          kMaterialItems.list.data(), kMaterialItems.list.size()},
}};

struct LuaEnum {
    EnumGroup group;
};

struct LuaEnumItem {
    EnumGroup group;
    uint16_t  itemIndex;
};

const EnumGroupDef& GetGroupDef(EnumGroup group) {
    const size_t idx = static_cast<size_t>(group);
    return kGroups[idx < kGroups.size() ? idx : 0];
}

void PushEnumGroup(lua_State* L, EnumGroup group) {
    auto* ud = static_cast<LuaEnum*>(lua_newuserdata(L, sizeof(LuaEnum)));
    ud->group = group;
    luaL_getmetatable(L, kMtEnum);
    lua_setmetatable(L, -2);
}

void PushEnumItemByIndex(lua_State* L, EnumGroup group, uint16_t itemIndex) {
    auto* ud = static_cast<LuaEnumItem*>(lua_newuserdata(L, sizeof(LuaEnumItem)));
    ud->group     = group;
    ud->itemIndex = itemIndex;
    luaL_getmetatable(L, kMtEnumItem);
    lua_setmetatable(L, -2);
}

void SetFieldFn(lua_State* L, int idx, const char* name, lua_CFunction fn) {
    const int absIdx = (idx < 0) ? (lua_gettop(L) + idx + 1) : idx;
    lua_pushcfunction(L, fn, name);
    lua_setfield(L, absIdx, name);
}

// --- Enums (root `Enum`) ---

int Enums_GetEnums(lua_State* L) {
    luaL_checkudata(L, 1, kMtEnums);
    lua_createtable(L, static_cast<int>(kGroups.size()), 0);
    for (size_t i = 0; i < kGroups.size(); ++i) {
        PushEnumGroup(L, kGroups[i].group);
        lua_rawseti(L, -2, static_cast<int>(i + 1));
    }
    return 1;
}

int Enums_Index(lua_State* L) {
    luaL_checkudata(L, 1, kMtEnums);
    const char* key = luaL_checkstring(L, 2);
    if (std::strcmp(key, "GetEnums") == 0) {
        lua_pushcfunction(L, Enums_GetEnums, "Enums.GetEnums");
        return 1;
    }
    for (const auto& g : kGroups) {
        if (std::strcmp(key, g.name) == 0) {
            PushEnumGroup(L, g.group);
            return 1;
        }
    }
    luaL_error(L, "'%s' is not a valid Enum", key);
    return 0;
}

int Enums_ToString(lua_State* L) {
    lua_pushliteral(L, "Enums");
    return 1;
}

// --- Enum (`Enum.<Group>`) ---

int Enum_GetEnumItems(lua_State* L) {
    auto* e = static_cast<LuaEnum*>(luaL_checkudata(L, 1, kMtEnum));
    const auto& g = GetGroupDef(e->group);
    lua_createtable(L, static_cast<int>(g.count), 0);
    for (size_t i = 0; i < g.count; ++i) {
        PushEnumItemByIndex(L, g.group, static_cast<uint16_t>(i));
        lua_rawseti(L, -2, static_cast<int>(i + 1));
    }
    return 1;
}

int Enum_Index(lua_State* L) {
    auto* e = static_cast<LuaEnum*>(luaL_checkudata(L, 1, kMtEnum));
    const char* key = luaL_checkstring(L, 2);
    if (std::strcmp(key, "GetEnumItems") == 0) {
        lua_pushcfunction(L, Enum_GetEnumItems, "Enum.GetEnumItems");
        return 1;
    }
    const auto& g = GetGroupDef(e->group);
    for (size_t i = 0; i < g.count; ++i) {
        if (std::strcmp(key, g.items[i].name) == 0) {
            PushEnumItemByIndex(L, g.group, static_cast<uint16_t>(i));
            return 1;
        }
    }
    luaL_error(L, "'%s' is not a valid member of Enum.%s", key, g.name);
    return 0;
}

int Enum_Eq(lua_State* L) {
    auto* a = static_cast<LuaEnum*>(luaL_checkudata(L, 1, kMtEnum));
    auto* b = static_cast<LuaEnum*>(luaL_checkudata(L, 2, kMtEnum));
    lua_pushboolean(L, a->group == b->group ? 1 : 0);
    return 1;
}

int Enum_ToString(lua_State* L) {
    auto* e = static_cast<LuaEnum*>(luaL_checkudata(L, 1, kMtEnum));
    lua_pushstring(L, GetGroupDef(e->group).name);
    return 1;
}

// --- EnumItem (`Enum.<Group>.<Item>`) ---

int EnumItem_Index(lua_State* L) {
    auto* item = static_cast<LuaEnumItem*>(luaL_checkudata(L, 1, kMtEnumItem));
    const char* key = luaL_checkstring(L, 2);
    const auto& g = GetGroupDef(item->group);
    const EnumItemDef& def = g.items[item->itemIndex < g.count ? item->itemIndex : 0];

    if (std::strcmp(key, "Name") == 0)     { lua_pushstring(L, def.name); return 1; }
    if (std::strcmp(key, "Value") == 0)    { lua_pushinteger(L, def.value); return 1; }
    if (std::strcmp(key, "EnumType") == 0) { PushEnumGroup(L, g.group); return 1; }
    luaL_error(L, "'%s' is not a valid member of EnumItem", key);
    return 0;
}

int EnumItem_Eq(lua_State* L) {
    auto* a = static_cast<LuaEnumItem*>(luaL_checkudata(L, 1, kMtEnumItem));
    auto* b = static_cast<LuaEnumItem*>(luaL_checkudata(L, 2, kMtEnumItem));
    if (a->group != b->group) {
        lua_pushboolean(L, 0);
        return 1;
    }
    const auto& g = GetGroupDef(a->group);
    const int va = g.items[a->itemIndex < g.count ? a->itemIndex : 0].value;
    const int vb = g.items[b->itemIndex < g.count ? b->itemIndex : 0].value;
    lua_pushboolean(L, va == vb ? 1 : 0);
    return 1;
}

int EnumItem_ToString(lua_State* L) {
    auto* item = static_cast<LuaEnumItem*>(luaL_checkudata(L, 1, kMtEnumItem));
    const auto& g = GetGroupDef(item->group);
    const EnumItemDef& def = g.items[item->itemIndex < g.count ? item->itemIndex : 0];
    char buf[128];
    std::snprintf(buf, sizeof(buf), "Enum.%s.%s", g.name, def.name);
    lua_pushstring(L, buf);
    return 1;
}

} // namespace

void RegisterEnumRegistry(lua_State* L) {
    luaL_newmetatable(L, kMtEnums);
    lua_pushliteral(L, "Enums"); lua_setfield(L, -2, "__type");
    SetFieldFn(L, -1, "__index",    Enums_Index);
    SetFieldFn(L, -1, "__tostring", Enums_ToString);
    lua_pop(L, 1);

    luaL_newmetatable(L, kMtEnum);
    lua_pushliteral(L, "Enum"); lua_setfield(L, -2, "__type");
    SetFieldFn(L, -1, "__index",    Enum_Index);
    SetFieldFn(L, -1, "__eq",       Enum_Eq);
    SetFieldFn(L, -1, "__tostring", Enum_ToString);
    lua_pop(L, 1);

    luaL_newmetatable(L, kMtEnumItem);
    lua_pushliteral(L, "EnumItem"); lua_setfield(L, -2, "__type");
    SetFieldFn(L, -1, "__index",    EnumItem_Index);
    SetFieldFn(L, -1, "__eq",       EnumItem_Eq);
    SetFieldFn(L, -1, "__tostring", EnumItem_ToString);
    lua_pop(L, 1);

    lua_newuserdata(L, 1);
    luaL_getmetatable(L, kMtEnums);
    lua_setmetatable(L, -2);
    lua_setglobal(L, "Enum");
}

void PushEnumItem(lua_State* L, EnumGroup group, int value) {
    const auto& g = GetGroupDef(group);
    for (size_t i = 0; i < g.count; ++i) {
        if (g.items[i].value == value) {
            PushEnumItemByIndex(L, group, static_cast<uint16_t>(i));
            return;
        }
    }
    PushEnumItemByIndex(L, group, 0);
}

void PushEnumItemByName(lua_State* L, EnumGroup group, std::string_view name, int fallbackValue) {
    const auto& g = GetGroupDef(group);
    for (size_t i = 0; i < g.count; ++i) {
        if (name == g.items[i].name) {
            PushEnumItemByIndex(L, group, static_cast<uint16_t>(i));
            return;
        }
    }
    PushEnumItem(L, group, fallbackValue);
}

bool TryGetAnyEnumItem(lua_State* L, int idx, EnumGroup& outGroup, int& outValue, const char** outName) {
    if (!lua_isuserdata(L, idx) || !lua_getmetatable(L, idx)) return false;
    luaL_getmetatable(L, kMtEnumItem);
    const bool eq = lua_rawequal(L, -1, -2) != 0;
    lua_pop(L, 2);
    if (!eq) return false;

    auto* item = static_cast<LuaEnumItem*>(lua_touserdata(L, idx));
    const auto& g = GetGroupDef(item->group);
    const EnumItemDef& def = g.items[item->itemIndex < g.count ? item->itemIndex : 0];
    outGroup = item->group;
    outValue = def.value;
    if (outName) *outName = def.name;
    return true;
}

bool TryGetEnumItem(lua_State* L, int idx, EnumGroup expectedGroup, int& outValue, const char** outName) {
    EnumGroup grp{};
    int val = 0;
    const char* name = nullptr;
    if (!TryGetAnyEnumItem(L, idx, grp, val, &name) || grp != expectedGroup) return false;
    outValue = val;
    if (outName) *outName = name;
    return true;
}

const char* EnumItemName(EnumGroup group, int value) {
    const auto& g = GetGroupDef(group);
    for (size_t i = 0; i < g.count; ++i) {
        if (g.items[i].value == value) return g.items[i].name;
    }
    return nullptr;
}

} // namespace velvet

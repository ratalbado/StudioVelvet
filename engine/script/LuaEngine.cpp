#include "engine/script/LuaEngine.hpp"
#include "engine/ecs/Materials.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <new>
#include <optional>
#include <sstream>

#include <luacode.h>
#include <lualib.h>
#include <glm/gtc/epsilon.hpp>
#include <glm/gtc/matrix_transform.hpp>

#include "engine/core/Log.hpp"
#include "engine/core/Paths.hpp"
#include "engine/scripting/EnumRegistry.hpp"
#include "engine/terrain/TerrainData.hpp"
#include "engine/vfx/VfxSerializer.hpp"

namespace velvet {

namespace {

constexpr const char* kMtVector3          = "Velvet.Vector3";
constexpr const char* kMtVector2          = "Velvet.Vector2";
constexpr const char* kMtCFrame           = "Velvet.CFrame";
constexpr const char* kMtColor3           = "Velvet.Color3";
constexpr const char* kMtTweenInfo        = "Velvet.TweenInfo";
constexpr const char* kMtTween            = "Velvet.Tween";
constexpr const char* kMtTweenService     = "Velvet.TweenService";
constexpr const char* kMtDebris           = "Velvet.Debris";
constexpr const char* kMtCollectionService = "Velvet.CollectionService";
constexpr const char* kMtRaycastParams    = "Velvet.RaycastParams";
constexpr const char* kMtOverlapParams    = "Velvet.OverlapParams";
constexpr const char* kMtInstance         = "Velvet.Instance";
constexpr const char* kMtRunService       = "Velvet.RunService";
constexpr const char* kMtVfxService       = "Velvet.VfxService";
constexpr const char* kMtDestructionService = "Velvet.DestructionService";
constexpr const char* kMtUserInputService = "Velvet.UserInputService";
constexpr const char* kMtSettings         = "Velvet.Settings";
constexpr const char* kMtCamera           = "Velvet.Camera";
constexpr const char* kMtSignal           = "Velvet.Signal";
constexpr const char* kMtConnection       = "Velvet.Connection";
constexpr const char* kEngineRegKey       = "__VELVET_ENGINE_PTR";

struct LuaVector3 { glm::vec3 v; };
struct LuaVector2 { glm::vec2 v; };
struct LuaCFrame  { glm::mat4 m; };
struct LuaColor3  { glm::vec3 c; };
struct LuaTweenInfo {
    float time;
    int   easingStyle;     // Enum.EasingStyle value
    int   easingDirection; // Enum.EasingDirection value
    int   repeatCount;
    bool  reverses;
    float delayTime;
};
struct LuaInstance   { entt::entity entity; };
struct LuaTween      { uint32_t id; };
struct LuaSpatialParams {
    SpatialFilter filter;
    bool          ignoreWater = false;
};
struct LuaSignal     { SignalKind kind; entt::entity owner; uint32_t keyId; };
struct LuaConnection { int id; };

LuaEngine* GetEngine(lua_State* L) {
    lua_getfield(L, LUA_REGISTRYINDEX, kEngineRegKey);
    auto* engine = static_cast<LuaEngine*>(lua_touserdata(L, -1));
    lua_pop(L, 1);
    return engine;
}

void SetFieldFn(lua_State* L, int tableIdx, const char* name, lua_CFunction fn) {
    const int absIdx = (tableIdx < 0) ? (lua_gettop(L) + tableIdx + 1) : tableIdx;
    lua_pushcfunction(L, fn, name);
    lua_setfield(L, absIdx, name);
}

void SetMtType(lua_State* L, const char* typeName) {
    lua_pushstring(L, typeName);
    lua_setfield(L, -2, "__type");
}

// -----------------------------------------------------------------------------
// Push / Check / TryGet helpers
// -----------------------------------------------------------------------------

void PushVector3(lua_State* L, const glm::vec3& v) {
    auto* ud = static_cast<LuaVector3*>(lua_newuserdata(L, sizeof(LuaVector3)));
    ud->v = v;
    luaL_getmetatable(L, kMtVector3);
    lua_setmetatable(L, -2);
}

bool TryGetVector3(lua_State* L, int idx, glm::vec3& out) {
    if (lua_isvector(L, idx)) {
        const float* v = lua_tovector(L, idx);
        out = glm::vec3(v[0], v[1], v[2]);
        return true;
    }
    if (lua_isuserdata(L, idx) && lua_getmetatable(L, idx)) {
        luaL_getmetatable(L, kMtVector3);
        const bool eq = lua_rawequal(L, -1, -2) != 0;
        lua_pop(L, 2);
        if (eq) { out = static_cast<LuaVector3*>(lua_touserdata(L, idx))->v; return true; }
    }
    return false;
}

glm::vec3 CheckVector3(lua_State* L, int idx) {
    glm::vec3 v;
    if (!TryGetVector3(L, idx, v)) luaL_typeerror(L, idx, "Vector3");
    return v;
}

void PushVector2(lua_State* L, const glm::vec2& v) {
    auto* ud = static_cast<LuaVector2*>(lua_newuserdata(L, sizeof(LuaVector2)));
    ud->v = v;
    luaL_getmetatable(L, kMtVector2);
    lua_setmetatable(L, -2);
}

bool TryGetVector2(lua_State* L, int idx, glm::vec2& out) {
    if (lua_isuserdata(L, idx) && lua_getmetatable(L, idx)) {
        luaL_getmetatable(L, kMtVector2);
        const bool eq = lua_rawequal(L, -1, -2) != 0;
        lua_pop(L, 2);
        if (eq) { out = static_cast<LuaVector2*>(lua_touserdata(L, idx))->v; return true; }
    }
    return false;
}

glm::vec2 CheckVector2(lua_State* L, int idx) {
    glm::vec2 v;
    if (!TryGetVector2(L, idx, v)) luaL_typeerror(L, idx, "Vector2");
    return v;
}

void PushCFrame(lua_State* L, const glm::mat4& m) {
    auto* ud = static_cast<LuaCFrame*>(lua_newuserdata(L, sizeof(LuaCFrame)));
    ud->m = m;
    luaL_getmetatable(L, kMtCFrame);
    lua_setmetatable(L, -2);
}

bool TryGetCFrame(lua_State* L, int idx, glm::mat4& out) {
    if (lua_isuserdata(L, idx) && lua_getmetatable(L, idx)) {
        luaL_getmetatable(L, kMtCFrame);
        const bool eq = lua_rawequal(L, -1, -2) != 0;
        lua_pop(L, 2);
        if (eq) { out = static_cast<LuaCFrame*>(lua_touserdata(L, idx))->m; return true; }
    }
    return false;
}

glm::mat4 CheckCFrame(lua_State* L, int idx) {
    return static_cast<LuaCFrame*>(luaL_checkudata(L, idx, kMtCFrame))->m;
}

void PushColor3(lua_State* L, const glm::vec3& c) {
    auto* ud = static_cast<LuaColor3*>(lua_newuserdata(L, sizeof(LuaColor3)));
    ud->c = c;
    luaL_getmetatable(L, kMtColor3);
    lua_setmetatable(L, -2);
}

bool TryGetColor3(lua_State* L, int idx, glm::vec3& out) {
    if (lua_isuserdata(L, idx) && lua_getmetatable(L, idx)) {
        luaL_getmetatable(L, kMtColor3);
        const bool eq = lua_rawequal(L, -1, -2) != 0;
        lua_pop(L, 2);
        if (eq) { out = static_cast<LuaColor3*>(lua_touserdata(L, idx))->c; return true; }
    }
    return false;
}

glm::vec3 CheckColor3(lua_State* L, int idx) {
    return static_cast<LuaColor3*>(luaL_checkudata(L, idx, kMtColor3))->c;
}

void PushTweenInfo(lua_State* L, const LuaTweenInfo& ti) {
    auto* ud = static_cast<LuaTweenInfo*>(lua_newuserdata(L, sizeof(LuaTweenInfo)));
    *ud = ti;
    luaL_getmetatable(L, kMtTweenInfo);
    lua_setmetatable(L, -2);
}

void PushInstance(lua_State* L, entt::entity entity) {
    if (entity == entt::null) { lua_pushnil(L); return; }
    auto* ud = static_cast<LuaInstance*>(lua_newuserdata(L, sizeof(LuaInstance)));
    ud->entity = entity;
    luaL_getmetatable(L, kMtInstance);
    lua_setmetatable(L, -2);
}

bool TryGetInstance(lua_State* L, int idx, entt::entity& out) {
    if (lua_isuserdata(L, idx) && lua_getmetatable(L, idx)) {
        luaL_getmetatable(L, kMtInstance);
        const bool eq = lua_rawequal(L, -1, -2) != 0;
        lua_pop(L, 2);
        if (eq) { out = static_cast<LuaInstance*>(lua_touserdata(L, idx))->entity; return true; }
    }
    return false;
}

entt::entity CheckInstance(lua_State* L, int idx, bool allowNil = false) {
    if (allowNil && lua_isnoneornil(L, idx)) return entt::null;
    return static_cast<LuaInstance*>(luaL_checkudata(L, idx, kMtInstance))->entity;
}

void PushSignal(lua_State* L, SignalKind kind, entt::entity owner = entt::null, uint32_t keyId = 0) {
    auto* sig = static_cast<LuaSignal*>(lua_newuserdata(L, sizeof(LuaSignal)));
    sig->kind  = kind;
    sig->owner = owner;
    sig->keyId = keyId;
    luaL_getmetatable(L, kMtSignal);
    lua_setmetatable(L, -2);
}

void PushConnection(lua_State* L, int connId) {
    auto* ud = static_cast<LuaConnection*>(lua_newuserdata(L, sizeof(LuaConnection)));
    ud->id = connId;
    luaL_getmetatable(L, kMtConnection);
    lua_setmetatable(L, -2);
}

void PushAttributeValue(lua_State* L, const AttributeValue& val) {
    switch (val.type) {
        case AttributeType::Bool:    lua_pushboolean(L, val.b ? 1 : 0); break;
        case AttributeType::Number:  lua_pushnumber(L, val.n); break;
        case AttributeType::String:  lua_pushlstring(L, val.s.data(), val.s.size()); break;
        case AttributeType::Vector2: PushVector2(L, val.v2); break;
        case AttributeType::Vector3: PushVector3(L, val.v3); break;
        case AttributeType::Color3:  PushColor3(L, val.v3); break;
        case AttributeType::CFrame:  PushCFrame(L, val.cf); break;
    }
}

// -----------------------------------------------------------------------------
// Math helpers
// -----------------------------------------------------------------------------

glm::mat4 Mat4FromEulerXYZ(float rx, float ry, float rz) {
    const glm::mat4 mx = glm::rotate(glm::mat4(1.0f), rx, glm::vec3(1.0f, 0.0f, 0.0f));
    const glm::mat4 my = glm::rotate(glm::mat4(1.0f), ry, glm::vec3(0.0f, 1.0f, 0.0f));
    const glm::mat4 mz = glm::rotate(glm::mat4(1.0f), rz, glm::vec3(0.0f, 0.0f, 1.0f));
    return mx * my * mz;
}

glm::mat4 Mat4FromEulerYXZ(float rx, float ry, float rz) {
    const glm::mat4 my = glm::rotate(glm::mat4(1.0f), ry, glm::vec3(0.0f, 1.0f, 0.0f));
    const glm::mat4 mx = glm::rotate(glm::mat4(1.0f), rx, glm::vec3(1.0f, 0.0f, 0.0f));
    const glm::mat4 mz = glm::rotate(glm::mat4(1.0f), rz, glm::vec3(0.0f, 0.0f, 1.0f));
    return my * mx * mz;
}

glm::vec3 EulerXYZFromMat3(const glm::mat3& r) {
    const float sy = std::clamp(r[2][0], -1.0f, 1.0f);
    const float ry = std::asin(sy);
    float rx = 0.0f, rz = 0.0f;
    if (std::abs(sy) < 0.99999f) {
        rx = std::atan2(-r[2][1], r[2][2]);
        rz = std::atan2(-r[1][0], r[0][0]);
    } else {
        rx = std::atan2(r[1][2], r[1][1]);
    }
    return glm::vec3(rx, ry, rz);
}

glm::vec3 EulerYXZFromMat3(const glm::mat3& r) {
    const float sx = std::clamp(-r[2][1], -1.0f, 1.0f);
    const float rx = std::asin(sx);
    float ry = 0.0f, rz = 0.0f;
    if (std::abs(sx) < 0.99999f) {
        ry = std::atan2(r[2][0], r[2][2]);
        rz = std::atan2(r[0][1], r[1][1]);
    } else {
        ry = std::atan2(-r[0][2], r[0][0]);
    }
    return glm::vec3(rx, ry, rz);
}

glm::mat4 BuildLookAtCFrame(const glm::vec3& pos, const glm::vec3& target, glm::vec3 up) {
    const glm::vec3 dir = target - pos;
    if (glm::length(dir) < 1e-6f) {
        return glm::translate(glm::mat4(1.0f), pos);
    }
    const glm::vec3 fwd = glm::normalize(dir);
    if (glm::length(up) < 1e-6f) up = glm::vec3(0.0f, 1.0f, 0.0f);
    else up = glm::normalize(up);

    if (std::abs(glm::dot(fwd, up)) > 0.9999f) {
        up = (fwd.y > 0.0f) ? glm::vec3(0.0f, 0.0f, 1.0f) : glm::vec3(0.0f, 0.0f, -1.0f);
    }
    const glm::vec3 right  = glm::normalize(glm::cross(fwd, up));
    const glm::vec3 realUp = glm::cross(right, fwd);
    glm::mat4 m(1.0f);
    m[0] = glm::vec4(right, 0.0f);
    m[1] = glm::vec4(realUp, 0.0f);
    m[2] = glm::vec4(-fwd, 0.0f);
    m[3] = glm::vec4(pos, 1.0f);
    return m;
}

bool Mat4ApproxEqual(const glm::mat4& a, const glm::mat4& b, float eps) {
    for (int col = 0; col < 4; ++col) {
        if (!glm::all(glm::epsilonEqual(a[col], b[col], eps))) return false;
    }
    return true;
}

std::string FormatLuaArgs(lua_State* L) {
    const int n = lua_gettop(L);
    std::ostringstream oss;
    for (int i = 1; i <= n; ++i) {
        if (i > 1) oss << '\t';
        size_t len = 0;
        const char* s = luaL_tolstring(L, i, &len);
        if (s) oss.write(s, static_cast<std::streamsize>(len));
        lua_pop(L, 1);
    }
    return oss.str();
}

// -----------------------------------------------------------------------------
// Global functions: print, warn, tick, require, fs
// -----------------------------------------------------------------------------

int LuaPrint(lua_State* L) { Logger::Info(FormatLuaArgs(L)); return 0; }
int LuaWarn(lua_State* L)  { Logger::Warn(FormatLuaArgs(L)); return 0; }
int LuaTick(lua_State* L)  {
    LuaEngine* e = GetEngine(L);
    lua_pushnumber(L, e ? e->UnixTimestampSeconds() : 0.0);
    return 1;
}

int FinishRequire(lua_State* L, int status) {
    LuaEngine* eng = GetEngine(L);
    uint64_t uuid = 0;
    size_t len = 0;
    const char* rawUuid = lua_tolstring(L, 2, &len);
    if (rawUuid && len == sizeof(uint64_t)) {
        std::memcpy(&uuid, rawUuid, sizeof(uint64_t));
    }
    if (eng && uuid != 0) {
        eng->SetModuleLoading(uuid, nullptr);
    }

    if (status != LUA_OK) {
        lua_error(L); // Propagate error object on top of stack
    }

    const int nres = lua_gettop(L) - 2; // Slot 1 = ModuleScript Instance, Slot 2 = raw UUID bytes
    if (nres != 1) {
        luaL_error(L, "Module code did not return exactly one value");
    }

    if (eng && uuid != 0) {
        const int ref = lua_ref(L, -1);
        eng->SetCachedModuleRef(uuid, ref);
    }
    return 1;
}

int Lua_RequireCont(lua_State* L, int status) {
    return FinishRequire(L, status);
}

int Lua_Require(lua_State* L) {
    LuaEngine* eng = GetEngine(L);
    World* world = eng ? eng->GetWorld() : nullptr;
    if (!eng || !world) luaL_error(L, "LuaEngine unavailable");

    entt::entity modEntity = entt::null;
    if (!TryGetInstance(L, 1, modEntity) || !world->IsValid(modEntity)) {
        luaL_error(L, "Attempted to call require with invalid argument(s). Expected ModuleScript.");
    }

    const auto& inst = world->Registry().get<InstanceComponent>(modEntity);
    if (inst.classType != ClassType::ModuleScript || !world->Registry().all_of<ScriptComponent>(modEntity)) {
        luaL_error(L, "Attempted to call require with invalid argument(s). Expected ModuleScript, got %s.",
                   ClassTypeToString(inst.classType));
    }

    const uint64_t uuid = world->GetUuid(modEntity);

    // Return cached value if already evaluated this Play session
    const int cachedRef = eng->GetCachedModuleRef(uuid);
    if (cachedRef != LUA_NOREF) {
        lua_getref(L, cachedRef);
        return 1;
    }

    if (eng->IsModuleLoading(uuid)) {
        luaL_error(L, "Requested module '%s' was required recursively", inst.name.c_str());
    }

    std::string source, readErr;
    if (!eng->ReadScriptSource(modEntity, source, readErr)) {
        luaL_error(L, "Failed to load ModuleScript '%s': %s", inst.name.c_str(), readErr.c_str());
    }

    lua_CompileOptions opts{};
    opts.optimizationLevel = 1;
    opts.debugLevel = 1;
    size_t sz = 0;
    char* bc = luau_compile(source.data(), source.size(), &opts, &sz);
    if (!bc) {
        luaL_error(L, "Failed to compile ModuleScript '%s'", inst.name.c_str());
    }

    // Keep exact stack layout: [1: modInstance, 2: uuidBytes, 3: chunkFn]
    lua_settop(L, 1);
    lua_pushlstring(L, reinterpret_cast<const char*>(&uuid), sizeof(uint64_t));

    const int loadStatus = luau_load(L, ("=" + world->GetFullName(modEntity)).c_str(), bc, sz, 0);
    std::free(bc);
    if (loadStatus != 0) {
        const char* err = lua_tostring(L, -1);
        luaL_error(L, "ModuleScript '%s' syntax error: %s", inst.name.c_str(), err ? err : "unknown error");
    }

    eng->AttachScriptEnvironment(L, -1, modEntity);
    eng->SetModuleLoading(uuid, L);

    // Yieldable protected call: supports yielding inside ModuleScripts AND synchronous completion via Lua_RequireCont.
    return lua_pcallyieldable(L, 0, LUA_MULTRET, 0);
}

// Scripts can come from a teammate or a downloaded project, so `fs` only reaches files inside the
// project folder (the game's own folder once exported).
int LuaFsReadFile(lua_State* L) {
    std::string data;
    const auto path = ResolveInside(std::filesystem::current_path(), luaL_checkstring(L, 1));
    if (!path || !ReadFile(*path, data)) {
        lua_pushnil(L);
        lua_pushstring(L, path ? "Failed to open file" : "Only files inside the project folder can be read");
        return 2;
    }
    lua_pushlstring(L, data.data(), data.size());
    return 1;
}

int LuaFsWriteFile(lua_State* L) {
    size_t len = 0; const char* data = luaL_checklstring(L, 2, &len);
    const auto path = ResolveInside(std::filesystem::current_path(), luaL_checkstring(L, 1));
    lua_pushboolean(L, path && WriteFileAtomic(*path, std::string(data, len)) ? 1 : 0);
    return 1;
}

// -----------------------------------------------------------------------------
// Vector3
// -----------------------------------------------------------------------------

int Vec3_New(lua_State* L) {
    PushVector3(L, {static_cast<float>(luaL_optnumber(L, 1, 0.0)),
                    static_cast<float>(luaL_optnumber(L, 2, 0.0)),
                    static_cast<float>(luaL_optnumber(L, 3, 0.0))});
    return 1;
}
int Vec3_Dot(lua_State* L)   { lua_pushnumber(L, glm::dot(CheckVector3(L, 1), CheckVector3(L, 2))); return 1; }
int Vec3_Cross(lua_State* L) { PushVector3(L, glm::cross(CheckVector3(L, 1), CheckVector3(L, 2))); return 1; }
int Vec3_Lerp(lua_State* L)  { PushVector3(L, glm::mix(CheckVector3(L, 1), CheckVector3(L, 2), static_cast<float>(luaL_checknumber(L, 3)))); return 1; }
int Vec3_FuzzyEq(lua_State* L) {
    const glm::vec3 a = CheckVector3(L, 1), b = CheckVector3(L, 2);
    const float eps = static_cast<float>(luaL_optnumber(L, 3, 1e-5));
    const glm::vec3 diff = glm::abs(a - b);
    const glm::vec3 scale = glm::max(glm::vec3(1.0f), glm::max(glm::abs(a), glm::abs(b)));
    lua_pushboolean(L, (diff.x <= eps * scale.x && diff.y <= eps * scale.y && diff.z <= eps * scale.z) ? 1 : 0);
    return 1;
}
int Vec3_Abs(lua_State* L)   { PushVector3(L, glm::abs(CheckVector3(L, 1))); return 1; }
int Vec3_Floor(lua_State* L) { PushVector3(L, glm::floor(CheckVector3(L, 1))); return 1; }
int Vec3_Ceil(lua_State* L)  { PushVector3(L, glm::ceil(CheckVector3(L, 1))); return 1; }
int Vec3_Sign(lua_State* L)  { PushVector3(L, glm::sign(CheckVector3(L, 1))); return 1; }
int Vec3_Min(lua_State* L) {
    glm::vec3 r = CheckVector3(L, 1);
    const int n = lua_gettop(L);
    for (int i = 2; i <= n; ++i) r = glm::min(r, CheckVector3(L, i));
    PushVector3(L, r);
    return 1;
}
int Vec3_Max(lua_State* L) {
    glm::vec3 r = CheckVector3(L, 1);
    const int n = lua_gettop(L);
    for (int i = 2; i <= n; ++i) r = glm::max(r, CheckVector3(L, i));
    PushVector3(L, r);
    return 1;
}
int Vec3_Angle(lua_State* L) {
    const glm::vec3 a = CheckVector3(L, 1), b = CheckVector3(L, 2);
    const float la = glm::length(a), lb = glm::length(b);
    if (la < 1e-6f || lb < 1e-6f) { lua_pushnumber(L, 0.0); return 1; }
    const glm::vec3 na = a / la, nb = b / lb;
    float ang = std::acos(std::clamp(glm::dot(na, nb), -1.0f, 1.0f));
    if (!lua_isnoneornil(L, 3)) {
        const glm::vec3 axis = CheckVector3(L, 3);
        if (glm::dot(glm::cross(na, nb), axis) < 0.0f) ang = -ang;
    }
    lua_pushnumber(L, ang);
    return 1;
}
int Vec3_Index(lua_State* L) {
    const glm::vec3 v = CheckVector3(L, 1);
    const char* key = luaL_checkstring(L, 2);
    if (std::strcmp(key, "X") == 0 || std::strcmp(key, "x") == 0) { lua_pushnumber(L, v.x); return 1; }
    if (std::strcmp(key, "Y") == 0 || std::strcmp(key, "y") == 0) { lua_pushnumber(L, v.y); return 1; }
    if (std::strcmp(key, "Z") == 0 || std::strcmp(key, "z") == 0) { lua_pushnumber(L, v.z); return 1; }
    if (std::strcmp(key, "Magnitude") == 0) { lua_pushnumber(L, glm::length(v)); return 1; }
    if (std::strcmp(key, "Unit") == 0) { const float l = glm::length(v); PushVector3(L, l > 1e-6f ? v / l : glm::vec3(0.0f)); return 1; }
    if (std::strcmp(key, "Dot") == 0)     { lua_pushcfunction(L, Vec3_Dot, "Vector3.Dot"); return 1; }
    if (std::strcmp(key, "Cross") == 0)   { lua_pushcfunction(L, Vec3_Cross, "Vector3.Cross"); return 1; }
    if (std::strcmp(key, "Lerp") == 0)    { lua_pushcfunction(L, Vec3_Lerp, "Vector3.Lerp"); return 1; }
    if (std::strcmp(key, "FuzzyEq") == 0) { lua_pushcfunction(L, Vec3_FuzzyEq, "Vector3.FuzzyEq"); return 1; }
    if (std::strcmp(key, "Abs") == 0)     { lua_pushcfunction(L, Vec3_Abs, "Vector3.Abs"); return 1; }
    if (std::strcmp(key, "Floor") == 0)   { lua_pushcfunction(L, Vec3_Floor, "Vector3.Floor"); return 1; }
    if (std::strcmp(key, "Ceil") == 0)    { lua_pushcfunction(L, Vec3_Ceil, "Vector3.Ceil"); return 1; }
    if (std::strcmp(key, "Sign") == 0)    { lua_pushcfunction(L, Vec3_Sign, "Vector3.Sign"); return 1; }
    if (std::strcmp(key, "Min") == 0)     { lua_pushcfunction(L, Vec3_Min, "Vector3.Min"); return 1; }
    if (std::strcmp(key, "Max") == 0)     { lua_pushcfunction(L, Vec3_Max, "Vector3.Max"); return 1; }
    if (std::strcmp(key, "Angle") == 0)   { lua_pushcfunction(L, Vec3_Angle, "Vector3.Angle"); return 1; }
    lua_pushnil(L); return 1;
}
int Vec3_Add(lua_State* L) { PushVector3(L, CheckVector3(L, 1) + CheckVector3(L, 2)); return 1; }
int Vec3_Sub(lua_State* L) { PushVector3(L, CheckVector3(L, 1) - CheckVector3(L, 2)); return 1; }
int Vec3_Unm(lua_State* L) { PushVector3(L, -CheckVector3(L, 1)); return 1; }
int Vec3_Mul(lua_State* L) {
    if (lua_isnumber(L, 1)) PushVector3(L, static_cast<float>(lua_tonumber(L, 1)) * CheckVector3(L, 2));
    else if (lua_isnumber(L, 2)) PushVector3(L, CheckVector3(L, 1) * static_cast<float>(lua_tonumber(L, 2)));
    else PushVector3(L, CheckVector3(L, 1) * CheckVector3(L, 2));
    return 1;
}
int Vec3_Div(lua_State* L) {
    if (lua_isnumber(L, 1)) {
        const float s = static_cast<float>(lua_tonumber(L, 1));
        const glm::vec3 b = CheckVector3(L, 2);
        PushVector3(L, glm::vec3(s / b.x, s / b.y, s / b.z));
    } else if (lua_isnumber(L, 2)) {
        PushVector3(L, CheckVector3(L, 1) / static_cast<float>(lua_tonumber(L, 2)));
    } else {
        PushVector3(L, CheckVector3(L, 1) / CheckVector3(L, 2));
    }
    return 1;
}
int Vec3_Idiv(lua_State* L) {
    if (lua_isnumber(L, 2)) {
        PushVector3(L, glm::floor(CheckVector3(L, 1) / static_cast<float>(lua_tonumber(L, 2))));
    } else {
        PushVector3(L, glm::floor(CheckVector3(L, 1) / CheckVector3(L, 2)));
    }
    return 1;
}
int Vec3_Eq(lua_State* L) { lua_pushboolean(L, glm::all(glm::epsilonEqual(CheckVector3(L, 1), CheckVector3(L, 2), 1e-5f)) ? 1 : 0); return 1; }
int Vec3_ToString(lua_State* L) {
    const glm::vec3 v = CheckVector3(L, 1);
    char buf[96]; std::snprintf(buf, sizeof(buf), "%g, %g, %g", v.x, v.y, v.z);
    lua_pushstring(L, buf); return 1;
}

// -----------------------------------------------------------------------------
// Vector2
// -----------------------------------------------------------------------------

int Vec2_New(lua_State* L) {
    PushVector2(L, {static_cast<float>(luaL_optnumber(L, 1, 0.0)),
                    static_cast<float>(luaL_optnumber(L, 2, 0.0))});
    return 1;
}
int Vec2_Dot(lua_State* L) { lua_pushnumber(L, glm::dot(CheckVector2(L, 1), CheckVector2(L, 2))); return 1; }
int Vec2_Cross(lua_State* L) {
    const glm::vec2 a = CheckVector2(L, 1), b = CheckVector2(L, 2);
    lua_pushnumber(L, static_cast<double>(a.x * b.y - a.y * b.x));
    return 1;
}
int Vec2_Lerp(lua_State* L) {
    PushVector2(L, glm::mix(CheckVector2(L, 1), CheckVector2(L, 2), static_cast<float>(luaL_checknumber(L, 3))));
    return 1;
}
int Vec2_FuzzyEq(lua_State* L) {
    const glm::vec2 a = CheckVector2(L, 1), b = CheckVector2(L, 2);
    const float eps = static_cast<float>(luaL_optnumber(L, 3, 1e-5));
    const glm::vec2 diff = glm::abs(a - b);
    const glm::vec2 scale = glm::max(glm::vec2(1.0f), glm::max(glm::abs(a), glm::abs(b)));
    lua_pushboolean(L, (diff.x <= eps * scale.x && diff.y <= eps * scale.y) ? 1 : 0);
    return 1;
}
int Vec2_Abs(lua_State* L)   { PushVector2(L, glm::abs(CheckVector2(L, 1))); return 1; }
int Vec2_Floor(lua_State* L) { PushVector2(L, glm::floor(CheckVector2(L, 1))); return 1; }
int Vec2_Ceil(lua_State* L)  { PushVector2(L, glm::ceil(CheckVector2(L, 1))); return 1; }
int Vec2_Sign(lua_State* L)  { PushVector2(L, glm::sign(CheckVector2(L, 1))); return 1; }
int Vec2_Min(lua_State* L) {
    glm::vec2 r = CheckVector2(L, 1);
    const int n = lua_gettop(L);
    for (int i = 2; i <= n; ++i) r = glm::min(r, CheckVector2(L, i));
    PushVector2(L, r);
    return 1;
}
int Vec2_Max(lua_State* L) {
    glm::vec2 r = CheckVector2(L, 1);
    const int n = lua_gettop(L);
    for (int i = 2; i <= n; ++i) r = glm::max(r, CheckVector2(L, i));
    PushVector2(L, r);
    return 1;
}
int Vec2_Angle(lua_State* L) {
    const glm::vec2 a = CheckVector2(L, 1), b = CheckVector2(L, 2);
    const float la = glm::length(a), lb = glm::length(b);
    if (la < 1e-6f || lb < 1e-6f) { lua_pushnumber(L, 0.0); return 1; }
    const float cross = a.x * b.y - a.y * b.x;
    const float dot   = a.x * b.x + a.y * b.y;
    lua_pushnumber(L, std::atan2(cross, dot));
    return 1;
}
int Vec2_Index(lua_State* L) {
    const glm::vec2 v = CheckVector2(L, 1);
    const char* key = luaL_checkstring(L, 2);
    if (std::strcmp(key, "X") == 0 || std::strcmp(key, "x") == 0) { lua_pushnumber(L, v.x); return 1; }
    if (std::strcmp(key, "Y") == 0 || std::strcmp(key, "y") == 0) { lua_pushnumber(L, v.y); return 1; }
    if (std::strcmp(key, "Magnitude") == 0) { lua_pushnumber(L, glm::length(v)); return 1; }
    if (std::strcmp(key, "Unit") == 0) { const float l = glm::length(v); PushVector2(L, l > 1e-6f ? v / l : glm::vec2(0.0f)); return 1; }
    if (std::strcmp(key, "Dot") == 0)     { lua_pushcfunction(L, Vec2_Dot, "Vector2.Dot"); return 1; }
    if (std::strcmp(key, "Cross") == 0)   { lua_pushcfunction(L, Vec2_Cross, "Vector2.Cross"); return 1; }
    if (std::strcmp(key, "Lerp") == 0)    { lua_pushcfunction(L, Vec2_Lerp, "Vector2.Lerp"); return 1; }
    if (std::strcmp(key, "FuzzyEq") == 0) { lua_pushcfunction(L, Vec2_FuzzyEq, "Vector2.FuzzyEq"); return 1; }
    if (std::strcmp(key, "Abs") == 0)     { lua_pushcfunction(L, Vec2_Abs, "Vector2.Abs"); return 1; }
    if (std::strcmp(key, "Floor") == 0)   { lua_pushcfunction(L, Vec2_Floor, "Vector2.Floor"); return 1; }
    if (std::strcmp(key, "Ceil") == 0)    { lua_pushcfunction(L, Vec2_Ceil, "Vector2.Ceil"); return 1; }
    if (std::strcmp(key, "Sign") == 0)    { lua_pushcfunction(L, Vec2_Sign, "Vector2.Sign"); return 1; }
    if (std::strcmp(key, "Min") == 0)     { lua_pushcfunction(L, Vec2_Min, "Vector2.Min"); return 1; }
    if (std::strcmp(key, "Max") == 0)     { lua_pushcfunction(L, Vec2_Max, "Vector2.Max"); return 1; }
    if (std::strcmp(key, "Angle") == 0)   { lua_pushcfunction(L, Vec2_Angle, "Vector2.Angle"); return 1; }
    lua_pushnil(L); return 1;
}
int Vec2_Add(lua_State* L) { PushVector2(L, CheckVector2(L, 1) + CheckVector2(L, 2)); return 1; }
int Vec2_Sub(lua_State* L) { PushVector2(L, CheckVector2(L, 1) - CheckVector2(L, 2)); return 1; }
int Vec2_Unm(lua_State* L) { PushVector2(L, -CheckVector2(L, 1)); return 1; }
int Vec2_Mul(lua_State* L) {
    if (lua_isnumber(L, 1)) PushVector2(L, static_cast<float>(lua_tonumber(L, 1)) * CheckVector2(L, 2));
    else if (lua_isnumber(L, 2)) PushVector2(L, CheckVector2(L, 1) * static_cast<float>(lua_tonumber(L, 2)));
    else PushVector2(L, CheckVector2(L, 1) * CheckVector2(L, 2));
    return 1;
}
int Vec2_Div(lua_State* L) {
    if (lua_isnumber(L, 1)) {
        const float s = static_cast<float>(lua_tonumber(L, 1));
        const glm::vec2 b = CheckVector2(L, 2);
        PushVector2(L, glm::vec2(s / b.x, s / b.y));
    } else if (lua_isnumber(L, 2)) {
        PushVector2(L, CheckVector2(L, 1) / static_cast<float>(lua_tonumber(L, 2)));
    } else {
        PushVector2(L, CheckVector2(L, 1) / CheckVector2(L, 2));
    }
    return 1;
}
int Vec2_Idiv(lua_State* L) {
    if (lua_isnumber(L, 2)) PushVector2(L, glm::floor(CheckVector2(L, 1) / static_cast<float>(lua_tonumber(L, 2))));
    else PushVector2(L, glm::floor(CheckVector2(L, 1) / CheckVector2(L, 2)));
    return 1;
}
int Vec2_Eq(lua_State* L) { lua_pushboolean(L, glm::all(glm::epsilonEqual(CheckVector2(L, 1), CheckVector2(L, 2), 1e-5f)) ? 1 : 0); return 1; }
int Vec2_ToString(lua_State* L) {
    const glm::vec2 v = CheckVector2(L, 1);
    char buf[64]; std::snprintf(buf, sizeof(buf), "%g, %g", v.x, v.y);
    lua_pushstring(L, buf); return 1;
}

// -----------------------------------------------------------------------------
// CFrame
// -----------------------------------------------------------------------------

int CFrame_New(lua_State* L) {
    const int n = lua_gettop(L);
    if (n == 0) { PushCFrame(L, glm::mat4(1.0f)); return 1; }

    glm::vec3 pos;
    if (TryGetVector3(L, 1, pos)) {
        if (n >= 2) {
            PushCFrame(L, BuildLookAtCFrame(pos, CheckVector3(L, 2), glm::vec3(0.0f, 1.0f, 0.0f)));
            return 1;
        }
        PushCFrame(L, glm::translate(glm::mat4(1.0f), pos));
        return 1;
    }

    if (n == 3) {
        PushCFrame(L, glm::translate(glm::mat4(1.0f), {
            static_cast<float>(luaL_checknumber(L, 1)),
            static_cast<float>(luaL_checknumber(L, 2)),
            static_cast<float>(luaL_checknumber(L, 3))
        }));
        return 1;
    }

    if (n == 7) {
        const glm::vec3 p(
            static_cast<float>(luaL_checknumber(L, 1)),
            static_cast<float>(luaL_checknumber(L, 2)),
            static_cast<float>(luaL_checknumber(L, 3)));
        const float qx = static_cast<float>(luaL_checknumber(L, 4));
        const float qy = static_cast<float>(luaL_checknumber(L, 5));
        const float qz = static_cast<float>(luaL_checknumber(L, 6));
        const float qw = static_cast<float>(luaL_checknumber(L, 7));
        glm::quat q(qw, qx, qy, qz);
        if (glm::dot(q, q) > 1e-8f) q = glm::normalize(q);
        else q = glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
        PushCFrame(L, glm::translate(glm::mat4(1.0f), p) * glm::mat4_cast(q));
        return 1;
    }

    if (n == 12) {
        const float x   = static_cast<float>(luaL_checknumber(L, 1));
        const float y   = static_cast<float>(luaL_checknumber(L, 2));
        const float z   = static_cast<float>(luaL_checknumber(L, 3));
        const float r00 = static_cast<float>(luaL_checknumber(L, 4));
        const float r01 = static_cast<float>(luaL_checknumber(L, 5));
        const float r02 = static_cast<float>(luaL_checknumber(L, 6));
        const float r10 = static_cast<float>(luaL_checknumber(L, 7));
        const float r11 = static_cast<float>(luaL_checknumber(L, 8));
        const float r12 = static_cast<float>(luaL_checknumber(L, 9));
        const float r20 = static_cast<float>(luaL_checknumber(L, 10));
        const float r21 = static_cast<float>(luaL_checknumber(L, 11));
        const float r22 = static_cast<float>(luaL_checknumber(L, 12));
        glm::mat4 m(1.0f);
        m[0] = glm::vec4(r00, r10, r20, 0.0f);
        m[1] = glm::vec4(r01, r11, r21, 0.0f);
        m[2] = glm::vec4(r02, r12, r22, 0.0f);
        m[3] = glm::vec4(x, y, z, 1.0f);
        PushCFrame(L, m);
        return 1;
    }

    luaL_error(L, "Invalid number of arguments (%d) to CFrame.new", n);
    return 0;
}

int CFrame_Angles(lua_State* L) {
    PushCFrame(L, Mat4FromEulerXYZ(static_cast<float>(luaL_checknumber(L, 1)),
                                   static_cast<float>(luaL_checknumber(L, 2)),
                                   static_cast<float>(luaL_checknumber(L, 3))));
    return 1;
}

int CFrame_FromEulerAnglesYXZ(lua_State* L) {
    PushCFrame(L, Mat4FromEulerYXZ(static_cast<float>(luaL_checknumber(L, 1)),
                                   static_cast<float>(luaL_checknumber(L, 2)),
                                   static_cast<float>(luaL_checknumber(L, 3))));
    return 1;
}

int CFrame_FromAxisAngle(lua_State* L) {
    const glm::vec3 axis = CheckVector3(L, 1);
    const float angle = static_cast<float>(luaL_checknumber(L, 2));
    if (glm::length(axis) < 1e-6f) { PushCFrame(L, glm::mat4(1.0f)); return 1; }
    PushCFrame(L, glm::rotate(glm::mat4(1.0f), angle, glm::normalize(axis)));
    return 1;
}

int CFrame_FromMatrix(lua_State* L) {
    const glm::vec3 pos = CheckVector3(L, 1);
    const glm::vec3 vx  = CheckVector3(L, 2);
    const glm::vec3 vy  = CheckVector3(L, 3);
    const glm::vec3 vz  = !lua_isnoneornil(L, 4) ? CheckVector3(L, 4) : glm::cross(vx, vy);
    glm::mat4 m(1.0f);
    m[0] = glm::vec4(vx, 0.0f);
    m[1] = glm::vec4(vy, 0.0f);
    m[2] = glm::vec4(vz, 0.0f);
    m[3] = glm::vec4(pos, 1.0f);
    PushCFrame(L, m);
    return 1;
}

int CFrame_LookAt(lua_State* L) {
    const glm::vec3 pos    = CheckVector3(L, 1);
    const glm::vec3 target = CheckVector3(L, 2);
    const glm::vec3 up     = !lua_isnoneornil(L, 3) ? CheckVector3(L, 3) : glm::vec3(0.0f, 1.0f, 0.0f);
    PushCFrame(L, BuildLookAtCFrame(pos, target, up));
    return 1;
}

int CFrame_Inverse(lua_State* L) { PushCFrame(L, glm::inverse(CheckCFrame(L, 1))); return 1; }

int CFrame_Lerp(lua_State* L) {
    const glm::mat4 a = CheckCFrame(L, 1), b = CheckCFrame(L, 2);
    const float al = static_cast<float>(luaL_checknumber(L, 3));
    const glm::quat qa = glm::normalize(glm::quat_cast(glm::mat3(a)));
    const glm::quat qb = glm::normalize(glm::quat_cast(glm::mat3(b)));
    PushCFrame(L, glm::translate(glm::mat4(1.0f), glm::mix(glm::vec3(a[3]), glm::vec3(b[3]), al)) *
                  glm::mat4_cast(glm::slerp(qa, qb, al)));
    return 1;
}

int CFrame_ToWorldSpace(lua_State* L) {
    const glm::mat4 self = CheckCFrame(L, 1);
    const int n = lua_gettop(L);
    if (n < 2) { PushCFrame(L, self); return 1; }
    for (int i = 2; i <= n; ++i) PushCFrame(L, self * CheckCFrame(L, i));
    return n - 1;
}

int CFrame_ToObjectSpace(lua_State* L) {
    const glm::mat4 invSelf = glm::inverse(CheckCFrame(L, 1));
    const int n = lua_gettop(L);
    if (n < 2) { PushCFrame(L, invSelf); return 1; }
    for (int i = 2; i <= n; ++i) PushCFrame(L, invSelf * CheckCFrame(L, i));
    return n - 1;
}

int CFrame_PointToWorldSpace(lua_State* L) {
    const glm::mat4 self = CheckCFrame(L, 1);
    const int n = lua_gettop(L);
    for (int i = 2; i <= n; ++i) PushVector3(L, glm::vec3(self * glm::vec4(CheckVector3(L, i), 1.0f)));
    return std::max(0, n - 1);
}

int CFrame_PointToObjectSpace(lua_State* L) {
    const glm::mat4 invSelf = glm::inverse(CheckCFrame(L, 1));
    const int n = lua_gettop(L);
    for (int i = 2; i <= n; ++i) PushVector3(L, glm::vec3(invSelf * glm::vec4(CheckVector3(L, i), 1.0f)));
    return std::max(0, n - 1);
}

int CFrame_VectorToWorldSpace(lua_State* L) {
    const glm::mat3 rot = glm::mat3(CheckCFrame(L, 1));
    const int n = lua_gettop(L);
    for (int i = 2; i <= n; ++i) PushVector3(L, rot * CheckVector3(L, i));
    return std::max(0, n - 1);
}

int CFrame_VectorToObjectSpace(lua_State* L) {
    const glm::mat3 invRot = glm::inverse(glm::mat3(CheckCFrame(L, 1)));
    const int n = lua_gettop(L);
    for (int i = 2; i <= n; ++i) PushVector3(L, invRot * CheckVector3(L, i));
    return std::max(0, n - 1);
}

int CFrame_GetComponents(lua_State* L) {
    const glm::mat4 m = CheckCFrame(L, 1);
    lua_pushnumber(L, m[3][0]); lua_pushnumber(L, m[3][1]); lua_pushnumber(L, m[3][2]);
    lua_pushnumber(L, m[0][0]); lua_pushnumber(L, m[1][0]); lua_pushnumber(L, m[2][0]);
    lua_pushnumber(L, m[0][1]); lua_pushnumber(L, m[1][1]); lua_pushnumber(L, m[2][1]);
    lua_pushnumber(L, m[0][2]); lua_pushnumber(L, m[1][2]); lua_pushnumber(L, m[2][2]);
    return 12;
}

int CFrame_ToEulerAnglesXYZ(lua_State* L) {
    const glm::vec3 e = EulerXYZFromMat3(glm::mat3(CheckCFrame(L, 1)));
    lua_pushnumber(L, e.x); lua_pushnumber(L, e.y); lua_pushnumber(L, e.z);
    return 3;
}

int CFrame_ToEulerAnglesYXZ(lua_State* L) {
    const glm::vec3 e = EulerYXZFromMat3(glm::mat3(CheckCFrame(L, 1)));
    lua_pushnumber(L, e.x); lua_pushnumber(L, e.y); lua_pushnumber(L, e.z);
    return 3;
}

int CFrame_FuzzyEq(lua_State* L) {
    const glm::mat4 a = CheckCFrame(L, 1), b = CheckCFrame(L, 2);
    const float eps = static_cast<float>(luaL_optnumber(L, 3, 1e-5));
    lua_pushboolean(L, Mat4ApproxEqual(a, b, eps) ? 1 : 0);
    return 1;
}

int CFrame_Index(lua_State* L) {
    const glm::mat4 m = CheckCFrame(L, 1);
    const char* key = luaL_checkstring(L, 2);
    if (std::strcmp(key, "Position") == 0 || std::strcmp(key, "p") == 0) { PushVector3(L, glm::vec3(m[3])); return 1; }
    if (std::strcmp(key, "X") == 0) { lua_pushnumber(L, m[3].x); return 1; }
    if (std::strcmp(key, "Y") == 0) { lua_pushnumber(L, m[3].y); return 1; }
    if (std::strcmp(key, "Z") == 0) { lua_pushnumber(L, m[3].z); return 1; }
    if (std::strcmp(key, "RightVector") == 0 || std::strcmp(key, "XVector") == 0) { PushVector3(L, glm::vec3(m[0])); return 1; }
    if (std::strcmp(key, "UpVector") == 0    || std::strcmp(key, "YVector") == 0) { PushVector3(L, glm::vec3(m[1])); return 1; }
    if (std::strcmp(key, "LookVector") == 0) { PushVector3(L, -glm::vec3(m[2])); return 1; }
    if (std::strcmp(key, "ZVector") == 0)    { PushVector3(L, glm::vec3(m[2])); return 1; }
    if (std::strcmp(key, "Rotation") == 0)   { glm::mat4 r = m; r[3] = {0, 0, 0, 1}; PushCFrame(L, r); return 1; }
    if (std::strcmp(key, "Inverse") == 0)             { lua_pushcfunction(L, CFrame_Inverse, "CFrame.Inverse"); return 1; }
    if (std::strcmp(key, "Lerp") == 0)                { lua_pushcfunction(L, CFrame_Lerp, "CFrame.Lerp"); return 1; }
    if (std::strcmp(key, "ToWorldSpace") == 0)        { lua_pushcfunction(L, CFrame_ToWorldSpace, "CFrame.ToWorldSpace"); return 1; }
    if (std::strcmp(key, "ToObjectSpace") == 0)       { lua_pushcfunction(L, CFrame_ToObjectSpace, "CFrame.ToObjectSpace"); return 1; }
    if (std::strcmp(key, "PointToWorldSpace") == 0)   { lua_pushcfunction(L, CFrame_PointToWorldSpace, "CFrame.PointToWorldSpace"); return 1; }
    if (std::strcmp(key, "PointToObjectSpace") == 0)  { lua_pushcfunction(L, CFrame_PointToObjectSpace, "CFrame.PointToObjectSpace"); return 1; }
    if (std::strcmp(key, "VectorToWorldSpace") == 0)  { lua_pushcfunction(L, CFrame_VectorToWorldSpace, "CFrame.VectorToWorldSpace"); return 1; }
    if (std::strcmp(key, "VectorToObjectSpace") == 0) { lua_pushcfunction(L, CFrame_VectorToObjectSpace, "CFrame.VectorToObjectSpace"); return 1; }
    if (std::strcmp(key, "GetComponents") == 0 || std::strcmp(key, "components") == 0) { lua_pushcfunction(L, CFrame_GetComponents, "CFrame.GetComponents"); return 1; }
    if (std::strcmp(key, "ToEulerAnglesXYZ") == 0)    { lua_pushcfunction(L, CFrame_ToEulerAnglesXYZ, "CFrame.ToEulerAnglesXYZ"); return 1; }
    if (std::strcmp(key, "ToEulerAnglesYXZ") == 0 || std::strcmp(key, "ToOrientation") == 0) {
        lua_pushcfunction(L, CFrame_ToEulerAnglesYXZ, "CFrame.ToEulerAnglesYXZ"); return 1;
    }
    if (std::strcmp(key, "FuzzyEq") == 0)             { lua_pushcfunction(L, CFrame_FuzzyEq, "CFrame.FuzzyEq"); return 1; }
    lua_pushnil(L); return 1;
}

int CFrame_Mul(lua_State* L) {
    const glm::mat4 a = CheckCFrame(L, 1);
    glm::mat4 b;
    if (TryGetCFrame(L, 2, b)) { PushCFrame(L, a * b); return 1; }
    glm::vec3 v;
    if (TryGetVector3(L, 2, v)) { PushVector3(L, glm::vec3(a * glm::vec4(v, 1.0f))); return 1; }
    luaL_error(L, "CFrame can only be multiplied by CFrame or Vector3");
    return 0;
}

int CFrame_Add(lua_State* L) { glm::mat4 a = CheckCFrame(L, 1); a[3] += glm::vec4(CheckVector3(L, 2), 0.0f); PushCFrame(L, a); return 1; }
int CFrame_Sub(lua_State* L) { glm::mat4 a = CheckCFrame(L, 1); a[3] -= glm::vec4(CheckVector3(L, 2), 0.0f); PushCFrame(L, a); return 1; }
int CFrame_Eq(lua_State* L)  { lua_pushboolean(L, Mat4ApproxEqual(CheckCFrame(L, 1), CheckCFrame(L, 2), 1e-5f) ? 1 : 0); return 1; }

int CFrame_ToString(lua_State* L) {
    const glm::mat4 m = CheckCFrame(L, 1);
    char buf[256];
    std::snprintf(buf, sizeof(buf), "%g, %g, %g, %g, %g, %g, %g, %g, %g, %g, %g, %g",
                  m[3][0], m[3][1], m[3][2],
                  m[0][0], m[1][0], m[2][0],
                  m[0][1], m[1][1], m[2][1],
                  m[0][2], m[1][2], m[2][2]);
    lua_pushstring(L, buf); return 1;
}

// -----------------------------------------------------------------------------
// Color3
// -----------------------------------------------------------------------------

int ParseHexDigit(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return 10 + (c - 'a');
    if (c >= 'A' && c <= 'F') return 10 + (c - 'A');
    return -1;
}

int Color3_New(lua_State* L) {
    PushColor3(L, {static_cast<float>(luaL_optnumber(L, 1, 0.0)),
                   static_cast<float>(luaL_optnumber(L, 2, 0.0)),
                   static_cast<float>(luaL_optnumber(L, 3, 0.0))});
    return 1;
}
int Color3_FromRGB(lua_State* L) {
    PushColor3(L, {static_cast<float>(luaL_optnumber(L, 1, 0.0)) / 255.0f,
                   static_cast<float>(luaL_optnumber(L, 2, 0.0)) / 255.0f,
                   static_cast<float>(luaL_optnumber(L, 3, 0.0)) / 255.0f});
    return 1;
}
int Color3_FromHSV(lua_State* L) {
    float h = std::fmod(static_cast<float>(luaL_checknumber(L, 1)), 1.0f); if (h < 0.0f) h += 1.0f;
    const float s = std::clamp(static_cast<float>(luaL_checknumber(L, 2)), 0.0f, 1.0f);
    const float v = std::clamp(static_cast<float>(luaL_checknumber(L, 3)), 0.0f, 1.0f);
    const float c = v * s, x = c * (1.0f - std::abs(std::fmod(h * 6.0f, 2.0f) - 1.0f)), m = v - c;
    glm::vec3 rgb(0.0f);
    const float hp = h * 6.0f;
    if (hp < 1.0f) rgb = {c, x, 0}; else if (hp < 2.0f) rgb = {x, c, 0}; else if (hp < 3.0f) rgb = {0, c, x};
    else if (hp < 4.0f) rgb = {0, x, c}; else if (hp < 5.0f) rgb = {x, 0, c}; else rgb = {c, 0, x};
    PushColor3(L, rgb + glm::vec3(m));
    return 1;
}
int Color3_FromHex(lua_State* L) {
    size_t len = 0;
    const char* raw = luaL_checklstring(L, 1, &len);
    std::string_view sv(raw, len);
    if (!sv.empty() && sv.front() == '#') sv.remove_prefix(1);

    int r = 0, g = 0, b = 0;
    if (sv.size() == 6) {
        const int d0 = ParseHexDigit(sv[0]), d1 = ParseHexDigit(sv[1]);
        const int d2 = ParseHexDigit(sv[2]), d3 = ParseHexDigit(sv[3]);
        const int d4 = ParseHexDigit(sv[4]), d5 = ParseHexDigit(sv[5]);
        if (d0 < 0 || d1 < 0 || d2 < 0 || d3 < 0 || d4 < 0 || d5 < 0) luaL_error(L, "Invalid hex color string");
        r = d0 * 16 + d1; g = d2 * 16 + d3; b = d4 * 16 + d5;
    } else if (sv.size() == 3) {
        const int d0 = ParseHexDigit(sv[0]), d1 = ParseHexDigit(sv[1]), d2 = ParseHexDigit(sv[2]);
        if (d0 < 0 || d1 < 0 || d2 < 0) luaL_error(L, "Invalid hex color string");
        r = d0 * 17; g = d1 * 17; b = d2 * 17;
    } else {
        luaL_error(L, "Invalid hex color string (expected #RRGGBB or #RGB)");
    }

    PushColor3(L, glm::vec3(r / 255.0f, g / 255.0f, b / 255.0f));
    return 1;
}
int Color3_Lerp(lua_State* L) { PushColor3(L, glm::mix(CheckColor3(L, 1), CheckColor3(L, 2), static_cast<float>(luaL_checknumber(L, 3)))); return 1; }
int Color3_ToHSV(lua_State* L) {
    const glm::vec3 c = CheckColor3(L, 1);
    const float maxC = std::max({c.r, c.g, c.b});
    const float minC = std::min({c.r, c.g, c.b});
    const float delta = maxC - minC;
    float h = 0.0f;
    if (delta > 1e-6f) {
        if (maxC == c.r) h = std::fmod((c.g - c.b) / delta, 6.0f);
        else if (maxC == c.g) h = (c.b - c.r) / delta + 2.0f;
        else h = (c.r - c.g) / delta + 4.0f;
        h /= 6.0f;
        if (h < 0.0f) h += 1.0f;
    }
    const float s = (maxC > 1e-6f) ? (delta / maxC) : 0.0f;
    lua_pushnumber(L, h); lua_pushnumber(L, s); lua_pushnumber(L, maxC);
    return 3;
}
int Color3_ToHex(lua_State* L) {
    const glm::vec3 c = CheckColor3(L, 1);
    const int r = static_cast<int>(std::round(std::clamp(c.r, 0.0f, 1.0f) * 255.0f));
    const int g = static_cast<int>(std::round(std::clamp(c.g, 0.0f, 1.0f) * 255.0f));
    const int b = static_cast<int>(std::round(std::clamp(c.b, 0.0f, 1.0f) * 255.0f));
    char buf[16];
    std::snprintf(buf, sizeof(buf), "%02x%02x%02x", r, g, b);
    lua_pushstring(L, buf);
    return 1;
}
int Color3_Index(lua_State* L) {
    const glm::vec3 c = CheckColor3(L, 1); const char* key = luaL_checkstring(L, 2);
    if (std::strcmp(key, "R") == 0 || std::strcmp(key, "r") == 0) { lua_pushnumber(L, c.r); return 1; }
    if (std::strcmp(key, "G") == 0 || std::strcmp(key, "g") == 0) { lua_pushnumber(L, c.g); return 1; }
    if (std::strcmp(key, "B") == 0 || std::strcmp(key, "b") == 0) { lua_pushnumber(L, c.b); return 1; }
    if (std::strcmp(key, "Lerp") == 0)  { lua_pushcfunction(L, Color3_Lerp, "Color3.Lerp"); return 1; }
    if (std::strcmp(key, "ToHSV") == 0) { lua_pushcfunction(L, Color3_ToHSV, "Color3.ToHSV"); return 1; }
    if (std::strcmp(key, "ToHex") == 0) { lua_pushcfunction(L, Color3_ToHex, "Color3.ToHex"); return 1; }
    lua_pushnil(L); return 1;
}
int Color3_Eq(lua_State* L) { lua_pushboolean(L, glm::all(glm::epsilonEqual(CheckColor3(L, 1), CheckColor3(L, 2), 1e-4f)) ? 1 : 0); return 1; }
int Color3_ToString(lua_State* L) {
    const glm::vec3 c = CheckColor3(L, 1);
    char buf[96]; std::snprintf(buf, sizeof(buf), "%g, %g, %g", c.r, c.g, c.b);
    lua_pushstring(L, buf); return 1;
}

// -----------------------------------------------------------------------------
// TweenInfo
// -----------------------------------------------------------------------------

int TweenInfo_New(lua_State* L) {
    LuaTweenInfo ti{};
    ti.time            = static_cast<float>(luaL_optnumber(L, 1, 1.0));
    ti.easingStyle     = 3; // Quad
    ti.easingDirection = 1; // Out
    ti.repeatCount     = 0;
    ti.reverses        = false;
    ti.delayTime       = 0.0f;

    if (!lua_isnoneornil(L, 2)) {
        int val = 3;
        if (!TryGetEnumItem(L, 2, EnumGroup::EasingStyle, val)) luaL_typeerror(L, 2, "Enum.EasingStyle");
        ti.easingStyle = val;
    }
    if (!lua_isnoneornil(L, 3)) {
        int val = 1;
        if (!TryGetEnumItem(L, 3, EnumGroup::EasingDirection, val)) luaL_typeerror(L, 3, "Enum.EasingDirection");
        ti.easingDirection = val;
    }
    if (!lua_isnoneornil(L, 4)) ti.repeatCount = luaL_checkinteger(L, 4);
    if (!lua_isnoneornil(L, 5)) ti.reverses    = lua_toboolean(L, 5) != 0;
    if (!lua_isnoneornil(L, 6)) ti.delayTime   = static_cast<float>(luaL_checknumber(L, 6));

    PushTweenInfo(L, ti);
    return 1;
}

int TweenInfo_Index(lua_State* L) {
    const auto* ti = static_cast<LuaTweenInfo*>(luaL_checkudata(L, 1, kMtTweenInfo));
    const char* key = luaL_checkstring(L, 2);
    if (std::strcmp(key, "Time") == 0)            { lua_pushnumber(L, ti->time); return 1; }
    if (std::strcmp(key, "EasingStyle") == 0)     { PushEnumItem(L, EnumGroup::EasingStyle, ti->easingStyle); return 1; }
    if (std::strcmp(key, "EasingDirection") == 0) { PushEnumItem(L, EnumGroup::EasingDirection, ti->easingDirection); return 1; }
    if (std::strcmp(key, "RepeatCount") == 0)     { lua_pushinteger(L, ti->repeatCount); return 1; }
    if (std::strcmp(key, "Reverses") == 0)        { lua_pushboolean(L, ti->reverses ? 1 : 0); return 1; }
    if (std::strcmp(key, "DelayTime") == 0)       { lua_pushnumber(L, ti->delayTime); return 1; }
    lua_pushnil(L); return 1;
}

int TweenInfo_Eq(lua_State* L) {
    const auto* a = static_cast<LuaTweenInfo*>(luaL_checkudata(L, 1, kMtTweenInfo));
    const auto* b = static_cast<LuaTweenInfo*>(luaL_checkudata(L, 2, kMtTweenInfo));
    const bool eq = std::abs(a->time - b->time) < 1e-5f &&
                    a->easingStyle == b->easingStyle &&
                    a->easingDirection == b->easingDirection &&
                    a->repeatCount == b->repeatCount &&
                    a->reverses == b->reverses &&
                    std::abs(a->delayTime - b->delayTime) < 1e-5f;
    lua_pushboolean(L, eq ? 1 : 0);
    return 1;
}

int TweenInfo_ToString(lua_State* L) {
    const auto* ti = static_cast<LuaTweenInfo*>(luaL_checkudata(L, 1, kMtTweenInfo));
    char buf[160];
    std::snprintf(buf, sizeof(buf), "Time:%g DelayTime:%g RepeatCount:%d Reverses:%s EasingDirection:%s EasingStyle:%s",
                  ti->time, ti->delayTime, ti->repeatCount, ti->reverses ? "True" : "False",
                  EnumItemName(EnumGroup::EasingDirection, ti->easingDirection),
                  EnumItemName(EnumGroup::EasingStyle, ti->easingStyle));
    lua_pushstring(L, buf);
    return 1;
}

// -----------------------------------------------------------------------------
// RBXScriptSignal & RBXScriptConnection
// -----------------------------------------------------------------------------

int Connection_Disconnect(lua_State* L) {
    auto* conn = static_cast<LuaConnection*>(luaL_checkudata(L, 1, kMtConnection));
    if (LuaEngine* eng = GetEngine(L)) eng->Disconnect(conn->id);
    return 0;
}
int Connection_Index(lua_State* L) {
    auto* conn = static_cast<LuaConnection*>(luaL_checkudata(L, 1, kMtConnection));
    const char* key = luaL_checkstring(L, 2);
    if (std::strcmp(key, "Disconnect") == 0) { lua_pushcfunction(L, Connection_Disconnect, "RBXScriptConnection.Disconnect"); return 1; }
    if (std::strcmp(key, "Connected") == 0) {
        LuaEngine* eng = GetEngine(L);
        lua_pushboolean(L, (eng && eng->IsConnected(conn->id)) ? 1 : 0);
        return 1;
    }
    lua_pushnil(L); return 1;
}
int Connection_ToString(lua_State* L) {
    lua_pushliteral(L, "Connection");
    return 1;
}

int Signal_Connect(lua_State* L) {
    auto* sig = static_cast<LuaSignal*>(luaL_checkudata(L, 1, kMtSignal));
    luaL_checktype(L, 2, LUA_TFUNCTION);
    LuaEngine* eng = GetEngine(L);
    if (!eng) luaL_error(L, "LuaEngine unavailable");

    const int fnRef = lua_ref(L, 2);
    const int id = eng->AddConnection(sig->kind, sig->owner, fnRef, sig->keyId, false);
    PushConnection(L, id);
    return 1;
}

int Signal_Once(lua_State* L) {
    auto* sig = static_cast<LuaSignal*>(luaL_checkudata(L, 1, kMtSignal));
    luaL_checktype(L, 2, LUA_TFUNCTION);
    LuaEngine* eng = GetEngine(L);
    if (!eng) luaL_error(L, "LuaEngine unavailable");

    const int fnRef = lua_ref(L, 2);
    const int id = eng->AddConnection(sig->kind, sig->owner, fnRef, sig->keyId, true);
    PushConnection(L, id);
    return 1;
}

int Signal_Wait(lua_State* L) {
    auto* sig = static_cast<LuaSignal*>(luaL_checkudata(L, 1, kMtSignal));
    LuaEngine* eng = GetEngine(L);
    if (!eng) luaL_error(L, "LuaEngine unavailable");
    if (!lua_isyieldable(L)) luaL_error(L, "attempt to yield across metamethod/C-call boundary");

    auto token = eng->GetScheduler().SuspendCurrentThread(L);
    eng->AddSignalWaiter(sig->kind, sig->owner, sig->keyId, token);
    return lua_yield(L, 0);
}

int Signal_Index(lua_State* L) {
    const char* key = luaL_checkstring(L, 2);
    if (std::strcmp(key, "Connect") == 0) { lua_pushcfunction(L, Signal_Connect, "RBXScriptSignal.Connect"); return 1; }
    if (std::strcmp(key, "Once") == 0)    { lua_pushcfunction(L, Signal_Once,    "RBXScriptSignal.Once");    return 1; }
    if (std::strcmp(key, "Wait") == 0)    { lua_pushcfunction(L, Signal_Wait,    "RBXScriptSignal.Wait");    return 1; }
    lua_pushnil(L); return 1;
}

int Signal_ToString(lua_State* L) {
    lua_pushliteral(L, "Signal");
    return 1;
}

// -----------------------------------------------------------------------------
// Services: RunService, VfxService, UserInputService, Settings, Camera
// -----------------------------------------------------------------------------

void PushRunService(lua_State* L) {
    lua_newuserdata(L, 1); luaL_getmetatable(L, kMtRunService); lua_setmetatable(L, -2);
}
int RunService_IsRunning(lua_State* L) { lua_pushboolean(L, 1); return 1; }
int RunService_IsClient(lua_State* L)  { lua_pushboolean(L, 1); return 1; }
int RunService_IsServer(lua_State* L)  { lua_pushboolean(L, 1); return 1; }
int RunService_IsStudio(lua_State* L) {
    LuaEngine* eng = GetEngine(L);
    lua_pushboolean(L, (eng && eng->IsStudio()) ? 1 : 0);
    return 1;
}
int RunService_BindToRenderStep(lua_State* L) {
    luaL_checkudata(L, 1, kMtRunService);
    const char* name = luaL_checkstring(L, 2);
    const int priority = luaL_checkinteger(L, 3);
    luaL_checktype(L, 4, LUA_TFUNCTION);
    LuaEngine* eng = GetEngine(L);
    if (!eng) luaL_error(L, "LuaEngine unavailable");
    const int fnRef = lua_ref(L, 4);
    eng->BindToRenderStep(name, priority, fnRef);
    return 0;
}
int RunService_UnbindFromRenderStep(lua_State* L) {
    luaL_checkudata(L, 1, kMtRunService);
    const char* name = luaL_checkstring(L, 2);
    if (LuaEngine* eng = GetEngine(L)) eng->UnbindFromRenderStep(name);
    return 0;
}
int RunService_IsA(lua_State* L) {
    const char* cls = luaL_checkstring(L, 2);
    lua_pushboolean(L, (std::strcmp(cls, "RunService") == 0 || std::strcmp(cls, "Instance") == 0) ? 1 : 0);
    return 1;
}
int RunService_Index(lua_State* L) {
    const char* key = luaL_checkstring(L, 2);
    if (std::strcmp(key, "Heartbeat") == 0)            { PushSignal(L, SignalKind::Heartbeat); return 1; }
    if (std::strcmp(key, "RenderStepped") == 0)        { PushSignal(L, SignalKind::RenderStepped); return 1; }
    if (std::strcmp(key, "Stepped") == 0)              { PushSignal(L, SignalKind::Stepped); return 1; }
    if (std::strcmp(key, "BindToRenderStep") == 0)     { lua_pushcfunction(L, RunService_BindToRenderStep, "RunService.BindToRenderStep"); return 1; }
    if (std::strcmp(key, "UnbindFromRenderStep") == 0) { lua_pushcfunction(L, RunService_UnbindFromRenderStep, "RunService.UnbindFromRenderStep"); return 1; }
    if (std::strcmp(key, "IsRunning") == 0)            { lua_pushcfunction(L, RunService_IsRunning, "RunService.IsRunning"); return 1; }
    if (std::strcmp(key, "IsStudio") == 0)             { lua_pushcfunction(L, RunService_IsStudio, "RunService.IsStudio"); return 1; }
    if (std::strcmp(key, "IsClient") == 0)             { lua_pushcfunction(L, RunService_IsClient, "RunService.IsClient"); return 1; }
    if (std::strcmp(key, "IsServer") == 0)             { lua_pushcfunction(L, RunService_IsServer, "RunService.IsServer"); return 1; }
    if (std::strcmp(key, "IsA") == 0)                  { lua_pushcfunction(L, RunService_IsA, "RunService.IsA"); return 1; }
    if (std::strcmp(key, "Name") == 0 || std::strcmp(key, "ClassName") == 0) { lua_pushstring(L, "RunService"); return 1; }
    lua_pushnil(L); return 1;
}

// -----------------------------------------------------------------------------
// TweenService & Tween handle
// -----------------------------------------------------------------------------

void PushTweenHandle(lua_State* L, uint32_t tweenId) {
    auto* ud = static_cast<LuaTween*>(lua_newuserdata(L, sizeof(LuaTween)));
    ud->id = tweenId;
    luaL_getmetatable(L, kMtTween);
    lua_setmetatable(L, -2);
}

int Tween_Play(lua_State* L) {
    auto* tw = static_cast<LuaTween*>(luaL_checkudata(L, 1, kMtTween));
    LuaEngine* eng = GetEngine(L);
    if (eng && eng->GetWorld()) eng->GetTweenService().Play(*eng->GetWorld(), tw->id);
    return 0;
}

int Tween_Pause(lua_State* L) {
    auto* tw = static_cast<LuaTween*>(luaL_checkudata(L, 1, kMtTween));
    if (LuaEngine* eng = GetEngine(L)) eng->GetTweenService().Pause(tw->id);
    return 0;
}

int Tween_Cancel(lua_State* L) {
    auto* tw = static_cast<LuaTween*>(luaL_checkudata(L, 1, kMtTween));
    LuaEngine* eng = GetEngine(L);
    if (eng && eng->GetTweenService().Cancel(tw->id)) {
        eng->FireTweenCompleted(tw->id, TweenPlaybackState::Cancelled);
    }
    return 0;
}

int Tween_Destroy(lua_State* L) {
    return Tween_Cancel(L);
}

int Tween_Index(lua_State* L) {
    auto* tw = static_cast<LuaTween*>(luaL_checkudata(L, 1, kMtTween));
    const char* key = luaL_checkstring(L, 2);
    LuaEngine* eng = GetEngine(L);
    if (std::strcmp(key, "Play") == 0)    { lua_pushcfunction(L, Tween_Play,    "Tween.Play"); return 1; }
    if (std::strcmp(key, "Pause") == 0)   { lua_pushcfunction(L, Tween_Pause,   "Tween.Pause"); return 1; }
    if (std::strcmp(key, "Cancel") == 0)  { lua_pushcfunction(L, Tween_Cancel,  "Tween.Cancel"); return 1; }
    if (std::strcmp(key, "Destroy") == 0) { lua_pushcfunction(L, Tween_Destroy, "Tween.Destroy"); return 1; }
    if (std::strcmp(key, "Completed") == 0) { PushSignal(L, SignalKind::TweenCompleted, entt::null, tw->id); return 1; }
    if (std::strcmp(key, "PlaybackState") == 0) {
        const TweenPlaybackState st = eng ? eng->GetTweenService().GetState(tw->id) : TweenPlaybackState::Cancelled;
        PushEnumItem(L, EnumGroup::PlaybackState, static_cast<int>(st));
        return 1;
    }
    if (std::strcmp(key, "Instance") == 0) {
        PushInstance(L, eng ? eng->GetTweenService().GetTarget(tw->id) : entt::null);
        return 1;
    }
    if (std::strcmp(key, "TweenInfo") == 0) {
        if (eng) {
            if (const TweenConfig* cfg = eng->GetTweenService().GetConfig(tw->id)) {
                PushTweenInfo(L, LuaTweenInfo{cfg->time, cfg->easingStyle, cfg->easingDirection, cfg->repeatCount, cfg->reverses, cfg->delayTime});
                return 1;
            }
        }
        lua_pushnil(L);
        return 1;
    }
    if (std::strcmp(key, "Name") == 0 || std::strcmp(key, "ClassName") == 0) { lua_pushliteral(L, "Tween"); return 1; }
    lua_pushnil(L); return 1;
}

int TweenService_Create(lua_State* L) {
    luaL_checkudata(L, 1, kMtTweenService);
    const entt::entity target = CheckInstance(L, 2);
    const auto* ti = static_cast<LuaTweenInfo*>(luaL_checkudata(L, 3, kMtTweenInfo));
    luaL_checktype(L, 4, LUA_TTABLE);

    LuaEngine* eng = GetEngine(L);
    World* world = eng ? eng->GetWorld() : nullptr;
    if (!eng || !world || !world->IsValid(target)) luaL_error(L, "TweenService:Create target Instance is invalid");

    TweenConfig cfg;
    cfg.time            = std::max(0.0f, ti->time);
    cfg.easingStyle     = ti->easingStyle;
    cfg.easingDirection = ti->easingDirection;
    cfg.repeatCount     = ti->repeatCount;
    cfg.reverses        = ti->reverses;
    cfg.delayTime       = std::max(0.0f, ti->delayTime);

    std::vector<TweenPropertyTrack> tracks;
    const auto* vfx = world->Registry().try_get<VfxSystemComponent>(target);
    bool tint = false, strength = false; // Of an effect
    lua_pushnil(L);
    while (lua_next(L, 4) != 0) {
        if (lua_type(L, -2) != LUA_TSTRING) {
            lua_pop(L, 1);
            luaL_error(L, "TweenService:Create goal table keys must be strings");
        }
        const char* prop = lua_tostring(L, -2);
        TweenPropertyTrack trk;

        auto makeFloat = [&](TweenPropKind k) {
            trk.kind = k;
            trk.fGoal = static_cast<float>(luaL_checknumber(L, -1));
            tracks.push_back(std::move(trk));
        };
        auto makeVec3 = [&](TweenPropKind k) {
            trk.kind = k;
            trk.v3Goal = CheckVector3(L, -1);
            tracks.push_back(std::move(trk));
        };
        auto makeColor3 = [&](TweenPropKind k) {
            trk.kind = k;
            trk.v3Goal = CheckColor3(L, -1);
            tracks.push_back(std::move(trk));
        };

        if (std::strcmp(prop, "Position") == 0)               makeVec3(TweenPropKind::Position);
        else if (std::strcmp(prop, "CFrame") == 0) {
            const glm::mat4 cf = CheckCFrame(L, -1);
            trk.kind   = TweenPropKind::CFrame;
            trk.v3Goal = glm::vec3(cf[3]);
            trk.qGoal  = glm::normalize(glm::quat_cast(glm::mat3(cf)));
            tracks.push_back(std::move(trk));
        }
        else if (std::strcmp(prop, "Size") == 0 && !vfx)      makeVec3(TweenPropKind::Size);
        else if (std::strcmp(prop, "Color") == 0 && world->Registry().all_of<PartComponent>(target)) makeColor3(TweenPropKind::Color);
        else if (std::strcmp(prop, "Volume") == 0)            makeFloat(TweenPropKind::Volume);
        else if (std::strcmp(prop, "Pitch") == 0)             makeFloat(TweenPropKind::Pitch);
        else if (TweenService::ResolveField(world->Registry(), target, prop, trk)) {
            tint |= vfx && std::strcmp(prop, "Tint") == 0;
            strength |= vfx && std::strcmp(prop, "TintStrength") == 0;
            if (trk.kind == TweenPropKind::FieldNumber) {
                const float goal = static_cast<float>(luaL_checknumber(L, -1));
                trk.fGoal = trk.isInverted ? 1.0f - goal : goal;
            }
            else trk.v3Goal = trk.isDirection ? CheckVector3(L, -1) : CheckColor3(L, -1);
            tracks.push_back(std::move(trk));
        }
        else {
            // Treat unknown key as a custom numeric / Vector2 / Vector3 / Color3 / CFrame Attribute!
            trk.attrName = prop;
            glm::vec2 v2; glm::vec3 v3; glm::mat4 cf;
            if (lua_isnumber(L, -1)) {
                trk.kind  = TweenPropKind::AttrNumber;
                trk.fGoal = static_cast<float>(lua_tonumber(L, -1));
            } else if (TryGetVector2(L, -1, v2)) {
                trk.kind   = TweenPropKind::AttrVector2;
                trk.v2Goal = v2;
            } else if (TryGetVector3(L, -1, v3)) {
                trk.kind   = TweenPropKind::AttrVector3;
                trk.v3Goal = v3;
            } else if (TryGetColor3(L, -1, v3)) {
                trk.kind   = TweenPropKind::AttrColor3;
                trk.v3Goal = v3;
            } else if (TryGetCFrame(L, -1, cf)) {
                trk.kind   = TweenPropKind::AttrCFrame;
                trk.v3Goal = glm::vec3(cf[3]);
                trk.qGoal  = glm::normalize(glm::quat_cast(glm::mat3(cf)));
            } else {
                const char* tname = luaL_typename(L, -1);
                luaL_error(L, "TweenService:Create cannot tween property/attribute '%s' of type '%s'",
                           prop, tname);
            }
            tracks.push_back(std::move(trk));
        }

        lua_pop(L, 1);
    }
    if (TweenPropertyTrack trk; tint && !strength && TweenService::ResolveField(world->Registry(), target, "TintStrength", trk)) { // Or the color would not show
        trk.fGoal = 1.0f;
        tracks.push_back(std::move(trk));
    }

    const uint32_t id = eng->GetTweenService().Create(target, cfg, std::move(tracks));
    PushTweenHandle(L, id);
    return 1;
}

int TweenService_GetValue(lua_State* L) {
    luaL_checkudata(L, 1, kMtTweenService);
    const float alpha = static_cast<float>(luaL_checknumber(L, 2));
    int style = 0, dir = 1;
    if (!TryGetEnumItem(L, 3, EnumGroup::EasingStyle, style)) luaL_typeerror(L, 3, "Enum.EasingStyle");
    if (!TryGetEnumItem(L, 4, EnumGroup::EasingDirection, dir)) luaL_typeerror(L, 4, "Enum.EasingDirection");
    lua_pushnumber(L, TweenService::EvaluateEasing(style, dir, alpha));
    return 1;
}

void PushTweenService(lua_State* L) {
    lua_newuserdata(L, 1); luaL_getmetatable(L, kMtTweenService); lua_setmetatable(L, -2);
}

int TweenService_Index(lua_State* L) {
    const char* key = luaL_checkstring(L, 2);
    if (std::strcmp(key, "Create") == 0)   { lua_pushcfunction(L, TweenService_Create,   "TweenService.Create"); return 1; }
    if (std::strcmp(key, "GetValue") == 0) { lua_pushcfunction(L, TweenService_GetValue, "TweenService.GetValue"); return 1; }
    if (std::strcmp(key, "Name") == 0 || std::strcmp(key, "ClassName") == 0) { lua_pushliteral(L, "TweenService"); return 1; }
    lua_pushnil(L); return 1;
}

// -----------------------------------------------------------------------------
// Debris Service
// -----------------------------------------------------------------------------

int Debris_AddItem(lua_State* L) {
    luaL_checkudata(L, 1, kMtDebris);
    entt::entity item = entt::null;
    if (!TryGetInstance(L, 2, item)) return 0; // Safe no-op if nil/invalid (Roblox parity)
    const double lifetime = luaL_optnumber(L, 3, 10.0);
    if (LuaEngine* eng = GetEngine(L)) eng->AddDebrisItem(item, lifetime);
    return 0;
}

void PushDebris(lua_State* L) {
    lua_newuserdata(L, 1); luaL_getmetatable(L, kMtDebris); lua_setmetatable(L, -2);
}

int Debris_Index(lua_State* L) {
    const char* key = luaL_checkstring(L, 2);
    if (std::strcmp(key, "AddItem") == 0) { lua_pushcfunction(L, Debris_AddItem, "Debris.AddItem"); return 1; }
    if (std::strcmp(key, "Name") == 0 || std::strcmp(key, "ClassName") == 0) { lua_pushliteral(L, "Debris"); return 1; }
    lua_pushnil(L); return 1;
}

// -----------------------------------------------------------------------------
// CollectionService
// -----------------------------------------------------------------------------

int CollectionService_AddTag(lua_State* L) {
    luaL_checkudata(L, 1, kMtCollectionService);
    const entt::entity target = CheckInstance(L, 2);
    const char* tag = luaL_checkstring(L, 3);
    if (LuaEngine* eng = GetEngine(L)) eng->AddTag(target, tag);
    return 0;
}

int CollectionService_RemoveTag(lua_State* L) {
    luaL_checkudata(L, 1, kMtCollectionService);
    const entt::entity target = CheckInstance(L, 2);
    const char* tag = luaL_checkstring(L, 3);
    if (LuaEngine* eng = GetEngine(L)) eng->RemoveTag(target, tag);
    return 0;
}

int CollectionService_HasTag(lua_State* L) {
    luaL_checkudata(L, 1, kMtCollectionService);
    const entt::entity target = CheckInstance(L, 2);
    const char* tag = luaL_checkstring(L, 3);
    LuaEngine* eng = GetEngine(L);
    lua_pushboolean(L, (eng && eng->HasTag(target, tag)) ? 1 : 0);
    return 1;
}

int CollectionService_GetTags(lua_State* L) {
    luaL_checkudata(L, 1, kMtCollectionService);
    const entt::entity target = CheckInstance(L, 2);
    LuaEngine* eng = GetEngine(L);
    lua_newtable(L);
    if (!eng) return 1;
    const auto tags = eng->GetTags(target);
    for (size_t i = 0; i < tags.size(); ++i) {
        lua_pushlstring(L, tags[i].data(), tags[i].size());
        lua_rawseti(L, -2, static_cast<int>(i + 1));
    }
    return 1;
}

int CollectionService_GetTagged(lua_State* L) {
    luaL_checkudata(L, 1, kMtCollectionService);
    const char* tag = luaL_checkstring(L, 2);
    LuaEngine* eng = GetEngine(L);
    lua_newtable(L);
    if (!eng) return 1;
    const auto items = eng->GetTagged(tag);
    for (size_t i = 0; i < items.size(); ++i) {
        PushInstance(L, items[i]);
        lua_rawseti(L, -2, static_cast<int>(i + 1));
    }
    return 1;
}

int CollectionService_GetInstanceAddedSignal(lua_State* L) {
    luaL_checkudata(L, 1, kMtCollectionService);
    const char* tag = luaL_checkstring(L, 2);
    LuaEngine* eng = GetEngine(L);
    if (!eng) luaL_error(L, "LuaEngine unavailable");
    PushSignal(L, SignalKind::TagAdded, entt::null, eng->InternKey(tag));
    return 1;
}

int CollectionService_GetInstanceRemovedSignal(lua_State* L) {
    luaL_checkudata(L, 1, kMtCollectionService);
    const char* tag = luaL_checkstring(L, 2);
    LuaEngine* eng = GetEngine(L);
    if (!eng) luaL_error(L, "LuaEngine unavailable");
    PushSignal(L, SignalKind::TagRemoved, entt::null, eng->InternKey(tag));
    return 1;
}

void PushCollectionService(lua_State* L) {
    lua_newuserdata(L, 1); luaL_getmetatable(L, kMtCollectionService); lua_setmetatable(L, -2);
}

int CollectionService_Index(lua_State* L) {
    const char* key = luaL_checkstring(L, 2);
    if (std::strcmp(key, "AddTag") == 0)                   { lua_pushcfunction(L, CollectionService_AddTag, "CollectionService.AddTag"); return 1; }
    if (std::strcmp(key, "RemoveTag") == 0)                { lua_pushcfunction(L, CollectionService_RemoveTag, "CollectionService.RemoveTag"); return 1; }
    if (std::strcmp(key, "HasTag") == 0)                   { lua_pushcfunction(L, CollectionService_HasTag, "CollectionService.HasTag"); return 1; }
    if (std::strcmp(key, "GetTags") == 0)                  { lua_pushcfunction(L, CollectionService_GetTags, "CollectionService.GetTags"); return 1; }
    if (std::strcmp(key, "GetTagged") == 0)                { lua_pushcfunction(L, CollectionService_GetTagged, "CollectionService.GetTagged"); return 1; }
    if (std::strcmp(key, "GetInstanceAddedSignal") == 0)   { lua_pushcfunction(L, CollectionService_GetInstanceAddedSignal, "CollectionService.GetInstanceAddedSignal"); return 1; }
    if (std::strcmp(key, "GetInstanceRemovedSignal") == 0) { lua_pushcfunction(L, CollectionService_GetInstanceRemovedSignal, "CollectionService.GetInstanceRemovedSignal"); return 1; }
    if (std::strcmp(key, "Name") == 0 || std::strcmp(key, "ClassName") == 0) { lua_pushliteral(L, "CollectionService"); return 1; }
    lua_pushnil(L); return 1;
}

// -----------------------------------------------------------------------------
// RaycastParams & OverlapParams (GC-safe C++ userdata with destructor)
// -----------------------------------------------------------------------------

void DestroySpatialParams(lua_State*, void* ptr) {
    static_cast<LuaSpatialParams*>(ptr)->~LuaSpatialParams();
}

LuaSpatialParams* PushSpatialParams(lua_State* L, const char* mtName, bool defaultRespectCanCollide) {
    void* mem = lua_newuserdatadtor(L, sizeof(LuaSpatialParams), DestroySpatialParams);
    auto* params = new (mem) LuaSpatialParams();
    params->filter.filterType        = SpatialFilterType::Exclude;
    params->filter.maxParts          = 0;
    params->filter.respectCanCollide = defaultRespectCanCollide;
    luaL_getmetatable(L, mtName);
    lua_setmetatable(L, -2);
    return params;
}

int RaycastParams_New(lua_State* L) {
    PushSpatialParams(L, kMtRaycastParams, true);
    return 1;
}

int OverlapParams_New(lua_State* L) {
    PushSpatialParams(L, kMtOverlapParams, false);
    return 1;
}

LuaSpatialParams* CheckSpatialParams(lua_State* L, int idx, bool isOverlap) {
    return static_cast<LuaSpatialParams*>(luaL_checkudata(L, idx, isOverlap ? kMtOverlapParams : kMtRaycastParams));
}

bool TryGetSpatialParams(lua_State* L, int idx, const char* mtName, SpatialFilter& outFilter) {
    if (lua_isnoneornil(L, idx)) return false;
    if (lua_isuserdata(L, idx) && lua_getmetatable(L, idx)) {
        luaL_getmetatable(L, mtName);
        const bool eq = lua_rawequal(L, -1, -2) != 0;
        lua_pop(L, 2);
        if (eq) {
            outFilter = static_cast<LuaSpatialParams*>(lua_touserdata(L, idx))->filter;
            return true;
        }
    }
    luaL_typeerror(L, idx, std::strcmp(mtName, kMtOverlapParams) == 0 ? "OverlapParams" : "RaycastParams");
    return false;
}

int SpatialParams_AddToFilter(lua_State* L, bool isOverlap) {
    auto* params = CheckSpatialParams(L, 1, isOverlap);
    entt::entity single = entt::null;
    if (TryGetInstance(L, 2, single)) {
        params->filter.instances.push_back(single);
        return 0;
    }
    if (lua_istable(L, 2)) {
        const int len = lua_objlen(L, 2);
        for (int i = 1; i <= len; ++i) {
            lua_rawgeti(L, 2, i);
            entt::entity e = entt::null;
            if (TryGetInstance(L, -1, e)) params->filter.instances.push_back(e);
            lua_pop(L, 1);
        }
        return 0;
    }
    luaL_typeerror(L, 2, "Instance or table");
    return 0;
}

int RaycastParams_AddToFilter(lua_State* L) { return SpatialParams_AddToFilter(L, false); }
int OverlapParams_AddToFilter(lua_State* L) { return SpatialParams_AddToFilter(L, true); }

int SpatialParams_IndexImpl(lua_State* L, bool isOverlap) {
    auto* params = CheckSpatialParams(L, 1, isOverlap);
    const char* key = luaL_checkstring(L, 2);
    if (std::strcmp(key, "FilterDescendantsInstances") == 0) {
        LuaEngine* eng = GetEngine(L);
        World* world = eng ? eng->GetWorld() : nullptr;
        lua_createtable(L, static_cast<int>(params->filter.instances.size()), 0);
        int outIdx = 1;
        for (entt::entity e : params->filter.instances) {
            if (!world || world->IsValid(e)) {
                PushInstance(L, e);
                lua_rawseti(L, -2, outIdx++);
            }
        }
        return 1;
    }
    if (std::strcmp(key, "FilterType") == 0) {
        PushEnumItem(L, EnumGroup::RaycastFilterType, static_cast<int>(params->filter.filterType));
        return 1;
    }
    if (std::strcmp(key, "RespectCanCollide") == 0) {
        lua_pushboolean(L, params->filter.respectCanCollide ? 1 : 0);
        return 1;
    }
    if (isOverlap && std::strcmp(key, "MaxParts") == 0) {
        lua_pushinteger(L, params->filter.maxParts);
        return 1;
    }
    if (!isOverlap && std::strcmp(key, "IgnoreWater") == 0) {
        lua_pushboolean(L, params->ignoreWater ? 1 : 0);
        return 1;
    }
    if (std::strcmp(key, "AddToFilter") == 0) {
        lua_pushcfunction(L, isOverlap ? OverlapParams_AddToFilter : RaycastParams_AddToFilter, "SpatialParams.AddToFilter");
        return 1;
    }
    lua_pushnil(L);
    return 1;
}

int SpatialParams_NewIndexImpl(lua_State* L, bool isOverlap) {
    auto* params = CheckSpatialParams(L, 1, isOverlap);
    const char* key = luaL_checkstring(L, 2);
    if (std::strcmp(key, "FilterDescendantsInstances") == 0) {
        luaL_checktype(L, 3, LUA_TTABLE);
        params->filter.instances.clear();
        const int len = lua_objlen(L, 3);
        params->filter.instances.reserve(static_cast<size_t>(len));
        for (int i = 1; i <= len; ++i) {
            lua_rawgeti(L, 3, i);
            entt::entity e = entt::null;
            if (TryGetInstance(L, -1, e)) params->filter.instances.push_back(e);
            lua_pop(L, 1);
        }
        return 0;
    }
    if (std::strcmp(key, "FilterType") == 0) {
        int val = 0;
        if (!TryGetEnumItem(L, 3, EnumGroup::RaycastFilterType, val)) {
            luaL_typeerror(L, 3, "Enum.RaycastFilterType");
        }
        params->filter.filterType = (val == 1) ? SpatialFilterType::Include : SpatialFilterType::Exclude;
        return 0;
    }
    if (std::strcmp(key, "RespectCanCollide") == 0) {
        params->filter.respectCanCollide = lua_toboolean(L, 3) != 0;
        return 0;
    }
    if (isOverlap && std::strcmp(key, "MaxParts") == 0) {
        params->filter.maxParts = std::max(0, luaL_checkinteger(L, 3));
        return 0;
    }
    if (!isOverlap && std::strcmp(key, "IgnoreWater") == 0) {
        params->ignoreWater = lua_toboolean(L, 3) != 0;
        return 0;
    }
    luaL_error(L, "'%s' is not a writable property of %s", key, isOverlap ? "OverlapParams" : "RaycastParams");
    return 0;
}

int RaycastParams_Index(lua_State* L)    { return SpatialParams_IndexImpl(L, false); }
int RaycastParams_NewIndex(lua_State* L) { return SpatialParams_NewIndexImpl(L, false); }
int OverlapParams_Index(lua_State* L)    { return SpatialParams_IndexImpl(L, true); }
int OverlapParams_NewIndex(lua_State* L) { return SpatialParams_NewIndexImpl(L, true); }

int VfxService_SpawnPreset(lua_State* L) {
    luaL_checkudata(L, 1, kMtVfxService);
    const char* path = luaL_checkstring(L, 2);
    glm::mat4 worldCf(1.0f); glm::vec3 pos;
    if (TryGetCFrame(L, 3, worldCf)) {}
    else if (TryGetVector3(L, 3, pos)) worldCf = glm::translate(glm::mat4(1.0f), pos);
    else luaL_error(L, "VfxService:SpawnPreset expects Vector3 or CFrame");

    LuaEngine* eng = GetEngine(L);
    if (!eng || !eng->GetWorld() || !eng->GetVfx()) { lua_pushnil(L); return 1; }
    PushInstance(L, eng->GetVfx()->SpawnPreset(*eng->GetWorld(), path, worldCf));
    return 1;
}
void PushVfxService(lua_State* L) {
    lua_newuserdata(L, 1); luaL_getmetatable(L, kMtVfxService); lua_setmetatable(L, -2);
}
int VfxService_Index(lua_State* L) {
    const char* key = luaL_checkstring(L, 2);
    if (std::strcmp(key, "SpawnPreset") == 0) { lua_pushcfunction(L, VfxService_SpawnPreset, "VfxService.SpawnPreset"); return 1; }
    if (std::strcmp(key, "Name") == 0 || std::strcmp(key, "ClassName") == 0) { lua_pushstring(L, "VfxService"); return 1; }
    lua_pushnil(L); return 1;
}

// DestructionService (native C++20 GPU-instanced Terrain Destruction)
int DestructionService_CreateCrater(lua_State* L) {
    luaL_checkudata(L, 1, kMtDestructionService);
    LuaEngine* eng = GetEngine(L);
    if (!eng || !eng->GetDestruction() || !eng->GetWorld()) return 0;
    luaL_checktype(L, 2, LUA_TTABLE);

    CraterConfig cfg;
    auto readVec = [&](const char* field, glm::vec3& dst) {
        lua_getfield(L, 2, field);
        glm::vec3 v; glm::mat4 cf;
        if (TryGetVector3(L, -1, v)) dst = v;
        else if (TryGetCFrame(L, -1, cf)) dst = glm::vec3(cf[3]);
        lua_pop(L, 1);
    };
    readVec("Start", cfg.start);
    readVec("End", cfg.end);

    lua_getfield(L, 2, "Size");
    if (lua_isnumber(L, -1)) cfg.size = static_cast<float>(lua_tonumber(L, -1));
    lua_pop(L, 1);

    lua_getfield(L, 2, "Nodebris");
    if (lua_isnil(L, -1)) { lua_pop(L, 1); lua_getfield(L, 2, "NoDebris"); }
    if (lua_isboolean(L, -1)) cfg.noDebris = lua_toboolean(L, -1) != 0;
    lua_pop(L, 1);

    lua_getfield(L, 2, "DisperseFast");
    if (lua_isnumber(L, -1)) cfg.disperseFast = static_cast<float>(lua_tonumber(L, -1));
    lua_pop(L, 1);

    lua_getfield(L, 2, "ShatterOptions");
    if (lua_istable(L, -1)) {
        cfg.hasShatterOptions = true;
        lua_getfield(L, -1, "Hold");
        if (lua_isnumber(L, -1)) cfg.hold = static_cast<float>(lua_tonumber(L, -1));
        lua_pop(L, 1);
        lua_getfield(L, -1, "Close");
        if (lua_isnumber(L, -1)) cfg.closeDuration = static_cast<float>(lua_tonumber(L, -1));
        lua_pop(L, 1);
        lua_getfield(L, -1, "CaveIn");
        if (lua_isnumber(L, -1)) cfg.caveIn = static_cast<float>(lua_tonumber(L, -1));
        lua_pop(L, 1);
        lua_getfield(L, -1, "Radius");
        if (lua_isnumber(L, -1)) cfg.radiusOverride = static_cast<float>(lua_tonumber(L, -1));
        lua_pop(L, 1);
    }
    lua_pop(L, 1);

    eng->GetDestruction()->CreateCrater(*eng->GetWorld(), eng->GetPhysics(), cfg);
    return 0;
}

int DestructionService_CreateShatter(lua_State* L) {
    luaL_checkudata(L, 1, kMtDestructionService);
    LuaEngine* eng = GetEngine(L);
    if (!eng || !eng->GetDestruction() || !eng->GetWorld()) return 0;

    ShatterConfig cfg;
    int optsIdx = 0;
    glm::vec3 v; glm::mat4 cf;
    if (TryGetVector3(L, 2, v)) {
        cfg.center = v;
        optsIdx = 3;
    } else if (TryGetCFrame(L, 2, cf)) {
        cfg.center = glm::vec3(cf[3]);
        optsIdx = 3;
    } else if (lua_istable(L, 2)) {
        optsIdx = 2;
        lua_getfield(L, 2, "Center");
        if (TryGetVector3(L, -1, v)) cfg.center = v;
        else if (TryGetCFrame(L, -1, cf)) cfg.center = glm::vec3(cf[3]);
        lua_pop(L, 1);
    }
    if (optsIdx > 0 && lua_istable(L, optsIdx)) {
        lua_getfield(L, optsIdx, "Radius");
        if (lua_isnumber(L, -1)) cfg.radius = static_cast<float>(lua_tonumber(L, -1));
        lua_pop(L, 1);
        lua_getfield(L, optsIdx, "Hold");
        if (lua_isnumber(L, -1)) cfg.hold = static_cast<float>(lua_tonumber(L, -1));
        lua_pop(L, 1);
        lua_getfield(L, optsIdx, "Close");
        if (lua_isnumber(L, -1)) cfg.closeDuration = static_cast<float>(lua_tonumber(L, -1));
        lua_pop(L, 1);
        lua_getfield(L, optsIdx, "CaveIn");
        if (lua_isnumber(L, -1)) cfg.caveIn = static_cast<float>(lua_tonumber(L, -1));
        lua_pop(L, 1);
        lua_getfield(L, optsIdx, "Depth");
        if (lua_isnumber(L, -1)) cfg.depth = static_cast<float>(lua_tonumber(L, -1));
        lua_pop(L, 1);
        lua_getfield(L, optsIdx, "Jag");
        if (lua_isnumber(L, -1)) cfg.jag = static_cast<float>(lua_tonumber(L, -1));
        lua_pop(L, 1);
        lua_getfield(L, optsIdx, "SpawnDebris");
        if (lua_isboolean(L, -1)) cfg.spawnDebris = lua_toboolean(L, -1) != 0;
        lua_pop(L, 1);
    }

    eng->GetDestruction()->CreateShatter(*eng->GetWorld(), eng->GetPhysics(), cfg);
    return 0;
}

int DestructionService_CreateDashRock(lua_State* L) {
    luaL_checkudata(L, 1, kMtDestructionService);
    LuaEngine* eng = GetEngine(L);
    if (!eng || !eng->GetDestruction() || !eng->GetWorld()) return 0;
    luaL_checktype(L, 2, LUA_TTABLE);

    DashRockConfig cfg;
    lua_getfield(L, 2, "Character");
    entt::entity ent = entt::null;
    if (TryGetInstance(L, -1, ent)) cfg.character = ent;
    lua_pop(L, 1);

    lua_getfield(L, 2, "Origin");
    glm::vec3 v; glm::mat4 cf;
    if (TryGetVector3(L, -1, v)) { cfg.origin = v; cfg.hasOrigin = true; }
    else if (TryGetCFrame(L, -1, cf)) { cfg.origin = glm::vec3(cf[3]); cfg.hasOrigin = true; }
    lua_pop(L, 1);

    lua_getfield(L, 2, "MoveDirection");
    if (TryGetVector3(L, -1, v)) cfg.moveDirection = v;
    lua_pop(L, 1);

    lua_getfield(L, 2, "Duration");
    if (lua_isnumber(L, -1)) cfg.duration = static_cast<float>(lua_tonumber(L, -1));
    lua_pop(L, 1);

    lua_getfield(L, 2, "SpawnRate");
    if (lua_isnumber(L, -1)) cfg.spawnRate = static_cast<float>(lua_tonumber(L, -1));
    lua_pop(L, 1);

    lua_getfield(L, 2, "Sizemulti");
    if (lua_isnil(L, -1)) { lua_pop(L, 1); lua_getfield(L, 2, "SizeMulti"); }
    if (lua_isnumber(L, -1)) cfg.sizeMulti = static_cast<float>(lua_tonumber(L, -1));
    lua_pop(L, 1);

    eng->GetDestruction()->CreateDashRock(*eng->GetWorld(), cfg);
    return 0;
}

int DestructionService_CreateTrail(lua_State* L) {
    luaL_checkudata(L, 1, kMtDestructionService);
    LuaEngine* eng = GetEngine(L);
    if (!eng || !eng->GetDestruction() || !eng->GetWorld()) return 0;
    luaL_checktype(L, 2, LUA_TTABLE);

    TrailConfig cfg;
    lua_getfield(L, 2, "TargetPart");
    entt::entity ent = entt::null;
    if (TryGetInstance(L, -1, ent)) cfg.targetPart = ent;
    lua_pop(L, 1);

    lua_getfield(L, 2, "Duration");
    if (lua_isnumber(L, -1)) cfg.duration = static_cast<float>(lua_tonumber(L, -1));
    lua_pop(L, 1);

    lua_getfield(L, 2, "SpawnRate");
    if (lua_isnumber(L, -1)) cfg.spawnRate = static_cast<float>(lua_tonumber(L, -1));
    lua_pop(L, 1);

    lua_getfield(L, 2, "RockLifetime");
    if (lua_isnumber(L, -1)) cfg.rockLifetime = static_cast<float>(lua_tonumber(L, -1));
    lua_pop(L, 1);

    lua_getfield(L, 2, "SizeMulti");
    if (lua_isnumber(L, -1)) cfg.sizeMulti = static_cast<float>(lua_tonumber(L, -1));
    lua_pop(L, 1);

    eng->GetDestruction()->CreateTrail(*eng->GetWorld(), cfg);
    return 0;
}

int DestructionService_CreateWaterSplash(lua_State* L) {
    luaL_checkudata(L, 1, kMtDestructionService);
    LuaEngine* eng = GetEngine(L);
    if (!eng || !eng->GetDestruction() || !eng->GetWorld()) return 0;

    WaterSplashConfig cfg;
    int optsIdx = 0;
    glm::vec3 v; glm::mat4 cf;
    if (TryGetVector3(L, 2, v)) {
        cfg.position = v;
        optsIdx = 3;
    } else if (TryGetCFrame(L, 2, cf)) {
        cfg.position = glm::vec3(cf[3]);
        optsIdx = 3;
    } else if (lua_istable(L, 2)) {
        optsIdx = 2;
        lua_getfield(L, 2, "Position");
        if (TryGetVector3(L, -1, v)) cfg.position = v;
        else if (TryGetCFrame(L, -1, cf)) cfg.position = glm::vec3(cf[3]);
        lua_pop(L, 1);
    }
    if (optsIdx > 0 && lua_istable(L, optsIdx)) {
        lua_getfield(L, optsIdx, "Radius");
        if (lua_isnumber(L, -1)) cfg.radius = static_cast<float>(lua_tonumber(L, -1));
        lua_pop(L, 1);
        lua_getfield(L, optsIdx, "Intensity");
        if (lua_isnumber(L, -1)) cfg.intensity = static_cast<float>(lua_tonumber(L, -1));
        lua_pop(L, 1);
        lua_getfield(L, optsIdx, "WaterLevel");
        if (lua_isnumber(L, -1)) { cfg.waterLevel = static_cast<float>(lua_tonumber(L, -1)); cfg.hasWaterLevel = true; }
        lua_pop(L, 1);
        lua_getfield(L, optsIdx, "SpawnJet");
        if (lua_isboolean(L, -1)) cfg.spawnJet = lua_toboolean(L, -1) != 0;
        lua_pop(L, 1);
        lua_getfield(L, optsIdx, "SpawnDroplets");
        if (lua_isboolean(L, -1)) cfg.spawnDroplets = lua_toboolean(L, -1) != 0;
        lua_pop(L, 1);
    }

    eng->GetDestruction()->CreateWaterSplash(*eng->GetWorld(), cfg);
    return 0;
}

int DestructionService_SetIgnoreList(lua_State* L) {
    luaL_checkudata(L, 1, kMtDestructionService);
    LuaEngine* eng = GetEngine(L);
    if (!eng || !eng->GetDestruction() || !eng->GetWorld()) return 0;
    std::vector<entt::entity> list;
    if (lua_istable(L, 2)) {
        const int n = lua_objlen(L, 2);
        list.reserve(static_cast<size_t>(n));
        for (int i = 1; i <= n; ++i) {
            lua_rawgeti(L, 2, i);
            entt::entity e = entt::null;
            if (TryGetInstance(L, -1, e) && eng->GetWorld()->IsValid(e)) list.push_back(e);
            lua_pop(L, 1);
        }
    }
    eng->GetDestruction()->SetIgnoreList(list);
    return 0;
}

int DestructionService_Clear(lua_State* L) {
    luaL_checkudata(L, 1, kMtDestructionService);
    LuaEngine* eng = GetEngine(L);
    if (eng && eng->GetDestruction()) eng->GetDestruction()->Clear();
    return 0;
}

int DestructionService_GetStats(lua_State* L) {
    luaL_checkudata(L, 1, kMtDestructionService);
    LuaEngine* eng = GetEngine(L);
    lua_newtable(L);
    if (eng && eng->GetDestruction()) {
        const DestructionStats st = eng->GetDestruction()->GetStats();
        lua_pushinteger(L, st.activeCraters);        lua_setfield(L, -2, "ActiveCraters");
        lua_pushinteger(L, st.activeWaterImpacts);   lua_setfield(L, -2, "ActiveWaterImpacts");
        lua_pushinteger(L, st.solidInstances);       lua_setfield(L, -2, "SolidInstances");
        lua_pushinteger(L, st.transInstances);       lua_setfield(L, -2, "TransInstances");
        lua_pushinteger(L, st.ballisticRocks);       lua_setfield(L, -2, "BallisticRocks");
        lua_pushinteger(L, st.waterPlumes);          lua_setfield(L, -2, "WaterPlumes");
        lua_pushinteger(L, st.dustPuffs);            lua_setfield(L, -2, "DustPuffs");
        lua_pushinteger(L, st.terrainSlabInstances); lua_setfield(L, -2, "TerrainSlabInstances");
    }
    return 1;
}

void PushDestructionService(lua_State* L) {
    lua_newuserdata(L, 1); luaL_getmetatable(L, kMtDestructionService); lua_setmetatable(L, -2);
}

int DestructionService_Index(lua_State* L) {
    const char* key = luaL_checkstring(L, 2);
    if (std::strcmp(key, "CreateCrater") == 0)      { lua_pushcfunction(L, DestructionService_CreateCrater, "DestructionService.CreateCrater"); return 1; }
    if (std::strcmp(key, "CreateShatter") == 0)     { lua_pushcfunction(L, DestructionService_CreateShatter, "DestructionService.CreateShatter"); return 1; }
    if (std::strcmp(key, "CreateDashRock") == 0)    { lua_pushcfunction(L, DestructionService_CreateDashRock, "DestructionService.CreateDashRock"); return 1; }
    if (std::strcmp(key, "CreateTrail") == 0)       { lua_pushcfunction(L, DestructionService_CreateTrail, "DestructionService.CreateTrail"); return 1; }
    if (std::strcmp(key, "CreateWaterSplash") == 0) { lua_pushcfunction(L, DestructionService_CreateWaterSplash, "DestructionService.CreateWaterSplash"); return 1; }
    if (std::strcmp(key, "SetIgnoreList") == 0)     { lua_pushcfunction(L, DestructionService_SetIgnoreList, "DestructionService.SetIgnoreList"); return 1; }
    if (std::strcmp(key, "Clear") == 0)             { lua_pushcfunction(L, DestructionService_Clear, "DestructionService.Clear"); return 1; }
    if (std::strcmp(key, "GetStats") == 0)          { lua_pushcfunction(L, DestructionService_GetStats, "DestructionService.GetStats"); return 1; }
    if (std::strcmp(key, "Name") == 0 || std::strcmp(key, "ClassName") == 0) { lua_pushstring(L, "DestructionService"); return 1; }
    lua_pushnil(L); return 1;
}

// UserInputService (accepts both Enum.KeyCode / Enum.UserInputType and legacy strings!)
int UIS_IsKeyDown(lua_State* L) {
    luaL_checkudata(L, 1, kMtUserInputService);
    const char* keyName = nullptr;
    int enumVal = 0;
    if (TryGetEnumItem(L, 2, EnumGroup::KeyCode, enumVal, &keyName)) {
    } else {
        keyName = luaL_checkstring(L, 2);
    }
    LuaEngine* eng = GetEngine(L);
    const bool down = (eng && eng->GetInput() && keyName) ? eng->GetInput()->IsKeyDown(keyName) : false;
    lua_pushboolean(L, down ? 1 : 0);
    return 1;
}

int UIS_IsMouseButtonDown(lua_State* L) {
    luaL_checkudata(L, 1, kMtUserInputService);
    const char* btnName = nullptr;
    int enumVal = 0;
    if (TryGetEnumItem(L, 2, EnumGroup::UserInputType, enumVal, &btnName)) {
    } else {
        btnName = luaL_checkstring(L, 2);
    }
    LuaEngine* eng = GetEngine(L);
    const bool down = (eng && eng->GetInput() && btnName) ? eng->GetInput()->IsMouseButtonDown(btnName) : false;
    lua_pushboolean(L, down ? 1 : 0);
    return 1;
}

int UIS_GetMouseLocation(lua_State* L) {
    luaL_checkudata(L, 1, kMtUserInputService);
    LuaEngine* eng = GetEngine(L);
    const glm::vec2 loc = (eng && eng->GetInput()) ? eng->GetInput()->GetMouseLocation() : glm::vec2(0.0f);
    PushVector2(L, loc);
    return 1;
}

void PushUserInputService(lua_State* L) {
    lua_newuserdata(L, 1); luaL_getmetatable(L, kMtUserInputService); lua_setmetatable(L, -2);
}

int UIS_Index(lua_State* L) {
    const char* key = luaL_checkstring(L, 2);
    LuaEngine* eng = GetEngine(L);
    if (std::strcmp(key, "InputBegan") == 0)          { PushSignal(L, SignalKind::InputBegan); return 1; }
    if (std::strcmp(key, "InputEnded") == 0)          { PushSignal(L, SignalKind::InputEnded); return 1; }
    if (std::strcmp(key, "MouseMoved") == 0)          { PushSignal(L, SignalKind::MouseMoved); return 1; }
    if (std::strcmp(key, "IsKeyDown") == 0)           { lua_pushcfunction(L, UIS_IsKeyDown, "UserInputService.IsKeyDown"); return 1; }
    if (std::strcmp(key, "IsMouseButtonDown") == 0 || std::strcmp(key, "IsMouseButtonPressed") == 0) {
        lua_pushcfunction(L, UIS_IsMouseButtonDown, "UserInputService.IsMouseButtonDown"); return 1;
    }
    if (std::strcmp(key, "GetMouseLocation") == 0)    { lua_pushcfunction(L, UIS_GetMouseLocation, "UserInputService.GetMouseLocation"); return 1; }
    if (std::strcmp(key, "MouseBehavior") == 0) {
        const bool locked = (eng && eng->GetInput() && eng->GetInput()->GetMouseBehavior() == MouseBehavior::LockCenter);
        lua_pushstring(L, locked ? "LockCenter" : "Default");
        return 1;
    }
    if (std::strcmp(key, "Name") == 0 || std::strcmp(key, "ClassName") == 0) { lua_pushstring(L, "UserInputService"); return 1; }
    lua_pushnil(L); return 1;
}

int UIS_NewIndex(lua_State* L) {
    const char* key = luaL_checkstring(L, 2);
    LuaEngine* eng = GetEngine(L);
    if (std::strcmp(key, "MouseBehavior") == 0 && eng && eng->GetInput()) {
        const char* val = nullptr;
        int enumVal = 0;
        if (TryGetEnumItem(L, 3, EnumGroup::MouseBehavior, enumVal, &val)) {
        } else {
            val = luaL_checkstring(L, 3);
        }
        const MouseBehavior mb = (val && std::strcmp(val, "LockCenter") == 0) ? MouseBehavior::LockCenter : MouseBehavior::Default;
        eng->GetInput()->SetMouseBehavior(eng->GetWindow(), mb);
        return 0;
    }
    luaL_error(L, "'%s' is not a writable property of UserInputService", key);
    return 0;
}

// Settings (graphics quality; the running app applies changes on the next frame)
GraphicsSettings& CheckGraphics(lua_State* L) {
    LuaEngine* eng = GetEngine(L);
    if (!eng || !eng->GetGraphics()) luaL_error(L, "Settings is not available here");
    return *eng->GetGraphics();
}

int Settings_SetQuality(lua_State* L) {
    const char* name = luaL_checkstring(L, lua_isuserdata(L, 1) ? 2 : 1);
    GraphicsQuality quality;
    if (!ParseGraphicsQuality(name, quality)) {
        luaL_error(L, "Unknown quality '%s' (use Potato, Low, Medium or High)", name);
    }
    CheckGraphics(L).SetQuality(quality);
    return 0;
}

int Settings_Index(lua_State* L) {
    const char* key = luaL_checkstring(L, 2);
    if (std::strcmp(key, "SetQuality") == 0) { lua_pushcfunction(L, Settings_SetQuality, "Settings.SetQuality"); return 1; }
    const GraphicsSettings& g = CheckGraphics(L);
    if (std::strcmp(key, "Quality") == 0)         { lua_pushstring(L, GraphicsQualityToString(g.quality)); return 1; }
    if (std::strcmp(key, "RenderScale") == 0)     { lua_pushnumber(L, g.renderScale); return 1; }
    if (std::strcmp(key, "ShadowsEnabled") == 0)  { lua_pushboolean(L, g.shadowsEnabled ? 1 : 0); return 1; }
    if (std::strcmp(key, "BloomEnabled") == 0)    { lua_pushboolean(L, g.bloomEnabled ? 1 : 0); return 1; }
    if (std::strcmp(key, "OutlinesEnabled") == 0) { lua_pushboolean(L, g.outlinesEnabled ? 1 : 0); return 1; }
    if (std::strcmp(key, "MaxParticles") == 0)    { lua_pushinteger(L, g.maxParticles); return 1; }
    if (std::strcmp(key, "VSync") == 0)           { lua_pushboolean(L, g.vsync ? 1 : 0); return 1; }
    if (std::strcmp(key, "Fullscreen") == 0)      { lua_pushboolean(L, g.fullscreen ? 1 : 0); return 1; }
    luaL_error(L, "'%s' is not a member of Settings", key);
    return 0;
}

int Settings_NewIndex(lua_State* L) {
    const char* key = luaL_checkstring(L, 2);
    GraphicsSettings& g = CheckGraphics(L);
    auto checkBool = [L]() { luaL_checktype(L, 3, LUA_TBOOLEAN); return lua_toboolean(L, 3) != 0; };
    if (std::strcmp(key, "RenderScale") == 0)          g.renderScale = static_cast<float>(luaL_checknumber(L, 3));
    else if (std::strcmp(key, "ShadowsEnabled") == 0)  g.shadowsEnabled = checkBool();
    else if (std::strcmp(key, "BloomEnabled") == 0)    g.bloomEnabled = checkBool();
    else if (std::strcmp(key, "OutlinesEnabled") == 0) g.outlinesEnabled = checkBool();
    else if (std::strcmp(key, "MaxParticles") == 0) {
        g.maxParticles = static_cast<int>(std::clamp(luaL_checknumber(L, 3), 0.0, static_cast<double>(GraphicsSettings::kMaxParticleLimit)));
    }
    else if (std::strcmp(key, "VSync") == 0)           g.vsync = checkBool();
    else if (std::strcmp(key, "Fullscreen") == 0)      g.fullscreen = checkBool();
    else if (std::strcmp(key, "Quality") == 0)         luaL_error(L, "Use Settings.SetQuality(\"...\") to change Quality");
    else luaL_error(L, "'%s' is not a member of Settings", key);
    g.Clamp();
    return 0;
}

// workspace.CurrentCamera
void PushCamera(lua_State* L) {
    lua_newuserdata(L, 1); luaL_getmetatable(L, kMtCamera); lua_setmetatable(L, -2);
}

SceneCamera& CheckCamera(lua_State* L) {
    LuaEngine* eng = GetEngine(L);
    if (!eng || !eng->GetCamera()) luaL_error(L, "CurrentCamera is not available here");
    return *eng->GetCamera();
}

int Camera_Index(lua_State* L) {
    const char* key = luaL_checkstring(L, 2);
    if (std::strcmp(key, "Name") == 0 || std::strcmp(key, "ClassName") == 0) { lua_pushliteral(L, "Camera"); return 1; }
    const SceneCamera& c = CheckCamera(L);
    if (std::strcmp(key, "CFrame") == 0) {
        PushCFrame(L, glm::inverse(glm::lookAt(c.position, c.position + c.GetForward(), c.GetUp())));
        return 1;
    }
    if (std::strcmp(key, "Position") == 0)    { PushVector3(L, c.position); return 1; }
    if (std::strcmp(key, "FieldOfView") == 0) { lua_pushnumber(L, c.fovDeg); return 1; }
    luaL_error(L, "'%s' is not a member of Camera", key);
    return 0;
}

int Camera_NewIndex(lua_State* L) {
    const char* key = luaL_checkstring(L, 2);
    SceneCamera& c = CheckCamera(L);
    if (std::strcmp(key, "CFrame") == 0) {
        const glm::mat4 m = CheckCFrame(L, 3);
        const glm::vec3 position(m[3]);
        if (!std::isfinite(position.x + position.y + position.z)) luaL_error(L, "Camera position is not a number");
        c.SetFromCFrame(m);
    }
    else if (std::strcmp(key, "Position") == 0)    c.position = CheckVector3(L, 3);
    else if (std::strcmp(key, "FieldOfView") == 0) c.fovDeg = static_cast<float>(std::clamp(luaL_checknumber(L, 3), 10.0, 120.0));
    else luaL_error(L, "'%s' is not a member of Camera", key);
    return 0;
}

// -----------------------------------------------------------------------------
// Instance Methods
// -----------------------------------------------------------------------------

// A Workspace has one ground
void CheckTerrainParent(lua_State* L, const World& world, entt::entity terrain, entt::entity parent) {
    if (!world.IsDescendantOf(parent, world.GetWorkspace())) return;
    const entt::entity existing = FindTerrain(world);
    if (existing != entt::null && existing != terrain) luaL_error(L, "Workspace already has a Terrain");
}

int Instance_New(lua_State* L) {
    const char* className = luaL_checkstring(L, 1);
    const entt::entity parent = CheckInstance(L, 2, true);
    LuaEngine* eng = GetEngine(L);
    World* world = eng ? eng->GetWorld() : nullptr;
    if (!world) luaL_error(L, "World unavailable");
    if (std::strcmp(className, "Terrain") == 0) CheckTerrainParent(L, *world, entt::null, parent);

    const entt::entity e = world->CreateInstanceByClassName(className, parent);
    if (e == entt::null) luaL_error(L, "Unable to create Instance of type '%s'", className);
    if (PhysicsWorld* phys = eng->GetPhysics()) phys->SyncEntityHierarchy(*world, e);
    if (parent != entt::null && world->IsValid(parent)) {
        eng->NotifyChildAdded(parent, e);
    }
    PushInstance(L, e);
    return 1;
}

int Instance_FindFirstChild(lua_State* L) {
    const entt::entity self = CheckInstance(L, 1);
    const char* name = luaL_checkstring(L, 2);
    const bool recursive = lua_toboolean(L, 3) != 0;
    World* world = GetEngine(L)->GetWorld();
    if (!world->IsValid(self)) { lua_pushnil(L); return 1; }
    PushInstance(L, world->FindFirstChild(self, name, recursive));
    return 1;
}

int Instance_FindFirstChildOfClass(lua_State* L) {
    const entt::entity self = CheckInstance(L, 1);
    const char* cls = luaL_checkstring(L, 2);
    World* world = GetEngine(L)->GetWorld();
    if (!world->IsValid(self)) { lua_pushnil(L); return 1; }
    PushInstance(L, world->FindFirstChildOfClass(self, cls));
    return 1;
}

int Instance_FindFirstChildWhichIsA(lua_State* L) {
    const entt::entity self = CheckInstance(L, 1);
    const char* cls = luaL_checkstring(L, 2);
    const bool recursive = lua_toboolean(L, 3) != 0;
    World* world = GetEngine(L)->GetWorld();
    if (!world->IsValid(self)) { lua_pushnil(L); return 1; }
    PushInstance(L, world->FindFirstChildWhichIsA(self, cls, recursive));
    return 1;
}

int Instance_FindFirstAncestor(lua_State* L) {
    const entt::entity self = CheckInstance(L, 1);
    const char* name = luaL_checkstring(L, 2);
    World* world = GetEngine(L)->GetWorld();
    if (!world->IsValid(self)) { lua_pushnil(L); return 1; }
    entt::entity curr = world->Registry().get<HierarchyComponent>(self).parent;
    while (curr != entt::null && world->IsValid(curr)) {
        if (world->Registry().get<InstanceComponent>(curr).name == name) {
            PushInstance(L, curr); return 1;
        }
        curr = world->Registry().get<HierarchyComponent>(curr).parent;
    }
    lua_pushnil(L); return 1;
}

int Instance_FindFirstAncestorOfClass(lua_State* L) {
    const entt::entity self = CheckInstance(L, 1);
    const char* cls = luaL_checkstring(L, 2);
    World* world = GetEngine(L)->GetWorld();
    if (!world->IsValid(self)) { lua_pushnil(L); return 1; }
    entt::entity curr = world->Registry().get<HierarchyComponent>(self).parent;
    while (curr != entt::null && world->IsValid(curr)) {
        if (std::strcmp(ClassTypeToString(world->Registry().get<InstanceComponent>(curr).classType), cls) == 0) {
            PushInstance(L, curr); return 1;
        }
        curr = world->Registry().get<HierarchyComponent>(curr).parent;
    }
    lua_pushnil(L); return 1;
}

int Instance_FindFirstAncestorWhichIsA(lua_State* L) {
    const entt::entity self = CheckInstance(L, 1);
    const char* cls = luaL_checkstring(L, 2);
    World* world = GetEngine(L)->GetWorld();
    if (!world->IsValid(self)) { lua_pushnil(L); return 1; }
    entt::entity curr = world->Registry().get<HierarchyComponent>(self).parent;
    while (curr != entt::null && world->IsValid(curr)) {
        if (IsClassA(world->Registry().get<InstanceComponent>(curr).classType, cls)) {
            PushInstance(L, curr); return 1;
        }
        curr = world->Registry().get<HierarchyComponent>(curr).parent;
    }
    lua_pushnil(L); return 1;
}

int Instance_WaitForChild(lua_State* L) {
    const entt::entity self = CheckInstance(L, 1);
    const char* name = luaL_checkstring(L, 2);
    const bool hasTimeout = !lua_isnoneornil(L, 3);
    const double timeout = hasTimeout ? luaL_checknumber(L, 3) : 0.0;

    LuaEngine* eng = GetEngine(L);
    World* world = eng ? eng->GetWorld() : nullptr;
    if (!world || !world->IsValid(self)) luaL_error(L, "Attempt to call WaitForChild on destroyed Instance");

    const entt::entity existing = world->FindFirstChild(self, name, false);
    if (existing != entt::null) {
        PushInstance(L, existing);
        return 1;
    }

    if (!lua_isyieldable(L)) {
        luaL_error(L, "attempt to yield across metamethod/C-call boundary");
    }

    auto token = eng->GetScheduler().SuspendCurrentThread(L);
    eng->AddChildWaiter(self, name, token, hasTimeout);
    if (hasTimeout) {
        eng->GetScheduler().ScheduleWaitTimeout(token, timeout);
    }
    return lua_yield(L, 0);
}

int Instance_GetChildren(lua_State* L) {
    const entt::entity self = CheckInstance(L, 1);
    World* world = GetEngine(L)->GetWorld();
    lua_newtable(L);
    if (!world->IsValid(self)) return 1;
    const auto children = world->GetChildren(self);
    for (size_t i = 0; i < children.size(); ++i) {
        PushInstance(L, children[i]);
        lua_rawseti(L, -2, static_cast<int>(i + 1));
    }
    return 1;
}

int Instance_GetDescendants(lua_State* L) {
    const entt::entity self = CheckInstance(L, 1);
    World* world = GetEngine(L)->GetWorld();
    lua_newtable(L);
    if (!world->IsValid(self)) return 1;
    const auto desc = world->GetDescendants(self);
    for (size_t i = 0; i < desc.size(); ++i) {
        PushInstance(L, desc[i]);
        lua_rawseti(L, -2, static_cast<int>(i + 1));
    }
    return 1;
}

int Instance_ClearAllChildren(lua_State* L) {
    const entt::entity self = CheckInstance(L, 1);
    LuaEngine* eng = GetEngine(L);
    World* world = eng ? eng->GetWorld() : nullptr;
    if (!world || !world->IsValid(self)) return 0;
    for (entt::entity child : world->GetChildren(self)) {
        if (!world->IsProtectedService(child)) {
            eng->DestroyInstanceSubtree(child);
        }
    }
    return 0;
}

int Instance_Destroy(lua_State* L) {
    const entt::entity self = CheckInstance(L, 1);
    LuaEngine* eng = GetEngine(L);
    if (eng) eng->DestroyInstanceSubtree(self);
    return 0;
}

int Instance_Clone(lua_State* L) {
    const entt::entity self = CheckInstance(L, 1);
    LuaEngine* eng = GetEngine(L);
    World* world = eng->GetWorld();
    if (!world->IsValid(self)) { lua_pushnil(L); return 1; }
    const entt::entity cloned = world->CloneEntity(self, entt::null);
    if (cloned != entt::null) eng->RegisterClonedTags(cloned);
    PushInstance(L, cloned);
    return 1;
}

int Instance_AddTag(lua_State* L) {
    const entt::entity self = CheckInstance(L, 1);
    const char* tag = luaL_checkstring(L, 2);
    if (LuaEngine* eng = GetEngine(L)) eng->AddTag(self, tag);
    return 0;
}
int Instance_RemoveTag(lua_State* L) {
    const entt::entity self = CheckInstance(L, 1);
    const char* tag = luaL_checkstring(L, 2);
    if (LuaEngine* eng = GetEngine(L)) eng->RemoveTag(self, tag);
    return 0;
}
int Instance_HasTag(lua_State* L) {
    const entt::entity self = CheckInstance(L, 1);
    const char* tag = luaL_checkstring(L, 2);
    LuaEngine* eng = GetEngine(L);
    lua_pushboolean(L, (eng && eng->HasTag(self, tag)) ? 1 : 0);
    return 1;
}
int Instance_GetTags(lua_State* L) {
    const entt::entity self = CheckInstance(L, 1);
    LuaEngine* eng = GetEngine(L);
    lua_newtable(L);
    if (!eng) return 1;
    const auto tags = eng->GetTags(self);
    for (size_t i = 0; i < tags.size(); ++i) {
        lua_pushlstring(L, tags[i].data(), tags[i].size());
        lua_rawseti(L, -2, static_cast<int>(i + 1));
    }
    return 1;
}

int Instance_IsA(lua_State* L) {
    const entt::entity self = CheckInstance(L, 1);
    const char* target = luaL_checkstring(L, 2);
    World* world = GetEngine(L)->GetWorld();
    if (!world->IsValid(self)) { lua_pushboolean(L, 0); return 1; }
    const auto& inst = world->Registry().get<InstanceComponent>(self);
    lua_pushboolean(L, IsClassA(inst.classType, target) ? 1 : 0);
    return 1;
}

int Instance_IsDescendantOf(lua_State* L) {
    const entt::entity self = CheckInstance(L, 1);
    World* world = GetEngine(L)->GetWorld();
    if (!world->IsValid(self)) { lua_pushboolean(L, 0); return 1; }
    if (lua_isnoneornil(L, 2)) {
        // In Roblox, an instance whose ancestor chain reaches nil (not under DataModel) is descendant of nil
        lua_pushboolean(L, !world->IsDescendantOf(self, world->GetDataModel()) ? 1 : 0);
        return 1;
    }
    const entt::entity ancestor = CheckInstance(L, 2);
    const bool result = (self != ancestor) && world->IsDescendantOf(self, ancestor);
    lua_pushboolean(L, result ? 1 : 0);
    return 1;
}

int Instance_GetFullName(lua_State* L) {
    const entt::entity self = CheckInstance(L, 1);
    World* world = GetEngine(L)->GetWorld();
    if (!world->IsValid(self)) { lua_pushliteral(L, ""); return 1; }
    const std::string full = world->GetFullName(self);
    lua_pushlstring(L, full.data(), full.size());
    return 1;
}

// Instance Attributes (with backwards-compatible overload for ScreenGui 2/3-arg RmlUi DOM methods!)
int Instance_GetAttribute(lua_State* L) {
    const entt::entity self = CheckInstance(L, 1);
    LuaEngine* eng = GetEngine(L);
    World* world = eng ? eng->GetWorld() : nullptr;
    if (!world || !world->IsValid(self)) { lua_pushnil(L); return 1; }

    // Legacy ScreenGui DOM call: hud:GetAttribute(elementId, domAttr)
    if (world->Registry().all_of<ScreenGuiComponent>(self) && lua_gettop(L) >= 3) {
        const char* id   = luaL_checkstring(L, 2);
        const char* attr = luaL_checkstring(L, 3);
        if (eng->GetUi()) {
            if (auto val = eng->GetUi()->GetAttribute(*world, self, id, attr)) {
                lua_pushlstring(L, val->data(), val->size());
                return 1;
            }
        }
        lua_pushnil(L);
        return 1;
    }

    const char* key = luaL_checkstring(L, 2);
    const auto* attrs = world->Registry().try_get<AttributesComponent>(self);
    if (!attrs) { lua_pushnil(L); return 1; }
    auto it = attrs->values.find(key);
    if (it == attrs->values.end()) { lua_pushnil(L); return 1; }
    PushAttributeValue(L, it->second);
    return 1;
}

int Instance_SetAttribute(lua_State* L) {
    const entt::entity self = CheckInstance(L, 1);
    LuaEngine* eng = GetEngine(L);
    World* world = eng ? eng->GetWorld() : nullptr;
    if (!world || !world->IsValid(self)) luaL_error(L, "Attempt to call SetAttribute on destroyed Instance");

    // Legacy ScreenGui DOM call: hud:SetAttribute(elementId, domAttr, domVal)
    if (world->Registry().all_of<ScreenGuiComponent>(self) && lua_gettop(L) >= 4) {
        const char* id   = luaL_checkstring(L, 2);
        const char* attr = luaL_checkstring(L, 3);
        const char* val  = luaL_checkstring(L, 4);
        if (eng->GetUi()) eng->GetUi()->SetAttribute(*world, self, id, attr, val);
        return 0;
    }

    const char* key = luaL_checkstring(L, 2);
    if (lua_isnoneornil(L, 3)) {
        if (auto* attrs = world->Registry().try_get<AttributesComponent>(self)) {
            if (attrs->values.erase(key) > 0) {
                eng->NotifyAttributeChanged(self, key);
            }
        }
        return 0;
    }

    AttributeValue val;
    glm::vec2 v2;
    glm::vec3 v3;
    glm::mat4 cf;
    if (lua_isboolean(L, 3)) {
        val = AttributeValue::MakeBool(lua_toboolean(L, 3) != 0);
    } else if (lua_isnumber(L, 3)) {
        val = AttributeValue::MakeNumber(lua_tonumber(L, 3));
    } else if (lua_type(L, 3) == LUA_TSTRING) {
        size_t len = 0;
        const char* s = lua_tolstring(L, 3, &len);
        val = AttributeValue::MakeString(std::string(s, len));
    } else if (TryGetVector2(L, 3, v2)) {
        val = AttributeValue::MakeVector2(v2);
    } else if (TryGetVector3(L, 3, v3)) {
        val = AttributeValue::MakeVector3(v3);
    } else if (TryGetColor3(L, 3, v3)) {
        val = AttributeValue::MakeColor3(v3);
    } else if (TryGetCFrame(L, 3, cf)) {
        val = AttributeValue::MakeCFrame(cf);
    } else {
        luaL_error(L, "Unsupported Attribute type '%s' for attribute '%s'", luaL_typename(L, 3), key);
    }

    world->Registry().get_or_emplace<AttributesComponent>(self).values[key] = std::move(val);
    eng->NotifyAttributeChanged(self, key);
    return 0;
}

int Instance_GetAttributes(lua_State* L) {
    const entt::entity self = CheckInstance(L, 1);
    World* world = GetEngine(L)->GetWorld();
    lua_newtable(L);
    if (!world->IsValid(self)) return 1;
    const auto* attrs = world->Registry().try_get<AttributesComponent>(self);
    if (!attrs) return 1;
    for (const auto& [k, v] : attrs->values) {
        lua_pushlstring(L, k.data(), k.size());
        PushAttributeValue(L, v);
        lua_rawset(L, -3);
    }
    return 1;
}

int Instance_GetPropertyChangedSignal(lua_State* L) {
    const entt::entity self = CheckInstance(L, 1);
    const char* prop = luaL_checkstring(L, 2);
    LuaEngine* eng = GetEngine(L);
    if (!eng || !eng->GetWorld() || !eng->GetWorld()->IsValid(self)) {
        luaL_error(L, "Attempt to call GetPropertyChangedSignal on destroyed Instance");
    }
    PushSignal(L, SignalKind::PropertyChanged, self, eng->InternKey(prop));
    return 1;
}

int Instance_GetAttributeChangedSignal(lua_State* L) {
    const entt::entity self = CheckInstance(L, 1);
    const char* attr = luaL_checkstring(L, 2);
    LuaEngine* eng = GetEngine(L);
    if (!eng || !eng->GetWorld() || !eng->GetWorld()->IsValid(self)) {
        luaL_error(L, "Attempt to call GetAttributeChangedSignal on destroyed Instance");
    }
    PushSignal(L, SignalKind::AttributeChanged, self, eng->InternKey(attr));
    return 1;
}

int Instance_ApplyImpulse(lua_State* L) {
    const entt::entity self = CheckInstance(L, 1);
    const glm::vec3 impulse = CheckVector3(L, 2);
    LuaEngine* eng = GetEngine(L);
    if (eng->GetWorld()->IsValid(self) && eng->GetPhysics()) eng->GetPhysics()->ApplyImpulse(*eng->GetWorld(), self, impulse);
    return 0;
}

int Instance_PlayAnimation(lua_State* L) {
    const entt::entity self = CheckInstance(L, 1);
    const char* clip = luaL_checkstring(L, 2);
    const float fade  = static_cast<float>(luaL_optnumber(L, 3, 0.2));
    const float speed = static_cast<float>(luaL_optnumber(L, 4, 1.0));
    const bool looped = lua_isnoneornil(L, 5) ? true : (lua_toboolean(L, 5) != 0);
    LuaEngine* eng = GetEngine(L);
    if (eng->GetWorld()->IsValid(self) && eng->GetAnimation()) eng->GetAnimation()->PlayAnimation(*eng->GetWorld(), self, clip, fade, speed, looped);
    return 0;
}

int Instance_StopAnimation(lua_State* L) {
    const entt::entity self = CheckInstance(L, 1);
    const float fade = static_cast<float>(luaL_optnumber(L, 2, 0.2));
    LuaEngine* eng = GetEngine(L);
    if (eng->GetWorld()->IsValid(self) && eng->GetAnimation()) eng->GetAnimation()->StopAnimation(*eng->GetWorld(), self, fade);
    return 0;
}

int Instance_GetAnimations(lua_State* L) {
    const entt::entity self = CheckInstance(L, 1);
    LuaEngine* eng = GetEngine(L);
    lua_newtable(L);
    if (eng->GetWorld()->IsValid(self) && eng->GetAnimation()) {
        const auto clips = eng->GetAnimation()->GetAnimations(*eng->GetWorld(), self);
        for (size_t i = 0; i < clips.size(); ++i) {
            lua_pushlstring(L, clips[i].data(), clips[i].size());
            lua_rawseti(L, -2, static_cast<int>(i + 1));
        }
    }
    return 1;
}

int Instance_SetAnimationSpeed(lua_State* L) {
    const entt::entity self = CheckInstance(L, 1);
    const float speed = static_cast<float>(luaL_checknumber(L, 2));
    LuaEngine* eng = GetEngine(L);
    if (eng->GetWorld()->IsValid(self) && eng->GetAnimation()) eng->GetAnimation()->SetAnimationSpeed(*eng->GetWorld(), self, speed);
    return 0;
}

int Instance_SetFootIK(lua_State* L) {
    const entt::entity self = CheckInstance(L, 1);
    LuaEngine* eng = GetEngine(L);
    if (!eng->GetWorld()->IsValid(self) || !eng->GetAnimation()) return 0;
    if (lua_isnoneornil(L, 2)) {
        eng->GetAnimation()->ClearFootIK(*eng->GetWorld(), self);
        return 0;
    }
    luaL_checktype(L, 2, LUA_TTABLE);

    FootIKConfig cfg;
    auto readBool = [&](int tblIdx, const char* key, bool& dst) {
        lua_getfield(L, tblIdx, key);
        if (!lua_isnil(L, -1)) dst = lua_toboolean(L, -1) != 0;
        lua_pop(L, 1);
    };
    auto readFloat = [&](int tblIdx, const char* key, float& dst) {
        lua_getfield(L, tblIdx, key);
        if (lua_isnumber(L, -1)) dst = static_cast<float>(lua_tonumber(L, -1));
        lua_pop(L, 1);
    };
    auto readString = [&](int tblIdx, const char* key, std::string& dst) {
        lua_getfield(L, tblIdx, key);
        if (lua_isstring(L, -1)) dst = lua_tostring(L, -1);
        lua_pop(L, 1);
    };
    auto readVec3 = [&](int tblIdx, const char* key, glm::vec3& dst) {
        lua_getfield(L, tblIdx, key);
        glm::vec3 v;
        if (TryGetVector3(L, -1, v)) dst = v;
        lua_pop(L, 1);
    };

    readBool(2, "Enabled", cfg.enabled);
    readString(2, "PelvisBone", cfg.pelvisBone);
    readFloat(2, "MaxPelvisDrop", cfg.maxPelvisDrop);
    readFloat(2, "MaxPelvisLift", cfg.maxPelvisLift);
    readFloat(2, "PelvisSmooth", cfg.pelvisSmooth);
    readFloat(2, "FootSmooth", cfg.footSmooth);
    readFloat(2, "NormalSmooth", cfg.normalSmooth);
    readFloat(2, "WeightSmooth", cfg.weightSmooth);
    readFloat(2, "RayUp", cfg.rayUp);
    readFloat(2, "RayDown", cfg.rayDown);
    readFloat(2, "MaxStepUp", cfg.maxStepUp);
    readFloat(2, "MaxStepDown", cfg.maxStepDown);
    readFloat(2, "MinWalkableNormalY", cfg.minWalkableNormalY);
    readFloat(2, "MaxAnkleTiltDeg", cfg.maxAnkleTiltDeg);
    readFloat(2, "Soften", cfg.soften);
    readBool(2, "FootLockEnabled", cfg.footLockEnabled);
    readFloat(2, "FootLockPlantHeight", cfg.footLockPlantHeight);
    readFloat(2, "FootLockReleaseHeight", cfg.footLockReleaseHeight);
    readFloat(2, "FootLockMaxRadius", cfg.footLockMaxRadius);
    readFloat(2, "GroundContactWindow", cfg.groundContactWindow);

    lua_getfield(L, 2, "IgnoreInstances");
    if (lua_istable(L, -1)) {
        const int arrIdx = lua_absindex(L, -1);
        const int n = lua_objlen(L, arrIdx);
        for (int i = 1; i <= n; ++i) {
            lua_rawgeti(L, arrIdx, i);
            entt::entity e = entt::null;
            if (TryGetInstance(L, -1, e) && e != entt::null) {
                cfg.ignoreEntities.push_back(e);
            }
            lua_pop(L, 1);
        }
    }
    lua_pop(L, 1);

    lua_getfield(L, 2, "Legs");
    if (lua_istable(L, -1)) {
        const int arrIdx = lua_absindex(L, -1);
        const int n = lua_objlen(L, arrIdx);
        cfg.legs.reserve(static_cast<size_t>(std::max(0, n)));
        for (int i = 1; i <= n; ++i) {
            lua_rawgeti(L, arrIdx, i);
            if (lua_istable(L, -1)) {
                const int legIdx = lua_absindex(L, -1);
                FootIKLegConfig leg;
                readString(legIdx, "Hip", leg.hipBone);
                readString(legIdx, "Knee", leg.kneeBone);
                readString(legIdx, "Foot", leg.footBone);
                readFloat(legIdx, "SoleHeight", leg.soleHeight);
                readFloat(legIdx, "HeelOffset", leg.heelOffset);
                readFloat(legIdx, "ToeOffset", leg.toeOffset);
                readVec3(legIdx, "FootForwardAxis", leg.footForwardAxis);
                readVec3(legIdx, "KneePoleHint", leg.kneePoleHint);
                cfg.legs.push_back(std::move(leg));
            }
            lua_pop(L, 1);
        }
    }
    lua_pop(L, 1);

    eng->GetAnimation()->SetFootIK(*eng->GetWorld(), self, cfg);
    return 0;
}

int Instance_SetFootIKWeight(lua_State* L) {
    const entt::entity self = CheckInstance(L, 1);
    const float weight = static_cast<float>(luaL_checknumber(L, 2));
    const float lockWeight = lua_isnoneornil(L, 3) ? -1.0f : static_cast<float>(luaL_checknumber(L, 3));
    LuaEngine* eng = GetEngine(L);
    if (eng->GetWorld()->IsValid(self) && eng->GetAnimation()) {
        eng->GetAnimation()->SetFootIKWeight(*eng->GetWorld(), self, weight, lockWeight);
    }
    return 0;
}

int Instance_GetBoneCFrame(lua_State* L) {
    const entt::entity self = CheckInstance(L, 1);
    const char* boneName = luaL_checkstring(L, 2);
    LuaEngine* eng = GetEngine(L);
    glm::mat4 mat(1.0f);
    if (eng->GetWorld()->IsValid(self) && eng->GetAnimation() &&
        eng->GetAnimation()->GetBoneWorldMatrix(*eng->GetWorld(), self, boneName, mat)) {
        for (int c = 0; c < 3; ++c) {
            const float len = glm::length(glm::vec3(mat[c]));
            if (len > 1e-6f) mat[c] = glm::vec4(glm::vec3(mat[c]) / len, 0.0f);
            else mat[c] = glm::vec4(c == 0 ? 1.0f : 0.0f, c == 1 ? 1.0f : 0.0f, c == 2 ? 1.0f : 0.0f, 0.0f);
        }
        PushCFrame(L, mat);
        return 1;
    }
    lua_pushnil(L);
    return 1;
}

int Instance_GetBones(lua_State* L) {
    const entt::entity self = CheckInstance(L, 1);
    LuaEngine* eng = GetEngine(L);
    lua_newtable(L);
    if (eng->GetWorld()->IsValid(self) && eng->GetAnimation()) {
        const auto names = eng->GetAnimation()->GetBoneNames(*eng->GetWorld(), self);
        for (size_t i = 0; i < names.size(); ++i) {
            lua_pushlstring(L, names[i].data(), names[i].size());
            lua_rawseti(L, -2, static_cast<int>(i + 1));
        }
    }
    return 1;
}

int Instance_Play(lua_State* L) {
    const entt::entity self = CheckInstance(L, 1);
    LuaEngine* eng = GetEngine(L); World* w = eng->GetWorld();
    if (!w->IsValid(self)) return 0;
    if (w->Registry().all_of<SoundComponent>(self) && eng->GetAudio()) eng->GetAudio()->Play(*w, self);
    else if (w->Registry().all_of<VfxSystemComponent>(self) && eng->GetVfx()) eng->GetVfx()->Play(*w, self);
    return 0;
}

int Instance_Stop(lua_State* L) {
    const entt::entity self = CheckInstance(L, 1);
    LuaEngine* eng = GetEngine(L); World* w = eng->GetWorld();
    if (!w->IsValid(self)) return 0;
    if (w->Registry().all_of<SoundComponent>(self) && eng->GetAudio()) eng->GetAudio()->Stop(*w, self);
    else if (w->Registry().all_of<VfxSystemComponent>(self) && eng->GetVfx()) eng->GetVfx()->Stop(*w, self);
    return 0;
}

int Instance_Pause(lua_State* L) {
    const entt::entity self = CheckInstance(L, 1);
    LuaEngine* eng = GetEngine(L); World* w = eng->GetWorld();
    if (w->IsValid(self) && w->Registry().all_of<SoundComponent>(self) && eng->GetAudio()) eng->GetAudio()->Pause(*w, self);
    return 0;
}

int Instance_IsPlaying(lua_State* L) {
    const entt::entity self = CheckInstance(L, 1);
    LuaEngine* eng = GetEngine(L); World* w = eng->GetWorld();
    bool p = false;
    if (w->IsValid(self)) {
        if (w->Registry().all_of<SoundComponent>(self) && eng->GetAudio()) p = eng->GetAudio()->IsPlaying(*w, self);
        else if (auto* vfx = w->Registry().try_get<VfxSystemComponent>(self)) p = vfx->playing;
    }
    lua_pushboolean(L, p ? 1 : 0);
    return 1;
}

// The numbers that change a whole effect
struct VfxNumber { const char* name; float VfxSystemComponent::* member; float low, high; };
constexpr VfxNumber kVfxNumbers[] = {
    {"Size", &VfxSystemComponent::sizeScale, 0.01f, 100.0f},     {"Speed", &VfxSystemComponent::speedScale, 0.0f, 10.0f},
    {"Amount", &VfxSystemComponent::amountScale, 0.0f, 100.0f},  {"Brightness", &VfxSystemComponent::brightness, 0.0f, 100.0f},
    {"TintStrength", &VfxSystemComponent::tintStrength, 0.0f, 1.0f},
};
const VfxNumber* FindVfxNumber(const char* name) {
    for (const VfxNumber& n : kVfxNumbers) if (std::strcmp(n.name, name) == 0) return &n;
    return nullptr;
}

int Instance_VfxClear(lua_State* L) {
    const entt::entity self = CheckInstance(L, 1);
    LuaEngine* eng = GetEngine(L);
    if (eng->GetVfx() && eng->GetWorld()->IsValid(self)) eng->GetVfx()->Clear(*eng->GetWorld(), self);
    return 0;
}

int Instance_VfxBurst(lua_State* L) {
    const entt::entity self = CheckInstance(L, 1);
    const int count = luaL_checkinteger(L, 2);
    const char* name = luaL_optstring(L, 3, "");
    LuaEngine* eng = GetEngine(L);
    if (eng->GetVfx() && eng->GetWorld()->IsValid(self)) eng->GetVfx()->Burst(*eng->GetWorld(), self, count, name);
    return 0;
}

int Instance_VfxSetParam(lua_State* L) {
    const entt::entity self = CheckInstance(L, 1);
    const char* name = luaL_checkstring(L, 2);
    VfxParamValue val; glm::vec3 v;
    if (lua_isnumber(L, 3)) val = VfxParamValue::MakeFloat(static_cast<float>(lua_tonumber(L, 3)));
    else if (TryGetVector3(L, 3, v)) val = VfxParamValue::MakeVector3(v);
    else if (TryGetColor3(L, 3, v))  val = VfxParamValue::MakeColor3(v);
    else luaL_error(L, "SetParam expects number, Vector3, or Color3");

    LuaEngine* eng = GetEngine(L);
    if (eng->GetVfx() && eng->GetWorld()->IsValid(self)) eng->GetVfx()->SetParam(*eng->GetWorld(), self, name, val);
    return 0;
}

int Instance_VfxSetTarget(lua_State* L) {
    const entt::entity self = CheckInstance(L, 1);
    LuaEngine* eng = GetEngine(L);
    glm::vec3 position; glm::mat4 cf; entt::entity target = entt::null;
    if (!eng->GetVfx() || !eng->GetWorld()->IsValid(self)) return 0;
    if (TryGetVector3(L, 2, position)) eng->GetVfx()->SetTarget(*eng->GetWorld(), self, position);
    else if (TryGetCFrame(L, 2, cf)) eng->GetVfx()->SetTarget(*eng->GetWorld(), self, glm::vec3(cf[3]));
    else if (lua_isnoneornil(L, 2) || TryGetInstance(L, 2, target)) eng->GetVfx()->SetTarget(*eng->GetWorld(), self, target);
    else luaL_error(L, "SetTarget expects Instance, Vector3, CFrame, or nil");
    return 0;
}

int Instance_VfxSetLayerEnabled(lua_State* L) {
    const entt::entity self = CheckInstance(L, 1);
    const char* name = luaL_checkstring(L, 2);
    luaL_checktype(L, 3, LUA_TBOOLEAN);
    LuaEngine* eng = GetEngine(L);
    if (eng->GetVfx() && eng->GetWorld()->IsValid(self) && !eng->GetVfx()->SetLayerEnabled(*eng->GetWorld(), self, name, lua_toboolean(L, 3) != 0))
        luaL_error(L, "VfxSystem has no layer named \"%s\"", name);
    return 0;
}

// ScreenGui RmlUi DOM methods
int ScreenGui_SetText(lua_State* L) {
    const entt::entity self = CheckInstance(L, 1);
    const char* id = luaL_checkstring(L, 2);
    const char* txt = luaL_checkstring(L, 3);
    LuaEngine* eng = GetEngine(L);
    if (eng->GetUi()) eng->GetUi()->SetText(*eng->GetWorld(), self, id, txt);
    return 0;
}

int ScreenGui_SetProperty(lua_State* L) {
    const entt::entity self = CheckInstance(L, 1);
    const char* id = luaL_checkstring(L, 2);
    const char* prop = luaL_checkstring(L, 3);
    const char* val = luaL_checkstring(L, 4);
    LuaEngine* eng = GetEngine(L);
    if (eng->GetUi()) eng->GetUi()->SetProperty(*eng->GetWorld(), self, id, prop, val);
    return 0;
}

int ScreenGui_SetClass(lua_State* L) {
    const entt::entity self = CheckInstance(L, 1);
    const char* id = luaL_checkstring(L, 2);
    const char* cls = luaL_checkstring(L, 3);
    const bool active = lua_toboolean(L, 4) != 0;
    LuaEngine* eng = GetEngine(L);
    if (eng->GetUi()) eng->GetUi()->SetClass(*eng->GetWorld(), self, id, cls, active);
    return 0;
}

int ScreenGui_SetVisible(lua_State* L) {
    const entt::entity self = CheckInstance(L, 1);
    const char* id = luaL_checkstring(L, 2);
    const bool visible = lua_toboolean(L, 3) != 0;
    LuaEngine* eng = GetEngine(L);
    if (eng->GetUi()) eng->GetUi()->SetVisible(*eng->GetWorld(), self, id, visible);
    return 0;
}

int ScreenGui_OnClick(lua_State* L) {
    const entt::entity self = CheckInstance(L, 1);
    const char* id = luaL_checkstring(L, 2);
    luaL_checktype(L, 3, LUA_TFUNCTION);
    LuaEngine* eng = GetEngine(L);
    if (eng->GetUi()) eng->GetUi()->RegisterDomEvent(*eng->GetWorld(), self, id, true);
    const int fnRef = lua_ref(L, 3);
    PushConnection(L, eng->AddConnection(SignalKind::UiClick, self, fnRef, eng->InternKey(id), false));
    return 1;
}

int ScreenGui_OnHover(lua_State* L) {
    const entt::entity self = CheckInstance(L, 1);
    const char* id = luaL_checkstring(L, 2);
    luaL_checktype(L, 3, LUA_TFUNCTION);
    LuaEngine* eng = GetEngine(L);
    if (eng->GetUi()) eng->GetUi()->RegisterDomEvent(*eng->GetWorld(), self, id, false);
    const int fnRef = lua_ref(L, 3);
    PushConnection(L, eng->AddConnection(SignalKind::UiHover, self, fnRef, eng->InternKey(id), false));
    return 1;
}

int SoundService_PlayOneShot(lua_State* L) {
    const entt::entity self = CheckInstance(L, 1);
    LuaEngine* eng = GetEngine(L);
    World* world = eng->GetWorld();
    if (self != world->GetSoundService()) luaL_error(L, "PlayOneShot must be called on SoundService");

    std::string audioPath;
    float baseVolume = 1.0f;
    float basePitch  = 1.0f;

    // Accept either a Sound Instance (SoundService:PlayOneShot(SoundService.Slash, ...))
    // OR a friendly SFX name / path ("Slash", "anime_slash", "assets/audio/anime_slash.wav")!
    entt::entity soundEnt = entt::null;
    if (TryGetInstance(L, 2, soundEnt) && world->IsValid(soundEnt)) {
        if (const auto* sc = world->Registry().try_get<SoundComponent>(soundEnt)) {
            audioPath  = sc->audioPath;
            baseVolume = sc->volume;
            basePitch  = sc->pitch;
        }
    } else {
        const char* nameOrPath = luaL_checkstring(L, 2);
        // Check if a named Sound child lives inside SoundService (e.g. SoundService.ParryClang)
        const entt::entity namedSound = world->FindFirstChild(world->GetSoundService(), nameOrPath, true);
        if (namedSound != entt::null && world->Registry().all_of<SoundComponent>(namedSound)) {
            const auto& sc = world->Registry().get<SoundComponent>(namedSound);
            audioPath  = sc.audioPath;
            baseVolume = sc.volume;
            basePitch  = sc.pitch;
        } else {
            audioPath = nameOrPath;
        }
    }

    const bool hasVol   = !lua_isnoneornil(L, 3);
    const bool hasPitch = !lua_isnoneornil(L, 4);
    const float volume  = hasVol   ? (static_cast<float>(luaL_checknumber(L, 3)) * baseVolume) : baseVolume;
    const float pitch   = hasPitch ? (static_cast<float>(luaL_checknumber(L, 4)) * basePitch)  : basePitch;

    std::optional<glm::vec3> posOpt;
    if (!lua_isnoneornil(L, 5)) {
        glm::vec3 p; glm::mat4 cf;
        if (TryGetVector3(L, 5, p)) posOpt = p;
        else if (TryGetCFrame(L, 5, cf)) posOpt = glm::vec3(cf[3]);
        else luaL_error(L, "PlayOneShot position must be Vector3, CFrame, or nil");
    }
    if (!audioPath.empty()) {
        if (AudioEngine* aud = eng->GetAudio()) aud->PlayOneShot(world, audioPath, volume, pitch, posOpt);
    }
    return 0;
}

// -----------------------------------------------------------------------------
// Terrain
// -----------------------------------------------------------------------------

TerrainSurface CheckTerrain(lua_State* L, const char* method) {
    const entt::entity self = CheckInstance(L, 1);
    World* world = GetEngine(L)->GetWorld();
    const auto* terrain = world->IsValid(self) ? world->Registry().try_get<TerrainComponent>(self) : nullptr;
    if (!terrain) luaL_error(L, "%s must be called on a Terrain", method);
    return TerrainSurface(*terrain, glm::vec3(world->GetWorldMatrix(self)[3]));
}

int Terrain_GetHeightAt(lua_State* L) {
    const TerrainSurface surface = CheckTerrain(L, "GetHeightAt");
    lua_pushnumber(L, surface.HeightAt(static_cast<float>(luaL_checknumber(L, 2)), static_cast<float>(luaL_checknumber(L, 3))));
    return 1;
}

int Terrain_GetNormalAt(lua_State* L) {
    const TerrainSurface surface = CheckTerrain(L, "GetNormalAt");
    PushVector3(L, surface.NormalAt(static_cast<float>(luaL_checknumber(L, 2)), static_cast<float>(luaL_checknumber(L, 3))));
    return 1;
}

void SetWaterLevel(lua_State* L, entt::entity self, int arg) {
    const float level = static_cast<float>(luaL_checknumber(L, arg));
    if (!std::isfinite(level)) luaL_error(L, "WaterLevel must be a finite number");
    LuaEngine* eng = GetEngine(L);
    eng->GetWorld()->Registry().get<TerrainComponent>(self).waterLevel = level;
    eng->NotifyPropertyChanged(self, "WaterLevel");
}

int Terrain_SetWaterLevel(lua_State* L) {
    CheckTerrain(L, "SetWaterLevel");
    SetWaterLevel(L, CheckInstance(L, 1), 2);
    return 0;
}

int Workspace_Raycast(lua_State* L) {
    const entt::entity self = CheckInstance(L, 1);
    const glm::vec3 origin = CheckVector3(L, 2), direction = CheckVector3(L, 3);
    LuaEngine* eng = GetEngine(L); World* world = eng->GetWorld();
    if (self != world->GetWorkspace()) luaL_error(L, "Raycast must be called on Workspace");
    if (!eng->GetPhysics()) { lua_pushnil(L); return 1; }

    SpatialFilter filter;
    const bool hasFilter = TryGetSpatialParams(L, 4, kMtRaycastParams, filter);
    auto hit = eng->GetPhysics()->Raycast(*world, origin, direction, hasFilter ? &filter : nullptr);
    if (!hit) { lua_pushnil(L); return 1; }
    lua_newtable(L);
    PushInstance(L, hit->entity); lua_setfield(L, -2, "Instance");
    PushVector3(L, hit->position); lua_setfield(L, -2, "Position");
    PushVector3(L, hit->normal);   lua_setfield(L, -2, "Normal");
    lua_pushnumber(L, static_cast<double>(hit->distance)); lua_setfield(L, -2, "Distance");
    return 1;
}

// Other names for the same thing: Roblox's, and those of versions before materials
const char* PartFieldAlias(const char* key) {
    if (!strcmp(key,"Reflectance") || !strcmp(key,"Reflectivity")) return "Clearcoat";
    if (!strcmp(key,"FresnelStrength")) return "SpecularStrength";
    return key;
}

template<class T> void PushField(lua_State* L,const T& x,const char* name) {
    if constexpr(std::is_same_v<T,glm::vec3>) {
        if (IsDirectionField(name)) PushVector3(L,x); else PushColor3(L,x);
    } else if constexpr(std::is_same_v<T,std::string>) lua_pushstring(L,x.c_str());
    else if constexpr(std::is_same_v<T,bool>) lua_pushboolean(L,x);
    else lua_pushnumber(L,x);
}
// The last version's names of lighting settings, so its scripts keep running
const char* LightingFieldAlias(const char* key) {
    if (!strcmp(key,"SilverLining")) return "CloudSilverLining";
    if (!strcmp(key,"AOEnabled"))    return "SSAOEnabled";
    if (!strcmp(key,"AOStrength"))   return "SSAOIntensity";
    if (!strcmp(key,"AORadius"))     return "SSAORadius";
    if (!strcmp(key,"AOColor"))      return "SSAOColor";
    return key;
}
template<class T> void SetFieldValue(lua_State* L,T& x,const char* name,double lo,double hi) {
    if constexpr(std::is_same_v<T,glm::vec3>) {
        if (IsDirectionField(name)) {
            auto dir=CheckVector3(L,3);
            if(glm::dot(dir,dir)>1e-9f) x=glm::normalize(dir);
        } else x=CheckColor3(L,3);
    } else if constexpr(std::is_same_v<T,std::string>) x=luaL_checkstring(L,3);
    else if constexpr(std::is_same_v<T,bool>) x=lua_toboolean(L,3)!=0;
    else {
        double v=luaL_checknumber(L,3);
        if(std::isfinite(v)) x=static_cast<T>(std::clamp(v,lo,hi));
    }
}

int Workspace_GetPartBoundsInBox(lua_State* L) {
    const entt::entity self = CheckInstance(L, 1);
    const glm::mat4 cframe  = CheckCFrame(L, 2);
    const glm::vec3 size    = CheckVector3(L, 3);
    LuaEngine* eng = GetEngine(L); World* world = eng->GetWorld();
    if (self != world->GetWorkspace()) luaL_error(L, "GetPartBoundsInBox must be called on Workspace");

    lua_newtable(L);
    if (!eng->GetPhysics()) return 1;

    SpatialFilter filter;
    const bool hasFilter = TryGetSpatialParams(L, 4, kMtOverlapParams, filter);
    const auto hits = eng->GetPhysics()->GetPartBoundsInBox(*world, cframe, size, hasFilter ? &filter : nullptr);
    for (size_t i = 0; i < hits.size(); ++i) {
        PushInstance(L, hits[i]);
        lua_rawseti(L, -2, static_cast<int>(i + 1));
    }
    return 1;
}

int Workspace_GetPartBoundsInRadius(lua_State* L) {
    const entt::entity self = CheckInstance(L, 1);
    const glm::vec3 position = CheckVector3(L, 2);
    const float radius = static_cast<float>(luaL_checknumber(L, 3));
    LuaEngine* eng = GetEngine(L); World* world = eng->GetWorld();
    if (self != world->GetWorkspace()) luaL_error(L, "GetPartBoundsInRadius must be called on Workspace");

    lua_newtable(L);
    if (!eng->GetPhysics()) return 1;

    SpatialFilter filter;
    const bool hasFilter = TryGetSpatialParams(L, 4, kMtOverlapParams, filter);
    const auto hits = eng->GetPhysics()->GetPartBoundsInRadius(*world, position, radius, hasFilter ? &filter : nullptr);
    for (size_t i = 0; i < hits.size(); ++i) {
        PushInstance(L, hits[i]);
        lua_rawseti(L, -2, static_cast<int>(i + 1));
    }
    return 1;
}

int Instance_GetService(lua_State* L) {
    const entt::entity self = CheckInstance(L, 1);
    const char* s = luaL_checkstring(L, 2);
    World* w = GetEngine(L)->GetWorld();
    if (self != w->GetDataModel()) luaL_error(L, "GetService can only be called on game");
    if (std::strcmp(s, "Workspace") == 0)         { PushInstance(L, w->GetWorkspace()); return 1; }
    if (std::strcmp(s, "Lighting") == 0)          { PushInstance(L, w->GetLighting()); return 1; }
    if (std::strcmp(s, "SoundService") == 0)      { PushInstance(L, w->GetSoundService()); return 1; }
    if (std::strcmp(s, "StarterGui") == 0)        { PushInstance(L, w->GetStarterGui()); return 1; }
    if (std::strcmp(s, "ReplicatedStorage") == 0) { PushInstance(L, w->GetReplicatedStorage()); return 1; }
    if (std::strcmp(s, "ServerStorage") == 0)     { PushInstance(L, w->GetServerStorage()); return 1; }
    if (std::strcmp(s, "RunService") == 0)        { PushRunService(L); return 1; }
    if (std::strcmp(s, "TweenService") == 0)      { PushTweenService(L); return 1; }
    if (std::strcmp(s, "Debris") == 0)            { PushDebris(L); return 1; }
    if (std::strcmp(s, "CollectionService") == 0) { PushCollectionService(L); return 1; }
    if (std::strcmp(s, "VfxService") == 0)         { PushVfxService(L); return 1; }
    if (std::strcmp(s, "DestructionService") == 0) { PushDestructionService(L); return 1; }
    if (std::strcmp(s, "UserInputService") == 0)  { PushUserInputService(L); return 1; }
    luaL_error(L, "Unknown service '%s'", s); return 0;
}

int Instance_Index(lua_State* L) {
    const entt::entity self = CheckInstance(L, 1);
    const char* key = luaL_checkstring(L, 2);
    LuaEngine* eng = GetEngine(L);
    World* world = eng->GetWorld();
    if (!world->IsValid(self)) luaL_error(L, "Attempt to index destroyed Instance");

    auto& reg = world->Registry();
    const auto& inst = reg.get<InstanceComponent>(self);

    // Core Instance methods
    if (std::strcmp(key, "FindFirstChild") == 0)              { lua_pushcfunction(L, Instance_FindFirstChild, "Instance.FindFirstChild"); return 1; }
    if (std::strcmp(key, "FindFirstChildOfClass") == 0)       { lua_pushcfunction(L, Instance_FindFirstChildOfClass, "Instance.FindFirstChildOfClass"); return 1; }
    if (std::strcmp(key, "FindFirstChildWhichIsA") == 0)      { lua_pushcfunction(L, Instance_FindFirstChildWhichIsA, "Instance.FindFirstChildWhichIsA"); return 1; }
    if (std::strcmp(key, "FindFirstAncestor") == 0)           { lua_pushcfunction(L, Instance_FindFirstAncestor, "Instance.FindFirstAncestor"); return 1; }
    if (std::strcmp(key, "FindFirstAncestorOfClass") == 0)    { lua_pushcfunction(L, Instance_FindFirstAncestorOfClass, "Instance.FindFirstAncestorOfClass"); return 1; }
    if (std::strcmp(key, "FindFirstAncestorWhichIsA") == 0)   { lua_pushcfunction(L, Instance_FindFirstAncestorWhichIsA, "Instance.FindFirstAncestorWhichIsA"); return 1; }
    if (std::strcmp(key, "WaitForChild") == 0)                { lua_pushcfunction(L, Instance_WaitForChild, "Instance.WaitForChild"); return 1; }
    if (std::strcmp(key, "GetChildren") == 0)                 { lua_pushcfunction(L, Instance_GetChildren, "Instance.GetChildren"); return 1; }
    if (std::strcmp(key, "GetDescendants") == 0)              { lua_pushcfunction(L, Instance_GetDescendants, "Instance.GetDescendants"); return 1; }
    if (std::strcmp(key, "ClearAllChildren") == 0)            { lua_pushcfunction(L, Instance_ClearAllChildren, "Instance.ClearAllChildren"); return 1; }
    if (std::strcmp(key, "Destroy") == 0)                     { lua_pushcfunction(L, Instance_Destroy, "Instance.Destroy"); return 1; }
    if (std::strcmp(key, "Clone") == 0)                       { lua_pushcfunction(L, Instance_Clone, "Instance.Clone"); return 1; }
    if (std::strcmp(key, "IsA") == 0)                         { lua_pushcfunction(L, Instance_IsA, "Instance.IsA"); return 1; }
    if (std::strcmp(key, "IsDescendantOf") == 0)              { lua_pushcfunction(L, Instance_IsDescendantOf, "Instance.IsDescendantOf"); return 1; }
    if (std::strcmp(key, "GetFullName") == 0)                 { lua_pushcfunction(L, Instance_GetFullName, "Instance.GetFullName"); return 1; }
    if (std::strcmp(key, "GetAttribute") == 0)                { lua_pushcfunction(L, Instance_GetAttribute, "Instance.GetAttribute"); return 1; }
    if (std::strcmp(key, "SetAttribute") == 0)                { lua_pushcfunction(L, Instance_SetAttribute, "Instance.SetAttribute"); return 1; }
    if (std::strcmp(key, "GetAttributes") == 0)               { lua_pushcfunction(L, Instance_GetAttributes, "Instance.GetAttributes"); return 1; }
    if (std::strcmp(key, "GetPropertyChangedSignal") == 0)    { lua_pushcfunction(L, Instance_GetPropertyChangedSignal, "Instance.GetPropertyChangedSignal"); return 1; }
    if (std::strcmp(key, "GetAttributeChangedSignal") == 0)   { lua_pushcfunction(L, Instance_GetAttributeChangedSignal, "Instance.GetAttributeChangedSignal"); return 1; }
    if (std::strcmp(key, "AddTag") == 0)                      { lua_pushcfunction(L, Instance_AddTag, "Instance.AddTag"); return 1; }
    if (std::strcmp(key, "RemoveTag") == 0)                   { lua_pushcfunction(L, Instance_RemoveTag, "Instance.RemoveTag"); return 1; }
    if (std::strcmp(key, "HasTag") == 0)                      { lua_pushcfunction(L, Instance_HasTag, "Instance.HasTag"); return 1; }
    if (std::strcmp(key, "GetTags") == 0)                     { lua_pushcfunction(L, Instance_GetTags, "Instance.GetTags"); return 1; }

    // Core Instance events
    if (std::strcmp(key, "ChildAdded") == 0)       { PushSignal(L, SignalKind::ChildAdded, self); return 1; }
    if (std::strcmp(key, "ChildRemoved") == 0)     { PushSignal(L, SignalKind::ChildRemoved, self); return 1; }
    if (std::strcmp(key, "Destroying") == 0)       { PushSignal(L, SignalKind::Destroying, self); return 1; }
    if (std::strcmp(key, "AttributeChanged") == 0) { PushSignal(L, SignalKind::AttributeChanged, self, 0); return 1; }

    // Subsystem methods
    if (std::strcmp(key, "ApplyImpulse") == 0)      { lua_pushcfunction(L, Instance_ApplyImpulse, "Instance.ApplyImpulse"); return 1; }
    if (std::strcmp(key, "PlayAnimation") == 0)     { lua_pushcfunction(L, Instance_PlayAnimation, "MeshPart.PlayAnimation"); return 1; }
    if (std::strcmp(key, "StopAnimation") == 0)     { lua_pushcfunction(L, Instance_StopAnimation, "MeshPart.StopAnimation"); return 1; }
    if (std::strcmp(key, "GetAnimations") == 0)     { lua_pushcfunction(L, Instance_GetAnimations, "MeshPart.GetAnimations"); return 1; }
    if (std::strcmp(key, "SetAnimationSpeed") == 0) { lua_pushcfunction(L, Instance_SetAnimationSpeed, "MeshPart.SetAnimationSpeed"); return 1; }
    if (std::strcmp(key, "SetFootIK") == 0)         { lua_pushcfunction(L, Instance_SetFootIK, "MeshPart.SetFootIK"); return 1; }
    if (std::strcmp(key, "SetFootIKWeight") == 0)   { lua_pushcfunction(L, Instance_SetFootIKWeight, "MeshPart.SetFootIKWeight"); return 1; }
    if (std::strcmp(key, "GetBoneCFrame") == 0)     { lua_pushcfunction(L, Instance_GetBoneCFrame, "MeshPart.GetBoneCFrame"); return 1; }
    if (std::strcmp(key, "GetBones") == 0)          { lua_pushcfunction(L, Instance_GetBones, "MeshPart.GetBones"); return 1; }
    if (std::strcmp(key, "Play") == 0)              { lua_pushcfunction(L, Instance_Play, "Instance.Play"); return 1; }
    if (std::strcmp(key, "Stop") == 0)              { lua_pushcfunction(L, Instance_Stop, "Instance.Stop"); return 1; }
    if (std::strcmp(key, "Pause") == 0)             { lua_pushcfunction(L, Instance_Pause, "Sound.Pause"); return 1; }
    if (std::strcmp(key, "IsPlaying") == 0)         { lua_pushcfunction(L, Instance_IsPlaying, "Sound.IsPlaying"); return 1; }
    if (std::strcmp(key, "Clear") == 0)             { lua_pushcfunction(L, Instance_VfxClear, "VfxSystem.Clear"); return 1; }
    if (std::strcmp(key, "Burst") == 0)             { lua_pushcfunction(L, Instance_VfxBurst, "VfxSystem.Burst"); return 1; }
    if (std::strcmp(key, "SetParam") == 0)          { lua_pushcfunction(L, Instance_VfxSetParam, "VfxSystem.SetParam"); return 1; }
    if (std::strcmp(key, "SetTarget") == 0)         { lua_pushcfunction(L, Instance_VfxSetTarget, "VfxSystem.SetTarget"); return 1; }
    if (std::strcmp(key, "SetLayerEnabled") == 0)   { lua_pushcfunction(L, Instance_VfxSetLayerEnabled, "VfxSystem.SetLayerEnabled"); return 1; }
    if (std::strcmp(key, "SetText") == 0)           { lua_pushcfunction(L, ScreenGui_SetText, "ScreenGui.SetText"); return 1; }
    if (std::strcmp(key, "SetProperty") == 0)       { lua_pushcfunction(L, ScreenGui_SetProperty, "ScreenGui.SetProperty"); return 1; }
    if (std::strcmp(key, "SetClass") == 0)          { lua_pushcfunction(L, ScreenGui_SetClass, "ScreenGui.SetClass"); return 1; }
    if (std::strcmp(key, "SetVisible") == 0)        { lua_pushcfunction(L, ScreenGui_SetVisible, "ScreenGui.SetVisible"); return 1; }
    if (std::strcmp(key, "OnClick") == 0)           { lua_pushcfunction(L, ScreenGui_OnClick, "ScreenGui.OnClick"); return 1; }
    if (std::strcmp(key, "OnHover") == 0)           { lua_pushcfunction(L, ScreenGui_OnHover, "ScreenGui.OnHover"); return 1; }

    if ((std::strcmp(key, "PlayOneShot") == 0 || std::strcmp(key, "PlaySound") == 0) && self == world->GetSoundService()) {
        lua_pushcfunction(L, SoundService_PlayOneShot, "SoundService.PlayOneShot"); return 1;
    }
    if (std::strcmp(key, "Raycast") == 0 && self == world->GetWorkspace()) {
        lua_pushcfunction(L, Workspace_Raycast, "Workspace.Raycast"); return 1;
    }
    if (std::strcmp(key, "GetPartBoundsInBox") == 0 && self == world->GetWorkspace()) {
        lua_pushcfunction(L, Workspace_GetPartBoundsInBox, "Workspace.GetPartBoundsInBox"); return 1;
    }
    if (std::strcmp(key, "GetPartBoundsInRadius") == 0 && self == world->GetWorkspace()) {
        lua_pushcfunction(L, Workspace_GetPartBoundsInRadius, "Workspace.GetPartBoundsInRadius"); return 1;
    }
    if (std::strcmp(key, "CurrentCamera") == 0 && self == world->GetWorkspace()) { PushCamera(L); return 1; }
    if (std::strcmp(key, "Terrain") == 0 && self == world->GetWorkspace()) { // Whatever its Name is
        if (const entt::entity terrain = FindTerrain(*world); terrain != entt::null) { PushInstance(L, terrain); return 1; }
    }
    if (std::strcmp(key, "GetService") == 0 && self == world->GetDataModel()) {
        lua_pushcfunction(L, Instance_GetService, "DataModel.GetService"); return 1;
    }

    if (std::strcmp(key, "Name") == 0)      { lua_pushlstring(L, inst.name.data(), inst.name.size()); return 1; }
    if (std::strcmp(key, "ClassName") == 0) { lua_pushstring(L, ClassTypeToString(inst.classType)); return 1; }
    if (std::strcmp(key, "Parent") == 0)    { PushInstance(L, reg.get<HierarchyComponent>(self).parent); return 1; }

    if (self == world->GetDataModel()) {
        if (std::strcmp(key, "Workspace") == 0)         { PushInstance(L, world->GetWorkspace()); return 1; }
        if (std::strcmp(key, "Lighting") == 0)          { PushInstance(L, world->GetLighting()); return 1; }
        if (std::strcmp(key, "SoundService") == 0)      { PushInstance(L, world->GetSoundService()); return 1; }
        if (std::strcmp(key, "StarterGui") == 0)        { PushInstance(L, world->GetStarterGui()); return 1; }
        if (std::strcmp(key, "ReplicatedStorage") == 0) { PushInstance(L, world->GetReplicatedStorage()); return 1; }
        if (std::strcmp(key, "ServerStorage") == 0)     { PushInstance(L, world->GetServerStorage()); return 1; }
        if (std::strcmp(key, "RunService") == 0)        { PushRunService(L); return 1; }
        if (std::strcmp(key, "TweenService") == 0)      { PushTweenService(L); return 1; }
        if (std::strcmp(key, "Debris") == 0)            { PushDebris(L); return 1; }
        if (std::strcmp(key, "CollectionService") == 0) { PushCollectionService(L); return 1; }
        if (std::strcmp(key, "VfxService") == 0)         { PushVfxService(L); return 1; }
        if (std::strcmp(key, "DestructionService") == 0) { PushDestructionService(L); return 1; }
        if (std::strcmp(key, "UserInputService") == 0)  { PushUserInputService(L); return 1; }
    }

    if (auto* sg = reg.try_get<ScreenGuiComponent>(self)) {
        if (std::strcmp(key, "DocumentPath") == 0) { lua_pushlstring(L, sg->documentPath.data(), sg->documentPath.size()); return 1; }
        if (std::strcmp(key, "Enabled") == 0)      { lua_pushboolean(L, sg->enabled ? 1 : 0); return 1; }
        if (std::strcmp(key, "ZIndex") == 0)       { lua_pushinteger(L, sg->zIndex); return 1; }
    }

    if (auto* ss = reg.try_get<SoundServiceComponent>(self)) {
        if (std::strcmp(key, "MasterVolume") == 0) { lua_pushnumber(L, ss->masterVolume); return 1; }
        if (std::strcmp(key, "BGMVolume") == 0)    { lua_pushnumber(L, ss->bgmVolume); return 1; }
        if (std::strcmp(key, "SFXVolume") == 0)    { lua_pushnumber(L, ss->sfxVolume); return 1; }
        if (std::strcmp(key, "VoiceVolume") == 0)  { lua_pushnumber(L, ss->voiceVolume); return 1; }
    }

    if (auto* snd = reg.try_get<SoundComponent>(self)) {
        if (std::strcmp(key, "AudioPath") == 0 || std::strcmp(key, "SoundId") == 0) {
            lua_pushlstring(L, snd->audioPath.data(), snd->audioPath.size()); return 1;
        }
        if (std::strcmp(key, "Volume") == 0)      { lua_pushnumber(L, snd->volume); return 1; }
        if (std::strcmp(key, "Pitch") == 0)       { lua_pushnumber(L, snd->pitch); return 1; }
        if (std::strcmp(key, "Looped") == 0)      { lua_pushboolean(L, snd->looped ? 1 : 0); return 1; }
        if (std::strcmp(key, "Playing") == 0)     { lua_pushboolean(L, (eng->GetAudio() ? eng->GetAudio()->IsPlaying(*world, self) : snd->playing) ? 1 : 0); return 1; }
        if (std::strcmp(key, "PlayOnStart") == 0) { lua_pushboolean(L, snd->playOnStart ? 1 : 0); return 1; }
        if (std::strcmp(key, "Spatial3D") == 0)   { lua_pushboolean(L, snd->spatial3D ? 1 : 0); return 1; }
        if (std::strcmp(key, "MinDistance") == 0) { lua_pushnumber(L, snd->minDistance); return 1; }
        if (std::strcmp(key, "MaxDistance") == 0) { lua_pushnumber(L, snd->maxDistance); return 1; }
        if (std::strcmp(key, "Group") == 0)       { lua_pushlstring(L, snd->group.data(), snd->group.size()); return 1; }
    }

    if (auto* obj = reg.try_get<LightingComponent>(self)) {
        key = LightingFieldAlias(key);
#define FIELD(T,m,N,g,l,h,d) if (!std::strcmp(key,#N)) { PushField(L,obj->m,#N); return 1; }
#include "engine/ecs/Lighting.inc"
#undef FIELD
    }
    if (auto* obj = reg.try_get<LightComponent>(self)) {
#define FIELD(T,m,N,g,l,h,d) if (!std::strcmp(key,#N)) { PushField(L,obj->m,#N); return 1; }
#include "engine/ecs/Light.inc"
#undef FIELD
    }
    if (auto* obj = reg.try_get<PartComponent>(self)) {
        if (!strcmp(key,"Material"))    { PushEnumItem(L, EnumGroup::Material, FindMaterial(obj->material).value); return 1; }
        if (!strcmp(key,"SurfaceType")) { lua_pushstring(L, obj->material.c_str()); return 1; }
        if (!strcmp(key,"Smoothness") || !strcmp(key,"Glossiness")) { lua_pushnumber(L, 1.0 - obj->roughness); return 1; }
        key = PartFieldAlias(key);
#define FIELD(T,m,N,g,l,h,d) if (!std::strcmp(key,#N)) { PushField(L,obj->m,#N); return 1; }
#include "engine/ecs/Surface.inc"
#undef FIELD
    }

    if (auto* terrain = reg.try_get<TerrainComponent>(self)) {
        if (std::strcmp(key, "GetHeightAt") == 0)   { lua_pushcfunction(L, Terrain_GetHeightAt, "Terrain.GetHeightAt"); return 1; }
        if (std::strcmp(key, "GetNormalAt") == 0)   { lua_pushcfunction(L, Terrain_GetNormalAt, "Terrain.GetNormalAt"); return 1; }
        if (std::strcmp(key, "SetWaterLevel") == 0) { lua_pushcfunction(L, Terrain_SetWaterLevel, "Terrain.SetWaterLevel"); return 1; }
        if (std::strcmp(key, "WaterLevel") == 0)    { lua_pushnumber(L, terrain->waterLevel); return 1; }
        if (std::strcmp(key, "WaterEnabled") == 0)  { lua_pushboolean(L, terrain->waterEnabled ? 1 : 0); return 1; }
        if (std::strcmp(key, "WorldSize") == 0)     { lua_pushnumber(L, terrain->worldSize); return 1; }
        if (std::strcmp(key, "MaxHeight") == 0)     { lua_pushnumber(L, terrain->maxHeight); return 1; }
        if (std::strcmp(key, "Touched") == 0)       { PushSignal(L, SignalKind::Touched, self); return 1; }
    }

    if (auto* vfx = reg.try_get<VfxSystemComponent>(self)) {
        if (std::strcmp(key, "AttachBone") == 0) { lua_pushlstring(L, vfx->attachBone.data(), vfx->attachBone.size()); return 1; }
        if (std::strcmp(key, "PresetPath") == 0) { lua_pushlstring(L, vfx->presetPath.data(), vfx->presetPath.size()); return 1; }
        if (std::strcmp(key, "Playing") == 0)    { lua_pushboolean(L, vfx->playing ? 1 : 0); return 1; }
        if (std::strcmp(key, "Looping") == 0)    { lua_pushboolean(L, vfx->looping ? 1 : 0); return 1; }
        if (std::strcmp(key, "Tint") == 0)       { PushColor3(L, vfx->tint); return 1; }
        if (const VfxNumber* n = FindVfxNumber(key)) { lua_pushnumber(L, vfx->*n->member); return 1; }
    }

    if (auto* tr = reg.try_get<TransformComponent>(self)) {
        if (std::strcmp(key, "Position") == 0) { PushVector3(L, glm::vec3(world->GetWorldMatrix(self)[3])); return 1; }
        if (std::strcmp(key, "Rotation") == 0 || std::strcmp(key, "Orientation") == 0) {
            PushVector3(L, glm::degrees(EulerXYZFromMat3(glm::mat3(world->GetWorldMatrix(self))))); return 1;
        }
        if (std::strcmp(key, "CFrame") == 0) { PushCFrame(L, world->GetWorldMatrix(self)); return 1; }
        if (std::strcmp(key, "Size") == 0)   { PushVector3(L, tr->size); return 1; }
    }

    if (auto* part = reg.try_get<PartComponent>(self)) {
        if (std::strcmp(key, "Color") == 0)            { PushColor3(L, part->color); return 1; }
        if (std::strcmp(key, "Transparency") == 0)     { lua_pushnumber(L, part->transparency); return 1; }
        if (std::strcmp(key, "Shape") == 0)            { PushEnumItem(L, EnumGroup::PartType, part->shape); return 1; }
        if (std::strcmp(key, "Locked") == 0)           { lua_pushboolean(L, part->locked ? 1 : 0); return 1; }
        if (std::strcmp(key, "CustomVertShader") == 0) { lua_pushlstring(L, part->customVertPath.data(), part->customVertPath.size()); return 1; }
        if (std::strcmp(key, "CustomFragShader") == 0) { lua_pushlstring(L, part->customFragPath.data(), part->customFragPath.size()); return 1; }
    }

    if (auto* mp = reg.try_get<MeshPartComponent>(self)) {
        if (std::strcmp(key, "MeshPath") == 0) { lua_pushlstring(L, mp->meshPath.data(), mp->meshPath.size()); return 1; }
    }

    if (auto* phys = reg.try_get<PhysicsBodyComponent>(self)) {
        if (std::strcmp(key, "Anchored") == 0)    { lua_pushboolean(L, phys->anchored ? 1 : 0); return 1; }
        if (std::strcmp(key, "CanCollide") == 0)  { lua_pushboolean(L, phys->canCollide ? 1 : 0); return 1; }
        if (std::strcmp(key, "Friction") == 0)    { lua_pushnumber(L, phys->friction); return 1; }
        if (std::strcmp(key, "Restitution") == 0) { lua_pushnumber(L, phys->restitution); return 1; }
        if (std::strcmp(key, "AssemblyLinearVelocity") == 0 || std::strcmp(key, "Velocity") == 0) { PushVector3(L, phys->linearVelocity); return 1; }
        if (std::strcmp(key, "AssemblyAngularVelocity") == 0) { PushVector3(L, phys->angularVelocity); return 1; }
        if (std::strcmp(key, "Touched") == 0) { PushSignal(L, SignalKind::Touched, self); return 1; }
    }

    if (auto* sc = reg.try_get<ScriptComponent>(self)) {
        if (std::strcmp(key, "Source") == 0)  { lua_pushlstring(L, sc->source.data(), sc->source.size()); return 1; }
        if (std::strcmp(key, "Enabled") == 0) { lua_pushboolean(L, sc->enabled ? 1 : 0); return 1; }
    }

    const entt::entity child = world->FindFirstChild(self, key, false);
    if (child != entt::null) { PushInstance(L, child); return 1; }
    lua_pushnil(L); return 1;
}

int Instance_NewIndex(lua_State* L) {
    const entt::entity self = CheckInstance(L, 1);
    const char* key = luaL_checkstring(L, 2);
    LuaEngine* eng = GetEngine(L);
    World* world = eng->GetWorld();
    PhysicsWorld* physWorld = eng->GetPhysics();

    if (!world->IsValid(self)) luaL_error(L, "Attempt to modify destroyed Instance");
    auto& reg = world->Registry();

    if (std::strcmp(key, "Name") == 0) {
        if (!world->IsProtectedService(self)) {
            const char* newName = luaL_checkstring(L, 3);
            auto& nameField = reg.get<InstanceComponent>(self).name;
            if (nameField != newName) {
                nameField = newName;
                eng->NotifyNameChanged(self, nameField);
            }
        }
        return 0;
    }
    if (std::strcmp(key, "Parent") == 0) {
        const entt::entity newParent = CheckInstance(L, 3, true);
        const entt::entity oldParent = reg.get<HierarchyComponent>(self).parent;
        if (oldParent == newParent) return 0;
        if (reg.all_of<TerrainComponent>(self)) CheckTerrainParent(L, *world, self, newParent);

        if (world->SetParent(self, newParent, false)) {
            if (physWorld) physWorld->SyncEntityHierarchy(*world, self);
            eng->NotifyPropertyChanged(self, "Parent");
            if (oldParent != entt::null && world->IsValid(oldParent)) {
                eng->NotifyChildRemoved(oldParent, self);
            }
            if (newParent != entt::null && world->IsValid(newParent)) {
                eng->NotifyChildAdded(newParent, self);
            }
        }
        return 0;
    }

    if (auto* sg = reg.try_get<ScreenGuiComponent>(self)) {
        if (std::strcmp(key, "DocumentPath") == 0) { sg->documentPath = luaL_checkstring(L, 3); eng->NotifyPropertyChanged(self, "DocumentPath"); return 0; }
        if (std::strcmp(key, "Enabled") == 0)      { sg->enabled      = lua_toboolean(L, 3) != 0; eng->NotifyPropertyChanged(self, "Enabled"); return 0; }
        if (std::strcmp(key, "ZIndex") == 0)       { sg->zIndex       = luaL_checkinteger(L, 3); eng->NotifyPropertyChanged(self, "ZIndex"); return 0; }
    }

    if (auto* ss = reg.try_get<SoundServiceComponent>(self)) {
        if (std::strcmp(key, "MasterVolume") == 0) { ss->masterVolume = std::clamp(static_cast<float>(luaL_checknumber(L, 3)), 0.0f, 2.0f); eng->NotifyPropertyChanged(self, "MasterVolume"); return 0; }
        if (std::strcmp(key, "BGMVolume") == 0)    { ss->bgmVolume    = std::clamp(static_cast<float>(luaL_checknumber(L, 3)), 0.0f, 2.0f); eng->NotifyPropertyChanged(self, "BGMVolume"); return 0; }
        if (std::strcmp(key, "SFXVolume") == 0)    { ss->sfxVolume    = std::clamp(static_cast<float>(luaL_checknumber(L, 3)), 0.0f, 2.0f); eng->NotifyPropertyChanged(self, "SFXVolume"); return 0; }
        if (std::strcmp(key, "VoiceVolume") == 0)  { ss->voiceVolume  = std::clamp(static_cast<float>(luaL_checknumber(L, 3)), 0.0f, 2.0f); eng->NotifyPropertyChanged(self, "VoiceVolume"); return 0; }
    }

    if (auto* snd = reg.try_get<SoundComponent>(self)) {
        if (std::strcmp(key, "AudioPath") == 0 || std::strcmp(key, "SoundId") == 0) {
            snd->audioPath = luaL_checkstring(L, 3);
            eng->NotifyPropertyChanged(self, "AudioPath");
            eng->NotifyPropertyChanged(self, "SoundId");
            return 0;
        }
        if (std::strcmp(key, "Volume") == 0)      { snd->volume      = std::max(0.0f, static_cast<float>(luaL_checknumber(L, 3))); eng->NotifyPropertyChanged(self, "Volume"); return 0; }
        if (std::strcmp(key, "Pitch") == 0)       { snd->pitch       = std::clamp(static_cast<float>(luaL_checknumber(L, 3)), 0.1f, 4.0f); eng->NotifyPropertyChanged(self, "Pitch"); return 0; }
        if (std::strcmp(key, "Looped") == 0)      { snd->looped      = lua_toboolean(L, 3) != 0; eng->NotifyPropertyChanged(self, "Looped"); return 0; }
        if (std::strcmp(key, "PlayOnStart") == 0) { snd->playOnStart = lua_toboolean(L, 3) != 0; eng->NotifyPropertyChanged(self, "PlayOnStart"); return 0; }
        if (std::strcmp(key, "Spatial3D") == 0)   { snd->spatial3D   = lua_toboolean(L, 3) != 0; eng->NotifyPropertyChanged(self, "Spatial3D"); return 0; }
        if (std::strcmp(key, "MinDistance") == 0) { snd->minDistance = std::max(0.1f, static_cast<float>(luaL_checknumber(L, 3))); eng->NotifyPropertyChanged(self, "MinDistance"); return 0; }
        if (std::strcmp(key, "MaxDistance") == 0) { snd->maxDistance = std::max(0.2f, static_cast<float>(luaL_checknumber(L, 3))); eng->NotifyPropertyChanged(self, "MaxDistance"); return 0; }
        if (std::strcmp(key, "Group") == 0)       { snd->group       = luaL_checkstring(L, 3); eng->NotifyPropertyChanged(self, "Group"); return 0; }
        if (std::strcmp(key, "Playing") == 0) {
            const bool p = lua_toboolean(L, 3) != 0;
            if (AudioEngine* aud = eng->GetAudio()) { if (p) aud->Play(*world, self); else aud->Stop(*world, self); }
            else snd->playing = p;
            eng->NotifyPropertyChanged(self, "Playing");
            return 0;
        }
    }

    if (auto* obj = reg.try_get<LightingComponent>(self)) {
        key = LightingFieldAlias(key);
#define FIELD(T,m,N,g,l,h,d) if (!std::strcmp(key,#N)) { SetFieldValue(L,obj->m,#N,l,h); if (!std::strcmp(key,"ClockTime") || !std::strcmp(key,"SunAzimuth")) obj->UpdateSun(); eng->NotifyPropertyChanged(self, #N); return 0; }
#include "engine/ecs/Lighting.inc"
#undef FIELD
    }
    if (auto* obj = reg.try_get<LightComponent>(self)) {
#define FIELD(T,m,N,g,l,h,d) if (!std::strcmp(key,#N)) { SetFieldValue(L,obj->m,#N,l,h); eng->NotifyPropertyChanged(self, #N); return 0; }
#include "engine/ecs/Light.inc"
#undef FIELD
    }
    if (auto* obj = reg.try_get<PartComponent>(self)) {
        if (!strcmp(key,"Material") || !strcmp(key,"SurfaceType")) {
            int value = 0;
            const MaterialInfo* material = nullptr;
            if (TryGetEnumItem(L, 3, EnumGroup::Material, value)) material = FindMaterial(value);
            else if (lua_type(L, 3) == LUA_TSTRING && IsMaterialName(lua_tostring(L, 3))) material = &FindMaterial(lua_tostring(L, 3));
            if (!material) luaL_error(L, "Material must be an Enum.Material, such as Enum.Material.Wood");
            ApplyMaterial(*obj, *material);
            eng->NotifyPropertyChanged(self, "Material");
            return 0;
        }
        if (!strcmp(key,"Smoothness") || !strcmp(key,"Glossiness")) {
            obj->roughness = 1.0f - std::clamp(static_cast<float>(luaL_checknumber(L, 3)), 0.0f, 1.0f);
            eng->NotifyPropertyChanged(self, "Roughness");
            return 0;
        }
        key = PartFieldAlias(key);
#define FIELD(T,m,N,g,l,h,d) if (!std::strcmp(key,#N)) { SetFieldValue(L,obj->m,#N,l,h); eng->NotifyPropertyChanged(self, #N); return 0; }
#include "engine/ecs/Surface.inc"
#undef FIELD
    }

    if (auto* terrain = reg.try_get<TerrainComponent>(self)) {
        if (std::strcmp(key, "WaterLevel") == 0)   { SetWaterLevel(L, self, 3); return 0; }
        if (std::strcmp(key, "WaterEnabled") == 0) { terrain->waterEnabled = lua_toboolean(L, 3) != 0; eng->NotifyPropertyChanged(self, "WaterEnabled"); return 0; }
        if (std::strcmp(key, "WorldSize") == 0 || std::strcmp(key, "MaxHeight") == 0) luaL_error(L, "%s of a Terrain is read-only", key);
    }

    if (auto* vfx = reg.try_get<VfxSystemComponent>(self)) {
        if (const VfxNumber* n = FindVfxNumber(key)) {
            vfx->*n->member = std::clamp(static_cast<float>(luaL_checknumber(L, 3)), n->low, n->high);
            eng->NotifyPropertyChanged(self, n->name);
            return 0;
        }
        if (std::strcmp(key, "Tint") == 0) {
            vfx->tint = glm::clamp(CheckColor3(L, 3), glm::vec3(0.0f), glm::vec3(1.0f));
            if (vfx->tintStrength <= 0.0f) { vfx->tintStrength = 1.0f; eng->NotifyPropertyChanged(self, "TintStrength"); } // Or the color would not show
            eng->NotifyPropertyChanged(self, "Tint");
            return 0;
        }
        if (std::strcmp(key, "AttachBone") == 0) { vfx->attachBone = luaL_checkstring(L, 3); eng->NotifyPropertyChanged(self, "AttachBone"); return 0; }
        if (std::strcmp(key, "Looping") == 0)    { vfx->looping = lua_toboolean(L, 3) != 0; eng->NotifyPropertyChanged(self, "Looping"); return 0; }
        if (std::strcmp(key, "Playing") == 0) {
            const bool p = lua_toboolean(L, 3) != 0;
            if (eng->GetVfx()) { if (p) eng->GetVfx()->Play(*world, self); else eng->GetVfx()->Stop(*world, self); }
            else vfx->playing = p;
            eng->NotifyPropertyChanged(self, "Playing");
            return 0;
        }
        if (std::strcmp(key, "PresetPath") == 0) {
            VfxSystemComponent loaded;
            if (LoadVfxPresetFile(luaL_checkstring(L, 3), loaded)) {
                loaded.attachBone = vfx->attachBone; *vfx = std::move(loaded);
                if (eng->GetVfx()) eng->GetVfx()->Reset(*world, self);
                eng->NotifyPropertyChanged(self, "PresetPath");
            }
            return 0;
        }
    }

    if (auto* tr = reg.try_get<TransformComponent>(self)) {
        if (std::strcmp(key, "Position") == 0) {
            const glm::vec3 np = CheckVector3(L, 3);
            const glm::quat rot = glm::normalize(glm::quat_cast(glm::mat3(world->GetWorldMatrix(self))));
            world->SetWorldTransform(self, np, rot);
            if (physWorld) physWorld->SyncEntityTransform(*world, self, false);
            eng->NotifyPropertyChanged(self, "Position");
            eng->NotifyPropertyChanged(self, "CFrame");
            return 0;
        }
        if (std::strcmp(key, "Rotation") == 0 || std::strcmp(key, "Orientation") == 0) {
            const glm::vec3 deg = CheckVector3(L, 3);
            const glm::mat4 wm = world->GetWorldMatrix(self);
            const glm::quat rot = glm::normalize(glm::quat_cast(glm::mat3(Mat4FromEulerXYZ(glm::radians(deg.x), glm::radians(deg.y), glm::radians(deg.z)))));
            world->SetWorldTransform(self, glm::vec3(wm[3]), rot);
            if (physWorld) physWorld->SyncEntityTransform(*world, self, false);
            eng->NotifyPropertyChanged(self, "Orientation");
            eng->NotifyPropertyChanged(self, "Rotation");
            eng->NotifyPropertyChanged(self, "CFrame");
            return 0;
        }
        if (std::strcmp(key, "CFrame") == 0) {
            const glm::mat4 cf = CheckCFrame(L, 3);
            world->SetWorldTransform(self, glm::vec3(cf[3]), glm::normalize(glm::quat_cast(glm::mat3(cf))));
            if (physWorld) physWorld->SyncEntityTransform(*world, self, false);
            eng->NotifyPropertyChanged(self, "CFrame");
            eng->NotifyPropertyChanged(self, "Position");
            return 0;
        }
        if (std::strcmp(key, "Size") == 0) {
            tr->size = glm::max(CheckVector3(L, 3), glm::vec3(0.05f));
            if (physWorld) physWorld->SyncEntityTransform(*world, self, true);
            eng->NotifyPropertyChanged(self, "Size");
            return 0;
        }
    }

    if (auto* part = reg.try_get<PartComponent>(self)) {
        if (std::strcmp(key, "Color") == 0)            { part->color = CheckColor3(L, 3); eng->NotifyPropertyChanged(self, "Color"); return 0; }
        if (std::strcmp(key, "Transparency") == 0)     { part->transparency = std::clamp(static_cast<float>(luaL_checknumber(L, 3)), 0.0f, 1.0f); eng->NotifyPropertyChanged(self, "Transparency"); return 0; }
        if (std::strcmp(key, "Locked") == 0)           { part->locked = lua_toboolean(L, 3) != 0; eng->NotifyPropertyChanged(self, "Locked"); return 0; }
        if (std::strcmp(key, "CustomVertShader") == 0) { part->customVertPath = luaL_checkstring(L, 3); eng->NotifyPropertyChanged(self, "CustomVertShader"); return 0; }
        if (std::strcmp(key, "CustomFragShader") == 0) { part->customFragPath = luaL_checkstring(L, 3); eng->NotifyPropertyChanged(self, "CustomFragShader"); return 0; }
        if (std::strcmp(key, "Shape") == 0) {
            int val = 1;
            if (TryGetEnumItem(L, 3, EnumGroup::PartType, val)) {
                part->shape = val;
            } else if (lua_isstring(L, 3)) {
                const char* s = lua_tostring(L, 3);
                if (std::strcmp(s, "Ball") == 0) part->shape = 0;
                else if (std::strcmp(s, "Block") == 0) part->shape = 1;
                else if (std::strcmp(s, "Cylinder") == 0) part->shape = 2;
                else if (std::strcmp(s, "Wedge") == 0) part->shape = 3;
                else luaL_error(L, "Invalid PartType '%s'", s);
            } else {
                luaL_typeerror(L, 3, "Enum.PartType");
            }
            eng->NotifyPropertyChanged(self, "Shape");
            return 0;
        }
    }

    if (auto* mp = reg.try_get<MeshPartComponent>(self)) {
        if (std::strcmp(key, "MeshPath") == 0) {
            mp->meshPath = luaL_checkstring(L, 3);
            if (eng->GetAnimation()) eng->GetAnimation()->PreloadMesh(mp->meshPath);
            if (physWorld) physWorld->SyncEntityTransform(*world, self, true);
            eng->NotifyPropertyChanged(self, "MeshPath");
            return 0;
        }
    }

    if (auto* phys = reg.try_get<PhysicsBodyComponent>(self)) {
        if (std::strcmp(key, "Anchored") == 0)    { phys->anchored = lua_toboolean(L, 3) != 0; if (physWorld) physWorld->SyncEntityPhysicsProps(*world, self); eng->NotifyPropertyChanged(self, "Anchored"); return 0; }
        if (std::strcmp(key, "CanCollide") == 0)  { phys->canCollide = lua_toboolean(L, 3) != 0; if (physWorld) physWorld->SyncEntityPhysicsProps(*world, self); eng->NotifyPropertyChanged(self, "CanCollide"); return 0; }
        if (std::strcmp(key, "Friction") == 0)    { phys->friction = std::max(0.0f, static_cast<float>(luaL_checknumber(L, 3))); if (physWorld) physWorld->SyncEntityPhysicsProps(*world, self); eng->NotifyPropertyChanged(self, "Friction"); return 0; }
        if (std::strcmp(key, "Restitution") == 0) { phys->restitution = std::clamp(static_cast<float>(luaL_checknumber(L, 3)), 0.0f, 1.0f); if (physWorld) physWorld->SyncEntityPhysicsProps(*world, self); eng->NotifyPropertyChanged(self, "Restitution"); return 0; }
        if (std::strcmp(key, "AssemblyLinearVelocity") == 0 || std::strcmp(key, "Velocity") == 0) {
            phys->linearVelocity = CheckVector3(L, 3);
            if (physWorld) physWorld->SyncEntityPhysicsProps(*world, self);
            eng->NotifyPropertyChanged(self, "AssemblyLinearVelocity");
            eng->NotifyPropertyChanged(self, "Velocity");
            return 0;
        }
        if (std::strcmp(key, "AssemblyAngularVelocity") == 0) {
            phys->angularVelocity = CheckVector3(L, 3);
            if (physWorld) physWorld->SyncEntityPhysicsProps(*world, self);
            eng->NotifyPropertyChanged(self, "AssemblyAngularVelocity");
            return 0;
        }
    }

    if (auto* sc = reg.try_get<ScriptComponent>(self)) {
        if (std::strcmp(key, "Source") == 0)  { sc->source = luaL_checkstring(L, 3); eng->NotifyPropertyChanged(self, "Source"); return 0; }
        if (std::strcmp(key, "Enabled") == 0) { sc->enabled = lua_toboolean(L, 3) != 0; eng->NotifyPropertyChanged(self, "Enabled"); return 0; }
    }

    luaL_error(L, "'%s' is not a writable property of %s",
               key, ClassTypeToString(reg.get<InstanceComponent>(self).classType));
    return 0;
}

int Instance_Eq(lua_State* L) { lua_pushboolean(L, CheckInstance(L, 1) == CheckInstance(L, 2) ? 1 : 0); return 1; }

int Instance_ToString(lua_State* L) {
    const entt::entity self = CheckInstance(L, 1);
    World* w = GetEngine(L)->GetWorld();
    if (!w->IsValid(self)) { lua_pushstring(L, "<Destroyed Instance>"); return 1; }
    const auto& n = w->Registry().get<InstanceComponent>(self).name;
    lua_pushlstring(L, n.data(), n.size()); return 1;
}

} // namespace

// -----------------------------------------------------------------------------
// LuaEngine Lifecycle, Signals, Waiters, Module Cache & Event Dispatch
// -----------------------------------------------------------------------------

LuaEngine::~LuaEngine() { Stop(); }

uint32_t LuaEngine::InternKey(std::string_view key) {
    if (key.empty()) return 0;
    std::string s(key);
    auto it = m_keyToId.find(s);
    if (it != m_keyToId.end()) return it->second;
    const uint32_t id = m_nextKeyId++;
    m_keyToId.emplace(std::move(s), id);
    return id;
}

int LuaEngine::AddConnection(SignalKind kind, entt::entity owner, int fnRef, uint32_t keyId, bool once) {
    const int id = m_nextConnId++;
    m_connections.push_back(SignalConnection{id, fnRef, kind, owner, keyId, once, true});
    return id;
}

void LuaEngine::AddSignalWaiter(SignalKind kind, entt::entity owner, uint32_t keyId, TaskScheduler::WaitToken token) {
    m_signalWaiters.push_back(SignalWaiter{token, kind, owner, keyId});
}

void LuaEngine::AddChildWaiter(entt::entity parent, std::string childName, TaskScheduler::WaitToken token, bool hasTimeout) {
    m_childWaiters.push_back(ChildWaiter{token, parent, std::move(childName), m_scheduler.Clock(), hasTimeout, false});
}

void LuaEngine::Disconnect(int id) {
    for (auto& c : m_connections) {
        if (c.id == id && c.connected) {
            c.connected = false;
            if (m_L && c.fnRef != LUA_NOREF) lua_unref(m_L, c.fnRef);
            c.fnRef = LUA_NOREF;
            return;
        }
    }
}

bool LuaEngine::IsConnected(int id) const {
    for (const auto& c : m_connections) {
        if (c.id == id) return c.connected;
    }
    return false;
}

void LuaEngine::DisconnectOwnedBy(entt::entity entity) {
    for (auto& c : m_connections) {
        if (c.connected && c.owner == entity) {
            c.connected = false;
            if (m_L && c.fnRef != LUA_NOREF) lua_unref(m_L, c.fnRef);
            c.fnRef = LUA_NOREF;
        }
    }
    m_signalWaiters.erase(
        std::remove_if(m_signalWaiters.begin(), m_signalWaiters.end(),
                       [entity](const SignalWaiter& w) { return w.owner == entity; }),
        m_signalWaiters.end()
    );
    m_childWaiters.erase(
        std::remove_if(m_childWaiters.begin(), m_childWaiters.end(),
                       [entity](const ChildWaiter& w) { return w.parent == entity; }),
        m_childWaiters.end()
    );
}

void LuaEngine::OnThreadCancelled(lua_State* co) {
    m_signalWaiters.erase(
        std::remove_if(m_signalWaiters.begin(), m_signalWaiters.end(),
                       [co](const SignalWaiter& w) { return w.token.co == co; }),
        m_signalWaiters.end()
    );
    m_childWaiters.erase(
        std::remove_if(m_childWaiters.begin(), m_childWaiters.end(),
                       [co](const ChildWaiter& w) { return w.token.co == co; }),
        m_childWaiters.end()
    );
    for (auto it = m_loadingModules.begin(); it != m_loadingModules.end(); ) {
        if (it->second == co) it = m_loadingModules.erase(it);
        else ++it;
    }
}

void LuaEngine::PruneDisconnected() {
    if (m_dispatchDepth > 0) return;
    m_connections.erase(
        std::remove_if(m_connections.begin(), m_connections.end(),
                       [](const SignalConnection& c) { return !c.connected; }),
        m_connections.end()
    );
    m_signalWaiters.erase(
        std::remove_if(m_signalWaiters.begin(), m_signalWaiters.end(),
                       [this](const SignalWaiter& w) { return !m_scheduler.IsWaiterActive(w.token); }),
        m_signalWaiters.end()
    );
    m_childWaiters.erase(
        std::remove_if(m_childWaiters.begin(), m_childWaiters.end(),
                       [this](const ChildWaiter& w) { return !m_scheduler.IsWaiterActive(w.token); }),
        m_childWaiters.end()
    );
}

void LuaEngine::FireSignal(
    SignalKind kind,
    entt::entity owner,
    uint32_t keyId,
    const std::function<int(lua_State*)>& pushArgs
) {
    if (!m_L) return;

    ++m_dispatchDepth;

    // 1. Snapshot matching connection IDs
    std::vector<int> connIds;
    for (const auto& c : m_connections) {
        if (c.connected && c.kind == kind && c.owner == owner && c.keyId == keyId) {
            connIds.push_back(c.id);
        }
    }

    // 2. Extract matching Signal:Wait() waiters immediately so they wake only once
    std::vector<TaskScheduler::WaitToken> waiters;
    for (auto it = m_signalWaiters.begin(); it != m_signalWaiters.end(); ) {
        if (it->kind == kind && it->owner == owner && it->keyId == keyId) {
            if (m_scheduler.IsWaiterActive(it->token)) {
                waiters.push_back(it->token);
            }
            it = m_signalWaiters.erase(it);
        } else {
            ++it;
        }
    }

    // 3. Dispatch connected callbacks in yieldable pooled coroutines
    for (int id : connIds) {
        if (!m_L) break;
        int fnRef = LUA_NOREF;
        bool wasOnce = false;
        for (auto& c : m_connections) {
            if (c.id == id && c.connected) {
                fnRef   = c.fnRef;
                wasOnce = c.once;
                if (wasOnce) {
                    c.connected = false;
                    c.fnRef     = LUA_NOREF; // Keep fnRef alive until DispatchCallback finishes!
                }
                break;
            }
        }
        if (fnRef == LUA_NOREF) continue;

        m_scheduler.DispatchCallback(fnRef, pushArgs);

        if (wasOnce && m_L) {
            lua_unref(m_L, fnRef);
        }
    }

    // 4. Resume Signal:Wait() coroutines with fired arguments
    for (const auto& token : waiters) {
        if (!m_L) break;
        m_scheduler.ResumeWaiter(token, pushArgs);
    }

    --m_dispatchDepth;
    PruneDisconnected();
}

void LuaEngine::WakeChildWaiters(entt::entity parent, entt::entity child) {
    if (!m_L || !m_world || !m_world->IsValid(parent) || !m_world->IsValid(child)) return;
    if (m_childWaiters.empty()) return;

    const std::string& name = m_world->Registry().get<InstanceComponent>(child).name;
    std::vector<TaskScheduler::WaitToken> matched;

    for (auto it = m_childWaiters.begin(); it != m_childWaiters.end(); ) {
        if (!m_scheduler.IsWaiterActive(it->token)) {
            it = m_childWaiters.erase(it);
        } else if (it->parent == parent && it->childName == name) {
            matched.push_back(it->token);
            it = m_childWaiters.erase(it);
        } else {
            ++it;
        }
    }

    for (const auto& token : matched) {
        if (!m_L) break;
        m_scheduler.DeferWaiter(token, [child](lua_State* co) {
            PushInstance(co, child);
            return 1;
        });
    }
}

void LuaEngine::CheckInfiniteYieldWarnings() {
    if (!m_L || !m_world || m_childWaiters.empty()) return;
    const double now = m_scheduler.Clock();
    for (auto& w : m_childWaiters) {
        if (!w.hasTimeout && !w.warnedInfiniteYield && (now - w.startTime) >= 5.0 && m_scheduler.IsWaiterActive(w.token)) {
            w.warnedInfiniteYield = true;
            const std::string parentName = m_world->IsValid(w.parent) ? m_world->GetFullName(w.parent) : "<Destroyed>";
            Logger::Warn("Infinite yield possible on '" + parentName + ":WaitForChild(\"" + w.childName + "\")'");
        }
    }
}

void LuaEngine::NotifyChildAdded(entt::entity parent, entt::entity child) {
    if (!m_L || !m_world || !m_world->IsValid(parent) || !m_world->IsValid(child)) return;
    WakeChildWaiters(parent, child);
    FireSignal(SignalKind::ChildAdded, parent, 0, [child](lua_State* co) {
        PushInstance(co, child);
        return 1;
    });
}

void LuaEngine::NotifyChildRemoved(entt::entity parent, entt::entity child) {
    if (!m_L || !m_world || !m_world->IsValid(parent)) return;
    FireSignal(SignalKind::ChildRemoved, parent, 0, [child](lua_State* co) {
        PushInstance(co, child);
        return 1;
    });
}

void LuaEngine::NotifyNameChanged(entt::entity entity, std::string_view /*newName*/) {
    if (!m_L || !m_world || !m_world->IsValid(entity)) return;
    NotifyPropertyChanged(entity, "Name");
    const entt::entity parent = m_world->Registry().get<HierarchyComponent>(entity).parent;
    if (parent != entt::null && m_world->IsValid(parent)) {
        WakeChildWaiters(parent, entity);
    }
}

void LuaEngine::NotifyPropertyChanged(entt::entity entity, std::string_view propName) {
    if (!m_L || (m_connections.empty() && m_signalWaiters.empty())) return;
    auto it = m_keyToId.find(std::string(propName));
    if (it == m_keyToId.end()) return;
    FireSignal(SignalKind::PropertyChanged, entity, it->second, [](lua_State*) { return 0; });
}

void LuaEngine::NotifyAttributeChanged(entt::entity entity, std::string_view attrName) {
    if (!m_L || (m_connections.empty() && m_signalWaiters.empty())) return;
    std::string nameCopy(attrName);
    FireSignal(SignalKind::AttributeChanged, entity, 0, [&nameCopy](lua_State* co) {
        lua_pushlstring(co, nameCopy.data(), nameCopy.size());
        return 1;
    });
    auto it = m_keyToId.find(nameCopy);
    if (it != m_keyToId.end()) {
        FireSignal(SignalKind::AttributeChanged, entity, it->second, [](lua_State*) { return 0; });
    }
}

void LuaEngine::DestroyInstanceSubtree(entt::entity entity) {
    if (!m_world || !m_world->IsValid(entity) || m_world->IsProtectedService(entity)) return;

    const entt::entity oldParent = m_world->Registry().get<HierarchyComponent>(entity).parent;

    // Collect entire subtree pre-order while all entities are still valid
    std::vector<entt::entity> subtree;
    subtree.push_back(entity);
    const auto desc = m_world->GetDescendants(entity);
    subtree.insert(subtree.end(), desc.begin(), desc.end());

    // 1. Fire Destroying on every entity in the subtree while still valid
    if (m_L) {
        for (entt::entity e : subtree) {
            if (m_world->IsValid(e)) {
                FireSignal(SignalKind::Destroying, e, 0, [](lua_State*) { return 0; });
            }
        }
    }

    // 2. Cancel active tweens, remove CollectionService tags, and disconnect owned connections
    std::vector<TweenCompletionEvent> cancelledTweens;
    for (entt::entity e : subtree) {
        m_tweens.CancelForEntity(e, cancelledTweens);
        RemoveEntityFromTagBuckets(e);
        DisconnectOwnedBy(e);
    }
    for (const auto& ev : cancelledTweens) {
        FireTweenCompleted(ev.tweenId, ev.state);
    }

    // 3. Fire ChildRemoved on oldParent before actual ECS destruction so listeners can still read child.Name
    if (m_L && oldParent != entt::null && m_world->IsValid(oldParent) && m_world->IsValid(entity)) {
        NotifyChildRemoved(oldParent, entity);
    }

    // 4. Clean up physics & audio, then destroy ECS subtree
    for (entt::entity e : subtree) {
        if (!m_world->IsValid(e)) continue;
        if (m_physics) m_physics->SyncEntityDestroyed(e);
        if (m_audio)   m_audio->Stop(*m_world, e);
    }
    if (m_world->IsValid(entity)) {
        m_world->DestroyEntity(entity);
    }
    PruneDisconnected();
}

void LuaEngine::RegisterClonedTags(entt::entity root) {
    if (!m_world || !m_world->IsValid(root)) return;
    std::vector<entt::entity> entities;
    entities.push_back(root);
    const auto desc = m_world->GetDescendants(root);
    entities.insert(entities.end(), desc.begin(), desc.end());

    for (entt::entity e : entities) {
        const auto* tc = m_world->Registry().try_get<TagsComponent>(e);
        if (!tc) continue;
        for (const std::string& tag : tc->tags) {
            auto& bucket = m_tagBuckets[tag];
            if (std::find(bucket.begin(), bucket.end(), e) == bucket.end()) {
                bucket.push_back(e);
            }
            if (m_L) {
                FireSignal(SignalKind::TagAdded, entt::null, InternKey(tag), [e](lua_State* co) {
                    PushInstance(co, e);
                    return 1;
                });
            }
        }
    }
}

void LuaEngine::BindToRenderStep(std::string name, int priority, int fnRef) {
    UnbindFromRenderStep(name);
    m_renderStepBindings.push_back(RenderStepBinding{std::move(name), priority, fnRef});
    std::stable_sort(m_renderStepBindings.begin(), m_renderStepBindings.end(),
                     [](const RenderStepBinding& a, const RenderStepBinding& b) { return a.priority < b.priority; });
}

void LuaEngine::UnbindFromRenderStep(std::string_view name) {
    for (auto it = m_renderStepBindings.begin(); it != m_renderStepBindings.end(); ++it) {
        if (it->name == name) {
            if (m_L && it->fnRef != LUA_NOREF) lua_unref(m_L, it->fnRef);
            m_renderStepBindings.erase(it);
            return;
        }
    }
}

void LuaEngine::AddDebrisItem(entt::entity entity, double lifetimeSeconds) {
    if (!m_world || !m_world->IsValid(entity) || m_world->IsProtectedService(entity)) return;
    const double dur = (std::isfinite(lifetimeSeconds) && lifetimeSeconds > 0.0) ? lifetimeSeconds : 0.0;
    const uint64_t uuid = m_world->GetUuid(entity);
    const double expire = m_scheduler.Clock() + dur;

    // Update existing Debris timer if already scheduled (earliest expiry wins, matching Roblox)
    for (auto& d : m_debris) {
        if (d.entity == entity && d.uuid == uuid) {
            d.expireTime = std::min(d.expireTime, expire);
            return;
        }
    }
    m_debris.push_back(DebrisItem{entity, uuid, expire});
}

void LuaEngine::StepDebris() {
    if (!m_L || !m_world || m_debris.empty()) return;
    const double now = m_scheduler.Clock();
    std::vector<DebrisItem> expired;
    for (size_t i = m_debris.size(); i-- > 0; ) {
        const DebrisItem& d = m_debris[i];
        if (!m_world->IsValid(d.entity) || m_world->GetUuid(d.entity) != d.uuid) {
            m_debris[i] = m_debris.back();
            m_debris.pop_back();
            continue;
        }
        if (d.expireTime <= now + 1e-9) {
            expired.push_back(d);
            m_debris[i] = m_debris.back();
            m_debris.pop_back();
        }
    }
    for (const auto& d : expired) {
        if (!m_L || !m_world) break;
        if (m_world->IsValid(d.entity) && m_world->GetUuid(d.entity) == d.uuid) {
            DestroyInstanceSubtree(d.entity);
        }
    }
}

void LuaEngine::RebuildTagBuckets() {
    m_tagBuckets.clear();
    if (!m_world) return;
    auto view = m_world->Registry().view<TagsComponent>();
    for (entt::entity e : view) {
        for (const std::string& tag : view.get<TagsComponent>(e).tags) {
            auto& bucket = m_tagBuckets[tag];
            if (std::find(bucket.begin(), bucket.end(), e) == bucket.end()) {
                bucket.push_back(e);
            }
        }
    }
}

void LuaEngine::RemoveEntityFromTagBuckets(entt::entity entity) {
    if (!m_world || !m_world->IsValid(entity)) return;
    auto* tc = m_world->Registry().try_get<TagsComponent>(entity);
    if (!tc || tc->tags.empty()) return;

    const std::vector<std::string> removedTags = tc->tags;
    for (const std::string& tag : removedTags) {
        if (auto it = m_tagBuckets.find(tag); it != m_tagBuckets.end()) {
            auto& bucket = it->second;
            bucket.erase(std::remove(bucket.begin(), bucket.end(), entity), bucket.end());
            if (bucket.empty()) m_tagBuckets.erase(it);
        }
        if (m_L) {
            FireSignal(SignalKind::TagRemoved, entt::null, InternKey(tag), [entity](lua_State* co) {
                PushInstance(co, entity);
                return 1;
            });
        }
    }
}

void LuaEngine::AddTag(entt::entity entity, const std::string& tag) {
    if (!m_world || !m_world->IsValid(entity) || tag.empty()) return;
    auto& tc = m_world->Registry().get_or_emplace<TagsComponent>(entity);
    if (std::find(tc.tags.begin(), tc.tags.end(), tag) != tc.tags.end()) return;
    tc.tags.push_back(tag);

    auto& bucket = m_tagBuckets[tag];
    if (std::find(bucket.begin(), bucket.end(), entity) == bucket.end()) {
        bucket.push_back(entity);
    }

    if (m_L) {
        FireSignal(SignalKind::TagAdded, entt::null, InternKey(tag), [entity](lua_State* co) {
            PushInstance(co, entity);
            return 1;
        });
    }
}

void LuaEngine::RemoveTag(entt::entity entity, const std::string& tag) {
    if (!m_world || !m_world->IsValid(entity) || tag.empty()) return;
    auto* tc = m_world->Registry().try_get<TagsComponent>(entity);
    if (!tc) return;
    auto pos = std::find(tc->tags.begin(), tc->tags.end(), tag);
    if (pos == tc->tags.end()) return;
    tc->tags.erase(pos);

    if (auto it = m_tagBuckets.find(tag); it != m_tagBuckets.end()) {
        auto& bucket = it->second;
        bucket.erase(std::remove(bucket.begin(), bucket.end(), entity), bucket.end());
        if (bucket.empty()) m_tagBuckets.erase(it);
    }

    if (m_L) {
        FireSignal(SignalKind::TagRemoved, entt::null, InternKey(tag), [entity](lua_State* co) {
            PushInstance(co, entity);
            return 1;
        });
    }
}

bool LuaEngine::HasTag(entt::entity entity, std::string_view tag) const {
    if (!m_world || !m_world->IsValid(entity)) return false;
    const auto* tc = m_world->Registry().try_get<TagsComponent>(entity);
    if (!tc) return false;
    return std::find(tc->tags.begin(), tc->tags.end(), tag) != tc->tags.end();
}

std::vector<std::string> LuaEngine::GetTags(entt::entity entity) const {
    if (!m_world || !m_world->IsValid(entity)) return {};
    const auto* tc = m_world->Registry().try_get<TagsComponent>(entity);
    return tc ? tc->tags : std::vector<std::string>{};
}

std::vector<entt::entity> LuaEngine::GetTagged(const std::string& tag) const {
    std::vector<entt::entity> out;
    if (!m_world) return out;
    auto it = m_tagBuckets.find(tag);
    if (it == m_tagBuckets.end()) return out;
    out.reserve(it->second.size());
    for (entt::entity e : it->second) {
        if (m_world->IsValid(e)) out.push_back(e);
    }
    return out;
}

void LuaEngine::FireTweenCompleted(uint32_t tweenId, TweenPlaybackState state) {
    if (!m_L) return;
    FireSignal(SignalKind::TweenCompleted, entt::null, tweenId, [state](lua_State* co) {
        PushEnumItem(co, EnumGroup::PlaybackState, static_cast<int>(state));
        return 1;
    });
}

int LuaEngine::GetCachedModuleRef(uint64_t uuid) const {
    auto it = m_moduleCache.find(uuid);
    return (it != m_moduleCache.end()) ? it->second : LUA_NOREF;
}

void LuaEngine::SetCachedModuleRef(uint64_t uuid, int ref) {
    m_moduleCache[uuid] = ref;
}

bool LuaEngine::IsModuleLoading(uint64_t uuid) const {
    return m_loadingModules.contains(uuid);
}

void LuaEngine::SetModuleLoading(uint64_t uuid, lua_State* loaderThread) {
    if (loaderThread) m_loadingModules[uuid] = loaderThread;
    else m_loadingModules.erase(uuid);
}

void LuaEngine::AttachScriptEnvironment(lua_State* L, int funcIdx, entt::entity scriptEntity) {
    const int absFunc = (funcIdx < 0) ? (lua_gettop(L) + funcIdx + 1) : funcIdx;
    lua_newtable(L); // Child environment table
    PushInstance(L, scriptEntity);
    lua_setfield(L, -2, "script");

    lua_newtable(L); // Metatable with __index -> _G
    lua_pushvalue(L, LUA_GLOBALSINDEX);
    lua_setfield(L, -2, "__index");
    lua_setmetatable(L, -2);

    lua_setfenv(L, absFunc);
}

bool LuaEngine::ReadScriptSource(entt::entity scriptEntity, std::string& outSource, std::string& outError) const {
    if (!m_world || !m_world->IsValid(scriptEntity)) {
        outError = "Invalid script entity";
        return false;
    }
    const auto& sc = m_world->Registry().get<ScriptComponent>(scriptEntity);
    if (!sc.filePath.empty()) {
        const auto path = ResolveInside(std::filesystem::current_path(), sc.filePath);
        if (!path || !ReadFile(*path, outSource)) {
            outError = "Script file not found in project: " + sc.filePath;
            return false;
        }
        return true;
    }
    outSource = sc.source;
    return true;
}

double LuaEngine::ElapsedSeconds() const {
    return std::chrono::duration<double>(std::chrono::steady_clock::now() - m_startTime).count();
}

void LuaEngine::ApplyPreset(LightingConfig target,float duration){
    if(!m_world) return;
    auto& current=m_world->Registry().get<LightingComponent>(m_world->GetLighting());
    KeepGrass(current,target);
    if(duration>0 && std::isfinite(duration)) m_transition=Transition{current,target,0,duration};
    else { m_transition.reset(); current=target; }
}

double LuaEngine::UnixTimestampSeconds() const {
    return std::chrono::duration<double>(std::chrono::system_clock::now().time_since_epoch()).count();
}

void LuaEngine::RegisterBindings() {
    lua_pushlightuserdata(m_L, this);
    lua_setfield(m_L, LUA_REGISTRYINDEX, kEngineRegKey);

    // Core globals
    lua_pushcfunction(m_L, LuaPrint, "print"); lua_setglobal(m_L, "print");
    lua_pushcfunction(m_L, LuaWarn,  "warn");  lua_setglobal(m_L, "warn");
    lua_pushcfunction(m_L, LuaTick,  "tick");  lua_setglobal(m_L, "tick");

    // Yieldable Roblox-exact require(moduleScript)
    lua_pushcclosurek(m_L, Lua_Require, "require", 0, Lua_RequireCont);
    lua_setglobal(m_L, "require");

    // Roblox `shared` table
    lua_newtable(m_L);
    lua_setglobal(m_L, "shared");

    // Sandboxed project filesystem API
    lua_newtable(m_L);
    SetFieldFn(m_L, -1, "readFile", LuaFsReadFile);
    SetFieldFn(m_L, -1, "writeFile", LuaFsWriteFile);
    lua_setglobal(m_L, "fs");
    lua_newtable(m_L);
    SetFieldFn(m_L,-1,"Apply",[](lua_State* L){
        const char* id=luaL_checkstring(L,1);
        float seconds=float(luaL_optnumber(L,2,0));
        for(int i=0;i<int(std::size(kPresetNames));++i){
            if(!std::strcmp(id,kPresetNames[i])){
                LightingConfig look=BuiltinLighting(i);
                if(const World* w=GetEngine(L)->GetWorld()) FitFogToTerrain(*w,look);
                GetEngine(L)->ApplyPreset(look,seconds);
                lua_pushboolean(L,1); return 1;
            }
        }
        LightingConfig next;
        bool valid=DecodeLightingPreset(id,next);
        if(valid) GetEngine(L)->ApplyPreset(next,seconds);
        lua_pushboolean(L,valid); return 1;
    });
    SetFieldFn(m_L,-1,"Save",[](lua_State* L){
        auto json=EncodeLightingPreset(GetEngine(L)->GetWorld()->GetLightingSettings());
        lua_pushlstring(L,json.data(),json.size()); return 1;
    });
    lua_setglobal(m_L,"LightingPresets");

    // Enum registry (Enum.<Group>.<Item>)
    RegisterEnumRegistry(m_L);

    // Vector3
    luaL_newmetatable(m_L, kMtVector3);
    SetMtType(m_L, "Vector3");
    SetFieldFn(m_L, -1, "__index", Vec3_Index); SetFieldFn(m_L, -1, "__add", Vec3_Add);
    SetFieldFn(m_L, -1, "__sub", Vec3_Sub);     SetFieldFn(m_L, -1, "__mul", Vec3_Mul);
    SetFieldFn(m_L, -1, "__div", Vec3_Div);     SetFieldFn(m_L, -1, "__idiv", Vec3_Idiv);
    SetFieldFn(m_L, -1, "__unm", Vec3_Unm);     SetFieldFn(m_L, -1, "__eq", Vec3_Eq);
    SetFieldFn(m_L, -1, "__tostring", Vec3_ToString);
    lua_pop(m_L, 1);

    lua_newtable(m_L);
    SetFieldFn(m_L, -1, "new", Vec3_New);
    PushVector3(m_L, {0, 0, 0}); lua_setfield(m_L, -2, "zero");
    PushVector3(m_L, {1, 1, 1}); lua_setfield(m_L, -2, "one");
    PushVector3(m_L, {1, 0, 0}); lua_setfield(m_L, -2, "xAxis");
    PushVector3(m_L, {0, 1, 0}); lua_setfield(m_L, -2, "yAxis");
    PushVector3(m_L, {0, 0, 1}); lua_setfield(m_L, -2, "zAxis");
    lua_setglobal(m_L, "Vector3");

    // Vector2
    luaL_newmetatable(m_L, kMtVector2);
    SetMtType(m_L, "Vector2");
    SetFieldFn(m_L, -1, "__index", Vec2_Index); SetFieldFn(m_L, -1, "__add", Vec2_Add);
    SetFieldFn(m_L, -1, "__sub", Vec2_Sub);     SetFieldFn(m_L, -1, "__mul", Vec2_Mul);
    SetFieldFn(m_L, -1, "__div", Vec2_Div);     SetFieldFn(m_L, -1, "__idiv", Vec2_Idiv);
    SetFieldFn(m_L, -1, "__unm", Vec2_Unm);     SetFieldFn(m_L, -1, "__eq", Vec2_Eq);
    SetFieldFn(m_L, -1, "__tostring", Vec2_ToString);
    lua_pop(m_L, 1);

    lua_newtable(m_L);
    SetFieldFn(m_L, -1, "new", Vec2_New);
    PushVector2(m_L, {0, 0}); lua_setfield(m_L, -2, "zero");
    PushVector2(m_L, {1, 1}); lua_setfield(m_L, -2, "one");
    PushVector2(m_L, {1, 0}); lua_setfield(m_L, -2, "xAxis");
    PushVector2(m_L, {0, 1}); lua_setfield(m_L, -2, "yAxis");
    lua_setglobal(m_L, "Vector2");

    // CFrame
    luaL_newmetatable(m_L, kMtCFrame);
    SetMtType(m_L, "CFrame");
    SetFieldFn(m_L, -1, "__index", CFrame_Index); SetFieldFn(m_L, -1, "__mul", CFrame_Mul);
    SetFieldFn(m_L, -1, "__add", CFrame_Add);     SetFieldFn(m_L, -1, "__sub", CFrame_Sub);
    SetFieldFn(m_L, -1, "__eq", CFrame_Eq);       SetFieldFn(m_L, -1, "__tostring", CFrame_ToString);
    lua_pop(m_L, 1);

    lua_newtable(m_L);
    SetFieldFn(m_L, -1, "new",                CFrame_New);
    SetFieldFn(m_L, -1, "Angles",             CFrame_Angles);
    SetFieldFn(m_L, -1, "fromEulerAnglesXYZ", CFrame_Angles);
    SetFieldFn(m_L, -1, "fromEulerAnglesYXZ", CFrame_FromEulerAnglesYXZ);
    SetFieldFn(m_L, -1, "fromOrientation",    CFrame_FromEulerAnglesYXZ);
    SetFieldFn(m_L, -1, "fromAxisAngle",      CFrame_FromAxisAngle);
    SetFieldFn(m_L, -1, "fromMatrix",         CFrame_FromMatrix);
    SetFieldFn(m_L, -1, "lookAt",             CFrame_LookAt);
    PushCFrame(m_L, glm::mat4(1.0f)); lua_setfield(m_L, -2, "identity");
    lua_setglobal(m_L, "CFrame");

    // Color3
    luaL_newmetatable(m_L, kMtColor3);
    SetMtType(m_L, "Color3");
    SetFieldFn(m_L, -1, "__index", Color3_Index); SetFieldFn(m_L, -1, "__eq", Color3_Eq);
    SetFieldFn(m_L, -1, "__tostring", Color3_ToString);
    lua_pop(m_L, 1);

    lua_newtable(m_L);
    SetFieldFn(m_L, -1, "new",     Color3_New);
    SetFieldFn(m_L, -1, "fromRGB", Color3_FromRGB);
    SetFieldFn(m_L, -1, "fromHSV", Color3_FromHSV);
    SetFieldFn(m_L, -1, "fromHex", Color3_FromHex);
    lua_setglobal(m_L, "Color3");

    // TweenInfo
    luaL_newmetatable(m_L, kMtTweenInfo);
    SetMtType(m_L, "TweenInfo");
    SetFieldFn(m_L, -1, "__index",    TweenInfo_Index);
    SetFieldFn(m_L, -1, "__eq",       TweenInfo_Eq);
    SetFieldFn(m_L, -1, "__tostring", TweenInfo_ToString);
    lua_pop(m_L, 1);

    lua_newtable(m_L);
    SetFieldFn(m_L, -1, "new", TweenInfo_New);
    lua_setglobal(m_L, "TweenInfo");

    // RBXScriptConnection & RBXScriptSignal
    luaL_newmetatable(m_L, kMtConnection);
    SetMtType(m_L, "RBXScriptConnection");
    SetFieldFn(m_L, -1, "__index",    Connection_Index);
    SetFieldFn(m_L, -1, "__tostring", Connection_ToString);
    lua_pop(m_L, 1);

    luaL_newmetatable(m_L, kMtSignal);
    SetMtType(m_L, "RBXScriptSignal");
    SetFieldFn(m_L, -1, "__index",    Signal_Index);
    SetFieldFn(m_L, -1, "__tostring", Signal_ToString);
    lua_pop(m_L, 1);

    // Services & Camera
    luaL_newmetatable(m_L, kMtRunService);
    SetMtType(m_L, "Instance");
    SetFieldFn(m_L, -1, "__index", RunService_Index);
    lua_pop(m_L, 1);

    luaL_newmetatable(m_L, kMtVfxService);
    SetMtType(m_L, "Instance");
    SetFieldFn(m_L, -1, "__index", VfxService_Index);
    lua_pop(m_L, 1);

    luaL_newmetatable(m_L, kMtDestructionService);
    SetMtType(m_L, "Instance");
    SetFieldFn(m_L, -1, "__index", DestructionService_Index);
    lua_pop(m_L, 1);

    luaL_newmetatable(m_L, kMtUserInputService);
    SetMtType(m_L, "Instance");
    SetFieldFn(m_L, -1, "__index",    UIS_Index);
    SetFieldFn(m_L, -1, "__newindex", UIS_NewIndex);
    lua_pop(m_L, 1);

    luaL_newmetatable(m_L, kMtSettings);
    SetMtType(m_L, "Settings");
    SetFieldFn(m_L, -1, "__index",    Settings_Index);
    SetFieldFn(m_L, -1, "__newindex", Settings_NewIndex);
    lua_pop(m_L, 1);

    luaL_newmetatable(m_L, kMtCamera);
    SetMtType(m_L, "Instance");
    SetFieldFn(m_L, -1, "__index",    Camera_Index);
    SetFieldFn(m_L, -1, "__newindex", Camera_NewIndex);
    lua_pop(m_L, 1);

    // Phase 8B Services & Spatial Query Params
    luaL_newmetatable(m_L, kMtTween);
    SetMtType(m_L, "Instance");
    SetFieldFn(m_L, -1, "__index", Tween_Index);
    lua_pop(m_L, 1);

    luaL_newmetatable(m_L, kMtTweenService);
    SetMtType(m_L, "Instance");
    SetFieldFn(m_L, -1, "__index", TweenService_Index);
    lua_pop(m_L, 1);

    luaL_newmetatable(m_L, kMtDebris);
    SetMtType(m_L, "Instance");
    SetFieldFn(m_L, -1, "__index", Debris_Index);
    lua_pop(m_L, 1);

    luaL_newmetatable(m_L, kMtCollectionService);
    SetMtType(m_L, "Instance");
    SetFieldFn(m_L, -1, "__index", CollectionService_Index);
    lua_pop(m_L, 1);

    luaL_newmetatable(m_L, kMtRaycastParams);
    SetMtType(m_L, "RaycastParams");
    SetFieldFn(m_L, -1, "__index",    RaycastParams_Index);
    SetFieldFn(m_L, -1, "__newindex", RaycastParams_NewIndex);
    lua_pop(m_L, 1);

    lua_newtable(m_L);
    SetFieldFn(m_L, -1, "new", RaycastParams_New);
    lua_setglobal(m_L, "RaycastParams");

    luaL_newmetatable(m_L, kMtOverlapParams);
    SetMtType(m_L, "OverlapParams");
    SetFieldFn(m_L, -1, "__index",    OverlapParams_Index);
    SetFieldFn(m_L, -1, "__newindex", OverlapParams_NewIndex);
    lua_pop(m_L, 1);

    lua_newtable(m_L);
    SetFieldFn(m_L, -1, "new", OverlapParams_New);
    lua_setglobal(m_L, "OverlapParams");

    // Instance
    luaL_newmetatable(m_L, kMtInstance);
    SetMtType(m_L, "Instance");
    SetFieldFn(m_L, -1, "__index",    Instance_Index);
    SetFieldFn(m_L, -1, "__newindex", Instance_NewIndex);
    SetFieldFn(m_L, -1, "__eq",       Instance_Eq);
    SetFieldFn(m_L, -1, "__tostring", Instance_ToString);
    lua_pop(m_L, 1);

    lua_newtable(m_L);
    SetFieldFn(m_L, -1, "new", Instance_New);
    lua_setglobal(m_L, "Instance");

    // Global service aliases
    PushInstance(m_L, m_world->GetDataModel());         lua_setglobal(m_L, "game");
    PushInstance(m_L, m_world->GetWorkspace());         lua_setglobal(m_L, "Workspace");
    PushInstance(m_L, m_world->GetWorkspace());         lua_setglobal(m_L, "workspace");
    PushInstance(m_L, m_world->GetLighting());          lua_setglobal(m_L, "Lighting");
    PushInstance(m_L, m_world->GetSoundService());      lua_setglobal(m_L, "SoundService");
    PushInstance(m_L, m_world->GetStarterGui());        lua_setglobal(m_L, "StarterGui");
    PushInstance(m_L, m_world->GetReplicatedStorage()); lua_setglobal(m_L, "ReplicatedStorage");
    PushInstance(m_L, m_world->GetServerStorage());     lua_setglobal(m_L, "ServerStorage");
    PushRunService(m_L);                                lua_setglobal(m_L, "RunService");
    PushTweenService(m_L);                              lua_setglobal(m_L, "TweenService");
    PushDebris(m_L);                                    lua_setglobal(m_L, "Debris");
    PushCollectionService(m_L);                         lua_setglobal(m_L, "CollectionService");
    PushVfxService(m_L);                                lua_setglobal(m_L, "VfxService");
    PushDestructionService(m_L);                        lua_setglobal(m_L, "DestructionService");
    PushUserInputService(m_L);                          lua_setglobal(m_L, "UserInputService");

    lua_newuserdata(m_L, 1);
    luaL_getmetatable(m_L, kMtSettings);
    lua_setmetatable(m_L, -2);
    lua_setglobal(m_L, "Settings");
}

void LuaEngine::RunScriptEntity(entt::entity scriptEntity) {
    if (!m_L || !m_world || !m_world->IsValid(scriptEntity)) return;
    auto& reg = m_world->Registry();
    const auto& inst = reg.get<InstanceComponent>(scriptEntity);
    if (inst.classType != ClassType::Script) return; // Never auto-run ModuleScripts!
    const auto& sc = reg.get<ScriptComponent>(scriptEntity);
    if (!sc.enabled) return;

    std::string source, readErr;
    if (!ReadScriptSource(scriptEntity, source, readErr)) {
        Logger::Error("[" + inst.name + "] " + readErr);
        return;
    }
    if (source.empty()) return;

    lua_CompileOptions opts{};
    opts.optimizationLevel = 1;
    opts.debugLevel = 1;
    size_t sz = 0;
    char* bc = luau_compile(source.data(), source.size(), &opts, &sz);
    if (!bc) { Logger::Error("[" + inst.name + "] Failed to compile Luau"); return; }

    // Run every Script in its own yieldable coroutine via TaskScheduler!
    lua_State* co = lua_newthread(m_L);
    const int st = luau_load(co, ("=" + m_world->GetFullName(scriptEntity)).c_str(), bc, sz, 0);
    std::free(bc);
    if (st != 0) {
        Logger::Error("[" + inst.name + "] Load error: " + std::string(lua_tostring(co, -1) ? lua_tostring(co, -1) : ""));
        lua_pop(m_L, 1); // pop thread
        return;
    }

    AttachScriptEnvironment(co, -1, scriptEntity);
    m_scheduler.SpawnPreparedThread(m_L, co, 0);
}

void LuaEngine::CollectScriptsRecursive(entt::entity entity, std::vector<entt::entity>& outScripts) const {
    if (!m_world->IsValid(entity)) return;
    // Scripts stored in ReplicatedStorage / ServerStorage are templates and never auto-run on Play (Roblox parity)
    if (entity == m_world->GetReplicatedStorage() || entity == m_world->GetServerStorage()) return;
    const auto& reg = m_world->Registry();
    if (reg.get<InstanceComponent>(entity).classType == ClassType::Script && reg.all_of<ScriptComponent>(entity)) {
        outScripts.push_back(entity);
    }
    for (entt::entity c : m_world->GetChildren(entity)) {
        CollectScriptsRecursive(c, outScripts);
    }
}

bool LuaEngine::Start(
    World& world, PhysicsWorld* physics, AnimationManager* anim,
    VfxManager* vfx, AudioEngine* audio, UiSystem* ui, InputService* input, GLFWwindow* window,
    GraphicsSettings* graphics, SceneCamera* camera, DestructionManager* destruction
) {
    Stop();
    m_world = &world; m_physics = physics; m_anim = anim;
    m_vfx = vfx; m_audio = audio; m_ui = ui; m_input = input; m_window = window;
    m_graphics = graphics;
    m_camera = camera;
    m_destruction = destruction;
    m_startTime = std::chrono::steady_clock::now();

    m_L = luaL_newstate();
    if (!m_L) { Logger::Error("Failed to create Luau state"); return false; }

    luaL_openlibs(m_L);
    m_scheduler.Init(m_L);
    m_scheduler.SetCancelHook([this](lua_State* co) { OnThreadCancelled(co); });
    RebuildTagBuckets();
    RegisterBindings();

    Logger::Info("--- Play Mode Started (StudioVelvet " VELVET_ENGINE_VERSION ") ---");

    // Snapshot all enabled Scripts across DataModel before launching so mutations during startup are safe
    std::vector<entt::entity> scripts;
    CollectScriptsRecursive(m_world->GetDataModel(), scripts);
    for (entt::entity s : scripts) {
        if (!m_L) break;
        RunScriptEntity(s);
    }

    // Flush tasks deferred during top-level script startup
    m_scheduler.FlushDeferred();
    return true;
}

void LuaEngine::Step(float dt) {
    if(m_transition && m_world){
        auto& state=*m_transition;
        state.elapsed+=std::max(dt,0.f);
        float t=std::min(1.f,state.elapsed/state.duration);
        auto& current=m_world->Registry().get<LightingComponent>(m_world->GetLighting());
        LightingConfig look=BlendLighting(state.from,state.to,t*t*(3-2*t));
        KeepGrass(current,look); // Scripts may have changed it since
        current=look;
        if(t>=1)m_transition.reset();
    }
    if (!m_L) return;

    // 1. Advance scheduler clock & resume expired timers (task.wait, task.delay, WaitForChild timeouts)
    m_scheduler.AdvanceAndRunTimers(static_cast<double>(dt));
    if (!m_L) return;

    // 2. Step native C++ Debris timer list
    StepDebris();
    if (!m_L) return;

    // 3. Step native C++ TweenService in one flat contiguous vector (zero per-frame Luau calls!)
    std::vector<TweenCompletionEvent> completedTweens;
    m_tweens.Step(*m_world, m_physics, dt, completedTweens);
    for (const auto& ev : completedTweens) {
        if (!m_L) break;
        FireTweenCompleted(ev.tweenId, ev.state);
    }
    if (!m_L) return;

    // 4. RunService:BindToRenderStep callbacks in ascending priority order
    if (!m_renderStepBindings.empty()) {
        std::vector<std::pair<std::string, int>> snapshot;
        snapshot.reserve(m_renderStepBindings.size());
        for (const auto& b : m_renderStepBindings) snapshot.emplace_back(b.name, b.fnRef);
        for (const auto& [name, fnRef] : snapshot) {
            if (!m_L) break;
            // Re-verify still bound (a previous callback may have called UnbindFromRenderStep)
            bool stillBound = false;
            for (const auto& b : m_renderStepBindings) {
                if (b.name == name && b.fnRef == fnRef) { stillBound = true; break; }
            }
            if (!stillBound) continue;
            m_scheduler.DispatchCallback(fnRef, [dt](lua_State* co) {
                lua_pushnumber(co, static_cast<double>(dt));
                return 1;
            });
        }
    }
    if (!m_L) return;

    // 5. Fire RunService frame signals (Stepped, RenderStepped, Heartbeat)
    const double elapsed = m_scheduler.Clock();
    FireSignal(SignalKind::Stepped, entt::null, 0, [elapsed, dt](lua_State* co) {
        lua_pushnumber(co, elapsed);
        lua_pushnumber(co, static_cast<double>(dt));
        return 2;
    });
    if (!m_L) return;

    FireSignal(SignalKind::RenderStepped, entt::null, 0, [dt](lua_State* co) {
        lua_pushnumber(co, static_cast<double>(dt));
        return 1;
    });
    if (!m_L) return;

    FireSignal(SignalKind::Heartbeat, entt::null, 0, [dt](lua_State* co) {
        lua_pushnumber(co, static_cast<double>(dt));
        return 1;
    });
    if (!m_L) return;

    // 6. Warn once on 5s+ untimed WaitForChild calls (matching Roblox)
    CheckInfiniteYieldWarnings();

    // 7. Flush deferred queue (`task.defer`) at end of current frame
    m_scheduler.FlushDeferred();
    PruneDisconnected();
}

void LuaEngine::DispatchTouchEvents(const std::vector<TouchEvent>& events) {
    if (!m_L || !m_world || events.empty()) return;
    for (const auto& ev : events) {
        if (m_world->IsValid(ev.entityA) && m_world->IsValid(ev.entityB)) {
            FireSignal(SignalKind::Touched, ev.entityA, 0, [other = ev.entityB](lua_State* co) {
                PushInstance(co, other);
                return 1;
            });
        }
        if (m_L && m_world->IsValid(ev.entityB) && m_world->IsValid(ev.entityA)) {
            FireSignal(SignalKind::Touched, ev.entityB, 0, [other = ev.entityA](lua_State* co) {
                PushInstance(co, other);
                return 1;
            });
        }
    }
    PruneDisconnected();
}

void LuaEngine::DispatchUiEvents(const std::vector<UiCallbackEvent>& events) {
    if (!m_L || !m_world || events.empty()) return;
    for (const auto& ev : events) {
        const SignalKind targetKind = ev.isClick ? SignalKind::UiClick : SignalKind::UiHover;
        auto it = m_keyToId.find(ev.elementId);
        if (it == m_keyToId.end()) continue;
        FireSignal(targetKind, ev.guiEntity, it->second, [&ev](lua_State* co) {
            if (!ev.isClick) {
                lua_pushboolean(co, ev.hoverIn ? 1 : 0);
                return 1;
            }
            return 0;
        });
    }
    PruneDisconnected();
}

void LuaEngine::DispatchInputEvents(const std::vector<InputEvent>& events, const std::vector<MouseDeltaEvent>& deltas) {
    if (!m_L) return;

    for (const auto& ev : events) {
        const SignalKind kind = ev.began ? SignalKind::InputBegan : SignalKind::InputEnded;
        FireSignal(kind, entt::null, 0, [&ev](lua_State* co) {
            lua_createtable(co, 0, 3);
            PushEnumItemByName(co, EnumGroup::UserInputType, ev.inputType, 21);
            lua_setfield(co, -2, "UserInputType");
            PushEnumItemByName(co, EnumGroup::KeyCode, ev.keyCode, 0);
            lua_setfield(co, -2, "KeyCode");
            PushVector3(co, glm::vec3(ev.position.x, ev.position.y, 0.0f));
            lua_setfield(co, -2, "Position");
            lua_pushboolean(co, ev.gameProcessed ? 1 : 0);
            return 2;
        });
    }

    for (const auto& d : deltas) {
        FireSignal(SignalKind::MouseMoved, entt::null, 0, [d](lua_State* co) {
            lua_pushnumber(co, static_cast<double>(d.dx));
            lua_pushnumber(co, static_cast<double>(d.dy));
            return 2;
        });
    }
    PruneDisconnected();
}

void LuaEngine::ExecuteSnippet(const std::string& source, const std::string& chunkName) {
    if (!m_L || source.empty()) { Logger::Warn("Enter Play mode before executing Lua commands."); return; }
    lua_CompileOptions opts{}; opts.optimizationLevel = 1; opts.debugLevel = 1;
    size_t sz = 0;
    char* bc = luau_compile(source.data(), source.size(), &opts, &sz);
    if (!bc) { Logger::Error("Command compile failed."); return; }

    // Execute CommandBar snippets in a yieldable coroutine so task.wait/Signal:Wait work interactively!
    lua_State* co = lua_newthread(m_L);
    const int st = luau_load(co, chunkName.c_str(), bc, sz, 0);
    std::free(bc);
    if (st != 0) {
        Logger::Error(lua_tostring(co, -1) ? lua_tostring(co, -1) : "Load error");
        lua_pop(m_L, 1);
        return;
    }

    m_scheduler.SpawnPreparedThread(m_L, co, 0);
    m_scheduler.FlushDeferred();
}

void LuaEngine::Stop() {
    m_transition.reset();
    if (m_L) {
        // Release all signal connection refs
        for (auto& c : m_connections) {
            if (c.fnRef != LUA_NOREF) {
                lua_unref(m_L, c.fnRef);
                c.fnRef = LUA_NOREF;
            }
        }
        m_connections.clear();
        m_signalWaiters.clear();
        m_childWaiters.clear();

        // Release BindToRenderStep callbacks
        for (auto& b : m_renderStepBindings) {
            if (b.fnRef != LUA_NOREF) lua_unref(m_L, b.fnRef);
        }
        m_renderStepBindings.clear();

        // Clear native C++ TweenService, Debris, and CollectionService tag buckets
        m_tweens.Clear();
        m_debris.clear();
        m_tagBuckets.clear();

        // Clear ModuleScript require() cache
        for (auto& [uuid, ref] : m_moduleCache) {
            if (ref != LUA_NOREF && ref != LUA_REFNIL) {
                lua_unref(m_L, ref);
            }
        }
        m_moduleCache.clear();
        m_loadingModules.clear();

        // Cancel & release all pending coroutines, timers, deferred queues, and pooled threads
        m_scheduler.Shutdown();

        lua_close(m_L);
        m_L = nullptr;
        Logger::Info("--- Play Mode Stopped (Coroutines, Tweens & Debris Cleared; Scene Restored) ---");
    }

    m_tweens.Clear();
    m_debris.clear();
    m_tagBuckets.clear();
    m_renderStepBindings.clear();

    m_keyToId.clear();
    m_nextKeyId = 1;
    m_nextConnId = 1;
    m_dispatchDepth = 0;

    m_world = nullptr; m_physics = nullptr; m_anim = nullptr;
    m_vfx = nullptr; m_audio = nullptr; m_ui = nullptr;
    m_input = nullptr; m_window = nullptr; m_graphics = nullptr; m_camera = nullptr; m_destruction = nullptr;
}

} // namespace velvet

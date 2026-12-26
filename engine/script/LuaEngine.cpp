#include "engine/script/LuaEngine.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <optional>
#include <sstream>

#include <luacode.h>
#include <lualib.h>
#include <glm/gtc/epsilon.hpp>
#include <glm/gtc/matrix_transform.hpp>

#include "engine/core/Log.hpp"
#include "engine/core/Paths.hpp"
#include "engine/vfx/VfxSerializer.hpp"

namespace lego {

namespace {

constexpr const char* kMtVector3          = "Lego.Vector3";
constexpr const char* kMtCFrame           = "Lego.CFrame";
constexpr const char* kMtColor3           = "Lego.Color3";
constexpr const char* kMtInstance         = "Lego.Instance";
constexpr const char* kMtRunService       = "Lego.RunService";
constexpr const char* kMtVfxService       = "Lego.VfxService";
constexpr const char* kMtUserInputService = "Lego.UserInputService";
constexpr const char* kMtSettings         = "Lego.Settings";
constexpr const char* kMtCamera           = "Lego.Camera";
constexpr const char* kMtSignal           = "Lego.Signal";
constexpr const char* kMtConnection       = "Lego.Connection";
constexpr const char* kEngineRegKey       = "__LEGO_ENGINE_PTR";

struct LuaVector3    { glm::vec3 v; };
struct LuaCFrame     { glm::mat4 m; };
struct LuaColor3     { glm::vec3 c; };
struct LuaInstance   { entt::entity entity; };
struct LuaSignal     { SignalKind kind; entt::entity owner; };
struct LuaConnection { int id; };

LuaEngine* GetEngine(lua_State* L) {
    lua_getfield(L, LUA_REGISTRYINDEX, kEngineRegKey);
    auto* engine = static_cast<LuaEngine*>(lua_touserdata(L, -1));
    lua_pop(L, 1);
    return engine;
}

void SetFieldFn(lua_State* L, int tableIdx, const char* name, lua_CFunction fn) {
    int absIdx = (tableIdx < 0) ? (lua_gettop(L) + tableIdx + 1) : tableIdx;
    lua_pushcfunction(L, fn, name);
    lua_setfield(L, absIdx, name);
}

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
        bool eq = lua_rawequal(L, -1, -2) != 0;
        lua_pop(L, 2);
        if (eq) { out = static_cast<LuaVector3*>(lua_touserdata(L, idx))->v; return true; }
    }
    return false;
}

glm::vec3 CheckVector3(lua_State* L, int idx) {
    glm::vec3 v;
    if (!TryGetVector3(L, idx, v)) luaL_error(L, "Expected Vector3 at argument #%d", idx);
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
        bool eq = lua_rawequal(L, -1, -2) != 0;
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
        bool eq = lua_rawequal(L, -1, -2) != 0;
        lua_pop(L, 2);
        if (eq) { out = static_cast<LuaColor3*>(lua_touserdata(L, idx))->c; return true; }
    }
    return false;
}

glm::vec3 CheckColor3(lua_State* L, int idx) {
    return static_cast<LuaColor3*>(luaL_checkudata(L, idx, kMtColor3))->c;
}

void PushInstance(lua_State* L, entt::entity entity) {
    if (entity == entt::null) { lua_pushnil(L); return; }
    auto* ud = static_cast<LuaInstance*>(lua_newuserdata(L, sizeof(LuaInstance)));
    ud->entity = entity;
    luaL_getmetatable(L, kMtInstance);
    lua_setmetatable(L, -2);
}

entt::entity CheckInstance(lua_State* L, int idx, bool allowNil = false) {
    if (allowNil && lua_isnoneornil(L, idx)) return entt::null;
    return static_cast<LuaInstance*>(luaL_checkudata(L, idx, kMtInstance))->entity;
}

void PushSignal(lua_State* L, SignalKind kind, entt::entity owner = entt::null) {
    auto* sig = static_cast<LuaSignal*>(lua_newuserdata(L, sizeof(LuaSignal)));
    sig->kind  = kind;
    sig->owner = owner;
    luaL_getmetatable(L, kMtSignal);
    lua_setmetatable(L, -2);
}

void PushConnection(lua_State* L, int connId) {
    auto* ud = static_cast<LuaConnection*>(lua_newuserdata(L, sizeof(LuaConnection)));
    ud->id = connId;
    luaL_getmetatable(L, kMtConnection);
    lua_setmetatable(L, -2);
}

glm::mat4 Mat4FromEulerXYZ(float rx, float ry, float rz) {
    glm::mat4 mx = glm::rotate(glm::mat4(1.0f), rx, glm::vec3(1.0f, 0.0f, 0.0f));
    glm::mat4 my = glm::rotate(glm::mat4(1.0f), ry, glm::vec3(0.0f, 1.0f, 0.0f));
    glm::mat4 mz = glm::rotate(glm::mat4(1.0f), rz, glm::vec3(0.0f, 0.0f, 1.0f));
    return mx * my * mz;
}

glm::vec3 EulerXYZFromMat3(const glm::mat3& r) {
    float sy = std::clamp(r[2][0], -1.0f, 1.0f);
    float ry = std::asin(sy);
    float rx = 0.0f, rz = 0.0f;
    if (std::abs(sy) < 0.99999f) {
        rx = std::atan2(-r[2][1], r[2][2]);
        rz = std::atan2(-r[1][0], r[0][0]);
    } else {
        rx = std::atan2(r[1][2], r[1][1]);
    }
    return glm::vec3(rx, ry, rz);
}

std::string FormatLuaArgs(lua_State* L) {
    int n = lua_gettop(L);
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

int LuaPrint(lua_State* L) { Logger::Info(FormatLuaArgs(L)); return 0; }
int LuaWarn(lua_State* L)  { Logger::Warn(FormatLuaArgs(L)); return 0; }
int LuaTick(lua_State* L)  { LuaEngine* e = GetEngine(L); lua_pushnumber(L, e ? e->ElapsedSeconds() : 0.0); return 1; }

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
// Vector3 / CFrame / Color3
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
int Vec3_Index(lua_State* L) {
    glm::vec3 v = CheckVector3(L, 1);
    const char* key = luaL_checkstring(L, 2);
    if (std::strcmp(key, "X") == 0 || std::strcmp(key, "x") == 0) { lua_pushnumber(L, v.x); return 1; }
    if (std::strcmp(key, "Y") == 0 || std::strcmp(key, "y") == 0) { lua_pushnumber(L, v.y); return 1; }
    if (std::strcmp(key, "Z") == 0 || std::strcmp(key, "z") == 0) { lua_pushnumber(L, v.z); return 1; }
    if (std::strcmp(key, "Magnitude") == 0) { lua_pushnumber(L, glm::length(v)); return 1; }
    if (std::strcmp(key, "Unit") == 0) { float l = glm::length(v); PushVector3(L, l > 1e-6f ? v / l : glm::vec3(0.0f)); return 1; }
    if (std::strcmp(key, "Dot") == 0)   { lua_pushcfunction(L, Vec3_Dot, "Vector3.Dot"); return 1; }
    if (std::strcmp(key, "Cross") == 0) { lua_pushcfunction(L, Vec3_Cross, "Vector3.Cross"); return 1; }
    if (std::strcmp(key, "Lerp") == 0)  { lua_pushcfunction(L, Vec3_Lerp, "Vector3.Lerp"); return 1; }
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
    glm::vec3 a = CheckVector3(L, 1);
    if (lua_isnumber(L, 2)) PushVector3(L, a / static_cast<float>(lua_tonumber(L, 2)));
    else PushVector3(L, a / CheckVector3(L, 2));
    return 1;
}
int Vec3_Eq(lua_State* L) { lua_pushboolean(L, glm::all(glm::epsilonEqual(CheckVector3(L, 1), CheckVector3(L, 2), 1e-5f)) ? 1 : 0); return 1; }
int Vec3_ToString(lua_State* L) {
    glm::vec3 v = CheckVector3(L, 1);
    char buf[96]; std::snprintf(buf, sizeof(buf), "%.3f, %.3f, %.3f", v.x, v.y, v.z);
    lua_pushstring(L, buf); return 1;
}

int CFrame_New(lua_State* L) {
    int n = lua_gettop(L);
    if (n == 0) { PushCFrame(L, glm::mat4(1.0f)); return 1; }
    glm::vec3 pos;
    if (TryGetVector3(L, 1, pos)) {
        if (n >= 2) {
            glm::vec3 target = CheckVector3(L, 2);
            glm::vec3 up(0, 1, 0), dir = target - pos;
            if (glm::length(dir) < 1e-5f) { PushCFrame(L, glm::translate(glm::mat4(1.0f), pos)); return 1; }
            glm::vec3 fwd = glm::normalize(dir);
            if (std::abs(glm::dot(fwd, up)) > 0.999f) up = {0, 0, 1};
            glm::vec3 right = glm::normalize(glm::cross(fwd, up));
            glm::vec3 realUp = glm::cross(right, fwd);
            glm::mat4 m(1.0f);
            m[0] = glm::vec4(right, 0); m[1] = glm::vec4(realUp, 0); m[2] = glm::vec4(-fwd, 0); m[3] = glm::vec4(pos, 1);
            PushCFrame(L, m); return 1;
        }
        PushCFrame(L, glm::translate(glm::mat4(1.0f), pos)); return 1;
    }
    PushCFrame(L, glm::translate(glm::mat4(1.0f), {
        static_cast<float>(luaL_checknumber(L, 1)),
        static_cast<float>(luaL_checknumber(L, 2)),
        static_cast<float>(luaL_checknumber(L, 3))
    }));
    return 1;
}
int CFrame_Angles(lua_State* L) {
    PushCFrame(L, Mat4FromEulerXYZ(static_cast<float>(luaL_checknumber(L, 1)),
                                   static_cast<float>(luaL_checknumber(L, 2)),
                                   static_cast<float>(luaL_checknumber(L, 3))));
    return 1;
}
int CFrame_LookAt(lua_State* L) {
    glm::vec3 pos = CheckVector3(L, 1), target = CheckVector3(L, 2);
    glm::vec3 up = (lua_gettop(L) >= 3) ? CheckVector3(L, 3) : glm::vec3(0, 1, 0);
    glm::vec3 dir = target - pos;
    if (glm::length(dir) < 1e-5f) { PushCFrame(L, glm::translate(glm::mat4(1.0f), pos)); return 1; }
    glm::vec3 fwd = glm::normalize(dir);
    if (std::abs(glm::dot(fwd, glm::normalize(up))) > 0.999f) up = {0, 0, 1};
    glm::vec3 right = glm::normalize(glm::cross(fwd, up));
    glm::vec3 realUp = glm::cross(right, fwd);
    glm::mat4 m(1.0f);
    m[0] = glm::vec4(right, 0); m[1] = glm::vec4(realUp, 0); m[2] = glm::vec4(-fwd, 0); m[3] = glm::vec4(pos, 1);
    PushCFrame(L, m); return 1;
}
int CFrame_Inverse(lua_State* L) { PushCFrame(L, glm::inverse(CheckCFrame(L, 1))); return 1; }
int CFrame_Lerp(lua_State* L) {
    glm::mat4 a = CheckCFrame(L, 1), b = CheckCFrame(L, 2);
    float al = static_cast<float>(luaL_checknumber(L, 3));
    PushCFrame(L, glm::translate(glm::mat4(1.0f), glm::mix(glm::vec3(a[3]), glm::vec3(b[3]), al)) *
                  glm::mat4_cast(glm::slerp(glm::quat_cast(glm::mat3(a)), glm::quat_cast(glm::mat3(b)), al)));
    return 1;
}
int CFrame_ToEulerAnglesXYZ(lua_State* L) {
    glm::vec3 e = EulerXYZFromMat3(glm::mat3(CheckCFrame(L, 1)));
    lua_pushnumber(L, e.x); lua_pushnumber(L, e.y); lua_pushnumber(L, e.z); return 3;
}
int CFrame_PointToWorldSpace(lua_State* L) { PushVector3(L, glm::vec3(CheckCFrame(L, 1) * glm::vec4(CheckVector3(L, 2), 1.0f))); return 1; }
int CFrame_PointToObjectSpace(lua_State* L){ PushVector3(L, glm::vec3(glm::inverse(CheckCFrame(L, 1)) * glm::vec4(CheckVector3(L, 2), 1.0f))); return 1; }
int CFrame_Index(lua_State* L) {
    glm::mat4 m = CheckCFrame(L, 1);
    const char* key = luaL_checkstring(L, 2);
    if (std::strcmp(key, "Position") == 0 || std::strcmp(key, "p") == 0) { PushVector3(L, glm::vec3(m[3])); return 1; }
    if (std::strcmp(key, "X") == 0) { lua_pushnumber(L, m[3].x); return 1; }
    if (std::strcmp(key, "Y") == 0) { lua_pushnumber(L, m[3].y); return 1; }
    if (std::strcmp(key, "Z") == 0) { lua_pushnumber(L, m[3].z); return 1; }
    if (std::strcmp(key, "RightVector") == 0) { PushVector3(L, glm::vec3(m[0])); return 1; }
    if (std::strcmp(key, "UpVector") == 0)    { PushVector3(L, glm::vec3(m[1])); return 1; }
    if (std::strcmp(key, "LookVector") == 0)  { PushVector3(L, -glm::vec3(m[2])); return 1; }
    if (std::strcmp(key, "Rotation") == 0)    { glm::mat4 r = m; r[3] = {0,0,0,1}; PushCFrame(L, r); return 1; }
    if (std::strcmp(key, "Inverse") == 0)            { lua_pushcfunction(L, CFrame_Inverse, "CFrame.Inverse"); return 1; }
    if (std::strcmp(key, "Lerp") == 0)               { lua_pushcfunction(L, CFrame_Lerp, "CFrame.Lerp"); return 1; }
    if (std::strcmp(key, "ToEulerAnglesXYZ") == 0)   { lua_pushcfunction(L, CFrame_ToEulerAnglesXYZ, "CFrame.ToEulerAnglesXYZ"); return 1; }
    if (std::strcmp(key, "PointToWorldSpace") == 0)  { lua_pushcfunction(L, CFrame_PointToWorldSpace, "CFrame.PointToWorldSpace"); return 1; }
    if (std::strcmp(key, "PointToObjectSpace") == 0) { lua_pushcfunction(L, CFrame_PointToObjectSpace, "CFrame.PointToObjectSpace"); return 1; }
    lua_pushnil(L); return 1;
}
int CFrame_Mul(lua_State* L) {
    glm::mat4 a = CheckCFrame(L, 1), b;
    if (TryGetCFrame(L, 2, b)) { PushCFrame(L, a * b); return 1; }
    glm::vec3 v;
    if (TryGetVector3(L, 2, v)) { PushVector3(L, glm::vec3(a * glm::vec4(v, 1.0f))); return 1; }
    luaL_error(L, "CFrame can only be multiplied by CFrame or Vector3"); return 0;
}
int CFrame_Add(lua_State* L) { glm::mat4 a = CheckCFrame(L, 1); a[3] += glm::vec4(CheckVector3(L, 2), 0); PushCFrame(L, a); return 1; }
int CFrame_Sub(lua_State* L) { glm::mat4 a = CheckCFrame(L, 1); a[3] -= glm::vec4(CheckVector3(L, 2), 0); PushCFrame(L, a); return 1; }
int CFrame_ToString(lua_State* L) {
    glm::mat4 m = CheckCFrame(L, 1);
    char buf[128]; std::snprintf(buf, sizeof(buf), "CFrame(%.3f, %.3f, %.3f)", m[3].x, m[3].y, m[3].z);
    lua_pushstring(L, buf); return 1;
}

int Color3_New(lua_State* L) {
    PushColor3(L, {static_cast<float>(luaL_optnumber(L, 1, 0)),
                   static_cast<float>(luaL_optnumber(L, 2, 0)),
                   static_cast<float>(luaL_optnumber(L, 3, 0))});
    return 1;
}
int Color3_FromRGB(lua_State* L) {
    PushColor3(L, {static_cast<float>(luaL_optnumber(L, 1, 0)) / 255.0f,
                   static_cast<float>(luaL_optnumber(L, 2, 0)) / 255.0f,
                   static_cast<float>(luaL_optnumber(L, 3, 0)) / 255.0f});
    return 1;
}
int Color3_FromHSV(lua_State* L) {
    float h = std::fmod(static_cast<float>(luaL_checknumber(L, 1)), 1.0f); if (h < 0.0f) h += 1.0f;
    float s = std::clamp(static_cast<float>(luaL_checknumber(L, 2)), 0.0f, 1.0f);
    float v = std::clamp(static_cast<float>(luaL_checknumber(L, 3)), 0.0f, 1.0f);
    float c = v * s, x = c * (1.0f - std::abs(std::fmod(h * 6.0f, 2.0f) - 1.0f)), m = v - c;
    glm::vec3 rgb(0); float hp = h * 6.0f;
    if (hp < 1) rgb = {c, x, 0}; else if (hp < 2) rgb = {x, c, 0}; else if (hp < 3) rgb = {0, c, x};
    else if (hp < 4) rgb = {0, x, c}; else if (hp < 5) rgb = {x, 0, c}; else rgb = {c, 0, x};
    PushColor3(L, rgb + glm::vec3(m)); return 1;
}
int Color3_Lerp(lua_State* L) { PushColor3(L, glm::mix(CheckColor3(L, 1), CheckColor3(L, 2), static_cast<float>(luaL_checknumber(L, 3)))); return 1; }
int Color3_Index(lua_State* L) {
    glm::vec3 c = CheckColor3(L, 1); const char* key = luaL_checkstring(L, 2);
    if (std::strcmp(key, "R") == 0 || std::strcmp(key, "r") == 0) { lua_pushnumber(L, c.r); return 1; }
    if (std::strcmp(key, "G") == 0 || std::strcmp(key, "g") == 0) { lua_pushnumber(L, c.g); return 1; }
    if (std::strcmp(key, "B") == 0 || std::strcmp(key, "b") == 0) { lua_pushnumber(L, c.b); return 1; }
    if (std::strcmp(key, "Lerp") == 0) { lua_pushcfunction(L, Color3_Lerp, "Color3.Lerp"); return 1; }
    lua_pushnil(L); return 1;
}
int Color3_Eq(lua_State* L) { lua_pushboolean(L, glm::all(glm::epsilonEqual(CheckColor3(L, 1), CheckColor3(L, 2), 1e-4f)) ? 1 : 0); return 1; }
int Color3_ToString(lua_State* L) {
    glm::vec3 c = CheckColor3(L, 1);
    char buf[96]; std::snprintf(buf, sizeof(buf), "Color3(%.3f, %.3f, %.3f)", c.r, c.g, c.b);
    lua_pushstring(L, buf); return 1;
}

// -----------------------------------------------------------------------------
// Services: RunService, VfxService, UserInputService + Signals
// -----------------------------------------------------------------------------

int Connection_Disconnect(lua_State* L) {
    auto* conn = static_cast<LuaConnection*>(luaL_checkudata(L, 1, kMtConnection));
    if (LuaEngine* eng = GetEngine(L)) eng->Disconnect(conn->id);
    return 0;
}
int Connection_Index(lua_State* L) {
    auto* conn = static_cast<LuaConnection*>(luaL_checkudata(L, 1, kMtConnection));
    const char* key = luaL_checkstring(L, 2);
    if (std::strcmp(key, "Disconnect") == 0) { lua_pushcfunction(L, Connection_Disconnect, "Connection.Disconnect"); return 1; }
    if (std::strcmp(key, "Connected") == 0) {
        LuaEngine* eng = GetEngine(L);
        lua_pushboolean(L, (eng && eng->IsConnected(conn->id)) ? 1 : 0);
        return 1;
    }
    lua_pushnil(L); return 1;
}

int Signal_Connect(lua_State* L) {
    auto* sig = static_cast<LuaSignal*>(luaL_checkudata(L, 1, kMtSignal));
    luaL_checktype(L, 2, LUA_TFUNCTION);
    LuaEngine* eng = GetEngine(L);
    if (!eng) luaL_error(L, "LuaEngine unavailable");

    int fnRef = lua_ref(L, 2);
    int id = eng->AddConnection(sig->kind, sig->owner, fnRef);
    PushConnection(L, id);
    return 1;
}
int Signal_Index(lua_State* L) {
    if (std::strcmp(luaL_checkstring(L, 2), "Connect") == 0) {
        lua_pushcfunction(L, Signal_Connect, "Signal.Connect"); return 1;
    }
    lua_pushnil(L); return 1;
}

void PushRunService(lua_State* L) {
    lua_newuserdata(L, 1); luaL_getmetatable(L, kMtRunService); lua_setmetatable(L, -2);
}
int RunService_Index(lua_State* L) {
    const char* key = luaL_checkstring(L, 2);
    if (std::strcmp(key, "Heartbeat") == 0) { PushSignal(L, SignalKind::Heartbeat); return 1; }
    if (std::strcmp(key, "Name") == 0 || std::strcmp(key, "ClassName") == 0) { lua_pushstring(L, "RunService"); return 1; }
    lua_pushnil(L); return 1;
}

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

// Phase 5B: UserInputService
int UIS_IsKeyDown(lua_State* L) {
    luaL_checkudata(L, 1, kMtUserInputService);
    const char* keyName = luaL_checkstring(L, 2);
    LuaEngine* eng = GetEngine(L);
    bool down = (eng && eng->GetInput()) ? eng->GetInput()->IsKeyDown(keyName) : false;
    lua_pushboolean(L, down ? 1 : 0);
    return 1;
}

int UIS_IsMouseButtonDown(lua_State* L) {
    luaL_checkudata(L, 1, kMtUserInputService);
    const char* btn = luaL_checkstring(L, 2);
    LuaEngine* eng = GetEngine(L);
    bool down = (eng && eng->GetInput()) ? eng->GetInput()->IsMouseButtonDown(btn) : false;
    lua_pushboolean(L, down ? 1 : 0);
    return 1;
}

int UIS_GetMouseLocation(lua_State* L) {
    luaL_checkudata(L, 1, kMtUserInputService);
    LuaEngine* eng = GetEngine(L);
    glm::vec2 loc = (eng && eng->GetInput()) ? eng->GetInput()->GetMouseLocation() : glm::vec2(0.0f);
    PushVector3(L, glm::vec3(loc.x, loc.y, 0.0f));
    return 1;
}

void PushUserInputService(lua_State* L) {
    lua_newuserdata(L, 1); luaL_getmetatable(L, kMtUserInputService); lua_setmetatable(L, -2);
}

int UIS_Index(lua_State* L) {
    const char* key = luaL_checkstring(L, 2);
    LuaEngine* eng = GetEngine(L);
    if (std::strcmp(key, "InputBegan") == 0)        { PushSignal(L, SignalKind::InputBegan); return 1; }
    if (std::strcmp(key, "InputEnded") == 0)        { PushSignal(L, SignalKind::InputEnded); return 1; }
    if (std::strcmp(key, "MouseMoved") == 0)        { PushSignal(L, SignalKind::MouseMoved); return 1; }
    if (std::strcmp(key, "IsKeyDown") == 0)         { lua_pushcfunction(L, UIS_IsKeyDown, "UserInputService.IsKeyDown"); return 1; }
    if (std::strcmp(key, "IsMouseButtonDown") == 0) { lua_pushcfunction(L, UIS_IsMouseButtonDown, "UserInputService.IsMouseButtonDown"); return 1; }
    if (std::strcmp(key, "GetMouseLocation") == 0)  { lua_pushcfunction(L, UIS_GetMouseLocation, "UserInputService.GetMouseLocation"); return 1; }
    if (std::strcmp(key, "MouseBehavior") == 0) {
        bool locked = (eng && eng->GetInput() && eng->GetInput()->GetMouseBehavior() == MouseBehavior::LockCenter);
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
        const char* val = luaL_checkstring(L, 3);
        MouseBehavior mb = (std::strcmp(val, "LockCenter") == 0) ? MouseBehavior::LockCenter : MouseBehavior::Default;
        eng->GetInput()->SetMouseBehavior(eng->GetWindow(), mb);
        return 0;
    }
    luaL_error(L, "'%s' is not a writable property of UserInputService", key);
    return 0;
}

// Phase 5C: Settings (graphics quality; the running app applies changes on the next frame)
GraphicsSettings& CheckGraphics(lua_State* L) {
    LuaEngine* eng = GetEngine(L);
    if (!eng || !eng->GetGraphics()) luaL_error(L, "Settings is not available here");
    return *eng->GetGraphics();
}

// Works as both Settings.SetQuality("Low") and Settings:SetQuality("Low")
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

// -----------------------------------------------------------------------------
// workspace.CurrentCamera
// -----------------------------------------------------------------------------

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
    const SceneCamera& c = CheckCamera(L);
    if (std::strcmp(key, "CFrame") == 0) {
        PushCFrame(L, glm::inverse(glm::lookAt(c.position, c.position + c.GetForward(), glm::vec3(0.0f, 1.0f, 0.0f))));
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
    if (std::strcmp(key, "CFrame") == 0) { // The camera has no roll, only its direction is used
        const glm::mat4 m = CheckCFrame(L, 3);
        const glm::vec3 position(m[3]);
        if (!std::isfinite(position.x + position.y + position.z)) luaL_error(L, "Camera position is not a number");
        c.position = position;
        c.LookAlong(-glm::vec3(m[2]));
    }
    else if (std::strcmp(key, "Position") == 0)    c.position = CheckVector3(L, 3);
    else if (std::strcmp(key, "FieldOfView") == 0) c.fovDeg = static_cast<float>(std::clamp(luaL_checknumber(L, 3), 10.0, 120.0));
    else luaL_error(L, "'%s' is not a member of Camera", key);
    return 0;
}

// -----------------------------------------------------------------------------
// Instance (Thin entt::entity handle + Physics + Lighting + Anim + VFX + Audio + UI)
// -----------------------------------------------------------------------------

int Instance_New(lua_State* L) {
    const char* className = luaL_checkstring(L, 1);
    entt::entity parent = CheckInstance(L, 2, true);
    LuaEngine* eng = GetEngine(L);
    World* world = eng ? eng->GetWorld() : nullptr;
    if (!world) luaL_error(L, "World unavailable");

    entt::entity e = world->CreateInstanceByClassName(className, parent);
    if (e == entt::null) luaL_error(L, "Unable to create Instance of type '%s'", className);
    if (PhysicsWorld* phys = eng->GetPhysics()) phys->SyncEntityHierarchy(*world, e);
    PushInstance(L, e);
    return 1;
}

int Instance_FindFirstChild(lua_State* L) {
    entt::entity self = CheckInstance(L, 1);
    const char* name = luaL_checkstring(L, 2);
    bool recursive = lua_toboolean(L, 3) != 0;
    World* world = GetEngine(L)->GetWorld();
    if (!world->IsValid(self)) { lua_pushnil(L); return 1; }
    PushInstance(L, world->FindFirstChild(self, name, recursive));
    return 1;
}

int Instance_GetChildren(lua_State* L) {
    entt::entity self = CheckInstance(L, 1);
    World* world = GetEngine(L)->GetWorld();
    lua_newtable(L);
    if (!world->IsValid(self)) return 1;
    auto children = world->GetChildren(self);
    for (size_t i = 0; i < children.size(); ++i) {
        PushInstance(L, children[i]);
        lua_rawseti(L, -2, static_cast<int>(i + 1));
    }
    return 1;
}

int Instance_Destroy(lua_State* L) {
    entt::entity self = CheckInstance(L, 1);
    LuaEngine* eng = GetEngine(L);
    World* world = eng->GetWorld();
    if (world->IsValid(self)) {
        std::function<void(entt::entity)> cleanupSubtree = [&](entt::entity e) {
            for (entt::entity c : world->GetChildren(e)) cleanupSubtree(c);
            if (PhysicsWorld* phys = eng->GetPhysics()) phys->SyncEntityDestroyed(e);
            if (AudioEngine* aud = eng->GetAudio()) aud->Stop(*world, e);
        };
        cleanupSubtree(self);
        world->DestroyEntity(self);
    }
    return 0;
}

int Instance_Clone(lua_State* L) {
    entt::entity self = CheckInstance(L, 1);
    World* world = GetEngine(L)->GetWorld();
    if (!world->IsValid(self)) { lua_pushnil(L); return 1; }
    PushInstance(L, world->CloneEntity(self, entt::null));
    return 1;
}

int Instance_IsA(lua_State* L) {
    entt::entity self = CheckInstance(L, 1);
    const char* target = luaL_checkstring(L, 2);
    World* world = GetEngine(L)->GetWorld();
    if (!world->IsValid(self)) { lua_pushboolean(L, 0); return 1; }
    const auto& inst = world->Registry().get<InstanceComponent>(self);
    bool match = (std::strcmp(target, "Instance") == 0) ||
                 (std::strcmp(target, ClassTypeToString(inst.classType)) == 0) ||
                 (std::strcmp(target, "Part") == 0 && inst.classType == ClassType::MeshPart);
    lua_pushboolean(L, match ? 1 : 0);
    return 1;
}

int Instance_ApplyImpulse(lua_State* L) {
    entt::entity self = CheckInstance(L, 1);
    glm::vec3 impulse = CheckVector3(L, 2);
    LuaEngine* eng = GetEngine(L);
    if (eng->GetWorld()->IsValid(self) && eng->GetPhysics()) eng->GetPhysics()->ApplyImpulse(*eng->GetWorld(), self, impulse);
    return 0;
}

int Instance_PlayAnimation(lua_State* L) {
    entt::entity self = CheckInstance(L, 1);
    const char* clip = luaL_checkstring(L, 2);
    float fade  = static_cast<float>(luaL_optnumber(L, 3, 0.2));
    float speed = static_cast<float>(luaL_optnumber(L, 4, 1.0));
    bool looped = lua_isnoneornil(L, 5) ? true : (lua_toboolean(L, 5) != 0);
    LuaEngine* eng = GetEngine(L);
    if (eng->GetWorld()->IsValid(self) && eng->GetAnimation()) eng->GetAnimation()->PlayAnimation(*eng->GetWorld(), self, clip, fade, speed, looped);
    return 0;
}

int Instance_StopAnimation(lua_State* L) {
    entt::entity self = CheckInstance(L, 1);
    float fade = static_cast<float>(luaL_optnumber(L, 2, 0.2));
    LuaEngine* eng = GetEngine(L);
    if (eng->GetWorld()->IsValid(self) && eng->GetAnimation()) eng->GetAnimation()->StopAnimation(*eng->GetWorld(), self, fade);
    return 0;
}

int Instance_GetAnimations(lua_State* L) {
    entt::entity self = CheckInstance(L, 1);
    LuaEngine* eng = GetEngine(L);
    lua_newtable(L);
    if (eng->GetWorld()->IsValid(self) && eng->GetAnimation()) {
        auto clips = eng->GetAnimation()->GetAnimations(*eng->GetWorld(), self);
        for (size_t i = 0; i < clips.size(); ++i) {
            lua_pushlstring(L, clips[i].data(), clips[i].size());
            lua_rawseti(L, -2, static_cast<int>(i + 1));
        }
    }
    return 1;
}

int Instance_SetAnimationSpeed(lua_State* L) {
    entt::entity self = CheckInstance(L, 1);
    float speed = static_cast<float>(luaL_checknumber(L, 2));
    LuaEngine* eng = GetEngine(L);
    if (eng->GetWorld()->IsValid(self) && eng->GetAnimation()) eng->GetAnimation()->SetAnimationSpeed(*eng->GetWorld(), self, speed);
    return 0;
}

int Instance_Play(lua_State* L) {
    entt::entity self = CheckInstance(L, 1);
    LuaEngine* eng = GetEngine(L); World* w = eng->GetWorld();
    if (!w->IsValid(self)) return 0;
    if (w->Registry().all_of<SoundComponent>(self) && eng->GetAudio()) eng->GetAudio()->Play(*w, self);
    else if (w->Registry().all_of<VfxSystemComponent>(self) && eng->GetVfx()) eng->GetVfx()->Play(*w, self);
    return 0;
}

int Instance_Stop(lua_State* L) {
    entt::entity self = CheckInstance(L, 1);
    LuaEngine* eng = GetEngine(L); World* w = eng->GetWorld();
    if (!w->IsValid(self)) return 0;
    if (w->Registry().all_of<SoundComponent>(self) && eng->GetAudio()) eng->GetAudio()->Stop(*w, self);
    else if (w->Registry().all_of<VfxSystemComponent>(self) && eng->GetVfx()) eng->GetVfx()->Stop(*w, self);
    return 0;
}

int Instance_Pause(lua_State* L) {
    entt::entity self = CheckInstance(L, 1);
    LuaEngine* eng = GetEngine(L); World* w = eng->GetWorld();
    if (w->IsValid(self) && w->Registry().all_of<SoundComponent>(self) && eng->GetAudio()) eng->GetAudio()->Pause(*w, self);
    return 0;
}

int Instance_IsPlaying(lua_State* L) {
    entt::entity self = CheckInstance(L, 1);
    LuaEngine* eng = GetEngine(L); World* w = eng->GetWorld();
    bool p = false;
    if (w->IsValid(self)) {
        if (w->Registry().all_of<SoundComponent>(self) && eng->GetAudio()) p = eng->GetAudio()->IsPlaying(*w, self);
        else if (auto* vfx = w->Registry().try_get<VfxSystemComponent>(self)) p = vfx->playing;
    }
    lua_pushboolean(L, p ? 1 : 0);
    return 1;
}

int Instance_VfxClear(lua_State* L) {
    entt::entity self = CheckInstance(L, 1);
    LuaEngine* eng = GetEngine(L);
    if (eng->GetVfx() && eng->GetWorld()->IsValid(self)) eng->GetVfx()->Clear(*eng->GetWorld(), self);
    return 0;
}

int Instance_VfxBurst(lua_State* L) {
    entt::entity self = CheckInstance(L, 1);
    int count = luaL_checkinteger(L, 2);
    const char* name = luaL_optstring(L, 3, "");
    LuaEngine* eng = GetEngine(L);
    if (eng->GetVfx() && eng->GetWorld()->IsValid(self)) eng->GetVfx()->Burst(*eng->GetWorld(), self, count, name);
    return 0;
}

int Instance_VfxSetParam(lua_State* L) {
    entt::entity self = CheckInstance(L, 1);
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

// Phase 5B: ScreenGui RmlUi DOM methods
int ScreenGui_SetText(lua_State* L) {
    entt::entity self = CheckInstance(L, 1);
    const char* id = luaL_checkstring(L, 2);
    const char* txt = luaL_checkstring(L, 3);
    LuaEngine* eng = GetEngine(L);
    if (eng->GetUi()) eng->GetUi()->SetText(*eng->GetWorld(), self, id, txt);
    return 0;
}

int ScreenGui_SetProperty(lua_State* L) {
    entt::entity self = CheckInstance(L, 1);
    const char* id = luaL_checkstring(L, 2);
    const char* prop = luaL_checkstring(L, 3);
    const char* val = luaL_checkstring(L, 4);
    LuaEngine* eng = GetEngine(L);
    if (eng->GetUi()) eng->GetUi()->SetProperty(*eng->GetWorld(), self, id, prop, val);
    return 0;
}

int ScreenGui_SetClass(lua_State* L) {
    entt::entity self = CheckInstance(L, 1);
    const char* id = luaL_checkstring(L, 2);
    const char* cls = luaL_checkstring(L, 3);
    bool active = lua_toboolean(L, 4) != 0;
    LuaEngine* eng = GetEngine(L);
    if (eng->GetUi()) eng->GetUi()->SetClass(*eng->GetWorld(), self, id, cls, active);
    return 0;
}

int ScreenGui_SetVisible(lua_State* L) {
    entt::entity self = CheckInstance(L, 1);
    const char* id = luaL_checkstring(L, 2);
    bool visible = lua_toboolean(L, 3) != 0;
    LuaEngine* eng = GetEngine(L);
    if (eng->GetUi()) eng->GetUi()->SetVisible(*eng->GetWorld(), self, id, visible);
    return 0;
}

int ScreenGui_GetAttribute(lua_State* L) {
    entt::entity self = CheckInstance(L, 1);
    const char* id = luaL_checkstring(L, 2);
    const char* attr = luaL_checkstring(L, 3);
    LuaEngine* eng = GetEngine(L);
    if (eng->GetUi()) {
        if (auto val = eng->GetUi()->GetAttribute(*eng->GetWorld(), self, id, attr)) {
            lua_pushlstring(L, val->data(), val->size());
            return 1;
        }
    }
    lua_pushnil(L);
    return 1;
}

int ScreenGui_SetAttribute(lua_State* L) {
    entt::entity self = CheckInstance(L, 1);
    const char* id = luaL_checkstring(L, 2);
    const char* attr = luaL_checkstring(L, 3);
    const char* val = luaL_checkstring(L, 4);
    LuaEngine* eng = GetEngine(L);
    if (eng->GetUi()) eng->GetUi()->SetAttribute(*eng->GetWorld(), self, id, attr, val);
    return 0;
}

int ScreenGui_OnClick(lua_State* L) {
    entt::entity self = CheckInstance(L, 1);
    const char* id = luaL_checkstring(L, 2);
    luaL_checktype(L, 3, LUA_TFUNCTION);
    LuaEngine* eng = GetEngine(L);
    if (eng->GetUi()) eng->GetUi()->RegisterDomEvent(*eng->GetWorld(), self, id, true);
    int fnRef = lua_ref(L, 3);
    PushConnection(L, eng->AddConnection(SignalKind::UiClick, self, fnRef, id));
    return 1;
}

int ScreenGui_OnHover(lua_State* L) {
    entt::entity self = CheckInstance(L, 1);
    const char* id = luaL_checkstring(L, 2);
    luaL_checktype(L, 3, LUA_TFUNCTION);
    LuaEngine* eng = GetEngine(L);
    if (eng->GetUi()) eng->GetUi()->RegisterDomEvent(*eng->GetWorld(), self, id, false);
    int fnRef = lua_ref(L, 3);
    PushConnection(L, eng->AddConnection(SignalKind::UiHover, self, fnRef, id));
    return 1;
}

int SoundService_PlayOneShot(lua_State* L) {
    entt::entity self = CheckInstance(L, 1);
    LuaEngine* eng = GetEngine(L);
    World* world = eng->GetWorld();
    if (self != world->GetSoundService()) luaL_error(L, "PlayOneShot must be called on SoundService");

    const char* path = luaL_checkstring(L, 2);
    float volume = static_cast<float>(luaL_optnumber(L, 3, 1.0));
    float pitch  = static_cast<float>(luaL_optnumber(L, 4, 1.0));

    std::optional<glm::vec3> posOpt;
    if (!lua_isnoneornil(L, 5)) {
        glm::vec3 p; glm::mat4 cf;
        if (TryGetVector3(L, 5, p)) posOpt = p;
        else if (TryGetCFrame(L, 5, cf)) posOpt = glm::vec3(cf[3]);
        else luaL_error(L, "PlayOneShot position must be Vector3, CFrame, or nil");
    }
    if (AudioEngine* aud = eng->GetAudio()) aud->PlayOneShot(world, path, volume, pitch, posOpt);
    return 0;
}

int Workspace_Raycast(lua_State* L) {
    entt::entity self = CheckInstance(L, 1);
    glm::vec3 origin = CheckVector3(L, 2), direction = CheckVector3(L, 3);
    LuaEngine* eng = GetEngine(L); World* world = eng->GetWorld();
    if (self != world->GetWorkspace()) luaL_error(L, "Raycast must be called on Workspace");
    if (!eng->GetPhysics()) { lua_pushnil(L); return 1; }

    auto hit = eng->GetPhysics()->Raycast(*world, origin, direction);
    if (!hit) { lua_pushnil(L); return 1; }
    lua_newtable(L);
    PushInstance(L, hit->entity); lua_setfield(L, -2, "Instance");
    PushVector3(L, hit->position); lua_setfield(L, -2, "Position");
    PushVector3(L, hit->normal);   lua_setfield(L, -2, "Normal");
    lua_pushnumber(L, static_cast<double>(hit->distance)); lua_setfield(L, -2, "Distance");
    return 1;
}

template<class T> void PushField(lua_State* L,const T& x,const char* name) {
    if constexpr(std::is_same_v<T,glm::vec3>) {
        if (!strcmp(name,"SunDirection")) PushVector3(L,x); else PushColor3(L,x);
    } else if constexpr(std::is_same_v<T,std::string>) lua_pushstring(L,x.c_str());
    else if constexpr(std::is_same_v<T,bool>) lua_pushboolean(L,x);
    else lua_pushnumber(L,x);
}
template<class T> void SetFieldValue(lua_State* L,T& x,const char* name,double lo,double hi) {
    if constexpr(std::is_same_v<T,glm::vec3>) {
        if (!strcmp(name,"SunDirection")) {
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
int Instance_GetService(lua_State* L) {
    entt::entity self = CheckInstance(L, 1);
    const char* s = luaL_checkstring(L, 2);
    World* w = GetEngine(L)->GetWorld();
    if (self != w->GetDataModel()) luaL_error(L, "GetService can only be called on game");
    if (!strcmp(s,"TweenService")) { lua_getglobal(L,"TweenService"); return 1; }
    if (std::strcmp(s, "Workspace") == 0)        { PushInstance(L, w->GetWorkspace()); return 1; }
    if (std::strcmp(s, "Lighting") == 0)         { PushInstance(L, w->GetLighting()); return 1; }
    if (std::strcmp(s, "SoundService") == 0)     { PushInstance(L, w->GetSoundService()); return 1; }
    if (std::strcmp(s, "StarterGui") == 0)       { PushInstance(L, w->GetStarterGui()); return 1; }
    if (std::strcmp(s, "RunService") == 0)       { PushRunService(L); return 1; }
    if (std::strcmp(s, "VfxService") == 0)       { PushVfxService(L); return 1; }
    if (std::strcmp(s, "UserInputService") == 0) { PushUserInputService(L); return 1; }
    luaL_error(L, "Unknown service '%s'", s); return 0;
}

int Instance_Index(lua_State* L) {
    entt::entity self = CheckInstance(L, 1);
    const char* key = luaL_checkstring(L, 2);
    LuaEngine* eng = GetEngine(L);
    World* world = eng->GetWorld();
    if (!world->IsValid(self)) luaL_error(L, "Attempt to index destroyed Instance");

    auto& reg = world->Registry();
    const auto& inst = reg.get<InstanceComponent>(self);

    // Methods
    if (std::strcmp(key, "FindFirstChild") == 0)    { lua_pushcfunction(L, Instance_FindFirstChild, "Instance.FindFirstChild"); return 1; }
    if (std::strcmp(key, "GetChildren") == 0)       { lua_pushcfunction(L, Instance_GetChildren, "Instance.GetChildren"); return 1; }
    if (std::strcmp(key, "Destroy") == 0)           { lua_pushcfunction(L, Instance_Destroy, "Instance.Destroy"); return 1; }
    if (std::strcmp(key, "Clone") == 0)             { lua_pushcfunction(L, Instance_Clone, "Instance.Clone"); return 1; }
    if (std::strcmp(key, "IsA") == 0)               { lua_pushcfunction(L, Instance_IsA, "Instance.IsA"); return 1; }
    if (std::strcmp(key, "ApplyImpulse") == 0)      { lua_pushcfunction(L, Instance_ApplyImpulse, "Instance.ApplyImpulse"); return 1; }
    if (std::strcmp(key, "PlayAnimation") == 0)     { lua_pushcfunction(L, Instance_PlayAnimation, "MeshPart.PlayAnimation"); return 1; }
    if (std::strcmp(key, "StopAnimation") == 0)     { lua_pushcfunction(L, Instance_StopAnimation, "MeshPart.StopAnimation"); return 1; }
    if (std::strcmp(key, "GetAnimations") == 0)     { lua_pushcfunction(L, Instance_GetAnimations, "MeshPart.GetAnimations"); return 1; }
    if (std::strcmp(key, "SetAnimationSpeed") == 0) { lua_pushcfunction(L, Instance_SetAnimationSpeed, "MeshPart.SetAnimationSpeed"); return 1; }
    if (std::strcmp(key, "Play") == 0)              { lua_pushcfunction(L, Instance_Play, "Instance.Play"); return 1; }
    if (std::strcmp(key, "Stop") == 0)              { lua_pushcfunction(L, Instance_Stop, "Instance.Stop"); return 1; }
    if (std::strcmp(key, "Pause") == 0)             { lua_pushcfunction(L, Instance_Pause, "Sound.Pause"); return 1; }
    if (std::strcmp(key, "IsPlaying") == 0)         { lua_pushcfunction(L, Instance_IsPlaying, "Sound.IsPlaying"); return 1; }
    if (std::strcmp(key, "Clear") == 0)             { lua_pushcfunction(L, Instance_VfxClear, "VfxSystem.Clear"); return 1; }
    if (std::strcmp(key, "Burst") == 0)             { lua_pushcfunction(L, Instance_VfxBurst, "VfxSystem.Burst"); return 1; }
    if (std::strcmp(key, "SetParam") == 0)          { lua_pushcfunction(L, Instance_VfxSetParam, "VfxSystem.SetParam"); return 1; }
    if (std::strcmp(key, "SetText") == 0)           { lua_pushcfunction(L, ScreenGui_SetText, "ScreenGui.SetText"); return 1; }
    if (std::strcmp(key, "SetProperty") == 0)       { lua_pushcfunction(L, ScreenGui_SetProperty, "ScreenGui.SetProperty"); return 1; }
    if (std::strcmp(key, "SetClass") == 0)          { lua_pushcfunction(L, ScreenGui_SetClass, "ScreenGui.SetClass"); return 1; }
    if (std::strcmp(key, "SetVisible") == 0)        { lua_pushcfunction(L, ScreenGui_SetVisible, "ScreenGui.SetVisible"); return 1; }
    if (std::strcmp(key, "GetAttribute") == 0)      { lua_pushcfunction(L, ScreenGui_GetAttribute, "ScreenGui.GetAttribute"); return 1; }
    if (std::strcmp(key, "SetAttribute") == 0)      { lua_pushcfunction(L, ScreenGui_SetAttribute, "ScreenGui.SetAttribute"); return 1; }
    if (std::strcmp(key, "OnClick") == 0)           { lua_pushcfunction(L, ScreenGui_OnClick, "ScreenGui.OnClick"); return 1; }
    if (std::strcmp(key, "OnHover") == 0)           { lua_pushcfunction(L, ScreenGui_OnHover, "ScreenGui.OnHover"); return 1; }

    if (std::strcmp(key, "PlayOneShot") == 0 && self == world->GetSoundService()) {
        lua_pushcfunction(L, SoundService_PlayOneShot, "SoundService.PlayOneShot"); return 1;
    }
    if (std::strcmp(key, "Raycast") == 0 && self == world->GetWorkspace()) {
        lua_pushcfunction(L, Workspace_Raycast, "Workspace.Raycast"); return 1;
    }
    if (std::strcmp(key, "CurrentCamera") == 0 && self == world->GetWorkspace()) { PushCamera(L); return 1; }
    if (std::strcmp(key, "GetService") == 0 && self == world->GetDataModel()) {
        lua_pushcfunction(L, Instance_GetService, "DataModel.GetService"); return 1;
    }

    if (std::strcmp(key, "Name") == 0)      { lua_pushlstring(L, inst.name.data(), inst.name.size()); return 1; }
    if (std::strcmp(key, "ClassName") == 0) { lua_pushstring(L, ClassTypeToString(inst.classType)); return 1; }
    if (std::strcmp(key, "Parent") == 0)    { PushInstance(L, reg.get<HierarchyComponent>(self).parent); return 1; }

    if (self == world->GetDataModel()) {
        if (std::strcmp(key, "Workspace") == 0)        { PushInstance(L, world->GetWorkspace()); return 1; }
        if (!strcmp(key,"TweenService")) { lua_getglobal(L,"TweenService"); return 1; }
        if (std::strcmp(key, "Lighting") == 0)         { PushInstance(L, world->GetLighting()); return 1; }
        if (std::strcmp(key, "SoundService") == 0)     { PushInstance(L, world->GetSoundService()); return 1; }
        if (std::strcmp(key, "StarterGui") == 0)       { PushInstance(L, world->GetStarterGui()); return 1; }
        if (std::strcmp(key, "RunService") == 0)       { PushRunService(L); return 1; }
        if (std::strcmp(key, "VfxService") == 0)       { PushVfxService(L); return 1; }
        if (std::strcmp(key, "UserInputService") == 0) { PushUserInputService(L); return 1; }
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
        if (std::strcmp(key, "AudioPath") == 0)   { lua_pushlstring(L, snd->audioPath.data(), snd->audioPath.size()); return 1; }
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
#define FIELD(T,m,N,g,l,h,d) if (!std::strcmp(key,#N)) { PushField(L,obj->m,#N); return 1; }
#include "engine/ecs/Lighting.inc"
#undef FIELD
    }
    if (auto* obj = reg.try_get<LightComponent>(self)) {
#define FIELD(T,m,N,g,l,h,d) if (!std::strcmp(key,#N)) { PushField(L,obj->m,#N); return 1; }
#include "engine/ecs/Light.inc"
#undef FIELD
    }
    if (!strcmp(key,"Smoothness")) key="Glossiness";
    if (auto* obj = reg.try_get<PartComponent>(self)) {
#define FIELD(T,m,N,g,l,h,d) if (!std::strcmp(key,#N)) { PushField(L,obj->m,#N); return 1; }
#include "engine/ecs/Surface.inc"
#undef FIELD
    }

    if (auto* vfx = reg.try_get<VfxSystemComponent>(self)) {
        if (std::strcmp(key, "AttachBone") == 0) { lua_pushlstring(L, vfx->attachBone.data(), vfx->attachBone.size()); return 1; }
        if (std::strcmp(key, "PresetPath") == 0) { lua_pushlstring(L, vfx->presetPath.data(), vfx->presetPath.size()); return 1; }
        if (std::strcmp(key, "Playing") == 0)    { lua_pushboolean(L, vfx->playing ? 1 : 0); return 1; }
        if (std::strcmp(key, "Looping") == 0)    { lua_pushboolean(L, vfx->looping ? 1 : 0); return 1; }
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

    entt::entity child = world->FindFirstChild(self, key, false);
    if (child != entt::null) { PushInstance(L, child); return 1; }
    lua_pushnil(L); return 1;
}

int Instance_NewIndex(lua_State* L) {
    entt::entity self = CheckInstance(L, 1);
    const char* key = luaL_checkstring(L, 2);
    LuaEngine* eng = GetEngine(L);
    World* world = eng->GetWorld();
    PhysicsWorld* physWorld = eng->GetPhysics();

    if (!world->IsValid(self)) luaL_error(L, "Attempt to modify destroyed Instance");
    auto& reg = world->Registry();

    if (std::strcmp(key, "Name") == 0) {
        if (!world->IsProtectedService(self)) reg.get<InstanceComponent>(self).name = luaL_checkstring(L, 3);
        return 0;
    }
    if (std::strcmp(key, "Parent") == 0) {
        world->SetParent(self, CheckInstance(L, 3, true), false);
        if (physWorld) physWorld->SyncEntityHierarchy(*world, self);
        return 0;
    }

    if (auto* sg = reg.try_get<ScreenGuiComponent>(self)) {
        if (std::strcmp(key, "DocumentPath") == 0) { sg->documentPath = luaL_checkstring(L, 3); return 0; }
        if (std::strcmp(key, "Enabled") == 0)      { sg->enabled      = lua_toboolean(L, 3) != 0; return 0; }
        if (std::strcmp(key, "ZIndex") == 0)       { sg->zIndex       = luaL_checkinteger(L, 3); return 0; }
    }

    if (auto* ss = reg.try_get<SoundServiceComponent>(self)) {
        if (std::strcmp(key, "MasterVolume") == 0) { ss->masterVolume = std::clamp(static_cast<float>(luaL_checknumber(L, 3)), 0.0f, 2.0f); return 0; }
        if (std::strcmp(key, "BGMVolume") == 0)    { ss->bgmVolume    = std::clamp(static_cast<float>(luaL_checknumber(L, 3)), 0.0f, 2.0f); return 0; }
        if (std::strcmp(key, "SFXVolume") == 0)    { ss->sfxVolume    = std::clamp(static_cast<float>(luaL_checknumber(L, 3)), 0.0f, 2.0f); return 0; }
        if (std::strcmp(key, "VoiceVolume") == 0)  { ss->voiceVolume  = std::clamp(static_cast<float>(luaL_checknumber(L, 3)), 0.0f, 2.0f); return 0; }
    }

    if (auto* snd = reg.try_get<SoundComponent>(self)) {
        if (std::strcmp(key, "AudioPath") == 0)   { snd->audioPath   = luaL_checkstring(L, 3); return 0; }
        if (std::strcmp(key, "Volume") == 0)      { snd->volume      = std::max(0.0f, static_cast<float>(luaL_checknumber(L, 3))); return 0; }
        if (std::strcmp(key, "Pitch") == 0)       { snd->pitch       = std::clamp(static_cast<float>(luaL_checknumber(L, 3)), 0.1f, 4.0f); return 0; }
        if (std::strcmp(key, "Looped") == 0)      { snd->looped      = lua_toboolean(L, 3) != 0; return 0; }
        if (std::strcmp(key, "PlayOnStart") == 0) { snd->playOnStart = lua_toboolean(L, 3) != 0; return 0; }
        if (std::strcmp(key, "Spatial3D") == 0)   { snd->spatial3D   = lua_toboolean(L, 3) != 0; return 0; }
        if (std::strcmp(key, "MinDistance") == 0) { snd->minDistance = std::max(0.1f, static_cast<float>(luaL_checknumber(L, 3))); return 0; }
        if (std::strcmp(key, "MaxDistance") == 0) { snd->maxDistance = std::max(0.2f, static_cast<float>(luaL_checknumber(L, 3))); return 0; }
        if (std::strcmp(key, "Group") == 0)       { snd->group       = luaL_checkstring(L, 3); return 0; }
        if (std::strcmp(key, "Playing") == 0) {
            bool p = lua_toboolean(L, 3) != 0;
            if (AudioEngine* aud = eng->GetAudio()) { if (p) aud->Play(*world, self); else aud->Stop(*world, self); }
            else snd->playing = p;
            return 0;
        }
    }

    if (auto* obj = reg.try_get<LightingComponent>(self)) {
#define FIELD(T,m,N,g,l,h,d) if (!std::strcmp(key,#N)) { SetFieldValue(L,obj->m,#N,l,h); if (!std::strcmp(key,"ClockTime") || !std::strcmp(key,"SunAzimuth")) obj->UpdateSun(); return 0; }
#include "engine/ecs/Lighting.inc"
#undef FIELD
    }
    if (auto* obj = reg.try_get<LightComponent>(self)) {
#define FIELD(T,m,N,g,l,h,d) if (!std::strcmp(key,#N)) { SetFieldValue(L,obj->m,#N,l,h); return 0; }
#include "engine/ecs/Light.inc"
#undef FIELD
    }
    if (!strcmp(key,"Smoothness")) key="Glossiness";
    if (auto* obj = reg.try_get<PartComponent>(self)) {
#define FIELD(T,m,N,g,l,h,d) if (!std::strcmp(key,#N)) { SetFieldValue(L,obj->m,#N,l,h); return 0; }
#include "engine/ecs/Surface.inc"
#undef FIELD
    }

    if (auto* vfx = reg.try_get<VfxSystemComponent>(self)) {
        if (std::strcmp(key, "AttachBone") == 0) { vfx->attachBone = luaL_checkstring(L, 3); return 0; }
        if (std::strcmp(key, "Looping") == 0)    { vfx->looping = lua_toboolean(L, 3) != 0; return 0; }
        if (std::strcmp(key, "Playing") == 0) {
            bool p = lua_toboolean(L, 3) != 0;
            if (eng->GetVfx()) { if (p) eng->GetVfx()->Play(*world, self); else eng->GetVfx()->Stop(*world, self); }
            else vfx->playing = p;
            return 0;
        }
        if (std::strcmp(key, "PresetPath") == 0) {
            VfxSystemComponent loaded;
            if (LoadVfxPresetFile(luaL_checkstring(L, 3), loaded)) {
                loaded.attachBone = vfx->attachBone; *vfx = std::move(loaded);
                if (eng->GetVfx()) eng->GetVfx()->Reset(*world, self);
            }
            return 0;
        }
    }

    if (auto* tr = reg.try_get<TransformComponent>(self)) {
        if (std::strcmp(key, "Position") == 0) {
            glm::vec3 np = CheckVector3(L, 3);
            glm::quat rot = glm::normalize(glm::quat_cast(glm::mat3(world->GetWorldMatrix(self))));
            world->SetWorldTransform(self, np, rot);
            if (physWorld) physWorld->SyncEntityTransform(*world, self, false);
            return 0;
        }
        if (std::strcmp(key, "Rotation") == 0 || std::strcmp(key, "Orientation") == 0) {
            glm::vec3 deg = CheckVector3(L, 3);
            glm::mat4 wm = world->GetWorldMatrix(self);
            glm::quat rot = glm::normalize(glm::quat_cast(glm::mat3(Mat4FromEulerXYZ(glm::radians(deg.x), glm::radians(deg.y), glm::radians(deg.z)))));
            world->SetWorldTransform(self, glm::vec3(wm[3]), rot);
            if (physWorld) physWorld->SyncEntityTransform(*world, self, false);
            return 0;
        }
        if (std::strcmp(key, "CFrame") == 0) {
            glm::mat4 cf = CheckCFrame(L, 3);
            world->SetWorldTransform(self, glm::vec3(cf[3]), glm::normalize(glm::quat_cast(glm::mat3(cf))));
            if (physWorld) physWorld->SyncEntityTransform(*world, self, false);
            return 0;
        }
        if (std::strcmp(key, "Size") == 0) {
            tr->size = glm::max(CheckVector3(L, 3), glm::vec3(0.05f));
            if (physWorld) physWorld->SyncEntityTransform(*world, self, true);
            return 0;
        }
    }

    if (auto* part = reg.try_get<PartComponent>(self)) {
        if (std::strcmp(key, "Color") == 0)            { part->color = CheckColor3(L, 3); return 0; }
        if (std::strcmp(key, "CustomVertShader") == 0) { part->customVertPath = luaL_checkstring(L, 3); return 0; }
        if (std::strcmp(key, "CustomFragShader") == 0) { part->customFragPath = luaL_checkstring(L, 3); return 0; }
    }

    if (auto* mp = reg.try_get<MeshPartComponent>(self)) {
        if (std::strcmp(key, "MeshPath") == 0) {
            mp->meshPath = luaL_checkstring(L, 3);
            if (eng->GetAnimation()) eng->GetAnimation()->PreloadMesh(mp->meshPath);
            if (physWorld) physWorld->SyncEntityTransform(*world, self, true);
            return 0;
        }
    }

    if (auto* phys = reg.try_get<PhysicsBodyComponent>(self)) {
        if (std::strcmp(key, "Anchored") == 0)    { phys->anchored = lua_toboolean(L, 3) != 0; if (physWorld) physWorld->SyncEntityPhysicsProps(*world, self); return 0; }
        if (std::strcmp(key, "CanCollide") == 0)  { phys->canCollide = lua_toboolean(L, 3) != 0; if (physWorld) physWorld->SyncEntityPhysicsProps(*world, self); return 0; }
        if (std::strcmp(key, "Friction") == 0)    { phys->friction = std::max(0.0f, static_cast<float>(luaL_checknumber(L, 3))); if (physWorld) physWorld->SyncEntityPhysicsProps(*world, self); return 0; }
        if (std::strcmp(key, "Restitution") == 0) { phys->restitution = std::clamp(static_cast<float>(luaL_checknumber(L, 3)), 0.0f, 1.0f); if (physWorld) physWorld->SyncEntityPhysicsProps(*world, self); return 0; }
        if (std::strcmp(key, "AssemblyLinearVelocity") == 0 || std::strcmp(key, "Velocity") == 0) { phys->linearVelocity = CheckVector3(L, 3); if (physWorld) physWorld->SyncEntityPhysicsProps(*world, self); return 0; }
        if (std::strcmp(key, "AssemblyAngularVelocity") == 0) { phys->angularVelocity = CheckVector3(L, 3); if (physWorld) physWorld->SyncEntityPhysicsProps(*world, self); return 0; }
    }

    if (auto* sc = reg.try_get<ScriptComponent>(self)) {
        if (std::strcmp(key, "Source") == 0)  { sc->source = luaL_checkstring(L, 3); return 0; }
        if (std::strcmp(key, "Enabled") == 0) { sc->enabled = lua_toboolean(L, 3) != 0; return 0; }
    }

    luaL_error(L, "'%s' is not a writable property of %s",
               key, ClassTypeToString(reg.get<InstanceComponent>(self).classType));
    return 0;
}

int Instance_Eq(lua_State* L) { lua_pushboolean(L, CheckInstance(L, 1) == CheckInstance(L, 2) ? 1 : 0); return 1; }

int Instance_ToString(lua_State* L) {
    entt::entity self = CheckInstance(L, 1);
    World* w = GetEngine(L)->GetWorld();
    if (!w->IsValid(self)) { lua_pushstring(L, "<Destroyed Instance>"); return 1; }
    const auto& n = w->Registry().get<InstanceComponent>(self).name;
    lua_pushlstring(L, n.data(), n.size()); return 1;
}

} // namespace

// -----------------------------------------------------------------------------
// LuaEngine Lifecycle & Event Dispatch
// -----------------------------------------------------------------------------

LuaEngine::~LuaEngine() { Stop(); }

int LuaEngine::AddConnection(SignalKind kind, entt::entity owner, int fnRef, std::string elementId) {
    int id = m_nextConnId++;
    m_connections.push_back(SignalConnection{id, fnRef, kind, owner, std::move(elementId), true});
    return id;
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
    for (const auto& c : m_connections) if (c.id == id) return c.connected;
    return false;
}

void LuaEngine::PruneDisconnected() {
    m_connections.erase(
        std::remove_if(m_connections.begin(), m_connections.end(),
                       [](const SignalConnection& c) { return !c.connected; }),
        m_connections.end()
    );
}

double LuaEngine::ElapsedSeconds() const {
    return std::chrono::duration<double>(std::chrono::steady_clock::now() - m_startTime).count();
}

void LuaEngine::ApplyPreset(const LightingConfig& target,float duration){
    if(!m_world) return;
    auto& current=m_world->Registry().get<LightingComponent>(m_world->GetLighting());
    if(duration>0 && std::isfinite(duration)) m_transition=Transition{current,target,0,duration};
    else { m_transition.reset(); current=target; }
}

void LuaEngine::RegisterBindings() {
    lua_pushlightuserdata(m_L, this);
    lua_setfield(m_L, LUA_REGISTRYINDEX, kEngineRegKey);

    lua_pushcfunction(m_L, LuaPrint, "print"); lua_setglobal(m_L, "print");
    lua_pushcfunction(m_L, LuaWarn,  "warn");  lua_setglobal(m_L, "warn");
    lua_pushcfunction(m_L, LuaTick,  "tick");  lua_setglobal(m_L, "tick");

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
                GetEngine(L)->ApplyPreset(BuiltinLighting(i),seconds);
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

    luaL_newmetatable(m_L, kMtVector3);
    SetFieldFn(m_L, -1, "__index", Vec3_Index); SetFieldFn(m_L, -1, "__add", Vec3_Add);
    SetFieldFn(m_L, -1, "__sub", Vec3_Sub);     SetFieldFn(m_L, -1, "__mul", Vec3_Mul);
    SetFieldFn(m_L, -1, "__div", Vec3_Div);     SetFieldFn(m_L, -1, "__unm", Vec3_Unm);
    SetFieldFn(m_L, -1, "__eq", Vec3_Eq);       SetFieldFn(m_L, -1, "__tostring", Vec3_ToString);
    lua_pop(m_L, 1);

    lua_newtable(m_L);
    SetFieldFn(m_L, -1, "new", Vec3_New);
    PushVector3(m_L, {0,0,0}); lua_setfield(m_L, -2, "zero");
    PushVector3(m_L, {1,1,1}); lua_setfield(m_L, -2, "one");
    PushVector3(m_L, {1,0,0}); lua_setfield(m_L, -2, "xAxis");
    PushVector3(m_L, {0,1,0}); lua_setfield(m_L, -2, "yAxis");
    PushVector3(m_L, {0,0,1}); lua_setfield(m_L, -2, "zAxis");
    lua_setglobal(m_L, "Vector3");

    luaL_newmetatable(m_L, kMtCFrame);
    SetFieldFn(m_L, -1, "__index", CFrame_Index); SetFieldFn(m_L, -1, "__mul", CFrame_Mul);
    SetFieldFn(m_L, -1, "__add", CFrame_Add);     SetFieldFn(m_L, -1, "__sub", CFrame_Sub);
    SetFieldFn(m_L, -1, "__tostring", CFrame_ToString);
    lua_pop(m_L, 1);

    lua_newtable(m_L);
    SetFieldFn(m_L, -1, "new", CFrame_New); SetFieldFn(m_L, -1, "Angles", CFrame_Angles);
    SetFieldFn(m_L, -1, "fromEulerAnglesXYZ", CFrame_Angles); SetFieldFn(m_L, -1, "lookAt", CFrame_LookAt);
    PushCFrame(m_L, glm::mat4(1.0f)); lua_setfield(m_L, -2, "identity");
    lua_setglobal(m_L, "CFrame");

    luaL_newmetatable(m_L, kMtColor3);
    SetFieldFn(m_L, -1, "__index", Color3_Index); SetFieldFn(m_L, -1, "__eq", Color3_Eq);
    SetFieldFn(m_L, -1, "__tostring", Color3_ToString);
    lua_pop(m_L, 1);

    lua_newtable(m_L);
    SetFieldFn(m_L, -1, "new", Color3_New); SetFieldFn(m_L, -1, "fromRGB", Color3_FromRGB);
    SetFieldFn(m_L, -1, "fromHSV", Color3_FromHSV);
    lua_setglobal(m_L, "Color3");

    luaL_newmetatable(m_L, kMtConnection); SetFieldFn(m_L, -1, "__index", Connection_Index); lua_pop(m_L, 1);
    luaL_newmetatable(m_L, kMtSignal);     SetFieldFn(m_L, -1, "__index", Signal_Index);     lua_pop(m_L, 1);
    luaL_newmetatable(m_L, kMtRunService); SetFieldFn(m_L, -1, "__index", RunService_Index); lua_pop(m_L, 1);
    luaL_newmetatable(m_L, kMtVfxService); SetFieldFn(m_L, -1, "__index", VfxService_Index); lua_pop(m_L, 1);

    luaL_newmetatable(m_L, kMtUserInputService);
    SetFieldFn(m_L, -1, "__index",    UIS_Index);
    SetFieldFn(m_L, -1, "__newindex", UIS_NewIndex);
    lua_pop(m_L, 1);

    luaL_newmetatable(m_L, kMtSettings);
    SetFieldFn(m_L, -1, "__index",    Settings_Index);
    SetFieldFn(m_L, -1, "__newindex", Settings_NewIndex);
    lua_pop(m_L, 1);

    luaL_newmetatable(m_L, kMtCamera);
    SetFieldFn(m_L, -1, "__index",    Camera_Index);
    SetFieldFn(m_L, -1, "__newindex", Camera_NewIndex);
    lua_pop(m_L, 1);

    luaL_newmetatable(m_L, kMtInstance);
    SetFieldFn(m_L, -1, "__index",    Instance_Index);
    SetFieldFn(m_L, -1, "__newindex", Instance_NewIndex);
    SetFieldFn(m_L, -1, "__eq",       Instance_Eq);
    SetFieldFn(m_L, -1, "__tostring", Instance_ToString);
    lua_pop(m_L, 1);

    lua_newtable(m_L);
    SetFieldFn(m_L, -1, "new", Instance_New);
    lua_setglobal(m_L, "Instance");

    PushInstance(m_L, m_world->GetDataModel());    lua_setglobal(m_L, "game");
    PushInstance(m_L, m_world->GetWorkspace());    lua_setglobal(m_L, "Workspace");
    PushInstance(m_L, m_world->GetWorkspace());    lua_setglobal(m_L, "workspace");
    PushInstance(m_L, m_world->GetLighting());     lua_setglobal(m_L, "Lighting");
    PushInstance(m_L, m_world->GetSoundService()); lua_setglobal(m_L, "SoundService");
    PushInstance(m_L, m_world->GetStarterGui());   lua_setglobal(m_L, "StarterGui");
    PushRunService(m_L);                           lua_setglobal(m_L, "RunService");
    PushVfxService(m_L);                           lua_setglobal(m_L, "VfxService");
    PushUserInputService(m_L);                     lua_setglobal(m_L, "UserInputService");

    lua_newuserdata(m_L, 1);
    luaL_getmetatable(m_L, kMtSettings);
    lua_setmetatable(m_L, -2);
    lua_setglobal(m_L, "Settings");
}

void LuaEngine::RunScriptEntity(entt::entity scriptEntity) {
    auto& reg = m_world->Registry();
    const auto& inst = reg.get<InstanceComponent>(scriptEntity);
    const auto& sc = reg.get<ScriptComponent>(scriptEntity);
    if (!sc.enabled) return;
    std::string source = sc.source;
    if (!sc.filePath.empty()) { // A script stored in the project's scripts/ folder
        const auto path = ResolveInside(std::filesystem::current_path(), sc.filePath);
        if (!path || !ReadFile(*path, source)) {
            Logger::Error("[" + inst.name + "] Script file not found in the project: " + sc.filePath);
            return;
        }
    }
    if (source.empty()) return;

    lua_CompileOptions opts{}; opts.optimizationLevel = 1; opts.debugLevel = 1;
    size_t sz = 0;
    char* bc = luau_compile(source.data(), source.size(), &opts, &sz);
    if (!bc) { Logger::Error("[" + inst.name + "] Failed to compile Luau"); return; }

    int st = luau_load(m_L, ("=" + inst.name).c_str(), bc, sz, 0);
    std::free(bc);
    if (st != 0) {
        Logger::Error("[" + inst.name + "] Load error: " + std::string(lua_tostring(m_L, -1) ? lua_tostring(m_L, -1) : ""));
        lua_pop(m_L, 1);
        return;
    }

    lua_newtable(m_L);
    PushInstance(m_L, scriptEntity);
    lua_setfield(m_L, -2, "script");
    lua_newtable(m_L);
    lua_pushvalue(m_L, LUA_GLOBALSINDEX);
    lua_setfield(m_L, -2, "__index");
    lua_setmetatable(m_L, -2);
    lua_setfenv(m_L, -2);

    if (lua_pcall(m_L, 0, 0, 0) != 0) {
        Logger::Error("[" + inst.name + "] Runtime error: " + std::string(lua_tostring(m_L, -1) ? lua_tostring(m_L, -1) : ""));
        lua_pop(m_L, 1);
    }
}

void LuaEngine::RunScriptsRecursive(entt::entity entity) {
    if (!m_world->IsValid(entity)) return;
    if (m_world->Registry().all_of<ScriptComponent>(entity)) RunScriptEntity(entity);
    for (entt::entity c : m_world->GetChildren(entity)) RunScriptsRecursive(c);
}

bool LuaEngine::Start(
    World& world, PhysicsWorld* physics, AnimationManager* anim,
    VfxManager* vfx, AudioEngine* audio, UiSystem* ui, InputService* input, GLFWwindow* window,
    GraphicsSettings* graphics, SceneCamera* camera
) {
    Stop();
    m_world = &world; m_physics = physics; m_anim = anim;
    m_vfx = vfx; m_audio = audio; m_ui = ui; m_input = input; m_window = window;
    m_graphics = graphics;
    m_camera = camera;
    m_startTime = std::chrono::steady_clock::now();

    m_L = luaL_newstate();
    if (!m_L) { Logger::Error("Failed to create Luau state"); return false; }

    luaL_openlibs(m_L);
    RegisterBindings();
    ExecuteSnippet(R"LUAU(
TweenInfo = {new = function(seconds) return {Time=seconds} end}
TweenService = {}
local active = {}
function TweenService:Create(target, info, goals)
    assert(target == game.Lighting, "Expected game.Lighting")
    local duration = math.max(0, type(info) == "number" and info or info.Time)
    local tween = {}
    function tween:Cancel() active[self] = nil end
    function tween:Play()
        local keys = {}
        for name, goal in pairs(goals) do
            local start = target[name]
            if type(start) == "number" then
                assert(type(goal) == "number", name)
            else
                assert(start and start.Lerp, name)
                start:Lerp(goal, 0)
            end
            keys[name] = {start, goal}
            for _, state in pairs(active) do state.keys[name] = nil end
        end
        active[self] = {keys=keys, time=0, duration=duration}
    end
    return tween
end
RunService.Heartbeat:Connect(function(dt)
    for tween, state in pairs(active) do
        state.time += dt
        local t = state.duration == 0 and 1 or math.min(1,state.time/state.duration)
        for name, pair in pairs(state.keys) do
            local a,b = pair[1],pair[2]
            Lighting[name] = if type(a) == "number" then a+(b-a)*t else a:Lerp(b,t)
        end
        if t >= 1 then active[tween] = nil end
    end
end)
)LUAU","=LightingTweens");

    Logger::Info("--- Play Mode Started (Full Stack + RmlUi HUD + UserInputService) ---");
    RunScriptsRecursive(m_world->GetWorkspace());
    return true;
}

void LuaEngine::Step(float dt) {
    if(m_transition && m_world){
        auto& state=*m_transition;
        state.elapsed+=std::max(dt,0.f);
        float t=std::min(1.f,state.elapsed/state.duration);
        m_world->Registry().get<LightingComponent>(m_world->GetLighting())=
            BlendLighting(state.from,state.to,t*t*(3-2*t));
        if(t>=1)m_transition.reset();
    }
    if (!m_L || m_connections.empty()) return;
    std::vector<int> ids;
    for (const auto& c : m_connections) if (c.connected && c.kind == SignalKind::Heartbeat) ids.push_back(c.id);

    for (int id : ids) {
        int fnRef = LUA_NOREF;
        for (const auto& c : m_connections) if (c.id == id && c.connected) { fnRef = c.fnRef; break; }
        if (fnRef == LUA_NOREF) continue;
        lua_getref(m_L, fnRef);
        lua_pushnumber(m_L, static_cast<double>(dt));
        if (lua_pcall(m_L, 1, 0, 0) != 0) {
            Logger::Error(std::string("[Heartbeat] ") + (lua_tostring(m_L, -1) ? lua_tostring(m_L, -1) : "error"));
            lua_pop(m_L, 1);
        }
    }
    PruneDisconnected();
}

void LuaEngine::FireTouchedForEntity(entt::entity receiver, entt::entity other) {
    if (!m_L || !m_world || !m_world->IsValid(receiver) || !m_world->IsValid(other)) return;
    std::vector<int> ids;
    for (const auto& c : m_connections) if (c.connected && c.kind == SignalKind::Touched && c.owner == receiver) ids.push_back(c.id);

    for (int id : ids) {
        if (!m_world->IsValid(receiver) || !m_world->IsValid(other)) break;
        int fnRef = LUA_NOREF;
        for (const auto& c : m_connections) if (c.id == id && c.connected) { fnRef = c.fnRef; break; }
        if (fnRef == LUA_NOREF) continue;
        lua_getref(m_L, fnRef);
        PushInstance(m_L, other);
        if (lua_pcall(m_L, 1, 0, 0) != 0) {
            Logger::Error(std::string("[Touched] ") + (lua_tostring(m_L, -1) ? lua_tostring(m_L, -1) : "error"));
            lua_pop(m_L, 1);
        }
    }
}

void LuaEngine::DispatchTouchEvents(const std::vector<TouchEvent>& events) {
    if (!m_L || !m_world || events.empty()) return;
    for (const auto& ev : events) {
        FireTouchedForEntity(ev.entityA, ev.entityB);
        FireTouchedForEntity(ev.entityB, ev.entityA);
    }
    PruneDisconnected();
}

void LuaEngine::DispatchUiEvents(const std::vector<UiCallbackEvent>& events) {
    if (!m_L || !m_world || events.empty()) return;
    for (const auto& ev : events) {
        SignalKind targetKind = ev.isClick ? SignalKind::UiClick : SignalKind::UiHover;
        std::vector<int> ids;
        for (const auto& c : m_connections) {
            if (c.connected && c.kind == targetKind && c.owner == ev.guiEntity && c.elementId == ev.elementId) {
                ids.push_back(c.id);
            }
        }
        for (int id : ids) {
            int fnRef = LUA_NOREF;
            for (const auto& c : m_connections) if (c.id == id && c.connected) { fnRef = c.fnRef; break; }
            if (fnRef == LUA_NOREF) continue;

            lua_getref(m_L, fnRef);
            int nargs = 0;
            if (!ev.isClick) {
                lua_pushboolean(m_L, ev.hoverIn ? 1 : 0);
                nargs = 1;
            }
            if (lua_pcall(m_L, nargs, 0, 0) != 0) {
                Logger::Error(std::string("[UI Event] ") + (lua_tostring(m_L, -1) ? lua_tostring(m_L, -1) : "error"));
                lua_pop(m_L, 1);
            }
        }
    }
    PruneDisconnected();
}

void LuaEngine::DispatchInputEvents(const std::vector<InputEvent>& events, const std::vector<MouseDeltaEvent>& deltas) {
    if (!m_L || m_connections.empty()) return;

    for (const auto& ev : events) {
        SignalKind kind = ev.began ? SignalKind::InputBegan : SignalKind::InputEnded;
        std::vector<int> ids;
        for (const auto& c : m_connections) if (c.connected && c.kind == kind) ids.push_back(c.id);

        for (int id : ids) {
            int fnRef = LUA_NOREF;
            for (const auto& c : m_connections) if (c.id == id && c.connected) { fnRef = c.fnRef; break; }
            if (fnRef == LUA_NOREF) continue;

            lua_getref(m_L, fnRef);
            lua_newtable(m_L);
            lua_pushlstring(m_L, ev.inputType.data(), ev.inputType.size()); lua_setfield(m_L, -2, "UserInputType");
            lua_pushlstring(m_L, ev.keyCode.data(), ev.keyCode.size());     lua_setfield(m_L, -2, "KeyCode");
            PushVector3(m_L, glm::vec3(ev.position.x, ev.position.y, 0.0f)); lua_setfield(m_L, -2, "Position");
            lua_pushboolean(m_L, ev.gameProcessed ? 1 : 0);

            if (lua_pcall(m_L, 2, 0, 0) != 0) {
                Logger::Error(std::string("[Input] ") + (lua_tostring(m_L, -1) ? lua_tostring(m_L, -1) : "error"));
                lua_pop(m_L, 1);
            }
        }
    }

    for (const auto& d : deltas) {
        std::vector<int> ids;
        for (const auto& c : m_connections) if (c.connected && c.kind == SignalKind::MouseMoved) ids.push_back(c.id);
        for (int id : ids) {
            int fnRef = LUA_NOREF;
            for (const auto& c : m_connections) if (c.id == id && c.connected) { fnRef = c.fnRef; break; }
            if (fnRef == LUA_NOREF) continue;

            lua_getref(m_L, fnRef);
            lua_pushnumber(m_L, static_cast<double>(d.dx));
            lua_pushnumber(m_L, static_cast<double>(d.dy));
            if (lua_pcall(m_L, 2, 0, 0) != 0) {
                Logger::Error(std::string("[MouseMoved] ") + (lua_tostring(m_L, -1) ? lua_tostring(m_L, -1) : "error"));
                lua_pop(m_L, 1);
            }
        }
    }
    PruneDisconnected();
}

void LuaEngine::ExecuteSnippet(const std::string& source, const std::string& chunkName) {
    if (!m_L || source.empty()) { Logger::Warn("Enter Play mode before executing Lua commands."); return; }
    lua_CompileOptions opts{}; opts.optimizationLevel = 1; opts.debugLevel = 1;
    size_t sz = 0;
    char* bc = luau_compile(source.data(), source.size(), &opts, &sz);
    if (!bc) { Logger::Error("Command compile failed."); return; }

    int st = luau_load(m_L, chunkName.c_str(), bc, sz, 0);
    std::free(bc);
    if (st != 0) {
        Logger::Error(lua_tostring(m_L, -1) ? lua_tostring(m_L, -1) : "Load error");
        lua_pop(m_L, 1); return;
    }
    if (lua_pcall(m_L, 0, 0, 0) != 0) {
        Logger::Error(lua_tostring(m_L, -1) ? lua_tostring(m_L, -1) : "Runtime error");
        lua_pop(m_L, 1);
    }
}

void LuaEngine::Stop() {
    m_transition.reset();
    if (m_L) {
        m_connections.clear();
        lua_close(m_L);
        m_L = nullptr;
        Logger::Info("--- Play Mode Stopped (Scene, Physics, Anim, VFX, Audio & UI Restored) ---");
    }
    m_world = nullptr; m_physics = nullptr; m_anim = nullptr;
    m_vfx = nullptr; m_audio = nullptr; m_ui = nullptr;
    m_input = nullptr; m_window = nullptr; m_graphics = nullptr;
    m_nextConnId = 1;
}

} // namespace lego

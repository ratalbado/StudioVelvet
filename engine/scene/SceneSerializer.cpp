#include "engine/scene/SceneSerializer.hpp"
#include "engine/ecs/Materials.hpp"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <map>
#include <sstream>

#include "engine/core/Json.hpp"
#include "engine/core/Legacy.hpp"
#include "engine/core/Log.hpp"
#include "engine/core/Paths.hpp"
#include "engine/core/Uuid.hpp"
#include "engine/terrain/TerrainData.hpp"
#include "engine/vfx/VfxSerializer.hpp"

namespace velvet {

namespace {

// -----------------------------------------------------------------------------
// Writing
// -----------------------------------------------------------------------------

std::string ToJson(bool v)               { return v ? "true" : "false"; }
std::string ToJson(int v)                { return std::to_string(v); }
std::string ToJson(float v)              { return JsonNumber(v); }
std::string ToJson(double v)             { return JsonNumber(v); }
std::string ToJson(const std::string& v) { return JsonEscape(v); }
std::string ToJson(const glm::vec2& v) {
    return "[" + JsonNumber(v.x) + ", " + JsonNumber(v.y) + "]";
}
std::string ToJson(const glm::vec3& v) {
    return "[" + JsonNumber(v.x) + ", " + JsonNumber(v.y) + ", " + JsonNumber(v.z) + "]";
}
std::string ToJson(const glm::quat& q) { // [w, x, y, z]
    return "[" + JsonNumber(q.w) + ", " + JsonNumber(q.x) + ", " + JsonNumber(q.y) + ", " + JsonNumber(q.z) + "]";
}
std::string ToJson(const glm::mat4& m) {
    std::string out = "[";
    for (int col = 0; col < 4; ++col) {
        for (int row = 0; row < 4; ++row) {
            if (col != 0 || row != 0) out += ", ";
            out += JsonNumber(m[col][row]);
        }
    }
    out += "]";
    return out;
}

// Writes `{ "key": value, ... }` and takes care of the commas.
class ObjectWriter {
public:
    explicit ObjectWriter(std::ostringstream& os) : m_os(os) { m_os << "{"; }

    std::ostringstream& Key(const std::string& key) {
        m_os << (m_first ? "" : ", ") << JsonEscape(key) << ": ";
        m_first = false;
        return m_os;
    }
    template <typename T>
    ObjectWriter& Field(const char* key, const T& value) {
        Key(key) << ToJson(value);
        return *this;
    }
    void End() { m_os << "}"; }

private:
    std::ostringstream& m_os;
    bool m_first = true;
};

// Collects { key, JSON text } pairs with the same calls as ObjectWriter.
class PropertyList {
public:
    explicit PropertyList(InstanceProperties& out) : m_out(out) {}
    template <typename T>
    void Field(const char* key, const T& value) { m_out.emplace_back(key, ToJson(value)); }
    template <typename WriteFn>
    void Object(const char* key, WriteFn&& write) {
        std::ostringstream os;
        ObjectWriter object(os);
        write(object, os);
        object.End();
        m_out.emplace_back(key, os.str());
    }

private:
    InstanceProperties& m_out;
};

// Heights and paint are megabytes of text, so scene text only holds a hash that shows if they changed
struct TerrainOutput {
    bool embed = false;
    std::string scenePath; // Set while saving a file
};

void WriteChildren(std::ostringstream& os, const World& world, entt::entity parent, int depth, const TerrainOutput& terrain);

void WriteEntity(std::ostringstream& os, const World& world, entt::entity e, int depth, const TerrainOutput& terrain) {
    ObjectWriter obj(os);
    obj.Field("class", std::string(ClassTypeToString(world.Registry().get<InstanceComponent>(e).classType)));
    obj.Field("uuid", UuidToString(world.GetUuid(e)));
    for (const auto& [key, json] : SerializeInstanceProperties(world, e)) obj.Key(key) << json;
    if (const auto* c = world.Registry().try_get<TerrainComponent>(e); c && c->grid) {
        if (terrain.embed) obj.Field("terrainGrid", EncodeTerrainText(*c->grid));
        else {
            if (!terrain.scenePath.empty()) obj.Field("terrainFile", TerrainFilePath(world, e, terrain.scenePath));
            obj.Field("terrainContent", UuidToString(c->grid->ContentHash()));
        }
    }
    if (!world.GetChildren(e).empty()) {
        obj.Key("children");
        WriteChildren(os, world, e, depth, terrain);
    }
    obj.End();
}

void WriteChildren(std::ostringstream& os, const World& world, entt::entity parent, int depth, const TerrainOutput& terrain) {
    const std::string indent(static_cast<size_t>(depth) * 2, ' ');
    bool first = true;
    os << "[";
    for (entt::entity child : world.GetChildren(parent)) {
        if (world.IsProtectedService(child)) continue; // Services are written separately
        os << (first ? "\n" : ",\n") << indent << "  ";
        WriteEntity(os, world, child, depth + 1, terrain);
        first = false;
    }
    if (!first) os << "\n" << indent;
    os << "]";
}

// -----------------------------------------------------------------------------
// Reading
// -----------------------------------------------------------------------------

void Read(const JsonValue& o, const char* key, bool& v)        { if (auto* j = o.Get(key)) v = j->AsBool(v); }
void Read(const JsonValue& o, const char* key, int& v)         { if (auto* j = o.Get(key)) v = j->AsInt(v); }
void Read(const JsonValue& o, const char* key, float& v)       { if (auto* j = o.Get(key)) v = j->AsFloat(v); }
void Read(const JsonValue& o, const char* key, std::string& v) { if (auto* j = o.Get(key)) v = j->AsStr(v); }
void Read(const JsonValue& o, const char* key, glm::vec3& v)   { if (auto* j = o.Get(key)) v = j->AsVec3(v); }

void ReadValue(const JsonValue& j, glm::vec3& v) { v = j.AsVec3(v); }
void ReadValue(const JsonValue& j, glm::quat& v) {
    const glm::vec4 q = j.AsVec4({v.w, v.x, v.y, v.z});
    const glm::quat r(q.x, q.y, q.z, q.w);
    // Leave unit quaternions alone, so saving and loading never changes the last digit
    const float length2 = glm::dot(r, r);
    if (length2 > 1e-8f) v = std::abs(length2 - 1.0f) < 1e-5f ? r : glm::normalize(r);
}

bool ValidateChildren(const JsonValue& owner, std::string& error) {
    const JsonValue* children = owner.Get("children");
    if (!children) return true;
    if (children->kind != JsonValue::Kind::Array) { error = "\"children\" is not a list"; return false; }
    for (const auto& c : children->arr) {
        const JsonValue* cls = c.Get("class");
        const std::string name = cls ? cls->AsStr("") : "";
        if (!InstanceClassFromString(name)) { error = "unknown class '" + name + "'"; return false; }
        if (!ValidateChildren(c, error)) return false;
    }
    return true;
}

void LoadChildren(const JsonValue& owner, World& world, entt::entity parent);

void LoadEntity(const JsonValue& j, World& world, entt::entity parent) {
    const ClassType type = *InstanceClassFromString(j.Get("class")->AsStr(""));
    const entt::entity e = world.CreateInstance(type, "Instance", parent);
    if (const JsonValue* uuid = j.Get("uuid")) {
        // Keeps the new random id if the file has none, or has the same one twice after a hand merge
        if (const auto value = UuidFromString(uuid->AsStr(""))) world.SetUuid(e, *value);
    }
    for (const auto& [key, value] : j.obj) ApplyInstanceProperty(world, e, key, value);
    if (auto* c = world.Registry().try_get<TerrainComponent>(e); c && !j.Get("terrainGrid")) {
        if (const JsonValue* file = j.Get("terrainFile")) {
            const std::string path = file->AsStr("");
            std::error_code ec;
            std::string error = "not a path inside the project";
            TerrainGridPtr grid;
            if (const auto full = ResolveInside(std::filesystem::current_path(ec), path)) grid = LoadTerrainFile(PathToUtf8(*full), error);
            if (grid) c->grid = grid;
            else Logger::Error("Could not load the terrain " + path + ": " + error + ". It is flat for now.");
        }
    }
    if (const JsonValue* part = j.Get("part"); part && !part->Get("locked")) {
        // Saved before "locked" existed: dragging in the 3D view must not carry the ground along
        world.Registry().get<PartComponent>(e).locked = world.Registry().get<InstanceComponent>(e).name == "Baseplate";
    }
    LoadChildren(j, world, e);
}

void LoadChildren(const JsonValue& owner, World& world, entt::entity parent) {
    if (const JsonValue* children = owner.Get("children")) {
        for (const auto& c : children->arr) LoadEntity(c, world, parent);
    }
}

} // namespace

#include "LightingPresets.inl"

bool FitFogToTerrain(const World& world, LightingConfig& l) {
    float size = 0.0f;
    for (const auto [e, terrain] : world.Registry().view<const TerrainComponent>().each()) size = std::max(size, terrain.worldSize);
    if (!l.fogEnabled || l.fogMode != "Linear" || l.fogEnd >= size * 1.3f) return false; // The thick fog of water and night is on purpose
    l.fogStart = std::max(l.fogStart, size * 0.08f);
    l.fogEnd = size * 1.5f;
    return true;
}

void KeepLightingChanges(std::string& before, std::string& after) {
    JsonValue a, b;
    if (!JsonParser(before).Parse(a) || !JsonParser(after).Parse(b)) return;
    LightingConfig x, y;
    std::ostringstream first, second;
    ObjectWriter from(first), to(second);
#define FIELD(T,m,N,g,l,h,d) Read(a, #m, x.m); Read(b, #m, y.m); if (!(x.m == y.m)) { from.Field(#m, x.m); to.Field(#m, y.m); }
#include "engine/ecs/Lighting.inc"
#undef FIELD
    from.End();
    to.End();
    before = first.str();
    after = second.str();
}

void KeepGrass(const LightingConfig& scene, LightingConfig& look) {
    look.grassEnabled = scene.grassEnabled;
    look.grassHeight = scene.grassHeight;
}

glm::vec3 SceneCamera::GetForward() const {
    const float yaw = glm::radians(yawDeg);
    const float pitch = glm::radians(pitchDeg);
    return glm::normalize(glm::vec3(std::cos(yaw) * std::cos(pitch), std::sin(pitch), std::sin(yaw) * std::cos(pitch)));
}

glm::vec3 SceneCamera::GetUp() const {
    const glm::vec3 fwd = GetForward();
    const glm::vec3 worldUp(0.0f, 1.0f, 0.0f);
    glm::vec3 right0 = glm::cross(fwd, worldUp);
    if (glm::length(right0) < 1e-5f) right0 = glm::vec3(1.0f, 0.0f, 0.0f);
    else right0 = glm::normalize(right0);
    const glm::vec3 up0 = glm::normalize(glm::cross(right0, fwd));
    if (std::abs(rollDeg) < 1e-5f) return up0;
    const float r = glm::radians(rollDeg);
    return glm::normalize(-std::sin(r) * right0 + std::cos(r) * up0);
}

std::optional<ClassType> InstanceClassFromString(const std::string& name) {
    // Local lights use the same transform and hierarchy as other spatial instances.
    for (ClassType t : {ClassType::Folder, ClassType::Part, ClassType::MeshPart, ClassType::VfxSystem,
                        ClassType::PointLight, ClassType::SpotLight, ClassType::AreaLight, ClassType::EmissiveLight, ClassType::Sound, ClassType::ScreenGui, ClassType::Script, ClassType::ModuleScript,
                        ClassType::Terrain}) {
        if (name == ClassTypeToString(t)) return t;
    }
    return std::nullopt;
}

InstanceProperties SerializeInstanceProperties(const World& world, entt::entity e) {
    const auto& reg = world.Registry();
    InstanceProperties result;
    PropertyList out(result);

    if (const auto* c = reg.try_get<LightingComponent>(e)) {
        result.emplace_back("lighting", EncodeLightingPreset(*c));
    }
    if (const auto* c = reg.try_get<SoundServiceComponent>(e)) {
        out.Object("soundService", [&](ObjectWriter& o, std::ostringstream&) {
            o.Field("masterVolume", c->masterVolume).Field("bgmVolume", c->bgmVolume)
                .Field("sfxVolume", c->sfxVolume).Field("voiceVolume", c->voiceVolume);
        });
    }
    if (world.IsProtectedService(e)) return result; // Nothing else about a service can be edited

    out.Field("name", reg.get<InstanceComponent>(e).name);
    if (const auto* c = reg.try_get<TransformComponent>(e)) {
        out.Field("position", c->position);
        out.Field("rotation", c->rotation);
        out.Field("size", c->size);
    }
    if (const auto* c = reg.try_get<LightComponent>(e)) {
        out.Object("light", [&](ObjectWriter& o, std::ostringstream&) {
#define FIELD(T,m,N,g,l,h,d) o.Field(#m, c->m);
#include "engine/ecs/Light.inc"
#undef FIELD
        });
    }
    if (const auto* c = reg.try_get<TerrainComponent>(e)) {
        out.Object("terrain", [&](ObjectWriter& o, std::ostringstream&) {
            o.Field("worldSize", c->worldSize).Field("maxHeight", c->maxHeight)
                .Field("waterEnabled", c->waterEnabled).Field("waterLevel", c->waterLevel);
        });
    }
    if (const auto* c = reg.try_get<PartComponent>(e)) {
        out.Object("part", [&](ObjectWriter& o, std::ostringstream&) {
#define FIELD(T,m,N,g,l,h,d) o.Field(#m, c->m);
#include "engine/ecs/Surface.inc"
#undef FIELD
            o.Field("color", c->color).Field("customVertPath", c->customVertPath).Field("customFragPath", c->customFragPath)
                .Field("locked", c->locked).Field("shape", c->shape);
        });
    }
    if (const auto* c = reg.try_get<PhysicsBodyComponent>(e)) {
        out.Object("physics", [&](ObjectWriter& o, std::ostringstream&) {
            o.Field("anchored", c->anchored).Field("canCollide", c->canCollide)
                .Field("friction", c->friction).Field("restitution", c->restitution)
                .Field("linearVelocity", c->linearVelocity).Field("angularVelocity", c->angularVelocity);
        });
    }
    if (const auto* c = reg.try_get<MeshPartComponent>(e)) {
        out.Object("mesh", [&](ObjectWriter& o, std::ostringstream&) { o.Field("path", c->meshPath); });
    }
    if (const auto* c = reg.try_get<AnimatorComponent>(e)) {
        out.Object("animator", [&](ObjectWriter& o, std::ostringstream&) {
            o.Field("clip", c->currentClip).Field("speed", c->speed).Field("looped", c->looped).Field("playing", c->playing);
        });
    }
    if (const auto* c = reg.try_get<SoundComponent>(e)) {
        out.Object("sound", [&](ObjectWriter& o, std::ostringstream&) {
            o.Field("path", c->audioPath).Field("volume", c->volume).Field("pitch", c->pitch)
                .Field("looped", c->looped).Field("playOnStart", c->playOnStart).Field("spatial3D", c->spatial3D)
                .Field("minDistance", c->minDistance).Field("maxDistance", c->maxDistance).Field("group", c->group);
        });
    }
    if (const auto* c = reg.try_get<ScreenGuiComponent>(e)) {
        out.Object("gui", [&](ObjectWriter& o, std::ostringstream&) {
            o.Field("path", c->documentPath).Field("enabled", c->enabled).Field("zIndex", c->zIndex);
        });
    }
    if (const auto* c = reg.try_get<ScriptComponent>(e)) {
        out.Object("script", [&](ObjectWriter& o, std::ostringstream&) {
            o.Field("source", c->source).Field("filePath", c->filePath).Field("enabled", c->enabled);
        });
    }
    if (const auto* c = reg.try_get<AttributesComponent>(e); c && !c->values.empty()) {
        out.Object("attributes", [&](ObjectWriter& attrs, std::ostringstream& os) {
            const std::map<std::string, AttributeValue> sorted(c->values.begin(), c->values.end());
            for (const auto& [name, val] : sorted) {
                attrs.Key(name);
                ObjectWriter a(os);
                a.Field("type", static_cast<int>(val.type));
                switch (val.type) {
                    case AttributeType::Bool:    a.Field("value", val.b); break;
                    case AttributeType::Number:  a.Field("value", val.n); break;
                    case AttributeType::String:  a.Field("value", val.s); break;
                    case AttributeType::Vector2: a.Field("value", val.v2); break;
                    case AttributeType::Vector3: a.Field("value", val.v3); break;
                    case AttributeType::Color3:  a.Field("value", val.v3); break;
                    case AttributeType::CFrame:  a.Field("value", val.cf); break;
                }
                a.End();
            }
        });
    }
    if (const auto* c = reg.try_get<TagsComponent>(e); c && !c->tags.empty()) {
        std::vector<std::string> sorted = c->tags;
        std::sort(sorted.begin(), sorted.end());
        std::ostringstream os;
        os << "[";
        for (size_t i = 0; i < sorted.size(); ++i) {
            if (i > 0) os << ", ";
            os << JsonEscape(sorted[i]);
        }
        os << "]";
        result.emplace_back("tags", os.str());
    }
    if (const auto* c = reg.try_get<VfxSystemComponent>(e)) {
        out.Object("vfx", [&](ObjectWriter& vfx, std::ostringstream& os) {
            vfx.Field("presetPath", c->presetPath);
            vfx.Key("params");
            ObjectWriter params(os);
            const std::map<std::string, VfxParamValue> sorted(c->params.begin(), c->params.end()); // Same text every time
            for (const auto& [name, value] : sorted) {
                params.Key(name);
                ObjectWriter p(os);
                p.Field("type", static_cast<int>(value.type));
                if (value.type == VfxParamType::Float) p.Field("value", value.f);
                else p.Field("value", value.v);
                p.End();
            }
            params.End();
            vfx.Key("system") << SerializeVfxSystemToJson(*c);
        });
    }
    return result;
}

void ApplyInstanceProperty(World& world, entt::entity e, const std::string& key, const JsonValue& o) {
    auto& reg = world.Registry();
    if (world.IsProtectedService(e)) {
        if (auto* c = reg.try_get<LightingComponent>(e); c && key == "lighting") {
#define FIELD(T,m,N,g,l,h,d) Read(o, #m, c->m);
#include "engine/ecs/Lighting.inc"
#undef FIELD
        }
        if (auto* c = reg.try_get<SoundServiceComponent>(e); c && key == "soundService") {
            Read(o, "masterVolume", c->masterVolume);         Read(o, "bgmVolume", c->bgmVolume);
            Read(o, "sfxVolume", c->sfxVolume);               Read(o, "voiceVolume", c->voiceVolume);
        }
        return;
    }

    if (key == "name") { auto& name = reg.get<InstanceComponent>(e).name; name = o.AsStr(name); return; }
    if (auto* c = reg.try_get<TransformComponent>(e); c && (key == "position" || key == "rotation" || key == "size")) {
        if (key == "position") ReadValue(o, c->position);
        else if (key == "rotation") ReadValue(o, c->rotation);
        else ReadValue(o, c->size);
        world.MarkTransformDirty(e);
        return;
    }
    if (auto* c = reg.try_get<LightComponent>(e); c && key == "light") {
#define FIELD(T,m,N,g,l,h,d) Read(o, #m, c->m);
#include "engine/ecs/Light.inc"
#undef FIELD
    }
    if (auto* c = reg.try_get<TerrainComponent>(e); c && key == "terrain") {
        Read(o, "worldSize", c->worldSize);       Read(o, "maxHeight", c->maxHeight);
        Read(o, "waterEnabled", c->waterEnabled); Read(o, "waterLevel", c->waterLevel);
        c->worldSize = std::clamp(c->worldSize, kMinTerrainSize, kMaxTerrainSize);
        c->maxHeight = std::clamp(c->maxHeight, kMinTerrainHeight, kMaxTerrainHeight);
        c->waterLevel = std::clamp(c->waterLevel, -10000.0f, 10000.0f);
    }
    // All of the terrain or a changed rectangle of it (undo steps, Team Create, auto-save)
    if (auto* c = reg.try_get<TerrainComponent>(e); c && key == "terrainGrid") {
        if (o.kind != JsonValue::Kind::String || !ApplyTerrainText(*c, o.str)) Logger::Warn("Ignored terrain data that is damaged or for another resolution.");
    }
    if (auto* c = reg.try_get<PartComponent>(e); c && key == "part") {
        const JsonValue* oldSurface = o.Get("material") ? nullptr : o.Get("surfaceType");
        if (oldSurface) { // Before materials: SurfaceType, Glossiness and Reflectivity
            ApplyMaterial(*c, FindMaterial(oldSurface->AsStr("Standard")));
            float gloss = 1.0f - c->roughness;
            Read(o, "glossiness", gloss);
            if (c->material == "Plastic") c->roughness = std::clamp(1.0f - gloss, 0.0f, 1.0f);
        }
#define FIELD(T,m,N,g,l,h,d) Read(o, #m, c->m);
#include "engine/ecs/Surface.inc"
#undef FIELD
        if (oldSurface) c->specularStrength = c->normalStrength = 1.0f; // These meant something else
        if (!IsMaterialName(c->material)) c->material = "Plastic";
        Read(o, "color", c->color);
        Read(o, "customVertPath", c->customVertPath);
        Read(o, "customFragPath", c->customFragPath);
        Read(o, "locked", c->locked);
        Read(o, "shape", c->shape);
        c->transparency = std::clamp(c->transparency, 0.0f, 1.0f);
    }
    if (auto* c = reg.try_get<PhysicsBodyComponent>(e); c && key == "physics") {
        Read(o, "anchored", c->anchored);
        Read(o, "canCollide", c->canCollide);
        Read(o, "friction", c->friction);
        Read(o, "restitution", c->restitution);
        Read(o, "linearVelocity", c->linearVelocity);
        Read(o, "angularVelocity", c->angularVelocity);
    }
    if (auto* c = reg.try_get<MeshPartComponent>(e); c && key == "mesh") Read(o, "path", c->meshPath);
    if (auto* c = reg.try_get<AnimatorComponent>(e); c && key == "animator") {
        Read(o, "clip", c->currentClip);
        Read(o, "speed", c->speed);
        Read(o, "looped", c->looped);
        Read(o, "playing", c->playing);
    }
    if (auto* c = reg.try_get<SoundComponent>(e); c && key == "sound") {
        Read(o, "path", c->audioPath);
        Read(o, "volume", c->volume);
        Read(o, "pitch", c->pitch);
        Read(o, "looped", c->looped);
        Read(o, "playOnStart", c->playOnStart);
        Read(o, "spatial3D", c->spatial3D);
        Read(o, "minDistance", c->minDistance);
        Read(o, "maxDistance", c->maxDistance);
        Read(o, "group", c->group);
    }
    if (auto* c = reg.try_get<ScreenGuiComponent>(e); c && key == "gui") {
        Read(o, "path", c->documentPath);
        Read(o, "enabled", c->enabled);
        Read(o, "zIndex", c->zIndex);
    }
    if (auto* c = reg.try_get<ScriptComponent>(e); c && key == "script") {
        Read(o, "source", c->source);
        Read(o, "filePath", c->filePath);
        Read(o, "enabled", c->enabled);
    }
    if (key == "attributes" && o.kind == JsonValue::Kind::Object) {
        auto& attrs = reg.get_or_emplace<AttributesComponent>(e);
        attrs.values.clear();
        for (const auto& [name, entry] : o.obj) {
            int kind = 1;
            Read(entry, "type", kind);
            const JsonValue* jv = entry.Get("value");
            if (!jv) continue;
            switch (static_cast<AttributeType>(kind)) {
                case AttributeType::Bool:    attrs.values[name] = AttributeValue::MakeBool(jv->AsBool(false)); break;
                case AttributeType::Number:  attrs.values[name] = AttributeValue::MakeNumber(jv->AsDouble(0.0)); break;
                case AttributeType::String:  attrs.values[name] = AttributeValue::MakeString(jv->AsStr("")); break;
                case AttributeType::Vector2: attrs.values[name] = AttributeValue::MakeVector2(jv->AsVec2({0, 0})); break;
                case AttributeType::Vector3: attrs.values[name] = AttributeValue::MakeVector3(jv->AsVec3({0, 0, 0})); break;
                case AttributeType::Color3:  attrs.values[name] = AttributeValue::MakeColor3(jv->AsVec3({0, 0, 0})); break;
                case AttributeType::CFrame: {
                    glm::mat4 m(1.0f);
                    if (jv->kind == JsonValue::Kind::Array && jv->arr.size() == 16) {
                        for (int col = 0; col < 4; ++col)
                            for (int row = 0; row < 4; ++row)
                                m[col][row] = jv->arr[static_cast<size_t>(col * 4 + row)].AsFloat(col == row ? 1.0f : 0.0f);
                    }
                    attrs.values[name] = AttributeValue::MakeCFrame(m);
                    break;
                }
            }
        }
    }
    if (key == "tags" && o.kind == JsonValue::Kind::Array) {
        auto& tc = reg.get_or_emplace<TagsComponent>(e);
        tc.tags.clear();
        for (const auto& item : o.arr) {
            const std::string t = item.AsStr("");
            if (!t.empty() && std::find(tc.tags.begin(), tc.tags.end(), t) == tc.tags.end()) {
                tc.tags.push_back(t);
            }
        }
    }
    if (auto* c = reg.try_get<VfxSystemComponent>(e); c && key == "vfx") {
        if (auto* system = o.Get("system")) DeserializeVfxSystem(*system, *c);
        Read(o, "presetPath", c->presetPath);
        c->params.clear();
        if (auto* params = o.Get("params")) {
            for (const auto& [name, p] : params->obj) {
                VfxParamValue value;
                int kind = 0;
                Read(p, "type", kind);
                value.type = (kind == 1) ? VfxParamType::Vector3 : (kind == 2) ? VfxParamType::Color3 : VfxParamType::Float;
                if (value.type == VfxParamType::Float) Read(p, "value", value.f);
                else Read(p, "value", value.v);
                c->params[name] = value;
            }
        }
    }
}

bool IsInstanceProperty(const std::string& key) {
    static constexpr const char* kKeys[] = {
        "name", "position", "rotation", "size", "part", "physics", "mesh", "animator", "sound", "gui", "script", "attributes", "tags", "vfx",
        "lighting", "soundService", "light", "terrain", "terrainGrid"
    };
    return std::any_of(std::begin(kKeys), std::end(kKeys), [&](const char* k) { return key == k; });
}

void SceneCamera::LookAlong(const glm::vec3& direction) {
    const float length = glm::length(direction);
    if (length < 1e-6f) return;
    const glm::vec3 d = direction / length;
    pitchDeg = glm::degrees(std::asin(glm::clamp(d.y, -1.0f, 1.0f)));
    pitchDeg = glm::clamp(pitchDeg, -89.0f, 89.0f);
    if (std::abs(d.x) + std::abs(d.z) > 1e-6f) yawDeg = glm::degrees(std::atan2(d.z, d.x));
}

void SceneCamera::SetFromCFrame(const glm::mat4& m) {
    position = glm::vec3(m[3]);
    LookAlong(-glm::vec3(m[2]));
    const glm::vec3 fwd = GetForward();
    glm::vec3 right0 = glm::cross(fwd, glm::vec3(0.0f, 1.0f, 0.0f));
    if (glm::length(right0) < 1e-5f) right0 = glm::vec3(1.0f, 0.0f, 0.0f);
    else right0 = glm::normalize(right0);
    const glm::vec3 up0 = glm::normalize(glm::cross(right0, fwd));
    glm::vec3 camUp = glm::vec3(m[1]);
    if (glm::length(camUp) > 1e-5f) {
        camUp = glm::normalize(camUp);
        rollDeg = glm::degrees(std::atan2(-glm::dot(camUp, right0), glm::dot(camUp, up0)));
    } else {
        rollDeg = 0.0f;
    }
}

std::string TerrainFilePath(const World& world, entt::entity terrain, const std::string& scenePath) {
    std::filesystem::path path = PathFromUtf8(scenePath).lexically_normal();
    std::string name = PathToUtf8(path.is_absolute() ? path.filename() : path);
    if (name.starts_with("scenes/")) name.erase(0, 7);
    if (name.ends_with(".scene.json")) name.resize(name.size() - 11);
    // One that waits outside the Workspace must not overwrite the ground
    if (terrain != FindTerrain(world)) name += "-" + UuidToString(world.GetUuid(terrain));
    return "assets/terrain/" + name + ".terrain";
}

static std::string SceneText(const World& world, const SceneCamera& camera, const TerrainOutput& terrain) {
    std::ostringstream os;
    os << "{\n  \"format\": \"velvet-scene\",\n  \"version\": 1,\n  \"camera\": ";
    ObjectWriter(os).Field("position", camera.position).Field("yaw", camera.yawDeg)
        .Field("pitch", camera.pitchDeg).Field("fov", camera.fovDeg).End();

    for (entt::entity service : {world.GetLighting(), world.GetSoundService()}) {
        for (const auto& [key, json] : SerializeInstanceProperties(world, service)) os << ",\n  " << JsonEscape(key) << ": " << json;
    }

    const std::pair<const char*, entt::entity> containers[] = {
        {"game", world.GetDataModel()}, {"Workspace", world.GetWorkspace()}, {"Lighting", world.GetLighting()},
        {"SoundService", world.GetSoundService()}, {"StarterGui", world.GetStarterGui()},
        {"ReplicatedStorage", world.GetReplicatedStorage()}, {"ServerStorage", world.GetServerStorage()}
    };
    os << ",\n  \"services\": {";
    bool first = true;
    for (const auto& [name, entity] : containers) {
        os << (first ? "\n" : ",\n") << "    \"" << name << "\": { \"children\": ";
        WriteChildren(os, world, entity, 2, terrain);
        os << " }";
        first = false;
    }
    os << "\n  }\n}\n";
    return os.str();
}

std::string SerializeScene(const World& world, const SceneCamera& camera, bool embedTerrain) {
    return SceneText(world, camera, {embedTerrain, ""});
}

bool DeserializeScene(const std::string& json, World& world, SceneCamera& camera, std::string& error) {
    JsonValue root;
    JsonParser parser(json);
    if (!parser.Parse(root)) { error = "not valid JSON"; return false; }
    const JsonValue* format = root.Get("format");
    if (!format || !legacy::IsFormat(format->AsStr(""), "velvet-scene")) { error = "not a scene file"; return false; }
    const JsonValue* version = root.Get("version");
    if (!version || version->AsInt(0) != 1) { error = "made by a newer version of the engine"; return false; }
    const JsonValue* services = root.Get("services");
    if (!services || services->kind != JsonValue::Kind::Object) { error = "no \"services\" section"; return false; }
    for (const auto& [name, service] : services->obj) {
        if (!ValidateChildren(service, error)) return false;
    }

    world.ResetEmpty();
    camera = SceneCamera{};
    if (auto* c = root.Get("camera")) {
        Read(*c, "position", camera.position);
        Read(*c, "yaw", camera.yawDeg);
        Read(*c, "pitch", camera.pitchDeg);
        Read(*c, "fov", camera.fovDeg);
    }
    if (auto* o = root.Get("lighting")) ApplyInstanceProperty(world, world.GetLighting(), "lighting", *o);
    if (auto* o = root.Get("soundService")) ApplyInstanceProperty(world, world.GetSoundService(), "soundService", *o);

    auto load = [&](const char* name, entt::entity parent) {
        if (auto* service = services->Get(name)) LoadChildren(*service, world, parent);
    };
    load("game", world.GetDataModel());
    load("Workspace", world.GetWorkspace());
    load("Lighting", world.GetLighting());
    load("SoundService", world.GetSoundService());
    load("StarterGui", world.GetStarterGui());
    load("ReplicatedStorage", world.GetReplicatedStorage());
    load("ServerStorage", world.GetServerStorage());
    world.UpdateTransforms();
    return true;
}

bool SaveSceneFile(const std::string& path, const World& world, const SceneCamera& camera, const std::string& root) {
    const std::filesystem::path folder = PathFromUtf8(root);
    // Terrain first: a scene must never point to a file that is not there
    for (const entt::entity e : world.Registry().view<const TerrainComponent>()) {
        const auto& c = world.Registry().get<TerrainComponent>(e);
        const std::string file = PathToUtf8(folder / PathFromUtf8(TerrainFilePath(world, e, path)));
        std::string error;
        if (c.grid && !SaveTerrainFile(file, *c.grid, error)) {
            Logger::Error("Failed to save the terrain " + file + ": " + error);
            return false;
        }
    }
    if (WriteFileAtomic(folder / PathFromUtf8(path), SceneText(world, camera, {false, path}))) return true;
    Logger::Error("Failed to save scene: " + path);
    return false;
}

bool LoadSceneFile(const std::string& path, World& world, SceneCamera& camera) {
    std::string text;
    if (!ReadFile(PathFromUtf8(path), text)) {
        Logger::Error("Could not open scene: " + path);
        return false;
    }
    std::string error;
    if (!DeserializeScene(text, world, camera, error)) {
        Logger::Error("Could not load scene " + path + ": " + error);
        return false;
    }
    return true;
}

} // namespace velvet

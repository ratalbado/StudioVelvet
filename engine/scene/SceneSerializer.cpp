#include "engine/scene/SceneSerializer.hpp"

#include <cmath>
#include <fstream>
#include <optional>
#include <sstream>

#include "engine/core/Json.hpp"
#include "engine/core/Log.hpp"
#include "engine/core/Paths.hpp"
#include "engine/vfx/VfxSerializer.hpp"

namespace lego {

namespace {

// -----------------------------------------------------------------------------
// Writing
// -----------------------------------------------------------------------------

std::string ToJson(bool v)               { return v ? "true" : "false"; }
std::string ToJson(int v)                { return std::to_string(v); }
std::string ToJson(float v)              { return JsonNumber(v); }
std::string ToJson(const std::string& v) { return JsonEscape(v); }
std::string ToJson(const glm::vec3& v) {
    return "[" + JsonNumber(v.x) + ", " + JsonNumber(v.y) + ", " + JsonNumber(v.z) + "]";
}
std::string ToJson(const glm::quat& q) { // [w, x, y, z]
    return "[" + JsonNumber(q.w) + ", " + JsonNumber(q.x) + ", " + JsonNumber(q.y) + ", " + JsonNumber(q.z) + "]";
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

void WriteChildren(std::ostringstream& os, const World& world, entt::entity parent, int depth);

void WriteEntity(std::ostringstream& os, const World& world, entt::entity e, int depth) {
    const auto& reg  = world.Registry();
    const auto& inst = reg.get<InstanceComponent>(e);

    ObjectWriter obj(os);
    obj.Field("class", std::string(ClassTypeToString(inst.classType))).Field("name", inst.name);

    if (const auto* tr = reg.try_get<TransformComponent>(e)) {
        obj.Field("position", tr->position).Field("rotation", tr->rotation).Field("size", tr->size);
    }
    if (const auto* c = reg.try_get<PartComponent>(e)) {
        obj.Key("part");
        ObjectWriter(os).Field("color", c->color)
            .Field("customVertPath", c->customVertPath).Field("customFragPath", c->customFragPath).End();
    }
    if (const auto* c = reg.try_get<PhysicsBodyComponent>(e)) {
        obj.Key("physics");
        ObjectWriter(os).Field("anchored", c->anchored).Field("canCollide", c->canCollide)
            .Field("friction", c->friction).Field("restitution", c->restitution)
            .Field("linearVelocity", c->linearVelocity).Field("angularVelocity", c->angularVelocity).End();
    }
    if (const auto* c = reg.try_get<MeshPartComponent>(e)) {
        obj.Key("mesh");
        ObjectWriter(os).Field("path", c->meshPath).End();
    }
    if (const auto* c = reg.try_get<AnimatorComponent>(e)) {
        obj.Key("animator");
        ObjectWriter(os).Field("clip", c->currentClip).Field("speed", c->speed)
            .Field("looped", c->looped).Field("playing", c->playing).End();
    }
    if (const auto* c = reg.try_get<SoundComponent>(e)) {
        obj.Key("sound");
        ObjectWriter(os).Field("path", c->audioPath).Field("volume", c->volume).Field("pitch", c->pitch)
            .Field("looped", c->looped).Field("playOnStart", c->playOnStart).Field("spatial3D", c->spatial3D)
            .Field("minDistance", c->minDistance).Field("maxDistance", c->maxDistance).Field("group", c->group).End();
    }
    if (const auto* c = reg.try_get<ScreenGuiComponent>(e)) {
        obj.Key("gui");
        ObjectWriter(os).Field("path", c->documentPath).Field("enabled", c->enabled).Field("zIndex", c->zIndex).End();
    }
    if (const auto* c = reg.try_get<ScriptComponent>(e)) {
        obj.Key("script");
        ObjectWriter(os).Field("source", c->source).Field("filePath", c->filePath).Field("enabled", c->enabled).End();
    }
    if (const auto* c = reg.try_get<VfxSystemComponent>(e)) {
        obj.Key("vfx");
        ObjectWriter vfx(os);
        vfx.Field("presetPath", c->presetPath);
        vfx.Key("params");
        ObjectWriter params(os);
        for (const auto& [name, value] : c->params) {
            params.Key(name);
            ObjectWriter p(os);
            p.Field("type", static_cast<int>(value.type));
            if (value.type == VfxParamType::Float) p.Field("value", value.f);
            else p.Field("value", value.v);
            p.End();
        }
        params.End();
        vfx.Key("system") << SerializeVfxSystemToJson(*c);
        vfx.End();
    }

    if (!world.GetChildren(e).empty()) {
        obj.Key("children");
        WriteChildren(os, world, e, depth);
    }
    obj.End();
}

void WriteChildren(std::ostringstream& os, const World& world, entt::entity parent, int depth) {
    const std::string indent(static_cast<size_t>(depth) * 2, ' ');
    bool first = true;
    os << "[";
    for (entt::entity child : world.GetChildren(parent)) {
        if (world.IsProtectedService(child)) continue; // Services are written separately
        os << (first ? "\n" : ",\n") << indent << "  ";
        WriteEntity(os, world, child, depth + 1);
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
void Read(const JsonValue& o, const char* key, glm::quat& v) {
    if (auto* j = o.Get(key)) {
        const glm::vec4 q = j->AsVec4({v.w, v.x, v.y, v.z});
        const glm::quat r(q.x, q.y, q.z, q.w);
        if (glm::dot(r, r) > 1e-8f) v = glm::normalize(r);
    }
}

std::optional<ClassType> ParseInstanceClass(const std::string& name) {
    for (ClassType t : {ClassType::Folder, ClassType::Part, ClassType::MeshPart, ClassType::VfxSystem,
                        ClassType::Sound, ClassType::ScreenGui, ClassType::Script}) {
        if (name == ClassTypeToString(t)) return t;
    }
    return std::nullopt;
}

bool ValidateChildren(const JsonValue& owner, std::string& error) {
    const JsonValue* children = owner.Get("children");
    if (!children) return true;
    if (children->kind != JsonValue::Kind::Array) { error = "\"children\" is not a list"; return false; }
    for (const auto& c : children->arr) {
        const JsonValue* cls = c.Get("class");
        const std::string name = cls ? cls->AsStr("") : "";
        if (!ParseInstanceClass(name)) { error = "unknown class '" + name + "'"; return false; }
        if (!ValidateChildren(c, error)) return false;
    }
    return true;
}

void LoadChildren(const JsonValue& owner, World& world, entt::entity parent);

void LoadEntity(const JsonValue& j, World& world, entt::entity parent) {
    std::string name = "Instance";
    Read(j, "name", name);
    const ClassType type = *ParseInstanceClass(j.Get("class")->AsStr(""));
    const entt::entity e = world.CreateInstance(type, name, parent);
    auto& reg = world.Registry();

    auto& tr = reg.get<TransformComponent>(e);
    Read(j, "position", tr.position);
    Read(j, "rotation", tr.rotation);
    Read(j, "size", tr.size);

    if (auto* c = reg.try_get<PartComponent>(e)) if (auto* o = j.Get("part")) {
        Read(*o, "color", c->color);
        Read(*o, "customVertPath", c->customVertPath);
        Read(*o, "customFragPath", c->customFragPath);
    }
    if (auto* c = reg.try_get<PhysicsBodyComponent>(e)) if (auto* o = j.Get("physics")) {
        Read(*o, "anchored", c->anchored);
        Read(*o, "canCollide", c->canCollide);
        Read(*o, "friction", c->friction);
        Read(*o, "restitution", c->restitution);
        Read(*o, "linearVelocity", c->linearVelocity);
        Read(*o, "angularVelocity", c->angularVelocity);
    }
    if (auto* c = reg.try_get<MeshPartComponent>(e)) if (auto* o = j.Get("mesh")) {
        Read(*o, "path", c->meshPath);
    }
    if (auto* c = reg.try_get<AnimatorComponent>(e)) if (auto* o = j.Get("animator")) {
        Read(*o, "clip", c->currentClip);
        Read(*o, "speed", c->speed);
        Read(*o, "looped", c->looped);
        Read(*o, "playing", c->playing);
    }
    if (auto* c = reg.try_get<SoundComponent>(e)) if (auto* o = j.Get("sound")) {
        Read(*o, "path", c->audioPath);
        Read(*o, "volume", c->volume);
        Read(*o, "pitch", c->pitch);
        Read(*o, "looped", c->looped);
        Read(*o, "playOnStart", c->playOnStart);
        Read(*o, "spatial3D", c->spatial3D);
        Read(*o, "minDistance", c->minDistance);
        Read(*o, "maxDistance", c->maxDistance);
        Read(*o, "group", c->group);
    }
    if (auto* c = reg.try_get<ScreenGuiComponent>(e)) if (auto* o = j.Get("gui")) {
        Read(*o, "path", c->documentPath);
        Read(*o, "enabled", c->enabled);
        Read(*o, "zIndex", c->zIndex);
    }
    if (auto* c = reg.try_get<ScriptComponent>(e)) if (auto* o = j.Get("script")) {
        Read(*o, "source", c->source);
        Read(*o, "filePath", c->filePath);
        Read(*o, "enabled", c->enabled);
    }
    if (auto* c = reg.try_get<VfxSystemComponent>(e)) if (auto* o = j.Get("vfx")) {
        if (auto* system = o->Get("system")) DeserializeVfxSystem(*system, *c);
        Read(*o, "presetPath", c->presetPath);
        c->params.clear();
        if (auto* params = o->Get("params")) {
            for (const auto& [key, p] : params->obj) {
                VfxParamValue value;
                int kind = 0;
                Read(p, "type", kind);
                value.type = (kind == 1) ? VfxParamType::Vector3 : (kind == 2) ? VfxParamType::Color3 : VfxParamType::Float;
                if (value.type == VfxParamType::Float) Read(p, "value", value.f);
                else Read(p, "value", value.v);
                c->params[key] = value;
            }
        }
    }

    LoadChildren(j, world, e);
}

void LoadChildren(const JsonValue& owner, World& world, entt::entity parent) {
    if (const JsonValue* children = owner.Get("children")) {
        for (const auto& c : children->arr) LoadEntity(c, world, parent);
    }
}

} // namespace

glm::vec3 SceneCamera::GetForward() const {
    const float yaw = glm::radians(yawDeg);
    const float pitch = glm::radians(pitchDeg);
    return glm::normalize(glm::vec3(std::cos(yaw) * std::cos(pitch), std::sin(pitch), std::sin(yaw) * std::cos(pitch)));
}

std::string SerializeScene(const World& world, const SceneCamera& camera) {
    std::ostringstream os;
    os << "{\n  \"format\": \"lego-scene\",\n  \"version\": 1,\n  \"camera\": ";
    ObjectWriter(os).Field("position", camera.position).Field("yaw", camera.yawDeg)
        .Field("pitch", camera.pitchDeg).Field("fov", camera.fovDeg).End();

    const LightingComponent& l = world.GetLightingSettings();
    os << ",\n  \"lighting\": ";
    ObjectWriter(os).Field("sunDirection", l.sunDirection).Field("sunColor", l.sunColor)
        .Field("shadowColor", l.shadowColor).Field("ambientColor", l.ambientColor)
        .Field("celSteps", l.celSteps).Field("celSmoothness", l.celSmoothness)
        .Field("rimColor", l.rimColor).Field("rimStrength", l.rimStrength)
        .Field("outlineEnabled", l.outlineEnabled).Field("outlineThickness", l.outlineThickness)
        .Field("outlineColor", l.outlineColor).Field("shadowsEnabled", l.shadowsEnabled)
        .Field("fogEnabled", l.fogEnabled).Field("fogStart", l.fogStart).Field("fogEnd", l.fogEnd)
        .Field("fogColor", l.fogColor).Field("bloomEnabled", l.bloomEnabled)
        .Field("bloomThreshold", l.bloomThreshold).Field("bloomIntensity", l.bloomIntensity).End();

    const SoundServiceComponent& s = world.GetSoundServiceSettings();
    os << ",\n  \"soundService\": ";
    ObjectWriter(os).Field("masterVolume", s.masterVolume).Field("bgmVolume", s.bgmVolume)
        .Field("sfxVolume", s.sfxVolume).Field("voiceVolume", s.voiceVolume).End();

    const std::pair<const char*, entt::entity> containers[] = {
        {"game", world.GetDataModel()}, {"Workspace", world.GetWorkspace()}, {"Lighting", world.GetLighting()},
        {"SoundService", world.GetSoundService()}, {"StarterGui", world.GetStarterGui()}
    };
    os << ",\n  \"services\": {";
    bool first = true;
    for (const auto& [name, entity] : containers) {
        os << (first ? "\n" : ",\n") << "    \"" << name << "\": { \"children\": ";
        WriteChildren(os, world, entity, 2);
        os << " }";
        first = false;
    }
    os << "\n  }\n}\n";
    return os.str();
}

bool DeserializeScene(const std::string& json, World& world, SceneCamera& camera, std::string& error) {
    JsonValue root;
    JsonParser parser(json);
    if (!parser.Parse(root)) { error = "not valid JSON"; return false; }
    const JsonValue* format = root.Get("format");
    if (!format || format->AsStr("") != "lego-scene") { error = "not a scene file"; return false; }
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
    if (auto* o = root.Get("lighting")) {
        auto& l = world.Registry().get<LightingComponent>(world.GetLighting());
        Read(*o, "sunDirection", l.sunDirection);         Read(*o, "sunColor", l.sunColor);
        Read(*o, "shadowColor", l.shadowColor);           Read(*o, "ambientColor", l.ambientColor);
        Read(*o, "celSteps", l.celSteps);                 Read(*o, "celSmoothness", l.celSmoothness);
        Read(*o, "rimColor", l.rimColor);                 Read(*o, "rimStrength", l.rimStrength);
        Read(*o, "outlineEnabled", l.outlineEnabled);     Read(*o, "outlineThickness", l.outlineThickness);
        Read(*o, "outlineColor", l.outlineColor);         Read(*o, "shadowsEnabled", l.shadowsEnabled);
        Read(*o, "fogEnabled", l.fogEnabled);             Read(*o, "fogStart", l.fogStart);
        Read(*o, "fogEnd", l.fogEnd);                     Read(*o, "fogColor", l.fogColor);
        Read(*o, "bloomEnabled", l.bloomEnabled);         Read(*o, "bloomThreshold", l.bloomThreshold);
        Read(*o, "bloomIntensity", l.bloomIntensity);
    }
    if (auto* o = root.Get("soundService")) {
        auto& s = world.Registry().get<SoundServiceComponent>(world.GetSoundService());
        Read(*o, "masterVolume", s.masterVolume);         Read(*o, "bgmVolume", s.bgmVolume);
        Read(*o, "sfxVolume", s.sfxVolume);               Read(*o, "voiceVolume", s.voiceVolume);
    }

    auto load = [&](const char* name, entt::entity parent) {
        if (auto* service = services->Get(name)) LoadChildren(*service, world, parent);
    };
    load("game", world.GetDataModel());
    load("Workspace", world.GetWorkspace());
    load("Lighting", world.GetLighting());
    load("SoundService", world.GetSoundService());
    load("StarterGui", world.GetStarterGui());
    world.UpdateTransforms();
    return true;
}

bool SaveSceneFile(const std::string& path, const World& world, const SceneCamera& camera) {
    const std::filesystem::path file = PathFromUtf8(path);
    std::error_code ec;
    if (file.has_parent_path()) std::filesystem::create_directories(file.parent_path(), ec);

    std::ofstream out(file, std::ios::binary);
    out << SerializeScene(world, camera);
    out.close();
    if (!out) {
        Logger::Error("Failed to save scene: " + path);
        return false;
    }
    return true;
}

bool LoadSceneFile(const std::string& path, World& world, SceneCamera& camera) {
    std::ifstream in(PathFromUtf8(path), std::ios::binary);
    if (!in) {
        Logger::Error("Could not open scene: " + path);
        return false;
    }
    std::ostringstream ss;
    ss << in.rdbuf();
    std::string error;
    if (!DeserializeScene(ss.str(), world, camera, error)) {
        Logger::Error("Could not load scene " + path + ": " + error);
        return false;
    }
    return true;
}

} // namespace lego

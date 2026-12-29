#include "engine/vfx/VfxSerializer.hpp"

#include <algorithm>
#include <charconv>
#include <type_traits>

#include "engine/core/Json.hpp"
#include "engine/core/Log.hpp"
#include "engine/core/Paths.hpp"
#include "engine/project/Project.hpp"

namespace velvet {

namespace {

// Version 1 wrote every field and had one fixed module per force. Version 2 writes what differs
// from the defaults, so a missing field always means the default.
constexpr int kVersion = 2;

// Each struct lists its fields once. Reading and writing both walk this list, so they cannot differ.
template <class F> void Fields(F&& f, const VfxAnchor*) {
#define M(name) f(#name, &VfxAnchor::name)
    M(kind); M(offset); M(instance); M(bone);
#undef M
}
template <class F> void Fields(F&& f, const VfxSubEmitter*) {
#define M(name) f(#name, &VfxSubEmitter::name)
    M(trigger); M(target); M(count); M(chance); M(interval); M(inheritVelocity);
#undef M
}
template <class F> void Fields(F&& f, const VfxForce*) {
#define M(name) f(#name, &VfxForce::name)
    M(type); M(enabled); M(strength); M(vector); M(localAxis); M(syncWind); M(frequency); M(octaves); M(scrollSpeed); M(radius); M(pull); M(lift);
    M(killRadius); M(anchor); M(collision); M(bounce); M(friction); M(killOnHit); M(alignToNormal); M(strengthParam); M(positionParam);
#undef M
}
template <class F> void Fields(F&& f, const VfxEmitterConfig*) {
#define M(name) f(#name, &VfxEmitterConfig::name)
    M(name); M(enabled); M(rendererType); M(blendMode); M(maxParticles);
    M(spawnRate); M(spawnPerMeter); M(bursts); M(startDelay); M(emitTime); M(origin);
    M(shape); M(shapeRadius); M(shapeInnerRadius); M(shapeBoxExtents); M(coneAngleDeg); M(shapeShell); M(shapeNormalDir); M(shapeMeshPath); M(shapeBone);
    M(path); M(pathRadius); M(pathAngle); M(pathTime); M(pathRise); M(pathTilt); M(strands);
    M(lifetimeMin); M(lifetimeMax); M(speedMin); M(speedMax); M(sizeMin); M(sizeMax); M(rotationMin); M(rotationMax); M(angVelMin); M(angVelMax);
    M(baseDirection); M(dirSpreadDeg); M(inheritVelocity); M(localSpace); M(alignToNormal);
    M(facing); M(velocityAligned); M(stretchFactor); M(flipbookRows); M(flipbookCols); M(flipbookFps); M(flipbookBlend); M(softFadeDistance); M(proceduralShape);
    M(meshPath);
    M(ribbonUseCustomAxis); M(ribbonCustomAxis); M(ribbonWidth); M(ribbonMaxPoints); M(ribbonMinSegmentDist); M(ribbonUvTile); M(ribbonTaper);
    M(ringInnerRatio); M(ringHeight);
    M(beamStart); M(beamEnd); M(beamContinuous); M(beamSegments); M(beamNoise); M(beamNoiseFrequency); M(beamJagged); M(beamFlicker); M(beamArc);
    M(beamBranches); M(beamBranchLength);
    M(texturePath); M(noiseTexPath); M(distortionTexPath); M(rampTexPath); M(customFragPath);
    M(polarUv); M(uvTile); M(uvScroll); M(noiseScale); M(noiseScroll); M(distortionStrength); M(emissiveBoost);
    M(dissolveEnabled); M(dissolveEdgeWidth); M(dissolveEdgeColor); M(depthWrite); M(sortParticles);
    M(litParticles); M(litStyle); M(roughness); M(metallic); M(iridescence);
    M(sizeOverLife); M(colorOverLife); M(dissolveOverLife); M(properties); M(forces); M(subEmitters);
    M(colorParamName); M(emissiveParamName); M(burstScaleParamName); M(rateParamName); M(sizeParamName);
#undef M
}
template <class F> void Fields(F&& f, const VfxSystemComponent*) {
#define M(name) f(#name, &VfxSystemComponent::name)
    M(attachBone); M(localOffset); M(playing); M(looping); M(autoDestroy); M(duration); M(prewarm); M(seed);
    M(sizeScale); M(speedScale); M(amountScale); M(brightness); M(tint); M(tintStrength); M(placeHeight);
    M(lodNear); M(lodFar); M(lodMinRate); M(hasTarget); M(target); M(emitters);
#undef M
}

template <class T> concept HasFields = requires(const T* t) { Fields([](const char*, auto) {}, t); };

// ---------------------------------------------------------------- writing ---

class Writer {
public:
    std::string text;

    template <class T> void Value(const T& v, int indent) {
        if constexpr (std::is_same_v<T, bool>) text += v ? "true" : "false";
        else if constexpr (std::is_enum_v<T>) text += std::to_string(static_cast<int>(v));
        else if constexpr (std::is_same_v<T, uint64_t>) text += '"' + std::to_string(v) + '"'; // Too big for a JSON number
        else if constexpr (std::is_integral_v<T>) text += std::to_string(v);
        else if constexpr (std::is_same_v<T, float>) text += JsonNumber(v);
        else if constexpr (std::is_same_v<T, std::string>) text += JsonEscape(v);
        else if constexpr (std::is_same_v<T, glm::vec2>) Numbers({v.x, v.y});
        else if constexpr (std::is_same_v<T, glm::vec3>) Numbers({v.x, v.y, v.z});
        else if constexpr (std::is_same_v<T, glm::vec4>) Numbers({v.x, v.y, v.z, v.w});
        else if constexpr (HasFields<T>) Object(v, T{}, indent);
        else if constexpr (std::is_same_v<T, VfxValue>) { // 1, [0.5, 2] or {"curve": [...]}
            if (v.mode == VfxValueMode::Constant) Value(v.a, indent);
            else if (v.mode == VfxValueMode::Random) Numbers({v.a, v.b});
            else { text += "{\"curve\": "; Value(v.curve, indent); text += '}'; }
        } else if constexpr (std::is_same_v<T, VfxCurveKey>) {
            if (v.mode == VfxKeyMode::Free) Numbers({v.t, v.value, static_cast<float>(v.mode), v.in, v.out});
            else if (v.mode != VfxKeyMode::Linear) Numbers({v.t, v.value, static_cast<float>(v.mode)});
            else Numbers({v.t, v.value});
        } else if constexpr (std::is_same_v<T, VfxColorStop>) {
            text += '[' + JsonNumber(v.t) + ", ";
            Value(v.rgba, indent);
            text += ']';
        } else if constexpr (std::is_same_v<T, VfxBurst>) {
            text += '[' + JsonNumber(v.time) + ", " + std::to_string(v.count) + ", " + std::to_string(v.cycles) + ", " + JsonNumber(v.interval) + ']';
        } else if constexpr (std::is_same_v<T, VfxProperties>) {
            text += '{';
            bool first = true;
            for (size_t i = 0; i < kVfxPropertyCount; ++i) {
                const VfxPropertyInfo& info = GetVfxPropertyInfo(static_cast<VfxProperty>(i));
                if (v.values[i] == VfxValue(info.standard)) continue;
                text += (first ? "\"" : ", \"") + std::string(info.name) + "\": ";
                Value(v.values[i], indent);
                first = false;
            }
            text += '}';
        } else { // std::vector
            text += '[';
            for (size_t i = 0; i < v.size(); ++i) {
                if (i > 0) text += ", ";
                Value(v[i], indent);
            }
            text += ']';
        }
    }

    // Only what differs from `standard`
    template <class T> void Object(const T& v, const T& standard, int indent, bool root = false) {
        const std::string line = '\n' + std::string(static_cast<size_t>(indent) + 2, ' ');
        bool first = true;
        text += '{';
        if (root) { text += line + "\"version\": " + std::to_string(kVersion); first = false; }
        Fields([&](const char* key, auto member) {
            const bool always = std::string_view(key) == "name" || std::string_view(key) == "type";
            if (!always && v.*member == standard.*member) return;
            text += (first ? "" : ",") + line + '"' + key + "\": ";
            Value(v.*member, indent + 2);
            first = false;
        }, &v);
        text += (first ? "" : line.substr(0, line.size() - 2)) + "}";
    }

private:
    void Numbers(std::initializer_list<float> values) {
        text += '[';
        for (const float& v : values) text += (&v == values.begin() ? "" : ", ") + JsonNumber(v);
        text += ']';
    }
};

// ---------------------------------------------------------------- reading ---

struct Reader {
    int version = kVersion;

    template <class T> void Value(const JsonValue& j, T& v) const {
        if constexpr (std::is_same_v<T, bool>) v = j.AsBool(v);
        else if constexpr (std::is_enum_v<T>) v = static_cast<T>(std::clamp(j.AsInt(0), 0, Highest(v)));
        else if constexpr (std::is_same_v<T, uint64_t>) { const std::string s = j.AsStr("0"); v = 0; std::from_chars(s.data(), s.data() + s.size(), v); }
        else if constexpr (std::is_same_v<T, uint32_t>) v = static_cast<uint32_t>(std::clamp(j.AsDouble(0.0), 0.0, 4294967295.0));
        else if constexpr (std::is_same_v<T, int>) v = j.AsInt(v);
        else if constexpr (std::is_same_v<T, float>) v = j.AsFloat(v);
        else if constexpr (std::is_same_v<T, std::string>) v = j.AsStr(v);
        else if constexpr (std::is_same_v<T, glm::vec2>) v = j.AsVec2(v);
        else if constexpr (std::is_same_v<T, glm::vec3>) v = j.AsVec3(v);
        else if constexpr (std::is_same_v<T, glm::vec4>) v = j.AsVec4(v);
        else if constexpr (HasFields<T>) Object(j, v);
        else if constexpr (std::is_same_v<T, VfxValue>) {
            if (j.kind == JsonValue::Kind::Number) v = VfxValue(j.AsFloat(0.0f));
            else if (j.kind == JsonValue::Kind::Array && j.arr.size() >= 2) v = VfxValue::Between(j.arr[0].AsFloat(0.0f), j.arr[1].AsFloat(0.0f));
            else if (const JsonValue* curve = j.Get("curve")) { v = VfxValue::Over({}); Value(*curve, v.curve); }
        } else if constexpr (std::is_same_v<T, VfxCurveKey>) {
            v = {At(j, 0, 0.0f), At(j, 1, 1.0f), static_cast<VfxKeyMode>(std::clamp(static_cast<int>(At(j, 2, 0.0f)), 0, 3)), At(j, 3, 0.0f), At(j, 4, 0.0f)};
        } else if constexpr (std::is_same_v<T, VfxColorStop>) {
            v.t = At(j, 0, 0.0f);
            if (j.arr.size() >= 2) v.rgba = j.arr[1].AsVec4(v.rgba);
        } else if constexpr (std::is_same_v<T, VfxBurst>) {
            v = {At(j, 0, 0.0f), static_cast<int>(At(j, 1, 10.0f)), static_cast<int>(At(j, 2, 1.0f)), At(j, 3, 1.0f)};
        } else if constexpr (std::is_same_v<T, VfxProperties>) {
            v = {};
            for (size_t i = 0; i < kVfxPropertyCount; ++i)
                if (const JsonValue* p = j.Get(GetVfxPropertyInfo(static_cast<VfxProperty>(i)).name)) Value(*p, v.values[i]);
        } else { // std::vector
            if (j.kind != JsonValue::Kind::Array || (version < 2 && j.arr.empty())) return;
            v.clear();
            v.reserve(j.arr.size());
            for (const JsonValue& item : j.arr) {
                using Item = typename T::value_type;
                if (item.kind != (HasFields<Item> ? JsonValue::Kind::Object : JsonValue::Kind::Array)) continue;
                if constexpr (std::is_same_v<Item, VfxEmitterConfig>) if (v.size() >= 64) break;
                Value(item, v.emplace_back());
            }
            if constexpr (std::is_same_v<T, VfxCurve> || std::is_same_v<T, std::vector<VfxColorStop>>)
                std::stable_sort(v.begin(), v.end(), [](const auto& a, const auto& b) { return a.t < b.t; });
        }
    }

    template <class T> void Object(const JsonValue& j, T& v) const {
        Fields([&](const char* key, auto member) { if (const JsonValue* value = j.Get(key)) Value(*value, v.*member); }, &v);
        if constexpr (std::is_same_v<T, VfxEmitterConfig>) {
            if (version < 2) OldModules(j, v);
            v.maxParticles = std::clamp(v.maxParticles, 1, kVfxMaxLayerParticles);
            v.flipbookRows = std::clamp(v.flipbookRows, 1, 64);
            v.flipbookCols = std::clamp(v.flipbookCols, 1, 64);
            v.ribbonMaxPoints = std::clamp(v.ribbonMaxPoints, 4, 512);
            v.strands = std::clamp(v.strands, 1, 16);
            v.beamSegments = std::clamp(v.beamSegments, 2, 128);
            v.beamBranches = std::clamp(v.beamBranches, 0, 16);
        }
    }

private:
    static float At(const JsonValue& j, size_t i, float fallback) { return i < j.arr.size() ? j.arr[i].AsFloat(fallback) : fallback; }
    static int Highest(VfxRendererType) { return 4; }
    static int Highest(VfxBlendMode) { return 5; }
    static int Highest(VfxSpawnShape) { return 8; }
    static int Highest(VfxSubEmitterTrigger) { return 4; }
    static int Highest(VfxFacing) { return 1; }
    static int Highest(VfxPath) { return 3; }
    static int Highest(VfxLitStyle) { return 3; }
    static int Highest(VfxAnchorKind) { return 3; }
    static int Highest(VfxForceType) { return 7; }
    static int Highest(VfxCollisionMode) { return 2; }

    // Version 1: one switch and a few numbers for every kind of force
    static void OldModules(const JsonValue& j, VfxEmitterConfig& e) {
        e.shapeNormalDir = e.shape == VfxSpawnShape::Sphere;
        const auto on = [&](const char* key) { const JsonValue* v = j.Get(key); return v && v->AsBool(false); };
        const auto number = [&](const char* key, float fallback) { const JsonValue* v = j.Get(key); return v ? v->AsFloat(fallback) : fallback; };
        const auto vector = [&](const char* key, const glm::vec3& fallback) { const JsonValue* v = j.Get(key); return v ? v->AsVec3(fallback) : fallback; };
        const auto name = [&](const char* key) { const JsonValue* v = j.Get(key); return v ? v->AsStr("") : std::string(); };
        if (on("useGravity")) e.AddForce(VfxForceType::Gravity).vector = vector("gravity", {0.0f, -19.62f, 0.0f});
        if (on("useCurlNoise")) {
            VfxForce& f = e.AddForce(VfxForceType::CurlNoise);
            f.strength = number("curlStrength", 3.0f);
            f.frequency = number("curlFrequency", 0.9f);
            f.scrollSpeed = number("curlScrollSpeed", 0.8f);
        }
        if (const std::string param = name("attractorParamName"); on("useAttractor") || !param.empty()) {
            VfxForce& f = e.AddForce(VfxForceType::Attractor);
            f.enabled = on("useAttractor");
            f.anchor = {VfxAnchorKind::Point, vector("attractorPos", {0.0f, 2.0f, 0.0f}), 0, {}};
            f.strength = number("attractorStrength", 12.0f);
            f.radius = number("attractorRadius", 12.0f);
            f.positionParam = param;
        }
        if (on("useVortex")) {
            VfxForce& f = e.AddForce(VfxForceType::Vortex);
            f.vector = vector("vortexAxis", {0.0f, 1.0f, 0.0f});
            f.strength = number("vortexStrength", 8.0f);
            f.pull = number("vortexPull", 2.0f);
            f.strengthParam = name("vortexParamName");
        }
        if (on("useDrag")) e.AddForce(VfxForceType::Drag).strength = number("drag", 1.5f);
        if (on("usePhysicsCollision")) {
            VfxForce& f = e.AddForce(VfxForceType::Collision);
            f.bounce = number("bounce", 0.55f);
            f.friction = number("friction", 0.25f);
            f.killOnHit = on("killOnHit");
        }
        const int trigger = std::clamp(static_cast<int>(number("subEmitterTrigger", 0.0f)), 0, 3);
        if (const std::string target = name("subEmitterTarget"); trigger != 0 && !target.empty())
            e.subEmitters.push_back({static_cast<VfxSubEmitterTrigger>(trigger), target, static_cast<int>(number("subEmitterCount", 10.0f))});
    }
};

} // namespace

std::string SerializeVfxSystemToJson(const VfxSystemComponent& sys) {
    Writer w;
    w.Object(sys, VfxSystemComponent{}, 0, true);
    return w.text + '\n';
}

std::string SerializeVfxEmitterToJson(const VfxEmitterConfig& emitter) {
    VfxSystemComponent one;
    one.emitters.push_back(emitter);
    return SerializeVfxSystemToJson(one);
}

bool DeserializeVfxSystemFromJson(const std::string& jsonText, VfxSystemComponent& outSys) {
    JsonValue root;
    JsonParser parser(jsonText);
    return parser.Parse(root) && DeserializeVfxSystem(root, outSys);
}

bool DeserializeVfxSystem(const JsonValue& root, VfxSystemComponent& outSys) {
    if (root.kind != JsonValue::Kind::Object) return false;
    Reader reader;
    const JsonValue* version = root.Get("version");
    reader.version = version ? version->AsInt(1) : 1;
    VfxSystemComponent sys;
    reader.Object(root, sys);
    outSys = std::move(sys);
    return true;
}

bool SaveVfxPresetFile(const std::string& path, const VfxSystemComponent& sys) {
    VfxSystemComponent preset = sys;
    preset.playing = true;
    preset.hasTarget = false; // Belongs to this one Instance
    preset.target = VfxSystemComponent{}.target;
    if (!WriteFileAtomic(PathFromUtf8(path), SerializeVfxSystemToJson(preset))) {
        Logger::Error("Failed to save VFX preset: " + path);
        return false;
    }
    Logger::Info("Saved VFX preset: " + path);
    return true;
}

bool LoadVfxPresetFile(const std::string& path, VfxSystemComponent& outSys) {
    const VfxBuiltinPreset* builtin = FindVfxBuiltinPreset(path);
    const std::string resolved = ResolveAssetPath(path, AssetKind::VfxPreset);
    if (builtin && resolved == path) {
        outSys = builtin->create();
        return true;
    }
    std::string text;
    if (!ReadFile(PathFromUtf8(resolved), text)) {
        Logger::Error("Could not open VFX preset: " + path);
        return false;
    }
    if (!DeserializeVfxSystemFromJson(text, outSys)) {
        Logger::Error("Invalid VFX preset JSON: " + resolved);
        return false;
    }
    outSys.presetPath = resolved;
    return true;
}

} // namespace velvet

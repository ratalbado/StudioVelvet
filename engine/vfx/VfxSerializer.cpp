#include "engine/vfx/VfxSerializer.hpp"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <fstream>
#include <iomanip>
#include <map>
#include <sstream>

#include "engine/core/Json.hpp"
#include "engine/core/Log.hpp"
#include "engine/project/Project.hpp"

namespace velvet {

namespace {

// Shared zero-dependency JSON DOM (engine/core/Json.hpp)
using JVal = JsonValue;

std::string EscapeJson(const std::string& s) { return JsonEscape(s); }

void WriteVec2(std::ostringstream& os, const glm::vec2& v) {
    os << "[" << v.x << ", " << v.y << "]";
}
void WriteVec3(std::ostringstream& os, const glm::vec3& v) {
    os << "[" << v.x << ", " << v.y << ", " << v.z << "]";
}
void WriteVec4(std::ostringstream& os, const glm::vec4& v) {
    os << "[" << v.x << ", " << v.y << ", " << v.z << ", " << v.w << "]";
}

} // namespace

std::string SerializeVfxSystemToJson(const VfxSystemComponent& sys) {
    std::ostringstream os;
    os << std::fixed << std::setprecision(4);
    os << "{\n";
    os << "  \"attachBone\": " << EscapeJson(sys.attachBone) << ",\n";
    os << "  \"localOffset\": "; WriteVec3(os, sys.localOffset); os << ",\n";
    os << "  \"playing\": " << (sys.playing ? "true" : "false") << ",\n";
    os << "  \"looping\": " << (sys.looping ? "true" : "false") << ",\n";
    os << "  \"autoDestroy\": " << (sys.autoDestroy ? "true" : "false") << ",\n";
    os << "  \"duration\": " << sys.duration << ",\n";
    os << "  \"emitters\": [\n";

    for (size_t i = 0; i < sys.emitters.size(); ++i) {
        const auto& e = sys.emitters[i];
        os << "    {\n";
        os << "      \"name\": " << EscapeJson(e.name) << ",\n";
        os << "      \"enabled\": " << (e.enabled ? "true" : "false") << ",\n";
        os << "      \"rendererType\": " << static_cast<int>(e.rendererType) << ",\n";
        os << "      \"blendMode\": " << static_cast<int>(e.blendMode) << ",\n";
        os << "      \"maxParticles\": " << e.maxParticles << ",\n";
        os << "      \"spawnRate\": " << e.spawnRate << ",\n";
        os << "      \"shape\": " << static_cast<int>(e.shape) << ",\n";
        os << "      \"shapeRadius\": " << e.shapeRadius << ",\n";
        os << "      \"shapeInnerRadius\": " << e.shapeInnerRadius << ",\n";
        os << "      \"shapeBoxExtents\": "; WriteVec3(os, e.shapeBoxExtents); os << ",\n";
        os << "      \"coneAngleDeg\": " << e.coneAngleDeg << ",\n";
        os << "      \"shapeMeshPath\": " << EscapeJson(e.shapeMeshPath) << ",\n";
        os << "      \"lifetimeMin\": " << e.lifetimeMin << ",\n";
        os << "      \"lifetimeMax\": " << e.lifetimeMax << ",\n";
        os << "      \"speedMin\": " << e.speedMin << ",\n";
        os << "      \"speedMax\": " << e.speedMax << ",\n";
        os << "      \"sizeMin\": " << e.sizeMin << ",\n";
        os << "      \"sizeMax\": " << e.sizeMax << ",\n";
        os << "      \"rotationMin\": "; WriteVec3(os, e.rotationMin); os << ",\n";
        os << "      \"rotationMax\": "; WriteVec3(os, e.rotationMax); os << ",\n";
        os << "      \"angVelMin\": "; WriteVec3(os, e.angVelMin); os << ",\n";
        os << "      \"angVelMax\": "; WriteVec3(os, e.angVelMax); os << ",\n";
        os << "      \"baseDirection\": "; WriteVec3(os, e.baseDirection); os << ",\n";
        os << "      \"dirSpreadDeg\": " << e.dirSpreadDeg << ",\n";
        os << "      \"velocityAligned\": " << (e.velocityAligned ? "true" : "false") << ",\n";
        os << "      \"stretchFactor\": " << e.stretchFactor << ",\n";
        os << "      \"flipbookRows\": " << e.flipbookRows << ",\n";
        os << "      \"flipbookCols\": " << e.flipbookCols << ",\n";
        os << "      \"flipbookFps\": " << e.flipbookFps << ",\n";
        os << "      \"uvScroll\": "; WriteVec2(os, e.uvScroll); os << ",\n";
        os << "      \"softFadeDistance\": " << e.softFadeDistance << ",\n";
        os << "      \"proceduralShape\": " << e.proceduralShape << ",\n";
        os << "      \"meshPath\": " << EscapeJson(e.meshPath) << ",\n";
        os << "      \"ribbonUseCustomAxis\": " << (e.ribbonUseCustomAxis ? "true" : "false") << ",\n";
        os << "      \"ribbonCustomAxis\": "; WriteVec3(os, e.ribbonCustomAxis); os << ",\n";
        os << "      \"ribbonWidth\": " << e.ribbonWidth << ",\n";
        os << "      \"ribbonMaxPoints\": " << e.ribbonMaxPoints << ",\n";
        os << "      \"ribbonMinSegmentDist\": " << e.ribbonMinSegmentDist << ",\n";
        os << "      \"ribbonUvTile\": " << e.ribbonUvTile << ",\n";
        os << "      \"ringInnerRatio\": " << e.ringInnerRatio << ",\n";
        os << "      \"texturePath\": " << EscapeJson(e.texturePath) << ",\n";
        os << "      \"customFragPath\": " << EscapeJson(e.customFragPath) << ",\n";
        os << "      \"emissiveBoost\": " << e.emissiveBoost << ",\n";
        os << "      \"dissolveEnabled\": " << (e.dissolveEnabled ? "true" : "false") << ",\n";
        os << "      \"dissolveEdgeWidth\": " << e.dissolveEdgeWidth << ",\n";
        os << "      \"dissolveEdgeColor\": "; WriteVec3(os, e.dissolveEdgeColor); os << ",\n";
        os << "      \"useGravity\": " << (e.useGravity ? "true" : "false") << ",\n";
        os << "      \"gravity\": "; WriteVec3(os, e.gravity); os << ",\n";
        os << "      \"useDrag\": " << (e.useDrag ? "true" : "false") << ",\n";
        os << "      \"drag\": " << e.drag << ",\n";
        os << "      \"useCurlNoise\": " << (e.useCurlNoise ? "true" : "false") << ",\n";
        os << "      \"curlStrength\": " << e.curlStrength << ",\n";
        os << "      \"curlFrequency\": " << e.curlFrequency << ",\n";
        os << "      \"curlScrollSpeed\": " << e.curlScrollSpeed << ",\n";
        os << "      \"useAttractor\": " << (e.useAttractor ? "true" : "false") << ",\n";
        os << "      \"attractorPos\": "; WriteVec3(os, e.attractorPos); os << ",\n";
        os << "      \"attractorStrength\": " << e.attractorStrength << ",\n";
        os << "      \"attractorRadius\": " << e.attractorRadius << ",\n";
        os << "      \"attractorParamName\": " << EscapeJson(e.attractorParamName) << ",\n";
        os << "      \"useVortex\": " << (e.useVortex ? "true" : "false") << ",\n";
        os << "      \"vortexAxis\": "; WriteVec3(os, e.vortexAxis); os << ",\n";
        os << "      \"vortexStrength\": " << e.vortexStrength << ",\n";
        os << "      \"vortexPull\": " << e.vortexPull << ",\n";
        os << "      \"vortexParamName\": " << EscapeJson(e.vortexParamName) << ",\n";
        os << "      \"usePhysicsCollision\": " << (e.usePhysicsCollision ? "true" : "false") << ",\n";
        os << "      \"bounce\": " << e.bounce << ",\n";
        os << "      \"friction\": " << e.friction << ",\n";
        os << "      \"killOnHit\": " << (e.killOnHit ? "true" : "false") << ",\n";
        os << "      \"subEmitterTrigger\": " << static_cast<int>(e.subEmitterTrigger) << ",\n";
        os << "      \"subEmitterTarget\": " << EscapeJson(e.subEmitterTarget) << ",\n";
        os << "      \"subEmitterCount\": " << e.subEmitterCount << ",\n";
        os << "      \"colorParamName\": " << EscapeJson(e.colorParamName) << ",\n";
        os << "      \"emissiveParamName\": " << EscapeJson(e.emissiveParamName) << ",\n";
        os << "      \"burstScaleParamName\": " << EscapeJson(e.burstScaleParamName) << ",\n";

        os << "      \"bursts\": [";
        for (size_t b = 0; b < e.bursts.size(); ++b) {
            if (b > 0) os << ", ";
            os << "[" << e.bursts[b].time << ", " << e.bursts[b].count << ", "
               << e.bursts[b].cycles << ", " << e.bursts[b].interval << "]";
        }
        os << "],\n";

        auto writeCurve = [&](const char* key, const std::vector<VfxCurveKey>& keys, bool comma) {
            os << "      \"" << key << "\": [";
            for (size_t k = 0; k < keys.size(); ++k) {
                if (k > 0) os << ", ";
                os << "[" << keys[k].t << ", " << keys[k].value << "]";
            }
            os << "]" << (comma ? ",\n" : "\n");
        };
        writeCurve("sizeOverLife", e.sizeOverLife, true);
        writeCurve("dissolveOverLife", e.dissolveOverLife, true);

        os << "      \"colorOverLife\": [";
        for (size_t c = 0; c < e.colorOverLife.size(); ++c) {
            if (c > 0) os << ", ";
            os << "[" << e.colorOverLife[c].t << ", ";
            WriteVec4(os, e.colorOverLife[c].rgba);
            os << "]";
        }
        os << "]\n";

        os << "    }" << (i + 1 < sys.emitters.size() ? ",\n" : "\n");
    }

    os << "  ]\n}\n";
    return os.str();
}

bool DeserializeVfxSystemFromJson(const std::string& jsonText, VfxSystemComponent& outSys) {
    JVal root;
    JsonParser parser(jsonText);
    return parser.Parse(root) && DeserializeVfxSystem(root, outSys);
}

bool DeserializeVfxSystem(const JsonValue& root, VfxSystemComponent& outSys) {
    if (root.kind != JVal::Kind::Object) return false;

    VfxSystemComponent sys;
    if (auto* v = root.Get("attachBone"))  sys.attachBone  = v->AsStr("");
    if (auto* v = root.Get("localOffset")) sys.localOffset = v->AsVec3({0,0,0});
    if (auto* v = root.Get("playing"))     sys.playing     = v->AsBool(true);
    if (auto* v = root.Get("looping"))     sys.looping     = v->AsBool(true);
    if (auto* v = root.Get("autoDestroy")) sys.autoDestroy = v->AsBool(false);
    if (auto* v = root.Get("duration"))    sys.duration    = v->AsFloat(3.0f);

    if (auto* arr = root.Get("emitters"); arr && arr->kind == JVal::Kind::Array) {
        for (const auto& j : arr->arr) {
            if (j.kind != JVal::Kind::Object) continue;
            VfxEmitterConfig e;
            auto g = [&](const char* k) -> const JVal* { return j.Get(k); };
            if (auto* v = g("name")) e.name = v->AsStr(e.name);
            if (auto* v = g("enabled")) e.enabled = v->AsBool(e.enabled);
            if (auto* v = g("rendererType")) e.rendererType = static_cast<VfxRendererType>(std::clamp(v->AsInt(0), 0, 3));
            if (auto* v = g("blendMode")) e.blendMode = static_cast<VfxBlendMode>(std::clamp(v->AsInt(0), 0, 2));
            if (auto* v = g("maxParticles")) e.maxParticles = std::clamp(v->AsInt(512), 16, 4096);
            if (auto* v = g("spawnRate")) e.spawnRate = v->AsFloat(e.spawnRate);
            if (auto* v = g("shape")) e.shape = static_cast<VfxSpawnShape>(std::clamp(v->AsInt(0), 0, 5));
            if (auto* v = g("shapeRadius")) e.shapeRadius = v->AsFloat(e.shapeRadius);
            if (auto* v = g("shapeInnerRadius")) e.shapeInnerRadius = v->AsFloat(e.shapeInnerRadius);
            if (auto* v = g("shapeBoxExtents")) e.shapeBoxExtents = v->AsVec3(e.shapeBoxExtents);
            if (auto* v = g("coneAngleDeg")) e.coneAngleDeg = v->AsFloat(e.coneAngleDeg);
            if (auto* v = g("shapeMeshPath")) e.shapeMeshPath = v->AsStr("");
            if (auto* v = g("lifetimeMin")) e.lifetimeMin = v->AsFloat(e.lifetimeMin);
            if (auto* v = g("lifetimeMax")) e.lifetimeMax = v->AsFloat(e.lifetimeMax);
            if (auto* v = g("speedMin")) e.speedMin = v->AsFloat(e.speedMin);
            if (auto* v = g("speedMax")) e.speedMax = v->AsFloat(e.speedMax);
            if (auto* v = g("sizeMin")) e.sizeMin = v->AsFloat(e.sizeMin);
            if (auto* v = g("sizeMax")) e.sizeMax = v->AsFloat(e.sizeMax);
            if (auto* v = g("rotationMin")) e.rotationMin = v->AsVec3(e.rotationMin);
            if (auto* v = g("rotationMax")) e.rotationMax = v->AsVec3(e.rotationMax);
            if (auto* v = g("angVelMin")) e.angVelMin = v->AsVec3(e.angVelMin);
            if (auto* v = g("angVelMax")) e.angVelMax = v->AsVec3(e.angVelMax);
            if (auto* v = g("baseDirection")) e.baseDirection = v->AsVec3(e.baseDirection);
            if (auto* v = g("dirSpreadDeg")) e.dirSpreadDeg = v->AsFloat(e.dirSpreadDeg);
            if (auto* v = g("velocityAligned")) e.velocityAligned = v->AsBool(e.velocityAligned);
            if (auto* v = g("stretchFactor")) e.stretchFactor = v->AsFloat(e.stretchFactor);
            if (auto* v = g("flipbookRows")) e.flipbookRows = std::max(1, v->AsInt(1));
            if (auto* v = g("flipbookCols")) e.flipbookCols = std::max(1, v->AsInt(1));
            if (auto* v = g("flipbookFps")) e.flipbookFps = v->AsFloat(e.flipbookFps);
            if (auto* v = g("uvScroll")) e.uvScroll = v->AsVec2(e.uvScroll);
            if (auto* v = g("softFadeDistance")) e.softFadeDistance = v->AsFloat(e.softFadeDistance);
            if (auto* v = g("proceduralShape")) e.proceduralShape = v->AsInt(e.proceduralShape);
            if (auto* v = g("meshPath")) e.meshPath = v->AsStr(e.meshPath);
            if (auto* v = g("ribbonUseCustomAxis")) e.ribbonUseCustomAxis = v->AsBool(e.ribbonUseCustomAxis);
            if (auto* v = g("ribbonCustomAxis")) e.ribbonCustomAxis = v->AsVec3(e.ribbonCustomAxis);
            if (auto* v = g("ribbonWidth")) e.ribbonWidth = v->AsFloat(e.ribbonWidth);
            if (auto* v = g("ribbonMaxPoints")) e.ribbonMaxPoints = std::clamp(v->AsInt(48), 4, 256);
            if (auto* v = g("ribbonMinSegmentDist")) e.ribbonMinSegmentDist = v->AsFloat(e.ribbonMinSegmentDist);
            if (auto* v = g("ribbonUvTile")) e.ribbonUvTile = v->AsFloat(e.ribbonUvTile);
            if (auto* v = g("ringInnerRatio")) e.ringInnerRatio = v->AsFloat(e.ringInnerRatio);
            if (auto* v = g("texturePath")) e.texturePath = v->AsStr("");
            if (auto* v = g("customFragPath")) e.customFragPath = v->AsStr("");
            if (auto* v = g("emissiveBoost")) e.emissiveBoost = v->AsFloat(e.emissiveBoost);
            if (auto* v = g("dissolveEnabled")) e.dissolveEnabled = v->AsBool(e.dissolveEnabled);
            if (auto* v = g("dissolveEdgeWidth")) e.dissolveEdgeWidth = v->AsFloat(e.dissolveEdgeWidth);
            if (auto* v = g("dissolveEdgeColor")) e.dissolveEdgeColor = v->AsVec3(e.dissolveEdgeColor);
            if (auto* v = g("useGravity")) e.useGravity = v->AsBool(e.useGravity);
            if (auto* v = g("gravity")) e.gravity = v->AsVec3(e.gravity);
            if (auto* v = g("useDrag")) e.useDrag = v->AsBool(e.useDrag);
            if (auto* v = g("drag")) e.drag = v->AsFloat(e.drag);
            if (auto* v = g("useCurlNoise")) e.useCurlNoise = v->AsBool(e.useCurlNoise);
            if (auto* v = g("curlStrength")) e.curlStrength = v->AsFloat(e.curlStrength);
            if (auto* v = g("curlFrequency")) e.curlFrequency = v->AsFloat(e.curlFrequency);
            if (auto* v = g("curlScrollSpeed")) e.curlScrollSpeed = v->AsFloat(e.curlScrollSpeed);
            if (auto* v = g("useAttractor")) e.useAttractor = v->AsBool(e.useAttractor);
            if (auto* v = g("attractorPos")) e.attractorPos = v->AsVec3(e.attractorPos);
            if (auto* v = g("attractorStrength")) e.attractorStrength = v->AsFloat(e.attractorStrength);
            if (auto* v = g("attractorRadius")) e.attractorRadius = v->AsFloat(e.attractorRadius);
            if (auto* v = g("attractorParamName")) e.attractorParamName = v->AsStr("");
            if (auto* v = g("useVortex")) e.useVortex = v->AsBool(e.useVortex);
            if (auto* v = g("vortexAxis")) e.vortexAxis = v->AsVec3(e.vortexAxis);
            if (auto* v = g("vortexStrength")) e.vortexStrength = v->AsFloat(e.vortexStrength);
            if (auto* v = g("vortexPull")) e.vortexPull = v->AsFloat(e.vortexPull);
            if (auto* v = g("vortexParamName")) e.vortexParamName = v->AsStr("");
            if (auto* v = g("usePhysicsCollision")) e.usePhysicsCollision = v->AsBool(e.usePhysicsCollision);
            if (auto* v = g("bounce")) e.bounce = v->AsFloat(e.bounce);
            if (auto* v = g("friction")) e.friction = v->AsFloat(e.friction);
            if (auto* v = g("killOnHit")) e.killOnHit = v->AsBool(e.killOnHit);
            if (auto* v = g("subEmitterTrigger")) e.subEmitterTrigger = static_cast<VfxSubEmitterTrigger>(std::clamp(v->AsInt(0), 0, 3));
            if (auto* v = g("subEmitterTarget")) e.subEmitterTarget = v->AsStr("");
            if (auto* v = g("subEmitterCount")) e.subEmitterCount = v->AsInt(e.subEmitterCount);
            if (auto* v = g("colorParamName")) e.colorParamName = v->AsStr("");
            if (auto* v = g("emissiveParamName")) e.emissiveParamName = v->AsStr("");
            if (auto* v = g("burstScaleParamName")) e.burstScaleParamName = v->AsStr("");

            if (auto* bs = g("bursts"); bs && bs->kind == JVal::Kind::Array) {
                e.bursts.clear();
                for (const auto& b : bs->arr) {
                    if (b.kind == JVal::Kind::Array && b.arr.size() >= 4) {
                        e.bursts.push_back({b.arr[0].AsFloat(0), b.arr[1].AsInt(10), b.arr[2].AsInt(1), b.arr[3].AsFloat(1)});
                    }
                }
            }
            auto readCurve = [&](const char* k, std::vector<VfxCurveKey>& dst) {
                if (auto* cs = g(k); cs && cs->kind == JVal::Kind::Array && !cs->arr.empty()) {
                    dst.clear();
                    for (const auto& kv : cs->arr) {
                        if (kv.kind == JVal::Kind::Array && kv.arr.size() >= 2) {
                            dst.push_back({kv.arr[0].AsFloat(0), kv.arr[1].AsFloat(1)});
                        }
                    }
                }
            };
            readCurve("sizeOverLife", e.sizeOverLife);
            readCurve("dissolveOverLife", e.dissolveOverLife);

            if (auto* gs = g("colorOverLife"); gs && gs->kind == JVal::Kind::Array && !gs->arr.empty()) {
                e.colorOverLife.clear();
                for (const auto& st : gs->arr) {
                    if (st.kind == JVal::Kind::Array && st.arr.size() >= 2) {
                        e.colorOverLife.push_back({st.arr[0].AsFloat(0), st.arr[1].AsVec4({1,1,1,1})});
                    }
                }
            }

            sys.emitters.push_back(std::move(e));
        }
    }

    outSys = std::move(sys);
    return true;
}

bool SaveVfxPresetFile(const std::string& path, const VfxSystemComponent& sys) {
    std::ofstream out(path, std::ios::binary);
    if (!out) {
        Logger::Error("Failed to save VFX preset: " + path);
        return false;
    }
    out << SerializeVfxSystemToJson(sys);
    Logger::Info("Saved VFX preset: " + path);
    return out.good();
}

bool LoadVfxPresetFile(const std::string& path, VfxSystemComponent& outSys) {
    if (path == "__preset_anime_slash__" || path == "AnimeSlash") {
        outSys = CreateAnimeSlashExplosionPreset();
        return true;
    }
    if (path == "__preset_impact_explosion__" || path == "ImpactExplosion") {
        outSys = CreateImpactExplosionPreset();
        return true;
    }

    const std::string resolved = ResolveAssetPath(path, AssetKind::VfxPreset);
    std::ifstream in(resolved, std::ios::binary);
    if (!in) {
        Logger::Error("Could not open VFX preset: " + path);
        return false;
    }
    std::ostringstream ss;
    ss << in.rdbuf();
    if (!DeserializeVfxSystemFromJson(ss.str(), outSys)) {
        Logger::Error("Invalid VFX preset JSON: " + resolved);
        return false;
    }
    outSys.presetPath = resolved;
    Logger::Info("Loaded VFX preset: " + resolved);
    return true;
}

} // namespace velvet

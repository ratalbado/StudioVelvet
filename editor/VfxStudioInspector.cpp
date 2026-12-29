// The "VFX Studio" window: settings of the effect and of the selected layer, and the curve editor.

#include "editor/VfxStudioPanel.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <type_traits>

#include <imgui_internal.h>
#include <imgui_stdlib.h>

#include "editor/GameExporter.hpp"
#include "editor/StudioApp.hpp"
#include "engine/core/Log.hpp"
#include "engine/core/Paths.hpp"
#include "engine/vfx/VfxMeshes.hpp"

namespace velvet {

namespace {

constexpr const char* kModuleNames[] = {"Spawn", "Shape", "Start", "Renderer", "Material", "Color", "Values", "Forces", "Sub-Emitters", "Parameters"};
static_assert(std::size(kModuleNames) == static_cast<size_t>(VfxModule::Count));

constexpr const char* kRenderers[] = {"Sprite", "3D Mesh", "Ribbon Trail", "Ring / Shockwave", "Beam / Lightning"};
constexpr const char* kBlends[] = {"Additive", "Alpha", "Premultiplied", "Soft Additive", "Multiply", "Distortion / Heat Haze"};
constexpr const char* kShapes[] = {"Point", "Sphere", "Box", "Cone", "Torus / Ring", "Mesh Surface", "Hemisphere", "Skinned Bone", "Terrain Surface"};
constexpr const char* kPaths[] = {"None", "Swing", "Spiral", "Waves"};
constexpr const char* kFacings[] = {"Camera", "Fixed"};
constexpr const char* kLitStyles[] = {"Like the Scene", "PBR", "Cel", "Iridescent"};
constexpr const char* kAnchors[] = {"This Effect", "Target", "World Point", "Instance / Bone"};
constexpr const char* kTriggers[] = {"None", "On Spawn", "On Death", "On Collision", "On Interval"};
constexpr const char* kHits[] = {"Bounce", "Slide", "Stick"};

// What each module holds. Everything of a layer except its name is in exactly one of them.
#define SPAWN(X) X(maxParticles) X(spawnRate) X(spawnPerMeter) X(bursts) X(startDelay) X(emitTime)
#define SHAPE(X) X(origin) X(shape) X(shapeRadius) X(shapeInnerRadius) X(shapeBoxExtents) X(coneAngleDeg) X(shapeShell) X(shapeNormalDir) X(shapeMeshPath) \
    X(shapeBone) X(path) X(pathRadius) X(pathAngle) X(pathTime) X(pathRise) X(pathTilt)
#define START(X) X(lifetimeMin) X(lifetimeMax) X(speedMin) X(speedMax) X(sizeMin) X(sizeMax) X(rotationMin) X(rotationMax) X(angVelMin) X(angVelMax) \
    X(baseDirection) X(dirSpreadDeg) X(inheritVelocity) X(localSpace) X(alignToNormal)
#define RENDERER(X) X(rendererType) X(facing) X(velocityAligned) X(stretchFactor) X(flipbookRows) X(flipbookCols) X(flipbookFps) X(flipbookBlend) X(softFadeDistance) \
    X(proceduralShape) X(meshPath) X(depthWrite) X(sortParticles) X(strands) X(ribbonUseCustomAxis) X(ribbonCustomAxis) X(ribbonWidth) X(ribbonMaxPoints) \
    X(ribbonMinSegmentDist) X(ribbonUvTile) X(ribbonTaper) X(ringInnerRatio) X(ringHeight) X(beamStart) X(beamEnd) X(beamContinuous) X(beamSegments) X(beamNoise) \
    X(beamNoiseFrequency) X(beamJagged) X(beamFlicker) X(beamArc) X(beamBranches) X(beamBranchLength)
#define MATERIAL(X) X(blendMode) X(texturePath) X(noiseTexPath) X(distortionTexPath) X(rampTexPath) X(customFragPath) X(polarUv) X(uvTile) X(uvScroll) X(noiseScale) \
    X(noiseScroll) X(distortionStrength) X(emissiveBoost) X(dissolveEnabled) X(dissolveEdgeWidth) X(dissolveEdgeColor) X(litParticles) X(litStyle) X(roughness) \
    X(metallic) X(iridescence)
#define VALUES(X) X(sizeOverLife) X(dissolveOverLife) X(properties)
#define PARAMETERS(X) X(colorParamName) X(emissiveParamName) X(burstScaleParamName) X(rateParamName) X(sizeParamName)

const VfxEmitterConfig& Standard() { static const VfxEmitterConfig config; return config; }

std::string MeshName(const std::string& path) {
    if (path.empty()) return "None";
    if (path == "__slash_arc__") return "Slash Arc";
    if (path == "__shard__") return "Shard";
    if (path == "__rune__") return "Rune Disc";
    if (path == "__sphere__") return "Sphere";
    if (path == "__cube__") return "Cube";
    if (path == "__cylinder__") return "Cylinder";
    if (path == "__leaf__") return "Leaf";
    return AssetDisplayName(path);
}

constexpr const char* kShaderTemplate = R"GLSL(#version 330 core
// Draws one particle layer. Saved changes show at once in the running effect.
in vec2 vUV;          // 0 to 1 across the particle
in vec4 vColor;       // Color over life, brightness included
in float vAge01;      // 0 = just spawned, 1 = about to go
in float vDissolve;   // Dissolve over life
in float vSeed;       // Random number of this particle, 0 to 1
in vec3 vWorldPos;
layout (location = 0) out vec4 FragColor;
uniform sampler2D uMainTex;
uniform float uVfxTime;

void main() {
    vec2 p = vUV * 2.0 - 1.0;
    float ring = sin(length(p) * 14.0 - uVfxTime * 8.0 + vSeed * 6.28) * 0.5 + 0.5;
    float alpha = smoothstep(1.0, 0.2, length(p)) * ring;
    FragColor = vec4(vColor.rgb, vColor.a * alpha);
}
)GLSL";

} // namespace

void CopyVfxModule(VfxModule module, const VfxEmitterConfig& from, VfxEmitterConfig& to) {
#define COPY(field) to.field = from.field;
    switch (module) {
        case VfxModule::Spawn:       SPAWN(COPY) break;
        case VfxModule::Shape:       SHAPE(COPY) break;
        case VfxModule::Start:       START(COPY) break;
        case VfxModule::Renderer:    RENDERER(COPY) break;
        case VfxModule::Material:    MATERIAL(COPY) break;
        case VfxModule::Color:       to.colorOverLife = from.colorOverLife; break;
        case VfxModule::Values:      VALUES(COPY) break;
        case VfxModule::Forces:      to.forces = from.forces; break;
        case VfxModule::SubEmitters: to.subEmitters = from.subEmitters; break;
        case VfxModule::Parameters:  PARAMETERS(COPY) break;
        case VfxModule::Count: break;
    }
#undef COPY
}

// -------------------------------------------------------------------- rows ---

void VfxStudioPanel::Label(const char* label, const char* help) {
    ImGui::TableNextRow();
    ImGui::TableNextColumn();
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(label);
    if (help && ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("%s", help);
    ImGui::TableNextColumn();
    ImGui::PushID(label);
    ImGui::SetNextItemWidth(-1.0f);
}

bool VfxStudioPanel::Done(bool changed, const char* label) {
    ImGui::PopID();
    if (changed) m_app->m_editName = std::string("Change ") + label;
    return changed;
}

bool VfxStudioPanel::Float(const char* label, float& v, float speed, float low, float high, const char* format, const char* help) {
    Label(label, help);
    return Done(ImGui::DragFloat("##v", &v, speed, low, high, format, ImGuiSliderFlags_AlwaysClamp), label);
}

bool VfxStudioPanel::Range(const char* label, float& a, float& b, float speed, float low, float high, const char* format, const char* help) {
    Label(label, help ? help : "Random between these two");
    const float before = a, beforeB = b;
    const bool changed = ImGui::DragFloatRange2("##v", &a, &b, speed, low, high, format, format, ImGuiSliderFlags_AlwaysClamp);
    return Done(changed && (a != before || b != beforeB), label);
}

bool VfxStudioPanel::Int(const char* label, int& v, int low, int high, const char* help) {
    Label(label, help);
    return Done(ImGui::DragInt("##v", &v, std::max(0.1f, static_cast<float>(high - low) * 0.001f), low, high, "%d", ImGuiSliderFlags_AlwaysClamp), label);
}

bool VfxStudioPanel::Bool(const char* label, bool& v, const char* help) {
    Label(label, help);
    return Done(ToggleSwitch("##v", v), label);
}

bool VfxStudioPanel::Vec3(const char* label, glm::vec3& v, float speed, const char* help) {
    Label(label, help);
    return Done(ImGui::DragFloat3("##v", &v.x, speed, 0.0f, 0.0f, "%.2f"), label);
}

bool VfxStudioPanel::Vec2(const char* label, glm::vec2& v, float speed, const char* help) {
    Label(label, help);
    return Done(ImGui::DragFloat2("##v", &v.x, speed, 0.0f, 0.0f, "%.2f"), label);
}

bool VfxStudioPanel::Text(const char* label, std::string& v, const char* hint, const char* help) {
    Label(label, help);
    return Done(ImGui::InputTextWithHint("##v", hint, &v), label);
}

template <typename E, size_t N>
bool VfxStudioPanel::Choice(const char* label, E& v, const char* const (&names)[N], const char* help) {
    Label(label, help);
    int index = static_cast<int>(v);
    const bool changed = ImGui::Combo("##v", &index, names, static_cast<int>(N)) && index != static_cast<int>(v);
    if (changed) v = static_cast<E>(index);
    return Done(changed, label);
}

bool VfxStudioPanel::Texture(const char* label, std::string& path, const char* help) {
    Label(label, help);
    return Done(m_app->DrawAssetPicker(path, AssetKind::Texture), label);
}

bool VfxStudioPanel::MeshField(const char* label, std::string& path, bool builtIns) {
    Label(label);
    bool changed = false;
    if (ImGui::BeginCombo("##v", MeshName(path).c_str())) {
        if (builtIns) for (const char* name : kVfxBuiltinMeshes) if (ImGui::Selectable(MeshName(name).c_str(), path == name)) { path = name; changed = true; }
        if (!builtIns && ImGui::Selectable("None", path.empty())) { path.clear(); changed = true; }
        const auto files = m_app->m_project.IsOpen() ? ListProjectAssets(m_app->m_project.Root(), AssetKind::Model) : std::vector<std::string>{};
        if (!files.empty()) ImGui::SeparatorText("In this project");
        for (const std::string& file : files) if (ImGui::Selectable((AssetDisplayName(file) + "##" + file).c_str(), path == file)) { path = file; changed = true; }
        ImGui::EndCombo();
    }
    return Done(changed, label);
}

// A number that is constant, random or a curve. The button in front of it switches.
bool VfxStudioPanel::Value(const char* label, VfxValue& v, float low, float high, CurvePick pick, const char* help) {
    Label(label, help);
    const float s = UiScale(), size = ImGui::GetFrameHeight();
    bool changed = false;
    const ImVec2 at = ImGui::GetCursorScreenPos();
    if (ImGui::Button("##Mode", ImVec2(size, size))) ImGui::OpenPopup("Mode");
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", v.mode == VfxValueMode::Constant ? "Constant" : v.mode == VfxValueMode::Random ? "Random per particle" : "Curve over the particle's life");
    ImDrawList* draw = ImGui::GetWindowDrawList();
    const ImU32 color = ImGui::GetColorU32(v.mode == VfxValueMode::Constant ? ImGuiCol_TextDisabled : ImGuiCol_CheckMark);
    const ImVec2 mid(at.x + size * 0.5f, at.y + size * 0.5f);
    const float r = size * 0.27f;
    if (v.mode == VfxValueMode::Constant) draw->AddLine(ImVec2(mid.x - r, mid.y), ImVec2(mid.x + r, mid.y), color, 1.8f * s);
    else if (v.mode == VfxValueMode::Random) {
        draw->AddLine(ImVec2(mid.x - r, mid.y - r * 0.7f), ImVec2(mid.x + r, mid.y - r * 0.7f), color, 1.5f * s);
        draw->AddLine(ImVec2(mid.x - r, mid.y + r * 0.7f), ImVec2(mid.x + r, mid.y + r * 0.7f), color, 1.5f * s);
        draw->AddCircleFilled(ImVec2(mid.x + r * 0.2f, mid.y), 1.8f * s, color);
    } else draw->AddBezierCubic(ImVec2(mid.x - r, mid.y + r), ImVec2(mid.x, mid.y + r), ImVec2(mid.x, mid.y - r), ImVec2(mid.x + r, mid.y - r), color, 1.8f * s);
    if (ImGui::BeginPopup("Mode")) {
        if (ImGui::MenuItem("Constant", nullptr, v.mode == VfxValueMode::Constant)) { v.mode = VfxValueMode::Constant; changed = true; }
        if (ImGui::MenuItem("Random Min\xE2\x80\x93Max", nullptr, v.mode == VfxValueMode::Random)) {
            if (v.mode != VfxValueMode::Random && v.a >= v.b) { v.b = std::clamp(v.a * 1.25f, low, high); v.a = std::clamp(v.a * 0.75f, low, high); }
            v.mode = VfxValueMode::Random;
            changed = true;
        }
        if (ImGui::MenuItem("Curve over Particle Age", nullptr, v.mode == VfxValueMode::Curve)) {
            if (v.curve.empty()) v.curve = {{0.0f, v.a, VfxKeyMode::Smooth}, {1.0f, v.a, VfxKeyMode::Smooth}};
            v.mode = VfxValueMode::Curve;
            m_curve = pick;
            m_curveState = {};
            changed = true;
        }
        ImGui::EndPopup();
    }
    ImGui::SameLine(0.0f, 3.0f * s);
    ImGui::SetNextItemWidth(-1.0f);
    const float speed = std::max((high - low) * 0.002f, 0.001f);
    const char* format = high - low > 100.0f ? "%.0f" : "%.2f";
    if (v.mode == VfxValueMode::Constant) {
        changed |= ImGui::DragFloat("##v", &v.a, speed, low, high, format, ImGuiSliderFlags_AlwaysClamp);
    } else if (v.mode == VfxValueMode::Random) {
        changed |= ImGui::DragFloatRange2("##r", &v.a, &v.b, speed, low, high, format, format, ImGuiSliderFlags_AlwaysClamp);
    } else {
        const ImVec2 from = ImGui::GetCursorScreenPos(), room(ImGui::GetContentRegionAvail().x, size);
        if (ImGui::InvisibleButton("##Curve", room)) { m_curve = pick; m_curveState = {}; }
        const bool shown = m_curve == pick;
        draw->AddRectFilled(from, ImVec2(from.x + room.x, from.y + room.y), ImGui::GetColorU32(ImGui::IsItemHovered() ? ImGuiCol_FrameBgHovered : ImGuiCol_FrameBg), ImGui::GetStyle().FrameRounding);
        float bottom = 0.0f, top = 1.0f;
        CurveRange(v.curve, bottom, top);
        DrawCurve(draw, ImVec2(from.x + 4.0f * s, from.y + 3.0f * s), ImVec2(from.x + room.x - 4.0f * s, from.y + room.y - 3.0f * s), v.curve, bottom, top, ImGui::GetColorU32(ImGuiCol_CheckMark), 1.5f * s);
        if (shown) draw->AddRect(from, ImVec2(from.x + room.x, from.y + room.y), ImGui::GetColorU32(ImGuiCol_CheckMark), ImGui::GetStyle().FrameRounding);
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Click to edit the curve");
    }
    return Done(changed, label);
}

bool VfxStudioPanel::Anchor(const char* label, VfxAnchor& a, const char* help) {
    bool changed = Choice(label, a.kind, kAnchors, help);
    ImGui::PushID(label);
    World& w = m_app->ActiveWorld();
    if (a.kind == VfxAnchorKind::Instance) {
        const entt::entity current = a.instance ? w.FindByUuid(a.instance) : entt::null;
        Label("  Instance");
        bool picked = false;
        if (ImGui::BeginCombo("##v", current != entt::null ? w.Registry().get<InstanceComponent>(current).name.c_str() : a.instance ? "(deleted)" : "Choose...", ImGuiComboFlags_HeightLarge)) {
            static std::string filter;
            if (ImGui::IsWindowAppearing()) filter.clear();
            SearchField("Filter", "Search...", filter, -1.0f);
            int shown = 0;
            for (const auto [e, instance, transform] : w.Registry().view<InstanceComponent, TransformComponent>().each()) {
                if (e == m_entity || (!filter.empty() && !ContainsText(instance.name, filter)) || !w.IsDescendantOf(e, w.GetWorkspace())) continue;
                if (++shown > 200) { ImGui::TextDisabled("More: search by name"); break; }
                ImGui::PushID(static_cast<int>(entt::to_integral(e)));
                if (ImGui::Selectable(instance.name.c_str(), e == current)) { a.instance = w.GetUuid(e); a.bone.clear(); picked = true; }
                ImGui::PopID();
            }
            ImGui::EndCombo();
        }
        changed |= Done(picked, label);
        const auto bones = current != entt::null ? m_app->m_anim.GetBoneNames(w, current) : std::vector<std::string>{};
        if (!bones.empty()) {
            Label("  Bone");
            picked = false;
            if (ImGui::BeginCombo("##v", a.bone.empty() ? "None" : a.bone.c_str())) {
                if (ImGui::Selectable("None", a.bone.empty())) { a.bone.clear(); picked = true; }
                for (const std::string& bone : bones) if (ImGui::Selectable(bone.c_str(), bone == a.bone)) { a.bone = bone; picked = true; }
                ImGui::EndCombo();
            }
            changed |= Done(picked, label);
        }
    }
    changed |= Vec3(a.kind == VfxAnchorKind::Point ? "  Position" : "  Offset", a.offset, 0.02f, a.kind == VfxAnchorKind::Target ? "Used while vfx:SetTarget was not called" : nullptr);
    ImGui::PopID();
    return changed;
}

// ----------------------------------------------------------------- modules ---

bool VfxStudioPanel::BeginModule(VfxModule module, const char* title, const char* about) {
    const float s = UiScale(), size = ImGui::GetFrameHeight();
    VfxEmitterConfig& e = m_system->emitters[static_cast<size_t>(m_layer)];
    ImGui::PushID(static_cast<int>(module));
    bool& open = m_openModules[static_cast<size_t>(module)];
    ImGui::SetNextItemOpen(open); // The same for all layers
    const bool shown = open = ImGui::CollapsingHeader(title, ImGuiTreeNodeFlags_AllowOverlap);
    ImGui::OpenPopupOnItemClick("Module", ImGuiPopupFlags_MouseButtonRight);
    const ImVec2 low = ImGui::GetItemRectMin(), high = ImGui::GetItemRectMax(); // What it is for, in plain words
    const float from = low.x + ImGui::GetTreeNodeToLabelSpacing() + ImGui::CalcTextSize(title, nullptr, true).x + 14.0f * s, to = high.x - size - 8.0f * s, y = low.y + ImGui::GetStyle().FramePadding.y;
    if (to - from > 40.0f * s) {
        ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
        ImGui::RenderTextEllipsis(ImGui::GetWindowDrawList(), ImVec2(from, y), ImVec2(to, high.y), to, about, nullptr, nullptr);
        ImGui::PopStyleColor();
    }
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal) && ImGui::CalcTextSize(about).x > to - from) ImGui::SetTooltip("%s", about);
    ImGui::SameLine(ImGui::GetContentRegionAvail().x + ImGui::GetCursorPosX() - size - 2.0f * s);
    if (IconButton("More", Icon::More, "Copy, paste or reset")) ImGui::OpenPopup("Module");
    if (ImGui::BeginPopup("Module")) {
        const bool fits = m_copiedModule == module;
        if (ImGui::MenuItem("Copy")) { m_copied = e; m_copiedModule = module; m_app->ShowPill(std::string("Copied ") + kModuleNames[static_cast<int>(module)]); }
        if (ImGui::MenuItem("Paste", nullptr, false, fits)) { Edit("Paste Module"); CopyVfxModule(module, m_copied, e); }
        if (ImGui::MenuItem("Paste to All Layers", nullptr, false, fits)) { Edit("Paste Module"); for (VfxEmitterConfig& other : m_system->emitters) CopyVfxModule(module, m_copied, other); }
        ImGui::Separator();
        if (ImGui::MenuItem("Reset")) { Edit("Reset Module"); CopyVfxModule(module, Standard(), e); }
        ImGui::EndPopup();
    }
    if (shown && ImGui::BeginTable("Rows", 2, ImGuiTableFlags_SizingStretchProp)) {
        ImGui::TableSetupColumn("Name", 0, 0.40f);
        ImGui::TableSetupColumn("Value", 0, 0.60f);
        return true;
    }
    ImGui::PopID();
    return false;
}

// Settings that few effects need. They show by themselves when one of them is used
bool VfxStudioPanel::More(bool used) {
    ImGui::TableNextRow();
    ImGui::TableNextColumn();
    ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
    const bool open = ImGui::TreeNodeEx("More###Rare", ImGuiTreeNodeFlags_SpanAllColumns | ImGuiTreeNodeFlags_FramePadding | ImGuiTreeNodeFlags_NoTreePushOnOpen | (used ? ImGuiTreeNodeFlags_DefaultOpen : 0));
    ImGui::PopStyleColor();
    return open;
}

void VfxStudioPanel::EndModule() {
    ImGui::EndTable();
    ImGui::PopID();
    ImGui::Dummy(ImVec2(0.0f, 2.0f * UiScale()));
}

void VfxStudioPanel::DrawInspector() {
    if (m_system->emitters.empty()) { ImGui::TextDisabled("This effect has no layers yet."); return; }
    VfxEmitterConfig& e = m_system->emitters[static_cast<size_t>(m_layer)];
    ImGui::PushFont(m_app->m_fonts.bold, 0.0f);
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(e.name.c_str());
    ImGui::PopFont();
    if (ImGui::BeginChild("Modules", ImVec2(0.0f, 0.0f))) {
        ImGui::PushID(m_layer);
        const auto counted = [](const char* title, size_t count, const char* id) { return count ? std::string(title) + " (" + std::to_string(count) + ")" + id : std::string(title) + id; };
        if (BeginModule(VfxModule::Spawn, "Spawn", "How many and how often")) { DrawSpawn(e); EndModule(); }
        if (BeginModule(VfxModule::Start, "Start of a Particle", "How big, how fast and how long it lives")) { DrawStart(e); EndModule(); }
        if (BeginModule(VfxModule::Color, "Color over Life", "From its first moment to its last")) { DrawColor(e); EndModule(); }
        if (BeginModule(VfxModule::Shape, "Shape & Path", "Where they start")) { DrawShape(e); EndModule(); }
        if (BeginModule(VfxModule::Renderer, "Renderer", "What one of them looks like")) { DrawRenderer(e); EndModule(); }
        if (BeginModule(VfxModule::Material, "Material", "How it glows, its pictures and holes")) { DrawMaterial(e); EndModule(); }
        if (BeginModule(VfxModule::Values, "Values over Life", "What changes while it lives")) { DrawValues(e); EndModule(); }
        if (BeginModule(VfxModule::Forces, counted("Forces", e.forces.size(), "###Forces").c_str(), "What moves them: gravity, wind, swirls")) { DrawForces(e); EndModule(); }
        if (BeginModule(VfxModule::SubEmitters, counted("Sub-Emitters", e.subEmitters.size(), "###Subs").c_str(), "Starts another layer where these are")) { DrawSubEmitters(e); EndModule(); }
        if (BeginModule(VfxModule::Parameters, "Script Parameters", "Names that scripts can change")) { DrawParameters(e); EndModule(); }
        ImGui::PopID();
    }
    ImGui::EndChild();
}

void VfxStudioPanel::DrawSpawn(VfxEmitterConfig& e) {
    const float s = UiScale();
    Float("Rate", e.spawnRate, 0.5f, 0.0f, 5000.0f, "%.1f per s", "Particles per second");
    Float("Start Delay", e.startDelay, 0.01f, 0.0f, 60.0f, "%.2f s");

    Label("Bursts", "Many particles at one moment");
    if (ImGui::Button("Add Burst", ImVec2(-1.0f, 0.0f))) {
        Edit("Add Burst");
        const float at = std::max(0.0f, std::round((Cursor() - e.startDelay) * 20.0f) / 20.0f);
        e.bursts.push_back({at < m_system->duration ? at : 0.0f, 16, 1, 1.0f});
    }
    ImGui::PopID();
    int remove = -1;
    for (size_t i = 0; i < e.bursts.size(); ++i) {
        VfxBurst& b = e.bursts[i];
        ImGui::PushID(static_cast<int>(i));
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        ImGui::SetNextItemWidth(-1.0f);
        if (ImGui::DragFloat("##Time", &b.time, 0.005f, 0.0f, 60.0f, "  at %.2f s", ImGuiSliderFlags_AlwaysClamp)) m_app->m_editName = "Change Burst";
        ImGui::TableNextColumn();
        const float gap = 3.0f * s, each = (ImGui::GetContentRegionAvail().x - ImGui::GetFrameHeight() - gap * 3.0f) / 3.0f;
        ImGui::SetNextItemWidth(each);
        bool changed = ImGui::DragInt("##Count", &b.count, 0.3f, 1, 10000, "%d", ImGuiSliderFlags_AlwaysClamp);
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Particles");
        ImGui::SameLine(0.0f, gap);
        ImGui::SetNextItemWidth(each);
        changed |= ImGui::DragInt("##Cycles", &b.cycles, 0.05f, 0, 1000, b.cycles > 0 ? "x %d" : "x forever", ImGuiSliderFlags_AlwaysClamp);
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("How many times. 0 = forever");
        ImGui::SameLine(0.0f, gap);
        ImGui::SetNextItemWidth(each);
        ImGui::BeginDisabled(b.cycles == 1);
        changed |= ImGui::DragFloat("##Interval", &b.interval, 0.005f, 0.01f, 60.0f, "%.2f s", ImGuiSliderFlags_AlwaysClamp);
        ImGui::EndDisabled();
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Seconds between them");
        ImGui::SameLine(0.0f, gap);
        if (IconButton("Remove", Icon::Close, "Remove")) remove = static_cast<int>(i);
        if (changed) m_app->m_editName = "Change Burst";
        ImGui::PopID();
    }
    if (remove >= 0) { Edit("Remove Burst"); e.bursts.erase(e.bursts.begin() + remove); }
    if (!More(e.spawnPerMeter > 0.0f || e.emitTime > 0.0f)) return;
    Int("Max Particles", e.maxParticles, 1, kVfxMaxLayerParticles, "Memory is reserved for this many. When full, nothing new spawns");
    Float("Per Stud Moved", e.spawnPerMeter, 0.05f, 0.0f, 100.0f, "%.2f", "Particles for each stud the effect moves");
    Float("Emit For", e.emitTime, 0.01f, 0.0f, 60.0f, e.emitTime > 0.0f ? "%.2f s" : "whole duration");
}

void VfxStudioPanel::DrawShape(VfxEmitterConfig& e) {
    Choice("Shape", e.shape, kShapes);
    const VfxSpawnShape shape = e.shape;
    if (shape != VfxSpawnShape::Point && shape != VfxSpawnShape::Box)
        Float(shape == VfxSpawnShape::MeshSurface ? "Mesh Scale" : shape == VfxSpawnShape::SkinnedBone ? "Around the Bone" : "Radius", e.shapeRadius, 0.01f, 0.0f, 500.0f, "%.2f");
    if (shape == VfxSpawnShape::Torus) Float("Tube Radius", e.shapeInnerRadius, 0.01f, 0.0f, 100.0f);
    if (shape == VfxSpawnShape::Box) Vec3("Half Size", e.shapeBoxExtents, 0.02f);
    if (shape == VfxSpawnShape::Cone) Float("Angle", e.coneAngleDeg, 0.3f, 0.0f, 90.0f, "%.0f\xC2\xB0");
    if (shape == VfxSpawnShape::Sphere || shape == VfxSpawnShape::Hemisphere || shape == VfxSpawnShape::Box) Bool("Only the Surface", e.shapeShell);
    if (shape == VfxSpawnShape::MeshSurface) MeshField("Mesh", e.shapeMeshPath, false);
    if (shape == VfxSpawnShape::SkinnedBone) {
        World& w = m_app->ActiveWorld();
        const entt::entity owner = e.origin.kind == VfxAnchorKind::Instance ? w.FindByUuid(e.origin.instance) : m_entity != entt::null ? w.Registry().get<HierarchyComponent>(m_entity).parent : entt::null;
        const auto bones = w.IsValid(owner) ? m_app->m_anim.GetBoneNames(w, owner) : std::vector<std::string>{};
        Label("Bone", "Of the MeshPart this effect is in, or of the Instance chosen in Place");
        bool picked = false;
        if (bones.empty()) picked = ImGui::InputTextWithHint("##v", "whole skeleton", &e.shapeBone);
        else if (ImGui::BeginCombo("##v", e.shapeBone.empty() ? "Whole skeleton" : e.shapeBone.c_str())) {
            if (ImGui::Selectable("Whole skeleton", e.shapeBone.empty())) { e.shapeBone.clear(); picked = true; }
            for (const std::string& bone : bones) if (ImGui::Selectable(bone.c_str(), bone == e.shapeBone)) { e.shapeBone = bone; picked = true; }
            ImGui::EndCombo();
        }
        Done(picked, "Bone");
    }
    if (shape != VfxSpawnShape::Point) Bool("Fly Outward", e.shapeNormalDir, "Away from the surface instead of along Direction");
    Choice("Path", e.path, kPaths, "Moves the place where it spawns, so trails work on an effect that stands still");
    if (e.path != VfxPath::None) {
        Float("  Radius", e.pathRadius, 0.02f, 0.0f, 200.0f);
        Float(e.path == VfxPath::Swing ? "  Angle" : "  Turn Speed", e.pathAngle, 1.0f, -3600.0f, 3600.0f, e.path == VfxPath::Swing ? "%.0f\xC2\xB0" : "%.0f\xC2\xB0 per s");
        if (e.path == VfxPath::Swing) Float("  Time", e.pathTime, 0.005f, 0.01f, 30.0f, "%.2f s");
        else if (e.path == VfxPath::Waves) Float("  Wave Height", e.pathRise, 0.02f, -100.0f, 100.0f, "%.2f");
        else Float("  Rise", e.pathRise, 0.02f, -100.0f, 100.0f, "%.2f per s");
        Vec3("  Tilt", e.pathTilt, 1.0f, "In degrees");
    }
    if (More(!(e.origin == VfxAnchor{}))) Anchor("Place", e.origin, "Where the shape is");
}

void VfxStudioPanel::DrawStart(VfxEmitterConfig& e) {
    Range("Lifetime", e.lifetimeMin, e.lifetimeMax, 0.01f, 0.01f, 60.0f, "%.2f s");
    if (e.rendererType == VfxRendererType::Beam || e.rendererType == VfxRendererType::Ribbon) return;
    Range("Size", e.sizeMin, e.sizeMax, 0.01f, 0.0f, 500.0f);
    Range("Speed", e.speedMin, e.speedMax, 0.03f, -200.0f, 200.0f);
    Vec3("Direction", e.baseDirection, 0.01f);
    Float("Spread", e.dirSpreadDeg, 0.5f, 0.0f, 180.0f, "%.0f\xC2\xB0", "180 = every direction");
    const bool flat = e.rendererType == VfxRendererType::Sprite && e.facing == VfxFacing::Camera;
    if (flat) {
        Range("Rotation", e.rotationMin.z, e.rotationMax.z, 1.0f, -360.0f, 360.0f, "%.0f\xC2\xB0");
        Range("Spin", e.angVelMin.z, e.angVelMax.z, 2.0f, -3600.0f, 3600.0f, "%.0f\xC2\xB0/s");
    } else {
        Vec3("Rotation Min", e.rotationMin, 1.0f, "In degrees");
        Vec3("Rotation Max", e.rotationMax, 1.0f, "In degrees");
        Vec3("Spin Min", e.angVelMin, 2.0f, "Degrees per second");
        Vec3("Spin Max", e.angVelMax, 2.0f, "Degrees per second");
    }
    if (!More(e.inheritVelocity != 0.0f || e.localSpace || e.alignToNormal)) return;
    Float("Inherit Velocity", e.inheritVelocity, 0.005f, -2.0f, 2.0f, "%.2f", "Part of the speed the effect itself moves with");
    Bool("Move with Effect", e.localSpace, "Living particles stay attached to the effect");
    Bool("Lie on Surface", e.alignToNormal, "Turned like the surface they spawn on");
}

void VfxStudioPanel::DrawRenderer(VfxEmitterConfig& e) {
    Choice("Type", e.rendererType, kRenderers);
    switch (e.rendererType) {
        case VfxRendererType::Sprite:
            if (e.texturePath.empty()) Choice("Look", e.proceduralShape, kVfxShapeNames, "Drawn without a texture. Main Texture in Material replaces it");
            Choice("Facing", e.facing, kFacings, "Fixed: lies flat, turned by its rotation");
            Bool("Stretch by Speed", e.velocityAligned);
            if (e.velocityAligned) Float("  Amount", e.stretchFactor, 0.005f, 0.0f, 10.0f);
            if (!More(e.flipbookCols * e.flipbookRows > 1)) break;
            Int("Flipbook Columns", e.flipbookCols, 1, 64);
            Int("Flipbook Rows", e.flipbookRows, 1, 64);
            if (e.flipbookCols * e.flipbookRows > 1) {
                Float("  Pictures per s", e.flipbookFps, 0.1f, 0.0f, 240.0f, "%.1f");
                Bool("  Blend Pictures", e.flipbookBlend);
            }
            Float("Soft Fade", e.softFadeDistance, 0.005f, 0.0f, 20.0f, "%.2f studs", "Fades where it touches Parts and Terrain. 0 = off");
            Bool("Sort by Distance", e.sortParticles);
            break;
        case VfxRendererType::Mesh:
            MeshField("Mesh", e.meshPath, true);
            Bool("Stretch by Speed", e.velocityAligned, "Points along its movement");
            if (!More(false)) break;
            Bool("Solid", e.depthWrite, "Hides what is behind it");
            Bool("Sort by Distance", e.sortParticles);
            break;
        case VfxRendererType::Ribbon:
            Float("Width", e.ribbonWidth, 0.005f, 0.0f, 100.0f, "%.2f", "Size over Life and Scale X change it along the trail");
            Float("Pointed Ends", e.ribbonTaper, 0.005f, 0.0f, 0.5f, "%.2f");
            Int("Ribbons", e.strands, 1, 16, "Side by side around the path");
            if (!More(e.ribbonUseCustomAxis)) break;
            Bool("Own Axis", e.ribbonUseCustomAxis, "Lies along an axis instead of facing the camera");
            if (e.ribbonUseCustomAxis) Vec3("  Axis", e.ribbonCustomAxis, 0.01f);
            Int("Max Points", e.ribbonMaxPoints, 4, 512);
            Float("Point Distance", e.ribbonMinSegmentDist, 0.002f, 0.005f, 10.0f, "%.3f", "A new point after this many studs");
            Float("Texture Repeat", e.ribbonUvTile, 0.01f, 0.0f, 50.0f, "%.2f per stud");
            break;
        case VfxRendererType::Ring:
            Float("Inner Radius", e.ringInnerRatio, 0.005f, 0.0f, 1.0f, "%.2f", "Part of the outer one");
            Float("Height", e.ringHeight, 0.01f, -20.0f, 20.0f, "%.2f", "Times the radius. With Inner Radius 1 a cylinder, below that a cone");
            if (e.ringHeight != 0.0f) Float("Soft Fade", e.softFadeDistance, 0.005f, 0.0f, 20.0f, "%.2f studs");
            break;
        case VfxRendererType::Beam:
            Anchor("From", e.beamStart);
            Anchor("To", e.beamEnd);
            Float("Width", e.ribbonWidth, 0.005f, 0.0f, 100.0f);
            Bool("Always On", e.beamContinuous, "Off: one bolt for each particle that spawns");
            Float("Noise", e.beamNoise, 0.01f, 0.0f, 50.0f, "%.2f studs", "How far it strays from the straight line");
            Float("Jagged", e.beamJagged, 0.005f, 0.0f, 1.0f, "%.2f", "0 = flowing energy, 1 = lightning");
            Int("Branches", e.beamBranches, 0, 16);
            if (e.beamBranches > 0) Float("  Length", e.beamBranchLength, 0.005f, 0.05f, 1.0f);
            if (!More(false)) break;
            Float("Arc", e.beamArc, 0.02f, -100.0f, 100.0f, "%.2f studs", "Lifts the middle");
            Float("Flicker", e.beamFlicker, 0.1f, 0.0f, 60.0f, "%.0f per s", "New shapes per second");
            Float("Bends", e.beamNoiseFrequency, 0.01f, 0.01f, 20.0f, "%.2f per stud");
            Int("Segments", e.beamSegments, 2, 128);
            Float("Texture Repeat", e.ribbonUvTile, 0.01f, 0.0f, 50.0f, "%.2f per stud");
            break;
    }
}

void VfxStudioPanel::DrawMaterial(VfxEmitterConfig& e) {
    if (Choice("Blend Mode", e.blendMode, kBlends) && e.blendMode == VfxBlendMode::Distortion && e.distortionStrength == 0.0f) e.distortionStrength = 0.05f;
    if (e.blendMode != VfxBlendMode::Multiply && e.blendMode != VfxBlendMode::Distortion)
        Float("Glow", e.emissiveBoost, 0.02f, 0.0f, 50.0f, "%.2fx", "Brightness of its own light. Above 1 feeds Bloom");
    Texture("Main Texture", e.texturePath, "Color and alpha");
    if (Bool("Lit Particles", e.litParticles, "Lit by the sun, sky and lamps of the scene") && e.litParticles) e.emissiveBoost = 0.0f;
    if (e.litParticles) {
        Choice("  Shading", e.litStyle, kLitStyles);
        Float("  Roughness", e.roughness, 0.004f, 0.0f, 1.0f);
        Float("  Metallic", e.metallic, 0.004f, 0.0f, 1.0f);
    }
    if (e.litParticles || (e.rendererType == VfxRendererType::Sprite && e.proceduralShape == 5)) Float("  Iridescence", e.iridescence, 0.004f, 0.0f, 1.0f, "%.2f", "Colors of a soap film");
    Bool("Dissolve", e.dissolveEnabled, "Eats holes into it, by Dissolve over Life and Erosion Threshold");
    if (e.dissolveEnabled) {
        Float("  Edge Width", e.dissolveEdgeWidth, 0.002f, 0.0f, 1.0f);
        Label("  Edge Color");
        Done(ImGui::ColorEdit3("##v", &e.dissolveEdgeColor.x, ImGuiColorEditFlags_NoInputs), "Edge Color");
    }
    Float(e.blendMode == VfxBlendMode::Distortion ? "Heat Haze" : "Distortion Amount", e.distortionStrength, 0.001f, 0.0f, 2.0f, "%.3f", "How far the picture is pushed around");
    if (e.dissolveEnabled || e.distortionStrength > 0.0f) {
        Float("  Noise Scale", e.noiseScale, 0.01f, 0.01f, 50.0f);
        Vec2("  Noise Scroll", e.noiseScroll, 0.01f, "Per second");
    }
    if (!More(!e.noiseTexPath.empty() || !e.distortionTexPath.empty() || !e.rampTexPath.empty() || !e.customFragPath.empty() || e.polarUv || e.uvTile != glm::vec2(1.0f) || e.uvScroll != glm::vec2(0.0f))) return;
    Texture("Dissolve Noise", e.noiseTexPath, "Without one, noise is calculated");
    Texture("Distortion", e.distortionTexPath, "Red and green push the other textures around");
    Texture("Color Ramp", e.rampTexPath, "Brightness from left to right, life from bottom to top");
    Bool("Polar Coordinates", e.polarUv, "Wraps the textures around the middle");
    Vec2("Tiling", e.uvTile, 0.01f);
    Vec2("Scroll", e.uvScroll, 0.01f, "Per second");
    Label("Own Shader", "A .frag file that draws this layer. Saved changes show at once");
    Done(m_app->DrawAssetPicker(e.customFragPath, AssetKind::Shader), "Own Shader");
    if (e.customFragPath.empty() && m_app->m_project.IsOpen()) {
        Label("");
        if (ImGui::Button("New Shader", ImVec2(-1.0f, 0.0f))) {
            std::error_code ec;
            const std::string stem = "assets/shaders/" + MakeSafeFileName(e.name);
            std::string path = stem + ".frag";
            for (int i = 2; std::filesystem::exists(m_app->m_project.Root() / PathFromUtf8(path), ec); ++i) path = stem + " " + std::to_string(i) + ".frag";
            const auto full = m_app->m_project.ResolvePath(path);
            if (full) std::filesystem::create_directories(full->parent_path(), ec);
            if (full && WriteFileAtomic(*full, kShaderTemplate)) {
                Edit("New Shader");
                e.customFragPath = path;
                m_app->m_collab.FilesChanged();
                m_app->OpenAsset(path);
            } else {
                Logger::Error("Could not write " + path);
            }
        }
        ImGui::PopID();
    }
}

void VfxStudioPanel::DrawColor(VfxEmitterConfig& e) {
    ImGui::EndTable(); // As wide as the panel
    if (GradientBar("Gradient", e.colorOverLife, m_colorStop, ImGui::GetContentRegionAvail().x, LayerAge())) m_app->m_editName = "Change Color over Life";
    if (GradientStopFields(e.colorOverLife, m_colorStop)) m_app->m_editName = "Change Color over Life";
    ImGui::BeginTable("End", 2, ImGuiTableFlags_SizingStretchProp);
}

void VfxStudioPanel::DrawValues(VfxEmitterConfig& e) {
    const float s = UiScale();
    const auto curve = [&](const char* label, const VfxCurve& c, CurvePick pick) {
        Label(label);
        const ImVec2 from = ImGui::GetCursorScreenPos(), room(ImGui::GetContentRegionAvail().x, ImGui::GetFrameHeight());
        if (ImGui::InvisibleButton("##v", room)) { m_curve = pick; m_curveState = {}; }
        ImDrawList* draw = ImGui::GetWindowDrawList();
        draw->AddRectFilled(from, ImVec2(from.x + room.x, from.y + room.y), ImGui::GetColorU32(ImGui::IsItemHovered() ? ImGuiCol_FrameBgHovered : ImGuiCol_FrameBg), ImGui::GetStyle().FrameRounding);
        float low = 0.0f, high = 1.0f;
        CurveRange(c, low, high);
        DrawCurve(draw, ImVec2(from.x + 4.0f * s, from.y + 3.0f * s), ImVec2(from.x + room.x - 4.0f * s, from.y + room.y - 3.0f * s), c, low, high, ImGui::GetColorU32(ImGuiCol_CheckMark), 1.5f * s);
        if (m_curve == pick) draw->AddRect(from, ImVec2(from.x + room.x, from.y + room.y), ImGui::GetColorU32(ImGuiCol_CheckMark), ImGui::GetStyle().FrameRounding);
        ImGui::PopID();
    };
    curve("Size over Life", e.sizeOverLife, {CurveKind::Size, 0});
    if (e.dissolveEnabled) curve("Dissolve over Life", e.dissolveOverLife, {CurveKind::Dissolve, 0});
    for (size_t i = 0; i < kVfxPropertyCount; ++i) {
        const VfxPropertyInfo& info = GetVfxPropertyInfo(static_cast<VfxProperty>(i));
        Value(VfxDisplayName(info.name).c_str(), e.properties.values[i], info.low, info.high, {CurveKind::Property, static_cast<int>(i)}, info.help);
    }
}

void VfxStudioPanel::DrawForces(VfxEmitterConfig& e) {
    Label("Add");
    if (ImGui::BeginCombo("##v", "Choose a force...")) {
        for (int i = 0; i <= static_cast<int>(VfxForceType::Collision); ++i)
            if (ImGui::Selectable(VfxForceName(static_cast<VfxForceType>(i)))) { Edit("Add Force"); e.AddForce(static_cast<VfxForceType>(i)); }
        ImGui::EndCombo();
    }
    ImGui::PopID();
    int remove = -1, up = -1;
    for (int i = 0; i < static_cast<int>(e.forces.size()); ++i) {
        VfxForce& f = e.forces[static_cast<size_t>(i)];
        ImGui::PushID(i);
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        const bool open = ImGui::TreeNodeEx("Force", ImGuiTreeNodeFlags_SpanAvailWidth | ImGuiTreeNodeFlags_FramePadding | ImGuiTreeNodeFlags_NoTreePushOnOpen, "%s", VfxForceName(f.type));
        ImGui::TableNextColumn();
        if (ToggleSwitch("##On", f.enabled)) m_app->m_editName = "Change Force";
        ImGui::SameLine();
        ImGui::SetCursorPosX(ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x - ImGui::GetFrameHeight() * 2.0f - 2.0f * UiScale());
        ImGui::BeginDisabled(i == 0);
        if (ImGui::ArrowButton("Up", ImGuiDir_Up)) up = i;
        ImGui::EndDisabled();
        ImGui::SameLine(0.0f, 2.0f * UiScale());
        if (IconButton("Remove", Icon::Close, "Remove")) remove = i;
        if (open) DrawForce(e, i);
        ImGui::PopID();
    }
    if (up > 0) { Edit("Reorder Forces"); std::swap(e.forces[static_cast<size_t>(up)], e.forces[static_cast<size_t>(up) - 1]); }
    if (remove >= 0) { Edit("Remove Force"); e.forces.erase(e.forces.begin() + remove); }
}

void VfxStudioPanel::DrawForce(VfxEmitterConfig& e, int index) {
    VfxForce& f = e.forces[static_cast<size_t>(index)];
    const CurvePick pick{CurveKind::Force, index};
    bool place = false;
    switch (f.type) {
        case VfxForceType::Gravity:
            Value("  Strength", f.strength, -5.0f, 5.0f, pick);
            Vec3("  Acceleration", f.vector, 0.1f);
            break;
        case VfxForceType::Wind:
            Value("  Follow Speed", f.strength, 0.0f, 20.0f, pick, "How fast particles take over the wind");
            Bool("  Scene Wind", f.syncWind, "Direction from Lighting.WindDirection");
            Vec3("  Wind Speed", f.vector, 0.05f, f.syncWind ? "Only its length counts" : nullptr);
            Float("  Gusts", f.frequency, 0.01f, 0.0f, 20.0f, "%.2f per s");
            break;
        case VfxForceType::Drag: Value("  Strength", f.strength, 0.0f, 20.0f, pick, "Part of the speed lost per second"); break;
        case VfxForceType::CurlNoise:
            Value("  Strength", f.strength, 0.0f, 50.0f, pick);
            Float("  Frequency", f.frequency, 0.005f, 0.01f, 20.0f, "%.2f", "Swirls per stud");
            Int("  Octaves", f.octaves, 1, 4, "Finer swirls on top. Each costs as much as the first");
            Float("  Scroll Speed", f.scrollSpeed, 0.01f, -20.0f, 20.0f);
            break;
        case VfxForceType::Vortex:
            Value("  Spin", f.strength, -100.0f, 100.0f, pick);
            Vec3("  Axis", f.vector, 0.01f);
            Float("  Pull In", f.pull, 0.05f, -100.0f, 100.0f);
            Float("  Lift", f.lift, 0.05f, -100.0f, 100.0f, "%.2f", "Along the axis");
            Float("  Reach", f.radius, 0.05f, 0.0f, 500.0f, f.radius > 0.0f ? "%.2f studs" : "everywhere");
            place = true;
            break;
        case VfxForceType::Attractor:
            Value("  Strength", f.strength, -100.0f, 100.0f, pick, "Negative pushes away");
            Float("  Reach", f.radius, 0.05f, 0.0f, 500.0f, f.radius > 0.0f ? "%.2f studs" : "everywhere");
            Float("  Vanish Within", f.killRadius, 0.01f, 0.0f, 100.0f, f.killRadius > 0.0f ? "%.2f studs" : "never");
            place = true;
            break;
        case VfxForceType::Orbit:
            Value("  Turn Speed", f.strength, -1440.0f, 1440.0f, pick, "Degrees per second");
            Vec3("  Axis", f.vector, 0.01f);
            Float("  Distance", f.radius, 0.02f, 0.0f, 500.0f, "%.2f studs");
            Float("  Get There", f.pull, 0.02f, 0.0f, 50.0f, "%.2f", "How fast particles come to that distance");
            place = true;
            break;
        case VfxForceType::Collision:
            Choice("  When It Hits", f.collision, kHits, "Parts, MeshParts and Terrain");
            if (f.collision == VfxCollisionMode::Bounce) Float("  Bounce", f.bounce, 0.004f, 0.0f, 1.0f);
            if (f.collision != VfxCollisionMode::Stick) Float("  Friction", f.friction, 0.004f, 0.0f, 1.0f);
            Bool("  Vanish on Hit", f.killOnHit);
            Bool("  Lie on Surface", f.alignToNormal);
            break;
    }
    if (f.type == VfxForceType::Gravity || f.type == VfxForceType::Wind || f.type == VfxForceType::Vortex || f.type == VfxForceType::Orbit)
        Bool("  Turns with Effect", f.localAxis);
    if (place) Anchor("  Place", f.anchor);
    if (f.type != VfxForceType::Collision) Text("  Strength Param", f.strengthParam, "name", "vfx:SetParam(name, number) replaces the strength");
    if (place) Text("  Place Param", f.positionParam, "name", "vfx:SetParam(name, Vector3) replaces the place");
}

void VfxStudioPanel::DrawSubEmitters(VfxEmitterConfig& e) {
    Label("Add", "Spawns particles of another layer where this one's are");
    if (ImGui::BeginCombo("##v", "Choose when...")) {
        for (int i = 1; i < static_cast<int>(std::size(kTriggers)); ++i) {
            if (!ImGui::Selectable(kTriggers[i])) continue;
            VfxSubEmitter sub;
            sub.trigger = static_cast<VfxSubEmitterTrigger>(i);
            for (const VfxEmitterConfig& other : m_system->emitters) if (&other != &e) { sub.target = other.name; break; }
            Edit("Add Sub-Emitter");
            e.subEmitters.push_back(std::move(sub));
        }
        ImGui::EndCombo();
    }
    ImGui::PopID();
    int remove = -1;
    for (int i = 0; i < static_cast<int>(e.subEmitters.size()); ++i) {
        VfxSubEmitter& sub = e.subEmitters[static_cast<size_t>(i)];
        ImGui::PushID(i);
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        const bool open = ImGui::TreeNodeEx("Sub", ImGuiTreeNodeFlags_SpanAvailWidth | ImGuiTreeNodeFlags_FramePadding | ImGuiTreeNodeFlags_NoTreePushOnOpen | ImGuiTreeNodeFlags_DefaultOpen, "%s", kTriggers[std::clamp(static_cast<int>(sub.trigger), 0, 4)]);
        ImGui::TableNextColumn();
        const bool missing = std::none_of(m_system->emitters.begin(), m_system->emitters.end(), [&](const VfxEmitterConfig& other) { return other.name == sub.target; });
        ImGui::SetNextItemWidth(-ImGui::GetFrameHeight() - 3.0f * UiScale());
        if (ImGui::BeginCombo("##Target", missing ? (sub.target.empty() ? "Choose a layer..." : (sub.target + " (missing)").c_str()) : sub.target.c_str())) {
            for (const VfxEmitterConfig& other : m_system->emitters) if (ImGui::Selectable(other.name.c_str(), other.name == sub.target)) { sub.target = other.name; m_app->m_editName = "Change Sub-Emitter"; }
            ImGui::EndCombo();
        }
        ImGui::SameLine(0.0f, 3.0f * UiScale());
        if (IconButton("Remove", Icon::Close, "Remove")) remove = i;
        if (open) {
            Choice("  When", sub.trigger, kTriggers);
            Int("  Count", sub.count, 1, 1000);
            Float("  Chance", sub.chance, 0.005f, 0.0f, 1.0f);
            if (sub.trigger == VfxSubEmitterTrigger::OnInterval) Float("  Every", sub.interval, 0.002f, 0.005f, 30.0f, "%.3f s");
            Float("  Inherit Velocity", sub.inheritVelocity, 0.005f, -2.0f, 2.0f);
        }
        ImGui::PopID();
    }
    if (remove >= 0) { Edit("Remove Sub-Emitter"); e.subEmitters.erase(e.subEmitters.begin() + remove); }
}

void VfxStudioPanel::DrawParameters(VfxEmitterConfig& e) {
    Text("Color", e.colorParamName, "name", "vfx:SetParam(name, Color3) multiplies the color");
    Text("Glow", e.emissiveParamName, "name", "vfx:SetParam(name, number) replaces Glow");
    Text("Rate", e.rateParamName, "name", "vfx:SetParam(name, number) multiplies the spawn rate");
    Text("Burst Count", e.burstScaleParamName, "name", "vfx:SetParam(name, number) multiplies the bursts");
    Text("Size", e.sizeParamName, "name", "vfx:SetParam(name, number) multiplies the size");
}

// ------------------------------------------------------------- whole effect ---

void VfxStudioPanel::DrawSystemSettings() {
    ImGui::PushFont(m_app->m_fonts.bold, 0.0f);
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted("Effect");
    ImGui::PopFont();
    if (ImGui::BeginChild("System", ImVec2(0.0f, 0.0f)) && ImGui::BeginTable("Rows", 2, ImGuiTableFlags_SizingStretchProp)) {
        ImGui::TableSetupColumn("Name", 0, 0.45f);
        ImGui::TableSetupColumn("Value", 0, 0.55f);
        VfxSystemComponent& c = *m_system;
        Bool("Looping", c.looping);
        Float("Duration", c.duration, 0.02f, 0.05f, 120.0f, "%.2f s");
        Float("Size", c.sizeScale, 0.005f, 0.05f, 20.0f, "%.2fx", "Of the whole effect, whatever its layers say");
        Float("Speed", c.speedScale, 0.005f, 0.0f, 10.0f, "%.2fx", "How fast its time runs");
        Float("Amount", c.amountScale, 0.005f, 0.0f, 20.0f, "%.2fx", "Particles, ribbons and lightning bolts");
        Float("Brightness", c.brightness, 0.005f, 0.0f, 20.0f, "%.2fx");
        Label("Tint", "All colors turn into this one, white-hot and gray parts stay as they are");
        if (Done(ImGui::ColorEdit3("##v", &c.tint.x, ImGuiColorEditFlags_NoInputs), "Tint") && c.tintStrength == 0.0f) c.tintStrength = 1.0f;
        Float("  Strength", c.tintStrength, 0.004f, 0.0f, 1.0f, c.tintStrength > 0.0f ? "%.2f" : "off");
        if (!More(c.hasTarget || c.localOffset != glm::vec3(0.0f))) { ImGui::EndTable(); ImGui::EndChild(); return; }
        Float("Prewarm", c.prewarm, 0.02f, 0.0f, 20.0f, "%.2f s", "Seconds already gone when it first appears");
        int seed = static_cast<int>(c.seed & 0x7FFFFFFFu);
        Label("Seed", "The same number gives the same effect every time. 0 = different for every Instance");
        if (Done(ImGui::DragInt("##v", &seed, 1.0f, 0, 0x7FFFFFFF, seed ? "%d" : "random", ImGuiSliderFlags_AlwaysClamp), "Seed")) c.seed = static_cast<uint32_t>(seed);
        Vec3("Offset", c.localOffset, 0.02f);
        Bool("Target", c.hasTarget, "Where beams end and attractors pull. Scripts change it with vfx:SetTarget");
        if (c.hasTarget) {
            Anchor("  Follows", c.target);
        }
        Float("Height", c.placeHeight, 0.02f, 0.0f, 50.0f, c.placeHeight > 0.0f ? "%.2f studs" : "automatic", "Above the ground when it is put into a scene");
        Float("Full Until", c.lodNear, 0.5f, 0.0f, 5000.0f, "%.0f studs", "Farther away, fewer particles spawn");
        Float("Fewest From", c.lodFar, 0.5f, 0.0f, 5000.0f, "%.0f studs");
        Float("Fewest", c.lodMinRate, 0.004f, 0.0f, 1.0f, "%.2f", "Part of the particles that still spawn at that distance");
        ImGui::EndTable();
    }
    ImGui::EndChild();
}

// ------------------------------------------------------------------ curves ---

VfxCurve* VfxStudioPanel::PickedCurve(CurvePick pick, float& low, float& high, std::string& name) {
    if (m_system->emitters.empty()) return nullptr;
    VfxEmitterConfig& e = m_system->emitters[static_cast<size_t>(m_layer)];
    switch (pick.kind) {
        case CurveKind::Size: low = 0.0f; high = 20.0f; name = "Size over Life"; return &e.sizeOverLife;
        case CurveKind::Dissolve: low = 0.0f; high = 1.0f; name = "Dissolve over Life"; return &e.dissolveOverLife;
        case CurveKind::Property: {
            const VfxPropertyInfo& info = GetVfxPropertyInfo(static_cast<VfxProperty>(std::clamp(pick.index, 0, static_cast<int>(kVfxPropertyCount) - 1)));
            VfxValue& v = e.properties[static_cast<VfxProperty>(std::clamp(pick.index, 0, static_cast<int>(kVfxPropertyCount) - 1))];
            low = info.low;
            high = info.high;
            name = VfxDisplayName(info.name);
            return v.mode == VfxValueMode::Curve ? &v.curve : nullptr;
        }
        case CurveKind::Force: {
            if (pick.index < 0 || pick.index >= static_cast<int>(e.forces.size())) return nullptr;
            VfxForce& f = e.forces[static_cast<size_t>(pick.index)];
            const bool orbit = f.type == VfxForceType::Orbit;
            low = orbit ? -1440.0f : f.type == VfxForceType::Drag || f.type == VfxForceType::Wind || f.type == VfxForceType::CurlNoise ? 0.0f : -100.0f;
            high = orbit ? 1440.0f : 100.0f;
            name = std::string(VfxForceName(f.type)) + " Strength";
            return f.strength.mode == VfxValueMode::Curve ? &f.strength.curve : nullptr;
        }
    }
    return nullptr;
}

void VfxStudioPanel::DrawCurvePanel(float height) {
    if (m_system->emitters.empty()) return;
    const float s = UiScale();
    VfxEmitterConfig& e = m_system->emitters[static_cast<size_t>(m_layer)];
    float low = 0.0f, high = 1.0f;
    std::string name;
    if (m_curve.kind == CurveKind::Force && m_curve.index >= static_cast<int>(e.forces.size())) m_curve = {};
    PickedCurve(m_curve, low, high, name);
    ImGui::PushID("Curves");
    const float top = ImGui::GetCursorPosY();
    ImGui::SetNextItemWidth(160.0f * s);
    if (ImGui::BeginCombo("##Which", name.c_str(), ImGuiComboFlags_HeightLarge)) {
        const auto item = [&](CurvePick pick) {
            float a = 0.0f, b = 0.0f;
            std::string label;
            const bool used = PickedCurve(pick, a, b, label) != nullptr;
            ImGui::PushID(static_cast<int>(pick.kind) * 1000 + pick.index);
            if (!used) ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
            if (ImGui::Selectable(label.c_str(), pick == m_curve)) { m_curve = pick; m_curveState = {}; }
            if (!used) ImGui::PopStyleColor();
            ImGui::PopID();
        };
        item({CurveKind::Size, 0});
        item({CurveKind::Dissolve, 0});
        ImGui::Separator();
        for (int i = 0; i < static_cast<int>(kVfxPropertyCount); ++i) item({CurveKind::Property, i});
        if (!e.forces.empty()) ImGui::Separator();
        for (int i = 0; i < static_cast<int>(e.forces.size()); ++i) if (e.forces[static_cast<size_t>(i)].type != VfxForceType::Collision) item({CurveKind::Force, i});
        ImGui::EndCombo();
    }
    VfxCurve* curve = PickedCurve(m_curve, low, high, name);
    ImGui::SameLine();
    if (curve) {
        if (CurveToolbar(*curve, m_curveState, low, high)) m_app->m_editName = "Change " + name;
        const float used = ImGui::GetCursorPosY() - top;
        const ImVec2 size(ImGui::GetContentRegionAvail().x, std::max(90.0f * s, height - used));
        if (CurveEditor("Editor", *curve, m_curveState, size, low, high, LayerAge())) m_app->m_editName = "Change " + name;
    } else {
        VfxValue* value = m_curve.kind == CurveKind::Property ? &e.properties[static_cast<VfxProperty>(m_curve.index)] : &e.forces[static_cast<size_t>(m_curve.index)].strength;
        if (ImGui::Button("Use a Curve")) {
            Edit("Use a Curve");
            if (value->curve.empty()) value->curve = {{0.0f, value->a, VfxKeyMode::Smooth}, {1.0f, value->a, VfxKeyMode::Smooth}};
            value->mode = VfxValueMode::Curve;
        }
        ImGui::TextDisabled(value->mode == VfxValueMode::Random ? "Random between %.2f and %.2f" : "Always %.2f", static_cast<double>(value->a), static_cast<double>(value->b));
    }
    ImGui::PopID();
}

} // namespace velvet

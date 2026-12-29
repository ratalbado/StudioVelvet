// StudioApp: sculpting and painting the Terrain. The Terrain tab of the ribbon, the brush in the
// 3D view and the generator.

#include "editor/StudioApp.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <random>

#include <imgui_internal.h>

namespace velvet {

namespace {

struct ToolInfo { TerrainTool tool; const char* name; Icon icon; const char* tip; glm::vec3 light; };
constexpr ToolInfo kTools[] = {
    {TerrainTool::Raise,   "Raise",   Icon::TerrainRaise,   "Raise the ground. Hold Shift to lower it.", {0.20f, 1.00f, 0.55f}},
    {TerrainTool::Smooth,  "Smooth",  Icon::TerrainSmooth,  "Even out bumps and edges", {0.30f, 0.75f, 1.00f}},
    {TerrainTool::Flatten, "Flatten", Icon::TerrainFlatten, "Bring everything to the height where you click", {1.00f, 0.85f, 0.25f}},
    {TerrainTool::Hills,   "Hills",   Icon::Terrain,        "Noise / Rolling Hills: soft, random hills. Hold Shift for hollows.", {0.45f, 1.00f, 0.30f}},
    {TerrainTool::Erode,   "Erode",   Icon::TerrainErode,   "Let rain carve gullies and wash the ground down", {0.35f, 0.65f, 1.00f}},
    {TerrainTool::Terrace, "Terrace", Icon::TerrainTerrace, "Cut slopes into steps", {1.00f, 0.60f, 0.25f}},
};
struct LayerInfo { const char* tip; ImVec4 color; glm::vec3 light; };
constexpr LayerInfo kLayers[] = {
    {"Paint grass", {0.45f, 0.72f, 0.28f, 1.0f}, {0.40f, 1.00f, 0.25f}},
    {"Paint sand. Hold Shift to put grass back.", {0.90f, 0.78f, 0.52f, 1.0f}, {1.00f, 0.80f, 0.40f}},
    {"Paint rock. Hold Shift to put grass back.\nSteep cliffs turn to rock on their own.", {0.62f, 0.60f, 0.58f, 1.0f}, {0.75f, 0.70f, 0.65f}},
    {"Paint snow. Hold Shift to put grass back.", {0.88f, 0.94f, 1.00f, 1.0f}, {0.80f, 0.95f, 1.00f}},
};
constexpr const char* kPresetLabels[] = {"Rolling Hills", "Mountains", "Canyon", "Island", "Dunes", "Meadow"};
static_assert(std::size(kPresetLabels) == kTerrainPresetCount);
constexpr const char* kFalloffs[] = {"Smooth", "Sharp", "Flat"};

const ToolInfo* InfoOf(TerrainTool tool) {
    for (const ToolInfo& t : kTools) if (t.tool == tool) return &t;
    return nullptr;
}

} // namespace

// -----------------------------------------------------------------------------
// The brush
// -----------------------------------------------------------------------------

void StudioApp::SetTerrainTool(TerrainTool tool, TerrainLayer layer) {
    EndStroke(true);
    m_brush.tool = tool;
    m_brush.layer = layer;
    m_brushAt.reset();
}

void StudioApp::ResizeBrush(float factor) {
    m_brush.radius = std::clamp(m_brush.radius * factor, TerrainBrush::kMinRadius, TerrainBrush::kMaxRadius);
    char text[48];
    std::snprintf(text, sizeof(text), "Brush radius %.1f", m_brush.radius);
    ShowPill(text);
}

void StudioApp::EndStroke(bool keep) {
    if (!m_stroke.IsActive()) return;
    m_stroke.End();
    if (keep) m_undo.Commit(m_editWorld, m_selection.Uuids());
    else m_undo.Cancel(m_editWorld);
    if (ImGui::IsMouseDown(ImGuiMouseButton_Left)) m_drag.kind = DragKind::Cancelled; // Nothing new until the button is up
}

// Before the picture is drawn, so the ring is where the mouse is now
void StudioApp::AimBrush(const ViewRect& rect) {
    m_brushAt.reset();
    if (!IsBrushing() || m_isFlying || m_panning || (!m_viewportHovered && !m_stroke.IsActive())) return;
    const Ray ray = RayAt(rect, ImGui::GetIO().MousePos);
    if (const TerrainSurface surface = GetTerrainSurface(m_editWorld)) {
        if (const auto hit = surface.Raycast(ray.origin, ray.direction, 4000.0f)) m_brushAt = glm::vec2(hit->position.x, hit->position.z);
    }
}

void StudioApp::DrawBrushRing(const glm::mat4& viewProj) {
    if (!m_brushAt) return;
    const ToolInfo* tool = InfoOf(m_brush.tool);
    glm::vec3 light = tool ? tool->light : kLayers[static_cast<int>(m_brush.layer)].light;
    if (ImGui::GetIO().KeyShift && m_brush.tool == TerrainTool::Raise) light = {1.0f, 0.35f, 0.20f};
    const float half = m_brush.falloff == BrushFalloff::Smooth ? 0.541f : m_brush.falloff == BrushFalloff::Sharp ? 0.293f : 0.0f; // Of the radius
    m_ring.Draw(viewProj, m_camera.position, GetTerrainSurface(m_editWorld), *m_brushAt, m_brush.radius, m_brush.radius * half, light * (m_stroke.IsActive() ? 1.5f : 1.0f));
}

void StudioApp::UpdateBrush(float dt) {
    World& w = m_editWorld;
    const entt::entity e = FindTerrain(w);
    if (e == entt::null) { SetTerrainTool(TerrainTool::None); return; } // Deleted, also by a teammate
    auto& terrain = w.Registry().get<TerrainComponent>(e);
    const glm::vec3 position(w.GetWorldMatrix(e)[3]);

    if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
        if (m_stroke.IsActive()) EndStroke(false);
        else if (m_viewportHovered) SetTerrainTool(TerrainTool::None);
        return;
    }
    if (!m_stroke.IsActive()) {
        if (!m_brushAt || m_drag.kind != DragKind::None || !ImGui::IsMouseClicked(ImGuiMouseButton_Left)) return;
        if (const CollabUser* user = LockedByTeammate(e)) { ShowPill(user->name + " is editing that"); return; }
        EndPropertyEdit();
        const ToolInfo* tool = InfoOf(m_brush.tool);
        m_undo.Begin(tool ? std::string(tool->name) + " terrain" : std::string("Paint ") + kTerrainLayerNames[static_cast<int>(m_brush.layer)], m_selection.Uuids());
        m_undo.Track(w, w.GetUuid(e));
        if (!m_selection.Contains(w.GetUuid(e))) Select(e); // Reserves it in Team Create
        m_stroke.Begin(terrain, position, m_brush, *m_brushAt);
    }
    if (m_brushAt) m_stroke.Apply(terrain, position, m_brush, *m_brushAt, ImGui::GetIO().KeyShift, dt);
    if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) EndStroke(true);
}

// -----------------------------------------------------------------------------
// The generator
// -----------------------------------------------------------------------------

void StudioApp::GenerateLandscape(std::optional<TerrainPreset> preset) {
    if (m_isPlaying) return;
    World& w = m_editWorld;
    EndStroke(true);
    if (const entt::entity old = FindTerrain(w); old != entt::null) {
        if (const CollabUser* user = LockedByTeammate(old)) { ShowPill(user->name + " is editing that"); return; }
    }
    std::string pill = preset ? GetTerrainPresetInfo(*preset).name : "Flat terrain";
    RecordEdit("Generate terrain", [&] {
        auto& reg = w.Registry();
        entt::entity e = FindTerrain(w);
        if (e == entt::null) {
            e = w.CreateInstance(ClassType::Terrain, "Terrain", w.GetWorkspace());
            m_undo.TrackCreated(w.GetUuid(e));
        } else {
            m_undo.Track(w, w.GetUuid(e));
        }
        auto& terrain = reg.get<TerrainComponent>(e);
        const float baseY = w.GetWorldMatrix(e)[3].y;
        terrain.worldSize = m_newTerrainSize;
        if (preset) {
            m_recipe.preset = *preset;
            GenerateTerrain(terrain, m_recipe, baseY);
        } else {
            terrain.grid = std::make_shared<TerrainGrid>(m_recipe.resolution, static_cast<uint16_t>(std::clamp((-0.5f - baseY) / terrain.maxHeight, 0.0f, 1.0f) * 65535.0f));
            terrain.waterEnabled = false;
        }
        // Whatever stands on a baseplate should keep standing: hills rise around it
        for (const entt::entity part : w.GetChildren(w.GetWorkspace())) {
            const auto* p = reg.try_get<PartComponent>(part);
            if (!preset || !p || !p->locked || reg.get<InstanceComponent>(part).name != "Baseplate") continue;
            const glm::mat4 m = w.GetWorldMatrix(part);
            const glm::vec3 half = reg.get<TransformComponent>(part).size * 0.5f;
            if (m[1].y < 0.999f || std::max(half.x, half.z) > m_newTerrainSize * 0.3f) continue;
            const glm::vec2 reach(std::abs(m[0].x) * half.x + std::abs(m[2].x) * half.z, std::abs(m[0].z) * half.x + std::abs(m[2].z) * half.z), middle(m[3].x, m[3].z);
            MakeClearing(terrain, glm::vec3(w.GetWorldMatrix(e)[3]), middle - reach, middle + reach, m[3].y + half.y);
        }
        // Fog made for a small baseplate would hide all of it
        const entt::entity lighting = w.GetLighting();
        auto& l = reg.get<LightingComponent>(lighting);
        if (LightingComponent fitted = l; preset && !LockedByTeammate(lighting) && FitFogToTerrain(w, fitted)) {
            m_undo.Track(w, w.GetUuid(lighting));
            l = fitted;
            pill += ", fog moved back";
        }
        Select(e);
    });
    ShowPill(pill);
}

// -----------------------------------------------------------------------------
// Ribbon and Properties
// -----------------------------------------------------------------------------

void StudioApp::DrawGrassButton() {
    World& w = m_editWorld;
    auto& l = w.Registry().get<LightingComponent>(w.GetLighting());
    const bool canEdit = !m_isPlaying && !LockedByTeammate(w.GetLighting());
    if (!RibbonButton("3D Grass", Icon::Grass, "Real blades on everything made of Grass, on or off.\nThe height is in the Lighting Studio.", l.grassEnabled, 0, canEdit)) return;
    RecordEdit(l.grassEnabled ? "Turn off 3D grass" : "Turn on 3D grass", [&] {
        m_undo.Track(w, w.GetUuid(w.GetLighting()));
        l.grassEnabled = !l.grassEnabled;
        if (l.grassEnabled && l.grassHeight <= 0.01f) l.grassHeight = LightingConfig{}.grassHeight; // 0 was the way to turn it off in 1.0.0
    });
}

void StudioApp::DrawTerrainTab() {
    World& w = m_editWorld;
    const float s = UiScale();
    const entt::entity e = FindTerrain(w);
    const bool exists = e != entt::null, canEdit = exists && !m_isPlaying && !LockedByTeammate(e);
    ImGui::BeginDisabled(m_isPlaying);

    BeginCard();
    for (int i = 0; i < kTerrainPresetCount; ++i) {
        const auto& info = GetTerrainPresetInfo(static_cast<TerrainPreset>(i));
        const std::string tip = std::string(info.name) + "\n" + info.tip + (exists ? "\nReplaces the terrain. Undo brings it back." : "");
        if (RibbonButton(kPresetLabels[i], i == 3 ? Icon::Water : Icon::Terrain, tip.c_str(), false, 0, !m_isPlaying && (!exists || canEdit))) GenerateLandscape(static_cast<TerrainPreset>(i));
        ImGui::SameLine();
    }
    if (RibbonButton("Options", Icon::Settings, "Seed, height, size and detail of what the other buttons make", false, 0, !m_isPlaying)) ImGui::OpenPopup("GenerateOptions");
    if (ImGui::BeginPopup("GenerateOptions")) {
        const float width = 190.0f * s;
        int seed = static_cast<int>(m_recipe.seed);
        ImGui::SetNextItemWidth(width);
        if (ImGui::InputInt("Seed", &seed)) m_recipe.seed = static_cast<uint32_t>(std::max(seed, 0));
        ImGui::SameLine();
        if (IconButton("Shuffle", Icon::Refresh, "Another one")) m_recipe.seed = std::random_device{}() % 1000000u;
        ImGui::SetNextItemWidth(width);
        ImGui::SliderFloat("Height", &m_recipe.height, 0.25f, 2.0f, "%.2f x", ImGuiSliderFlags_AlwaysClamp);
        ImGui::SetNextItemWidth(width);
        ImGui::DragFloat("World size", &m_newTerrainSize, 4.0f, kMinTerrainSize, kMaxTerrainSize, "%.0f", ImGuiSliderFlags_AlwaysClamp);
        ImGui::SetNextItemWidth(width);
        const bool fine = m_recipe.resolution > 257;
        if (ImGui::BeginCombo("Detail", fine ? "513 x 513" : "257 x 257")) {
            if (ImGui::Selectable("257 x 257", !fine)) m_recipe.resolution = 257;
            if (ImGui::Selectable("513 x 513", fine)) m_recipe.resolution = 513;
            ImGui::EndCombo();
        }
        ImGui::Separator();
        if (ImGui::Button("Flat terrain", ImVec2(width, 0.0f)) && (!exists || canEdit)) { GenerateLandscape(std::nullopt); ImGui::CloseCurrentPopup(); }
        ImGui::EndPopup();
    }
    EndCard("Generate");

    const char* first = "Generate a terrain first";
    BeginCard();
    for (const ToolInfo& t : kTools) {
        const bool active = IsBrushing() && m_brush.tool == t.tool;
        if (RibbonButton(t.name, t.icon, canEdit ? t.tip : first, active, 0, canEdit)) SetTerrainTool(active ? TerrainTool::None : t.tool, m_brush.layer);
        ImGui::SameLine();
    }
    EndCard("Sculpt");

    BeginCard();
    for (int i = 0; i < static_cast<int>(std::size(kLayers)); ++i) {
        const bool active = IsBrushing() && m_brush.tool == TerrainTool::Paint && m_brush.layer == static_cast<TerrainLayer>(i);
        if (RibbonButton(kTerrainLayerNames[i], Icon::Paint, canEdit ? kLayers[i].tip : first, active, ImGui::GetColorU32(IconColorOnTheme(kLayers[i].color)), canEdit))
            SetTerrainTool(active ? TerrainTool::None : TerrainTool::Paint, static_cast<TerrainLayer>(i));
        ImGui::SameLine();
    }
    DrawGrassButton();
    EndCard("Paint");

    const ImGuiStyle style = ImGui::GetStyle(); // As it is now
    const float line = 27.0f * s, field = 104.0f * s;
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(8.0f * s, (line - ImGui::GetFontSize()) * 0.5f));
    BeginCard();
    ImGui::BeginGroup();
    ImGui::SetNextItemWidth(field);
    ImGui::SliderFloat("##Radius", &m_brush.radius, TerrainBrush::kMinRadius, TerrainBrush::kMaxRadius, "Radius %.1f", ImGuiSliderFlags_Logarithmic | ImGuiSliderFlags_AlwaysClamp);
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip)) ImGui::SetTooltip("Also %s and %s", m_keys.Text(Action::BrushSmaller).c_str(), m_keys.Text(Action::BrushLarger).c_str());
    float percent = m_brush.strength * 100.0f;
    ImGui::SetNextItemWidth(field);
    if (ImGui::SliderFloat("##Strength", &percent, 1.0f, 100.0f, "Strength %.0f%%", ImGuiSliderFlags_AlwaysClamp)) m_brush.strength = percent / 100.0f;
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip)) ImGui::SetTooltip("How fast the brush works");
    ImGui::EndGroup();
    ImGui::SameLine();
    ImGui::BeginGroup();
    ImGui::SetNextItemWidth(field);
    if (ImGui::BeginCombo("##Falloff", kFalloffs[static_cast<int>(m_brush.falloff)])) {
        for (int i = 0; i < 3; ++i) if (ImGui::Selectable(kFalloffs[i], static_cast<int>(m_brush.falloff) == i)) m_brush.falloff = static_cast<BrushFalloff>(i);
        ImGui::EndCombo();
    }
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip)) ImGui::SetTooltip("Falloff: how the brush gets weaker towards its edge");
    ImGui::BeginDisabled(m_brush.tool != TerrainTool::Terrace);
    ImGui::SetNextItemWidth(field);
    ImGui::SliderFloat("##Terrace", &m_brush.terraceHeight, 1.0f, 30.0f, "Step %.1f", ImGuiSliderFlags_AlwaysClamp);
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip | ImGuiHoveredFlags_AllowWhenDisabled)) ImGui::SetTooltip("Height of a step of the Terrace tool");
    ImGui::EndDisabled();
    ImGui::EndGroup();
    EndCard("Brush");

    BeginCard();
    ImGui::BeginDisabled(!canEdit);
    ImGui::BeginGroup();
    TerrainComponent none;
    auto& terrain = exists ? w.Registry().get<TerrainComponent>(e) : none;
    const float bottom = exists ? w.GetWorldMatrix(e)[3].y : 0.0f;
    const float top = ImGui::GetCursorPosY();
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, style.FramePadding);
    bool enabled = terrain.waterEnabled;
    if (ToggleSwitch("Water", enabled)) RecordEdit("Change WaterEnabled", [&] { m_undo.Track(w, w.GetUuid(e)); terrain.waterEnabled = enabled; });
    ImGui::PopStyleVar();
    ImGui::SetCursorPosY(top + line + 2.0f * s);
    ImGui::BeginDisabled(!terrain.waterEnabled);
    float level = terrain.waterLevel;
    ImGui::SetNextItemWidth(field * 1.25f);
    const bool changed = ImGui::SliderFloat("##WaterLevel", &level, bottom, bottom + terrain.maxHeight, "WaterLevel %.1f", ImGuiSliderFlags_AlwaysClamp);
    if (ImGui::IsItemActivated()) { // One undo step for the whole drag
        EndPropertyEdit();
        m_undo.Begin("Change WaterLevel", m_selection.Uuids());
        m_undo.Track(w, w.GetUuid(e));
        m_draggingWater = true;
        if (!m_selection.Contains(w.GetUuid(e))) Select(e);
    }
    if (changed) terrain.waterLevel = level;
    ImGui::EndDisabled();
    ImGui::EndGroup();
    ImGui::EndDisabled();
    EndCard("Water");
    ImGui::PopStyleVar();
    ImGui::EndDisabled();
}

// Also when the slider went away in the middle, e.g. because a teammate deleted the Terrain
void StudioApp::EndWaterDrag(bool now) {
    if (!m_draggingWater || (!now && ImGui::IsAnyItemActive())) return;
    m_draggingWater = false;
    m_undo.Commit(m_editWorld, m_selection.Uuids());
}

} // namespace velvet

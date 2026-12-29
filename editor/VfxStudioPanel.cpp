// The "VFX Studio" window: what it shows, the preview, and the toolbar, layers and timeline of the
// advanced mode. The simple mode is in VfxStudioSimple.cpp, the settings of a layer are in
// VfxStudioInspector.cpp.

#include "editor/VfxStudioPanel.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>

#include <glm/gtc/matrix_transform.hpp>

#include <imgui_internal.h>
#include <imgui_stdlib.h>

#include "editor/GameExporter.hpp"
#include "editor/StudioApp.hpp"
#include "editor/UserFiles.hpp"
#include "engine/core/Json.hpp"
#include "engine/core/Log.hpp"
#include "engine/core/Paths.hpp"
#include "engine/render/ShaderLib.hpp"
#include "engine/vfx/VfxSerializer.hpp"

namespace velvet {

namespace {

constexpr const char* kLayerPayload = "VELVET_VFX_LAYER";
constexpr const char* kChoiceFile = "vfx_studio.json"; // In the settings folder
constexpr const char* kSceneView = "3D Viewport";     // The window beside this one
constexpr uint64_t kAnySelection = ~uint64_t{0};      // Whatever is selected stays, but is not opened

ImU32 Blend(ImU32 color, float alpha) { return (color & 0x00FFFFFF) | (static_cast<ImU32>(static_cast<float>(color >> 24) * alpha) << 24); }

void DrawLayerIcon(ImDrawList* draw, const VfxEmitterConfig& e, ImVec2 at, float size, ImU32 color) {
    const float r = size * 0.42f, w = std::max(1.3f, size * 0.09f);
    switch (e.rendererType) {
        case VfxRendererType::Sprite:
            if (e.velocityAligned) {
                for (int i = -1; i <= 1; ++i) draw->AddLine(ImVec2(at.x - r + static_cast<float>(i) * r * 0.5f, at.y + r * 0.7f), ImVec2(at.x + r * 0.5f + static_cast<float>(i) * r * 0.5f, at.y - r * 0.7f), color, w);
            } else {
                draw->AddCircleFilled(at, r * 0.45f, color);
                for (int i = 0; i < 4; ++i) {
                    const float a = static_cast<float>(i) * 1.5708f;
                    draw->AddLine(ImVec2(at.x + std::cos(a) * r * 0.65f, at.y + std::sin(a) * r * 0.65f), ImVec2(at.x + std::cos(a) * r * 1.15f, at.y + std::sin(a) * r * 1.15f), color, w);
                }
            }
            break;
        case VfxRendererType::Mesh: DrawIcon(draw, Icon::Part, at, size, color); break;
        case VfxRendererType::Ribbon:
            draw->AddBezierCubic(ImVec2(at.x - r, at.y + r * 0.7f), ImVec2(at.x - r * 0.1f, at.y + r * 1.4f), ImVec2(at.x + r * 0.1f, at.y - r * 1.4f), ImVec2(at.x + r, at.y - r * 0.7f), color, w * 1.6f);
            break;
        case VfxRendererType::Ring:
            draw->AddEllipse(at, ImVec2(r * 1.1f, r * 0.55f), color, 0.0f, 0, w);
            draw->AddEllipse(at, ImVec2(r * 0.5f, r * 0.22f), color, 0.0f, 0, w * 0.8f);
            break;
        case VfxRendererType::Beam: {
            const ImVec2 zigzag[] = {{at.x - r, at.y + r * 0.6f}, {at.x - r * 0.2f, at.y - r * 0.3f}, {at.x + r * 0.15f, at.y + r * 0.35f}, {at.x + r, at.y - r * 0.6f}};
            draw->AddPolyline(zigzag, 4, color, 0, w * 1.2f);
            break;
        }
    }
}

// A small square letter button, like on a mixing desk
bool LetterButton(const char* letter, bool on, ImVec4 color, const char* tooltip) {
    const float size = ImGui::GetFrameHeight() * 0.78f;
    ImGui::SetCursorPosY(ImGui::GetCursorPosY() + (ImGui::GetFrameHeight() - size) * 0.5f);
    const ImVec2 at = ImGui::GetCursorScreenPos();
    const bool pressed = ImGui::InvisibleButton(letter, ImVec2(size, size));
    const bool over = ImGui::IsItemHovered();
    ImDrawList* draw = ImGui::GetWindowDrawList();
    const ImVec4 base = ImGui::GetStyleColorVec4(ImGuiCol_Text);
    draw->AddRectFilled(at, ImVec2(at.x + size, at.y + size), ImGui::GetColorU32(on ? color : WithAlpha(base, over ? 0.16f : 0.06f)), 3.0f * UiScale());
    const ImVec2 extent = ImGui::CalcTextSize(letter);
    draw->AddText(ImVec2(at.x + (size - extent.x) * 0.5f, at.y + (size - extent.y) * 0.5f), on ? IM_COL32(20, 20, 24, 255) : ImGui::GetColorU32(WithAlpha(base, over ? 1.0f : 0.55f)), letter);
    if (over) ImGui::SetTooltip("%s", tooltip);
    return pressed;
}

bool SpawnsItself(const VfxEmitterConfig& e) { return KeepsSpawning(e) || !e.bursts.empty(); }

// Layers to start from
enum class LayerKind { Glow, Sparks, Smoke, Flipbook, Mesh, Ribbon, Ring, Beam, HeatHaze, Count };
constexpr const char* kLayerKinds[] = {"Glow Particles", "Stretched Sparks", "Smoke", "Flipbook", "3D Mesh Particles", "Ribbon Trail", "Shockwave Ring", "Beam / Lightning", "Heat Haze"};
static_assert(std::size(kLayerKinds) == static_cast<size_t>(LayerKind::Count));

VfxEmitterConfig MakeLayer(LayerKind kind) {
    VfxEmitterConfig e;
    e.name = kLayerKinds[static_cast<int>(kind)];
    e.dissolveEnabled = false;
    switch (kind) {
        case LayerKind::Glow: e.shape = VfxSpawnShape::Sphere; break;
        case LayerKind::Sparks:
            e.velocityAligned = true;
            e.proceduralShape = 1;
            e.speedMin = 5.0f; e.speedMax = 9.0f;
            e.sizeMin = 0.1f; e.sizeMax = 0.2f;
            e.emissiveBoost = 5.0f;
            e.colorOverLife = {{0.0f, {1.0f, 0.9f, 0.6f, 1.0f}}, {1.0f, {1.0f, 0.3f, 0.05f, 0.0f}}};
            e.AddForce(VfxForceType::Gravity);
            e.AddForce(VfxForceType::Collision);
            break;
        case LayerKind::Smoke:
            e.blendMode = VfxBlendMode::Alpha;
            e.proceduralShape = 3;
            e.litParticles = true;
            e.roughness = 0.95f;
            e.emissiveBoost = 0.0f;
            e.spawnRate = 12.0f;
            e.lifetimeMin = 1.6f; e.lifetimeMax = 2.6f;
            e.sizeMin = 1.0f; e.sizeMax = 1.7f;
            e.speedMin = 0.8f; e.speedMax = 1.5f;
            e.rotationMax.z = 360.0f;
            e.sizeOverLife = {{0.0f, 0.4f, VfxKeyMode::Smooth}, {1.0f, 1.4f, VfxKeyMode::Smooth}};
            e.colorOverLife = {{0.0f, {0.7f, 0.7f, 0.74f, 0.0f}}, {0.15f, {0.7f, 0.7f, 0.74f, 0.6f}}, {1.0f, {0.8f, 0.8f, 0.85f, 0.0f}}};
            break;
        case LayerKind::Flipbook:
            e.flipbookRows = e.flipbookCols = 4;
            e.flipbookFps = 16.0f;
            e.flipbookBlend = true;
            e.spawnRate = 6.0f;
            e.sizeMin = 1.0f; e.sizeMax = 1.5f;
            break;
        case LayerKind::Mesh:
            e.rendererType = VfxRendererType::Mesh;
            e.blendMode = VfxBlendMode::Alpha;
            e.meshPath = "__shard__";
            e.litParticles = e.depthWrite = true;
            e.emissiveBoost = 0.0f;
            e.sizeMin = 0.2f; e.sizeMax = 0.4f;
            e.speedMin = 3.0f; e.speedMax = 6.0f;
            e.lifetimeMin = 1.0f; e.lifetimeMax = 1.8f;
            e.rotationMax = glm::vec3(360.0f);
            e.angVelMin = glm::vec3(-360.0f); e.angVelMax = glm::vec3(360.0f);
            e.sizeOverLife = {{0.0f, 1.0f}, {0.8f, 1.0f}, {1.0f, 0.0f}};
            e.colorOverLife = {{0.0f, {0.75f, 0.78f, 0.85f, 1.0f}}, {1.0f, {0.75f, 0.78f, 0.85f, 1.0f}}};
            e.AddForce(VfxForceType::Gravity);
            e.AddForce(VfxForceType::Collision);
            break;
        case LayerKind::Ribbon:
            e.rendererType = VfxRendererType::Ribbon;
            e.path = VfxPath::Spiral;
            e.pathRadius = 1.5f;
            e.pathAngle = 300.0f;
            e.spawnRate = 0.0f;
            e.ribbonTaper = 0.4f;
            e.sizeOverLife = {{0.0f, 1.0f}, {1.0f, 0.0f}};
            break;
        case LayerKind::Ring:
            e.rendererType = VfxRendererType::Ring;
            e.spawnRate = 0.0f;
            e.bursts = {{0.0f, 1, 0, 1.0f}};
            e.maxParticles = 8;
            e.lifetimeMin = e.lifetimeMax = 0.8f;
            e.speedMin = e.speedMax = 0.0f;
            e.sizeMin = e.sizeMax = 3.0f;
            e.dissolveEnabled = true;
            e.sizeOverLife = MakeVfxCurve(VfxCurvePreset::EaseOut, 0.1f, 1.0f);
            break;
        case LayerKind::Beam:
            e.rendererType = VfxRendererType::Beam;
            e.spawnRate = 0.0f;
            e.ribbonWidth = 0.25f;
            e.beamStart.offset = {-3.0f, 0.0f, 0.0f};
            e.beamEnd.offset = {3.0f, 0.0f, 0.0f};
            e.beamBranches = 3;
            e.emissiveBoost = 5.0f;
            e.sizeOverLife = {{0.0f, 1.0f}, {1.0f, 1.0f}};
            e.colorOverLife = {{0.0f, {0.45f, 0.75f, 1.0f, 1.0f}}, {1.0f, {0.45f, 0.75f, 1.0f, 1.0f}}};
            break;
        case LayerKind::HeatHaze:
            e.blendMode = VfxBlendMode::Distortion;
            e.distortionStrength = 0.06f;
            e.spawnRate = 8.0f;
            e.sizeMin = 1.5f; e.sizeMax = 2.4f;
            e.lifetimeMin = 1.0f; e.lifetimeMax = 1.6f;
            e.colorOverLife = {{0.0f, {1, 1, 1, 0}}, {0.3f, {1, 1, 1, 1}}, {1.0f, {1, 1, 1, 0}}};
            break;
        case LayerKind::Count: break;
    }
    return e;
}

} // namespace

// ------------------------------------------------------------------ window ---

void VfxStudioPanel::Open(uint64_t uuid) {
    m_open = m_focus = true;
    m_selected = uuid ? kAnySelection : 0; // 0: a selected VfxSystem counts as chosen just now
    if (uuid) ShowEffect(uuid);
}

void VfxStudioPanel::BeforeEdit(StudioApp& app) {
    World& w = app.ActiveWorld();
    const entt::entity e = m_open && m_hovered && !m_overModes && m_uuid ? w.FindByUuid(m_uuid) : entt::null;
    if (e != entt::null && app.Selected() != e) app.Select(e); // Teammates see who works on it, and undo knows what to keep
}

bool VfxStudioPanel::TakeShortcut(Action action) {
    if (!m_open || !m_focused) return false;
    const bool draft = m_hasDraft && !m_uuid && (m_advanced || m_view == View::Effect);
    if (draft && (action == Action::Undo || action == Action::Redo)) {
        if (action == Action::Undo ? m_draftPast.empty() : m_draftFuture.empty()) return false;
    } else if (!m_advanced || (!m_uuid && !draft) ||
               (action != Action::Cut && action != Action::Copy && action != Action::Paste && action != Action::Duplicate && action != Action::Delete && action != Action::Rename)) {
        return false;
    }
    m_shortcut = action;
    return true;
}

void VfxStudioPanel::RunShortcut() {
    const Action action = std::exchange(m_shortcut, Action::Count);
    if (action == Action::Count) return;
    if (action == Action::Undo || action == Action::Redo) { DraftHistory(action == Action::Undo); return; }
    if (!IsDraft() && m_app->Selected() != m_entity) m_app->Select(m_entity);
    if (action == Action::Paste) { PasteLayer(); return; }
    if (m_system->emitters.empty()) return;
    float low = 0.0f, high = 1.0f;
    std::string name;
    VfxCurve* curve = PickedCurve(m_curve, low, high, name);
    switch (action) {
        case Action::Copy: CopyLayer(); break;
        case Action::Cut: CopyLayer(); DeleteLayer(m_layer); break;
        case Action::Duplicate: AddLayer(m_system->emitters[static_cast<size_t>(m_layer)], "Duplicate Layer"); break;
        case Action::Rename: m_renaming = m_layer; m_renameFocus = true; m_renameText = m_system->emitters[static_cast<size_t>(m_layer)].name; break;
        case Action::Delete:
            if (curve && m_curveState.selected >= 0 && m_curveState.selected < static_cast<int>(curve->size())) {
                if (curve->size() < 2) break;
                Edit("Delete Key");
                curve->erase(curve->begin() + m_curveState.selected);
                m_curveState.selected = -1;
            } else {
                DeleteLayer(m_layer);
            }
            break;
        default: break;
    }
}

void VfxStudioPanel::CopyLayer() {
    const VfxEmitterConfig& e = m_system->emitters[static_cast<size_t>(m_layer)];
    ImGui::SetClipboardText(SerializeVfxEmitterToJson(e).c_str());
    m_app->ShowPill("Copied " + e.name);
}

void VfxStudioPanel::PasteLayer() {
    const char* text = ImGui::GetClipboardText();
    VfxSystemComponent holder;
    if (text && DeserializeVfxSystemFromJson(text, holder) && !holder.emitters.empty()) {
        for (VfxEmitterConfig& e : holder.emitters) AddLayer(std::move(e), "Paste Layer");
    } else {
        m_app->ShowPill("No VFX layer was copied");
    }
}

void VfxStudioPanel::Shutdown(StudioApp& app) {
    m_gallery.Shutdown(app.m_vfx);
    app.m_vfx.ClearWorldRuntime(&m_world);
    m_target.Destroy();
    m_stage.Destroy();
}

void VfxStudioPanel::Edit(const char* name) {
    if (!IsDraft()) m_app->BeginPropertyEdit(); // Nothing if the click already started it
    m_app->m_editName = name;
}

bool IsOwnEffect(const std::string& path) { return path.ends_with(".vfx.json") && !FindVfxBuiltinPreset(path); }

void KeepPlace(const VfxSystemComponent& from, VfxSystemComponent& to) {
    to.attachBone = from.attachBone;
    to.hasTarget = from.hasTarget;
    to.target = from.target;
}

void VfxStudioPanel::ResetEffect() {
    if (!IsDraft()) m_app->m_vfx.Reset(m_app->ActiveWorld(), m_entity);
    m_shown = m_simulated = {};
    m_needsFrame = true;
    Restart();
}

void VfxStudioPanel::ShowEffect(uint64_t uuid) {
    m_uuid = uuid;
    m_view = View::Effect;
    m_swap = 0;
    if (uuid != m_draftPlaced) m_hasDraft = false;
}

void VfxStudioPanel::ShowGallery() {
    // So that a click on it, in the Explorer for example, opens it again
    if (m_uuid && m_app->Selected() != entt::null && m_app->ActiveWorld().GetUuid(m_app->Selected()) == m_uuid) m_app->m_selection.Clear();
    m_uuid = m_swap = m_added = 0;
    m_hasDraft = false;
    m_view = View::Gallery;
}

void VfxStudioPanel::OpenDraft(const VfxSystemComponent& effect, const std::string& name) {
    World& w = m_app->ActiveWorld();
    const entt::entity selected = m_app->Selected();
    if (w.IsValid(selected) && w.Registry().all_of<VfxSystemComponent>(selected)) m_app->m_selection.Clear();
    m_draft = m_draftNow = effect;
    m_draftName = name;
    m_draftPast.clear();
    m_draftFuture.clear();
    m_hasDraft = true;
    m_uuid = m_swap = m_draftPlaced = 0;
    m_view = View::Effect;
    m_preview = entt::null;
}

void VfxStudioPanel::DraftHistory(bool undo) {
    auto& from = undo ? m_draftPast : m_draftFuture;
    if (from.empty() || !IsDraft()) return;
    (undo ? m_draftFuture : m_draftPast).push_back(m_draft);
    m_draft = m_draftNow = std::move(from.back());
    from.pop_back();
    m_app->ShowPill(undo ? "Undone" : "Done again");
}

// Which effect is shown: the one that was selected last, or a draft from the gallery
void VfxStudioPanel::FindEffect() {
    StudioApp& app = *m_app;
    World& w = app.ActiveWorld();
    const auto isVfx = [&](entt::entity e) { return w.IsValid(e) && w.Registry().all_of<VfxSystemComponent>(e); };
    const uint64_t before = m_uuid;
    if (const std::string project = app.m_project.IsOpen() ? PathToUtf8(app.m_project.Root()) : std::string(); project != m_project) {
        m_project = project;
        m_hasDraft = false;
        m_swap = m_added = 0;
        if (!isVfx(w.FindByUuid(m_uuid))) { m_uuid = 0; m_view = View::Gallery; }
    }
    const uint64_t selected = w.IsValid(app.Selected()) ? w.GetUuid(app.Selected()) : 0;
    const uint64_t last = std::exchange(m_selected, selected);
    if (selected != last && last != kAnySelection && isVfx(app.Selected())) ShowEffect(selected);

    m_entity = m_uuid ? w.FindByUuid(m_uuid) : entt::null;
    if (!isVfx(m_entity)) {
        m_entity = entt::null;
        if (m_uuid) { // Deleted, or adding it was undone
            m_view = m_hasDraft && m_uuid == m_draftPlaced ? View::Effect : View::Gallery;
            m_uuid = m_swap = 0;
        }
        if (m_advanced && !m_hasDraft) {
            const auto all = w.Registry().view<VfxSystemComponent>();
            if (!all.empty()) m_uuid = w.GetUuid(m_entity = *all.begin());
        }
    }
    m_system = m_entity != entt::null ? &w.Registry().get<VfxSystemComponent>(m_entity) : m_hasDraft ? &m_draft : nullptr;
    if (m_uuid != before || m_preview == entt::null || IsDraft() != m_wasDraft) {
        m_wasDraft = IsDraft();
        m_layer = 0;
        m_solo.clear();
        m_curveState = {};
        m_colorStop = m_renaming = m_partColor = -1;
        m_lit.clear();
        m_time = 0.0f;
        m_needsFrame = true;
        m_basePath.clear();
        m_hasBase = false;
    }
}

void VfxStudioPanel::SetAdvanced(bool advanced) {
    if (advanced == m_advanced) return;
    m_advanced = advanced;
    m_needsFrame = true;
    m_solo.assign(m_solo.size(), 0);
    if (!advanced) {
        m_playing = m_loop = true;
        m_speed = 1.0f;
        m_move = Move::Still;
        if (m_view == View::Gallery) m_uuid = 0;
    }
    Remember();
}

void VfxStudioPanel::Remember() const {
    const auto word = [](bool v) { return v ? "true" : "false"; };
    if (!WriteFileAtomic(GetStudioConfigDir() / kChoiceFile, std::string("{ \"advanced\": ") + word(m_advanced) + ", \"placed\": " + word(m_placed) + " }\n")) Logger::Warn("Could not remember the mode of the VFX Studio.");
}

// The first time, a tab in front of the 3D view moves to its right, so that one sees both
void VfxStudioPanel::PlaceBeside() {
    ImGuiWindow *self = ImGui::GetCurrentWindow(), *view = ImGui::FindWindowByName(kSceneView);
    if (!view || !view->DockNode) return;
    m_placed = true;
    Remember();
    if (self->DockNode != view->DockNode) return;
    ImGuiDockNode* node = view->DockNode;
    if (node->ParentNode && node->ParentNode->SplitAxis == ImGuiAxis_Y) node = node->ParentNode; // As high as the view and what is below it
    const float share = std::clamp(440.0f * UiScale() / std::max(node->Size.x, 1.0f), 0.3f, 0.5f);
    ImGui::DockContextQueueDock(ImGui::GetCurrentContext(), view, node, self, ImGuiDir_Right, 1.0f - share, false);
}

void VfxStudioPanel::ShowSceneView(bool always) {
    const ImGuiWindow* view = ImGui::FindWindowByName(kSceneView);
    if (view && (always || (view->DockNode && !view->DockTabIsVisible))) ImGui::SetWindowFocus(kSceneView);
}

float VfxStudioPanel::ModesWidth() const { return ImGui::CalcTextSize("SimpleAdvanced").x + 48.0f * UiScale(); }

void VfxStudioPanel::DrawModes() {
    const float s = UiScale(), pad = 12.0f * s, height = ImGui::GetFrameHeight(), round = height * 0.5f;
    const ImVec4 accent = ImGui::GetStyleColorVec4(ImGuiCol_CheckMark), text = ImGui::GetStyleColorVec4(ImGuiCol_Text);
    const ImVec2 at = ImGui::GetCursorScreenPos();
    ImDrawList* draw = ImGui::GetWindowDrawList();
    draw->AddRectFilled(at, ImVec2(at.x + ModesWidth(), at.y + height), ImGui::GetColorU32(WithAlpha(text, 0.08f)), round);
    float x = at.x;
    bool over = false;
    for (const bool advanced : {false, true}) {
        const char* name = advanced ? "Advanced" : "Simple";
        const ImVec2 extent = ImGui::CalcTextSize(name);
        const float width = extent.x + pad * 2.0f;
        ImGui::SetCursorScreenPos(ImVec2(x, at.y));
        if (ImGui::InvisibleButton(name, ImVec2(width, height))) m_wantAdvanced = advanced;
        over |= ImGui::IsItemHovered();
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", advanced ? "Every setting of every layer" : "Pick an effect and change how it looks");
        const float on = Animate(ImGui::GetItemID(), advanced == m_advanced), warm = ImGui::IsItemHovered() ? 1.0f : 0.72f;
        if (on > 0.01f) draw->AddRectFilled(ImVec2(x + 2.0f * s, at.y + 2.0f * s), ImVec2(x + width - 2.0f * s, at.y + height - 2.0f * s), ImGui::GetColorU32(WithAlpha(accent, 0.42f * on)), round);
        draw->AddText(ImVec2(x + pad, at.y + (height - extent.y) * 0.5f), ImGui::GetColorU32(WithAlpha(text, warm + (1.0f - warm) * on)), name);
        x += width;
    }
    m_overModes = over;
}

void VfxStudioPanel::Draw(StudioApp& app, float dt) {
    if (!m_open) { m_hovered = m_focused = false; return; }
    if (!std::exchange(m_choiceRead, true)) {
        std::string text;
        JsonValue root;
        if (ReadFile(GetStudioConfigDir() / kChoiceFile, text) && JsonParser(text).Parse(root)) {
            if (const JsonValue* v = root.Get("advanced")) m_advanced = m_wantAdvanced = v->AsBool(false);
            if (const JsonValue* v = root.Get("placed")) m_placed = v->AsBool(false);
        }
    }
    const float s = UiScale();
    ImGui::SetNextWindowSize(ImVec2(1180.0f * s, 760.0f * s), ImGuiCond_FirstUseEver);
    if (std::exchange(m_focus, false)) ImGui::SetNextWindowFocus();
    const bool visible = ImGui::Begin("VFX Studio", &m_open, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    m_focused = visible && ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows);
    m_app = &app;
    if (!visible) { // Another tab is in front of it, maybe the 3D view because a card is on its way there
        m_hovered = false;
        UseCard(m_gallery.Drag());
        ImGui::End();
        m_app = nullptr;
        return;
    }
    if (!m_placed) PlaceBeside();
    m_hovered = ImGui::IsWindowHovered(ImGuiHoveredFlags_RootAndChildWindows | ImGuiHoveredFlags_AllowWhenBlockedByActiveItem);
    app.m_fieldsHovered |= m_hovered;
    SetAdvanced(m_wantAdvanced);
    FindEffect();
    const CollabUser* locked = m_entity != entt::null ? app.LockedByTeammate(m_entity) : nullptr;
    if (locked) {
        ImGui::TextColored(ImVec4(1.0f, 0.75f, 0.35f, 1.0f), "%s is editing this effect", locked->name.c_str());
        m_shortcut = Action::Count;
    }
    if (m_system) {
        m_layer = std::clamp(m_layer, 0, std::max(0, static_cast<int>(m_system->emitters.size()) - 1));
        m_solo.resize(m_system->emitters.size(), 0);
    }
    m_locked = locked != nullptr;
    if (m_advanced) DrawAdvanced(dt); else DrawSimple(dt);
    DrawSaveAs();
    DrawSimpleSaveAs();
    if (m_hasDraft && !ImGui::IsAnyItemActive() && !(m_draft == m_draftNow)) { // One undo step for each change
        m_draftPast.push_back(std::exchange(m_draftNow, m_draft));
        if (m_draftPast.size() > 100) m_draftPast.erase(m_draftPast.begin());
        m_draftFuture.clear();
    }
    ImGui::End();
    m_app = nullptr;
    m_system = nullptr;
}

void VfxStudioPanel::DrawAdvanced(float dt) {
    const float s = UiScale(), width = ImGui::GetContentRegionAvail().x, modes = ModesWidth();
    const ImVec2 corner = ImGui::GetCursorPos();
    const bool ownRow = width < 640.0f * s;
    ImGui::SetCursorPosX(corner.x + width - modes);
    DrawModes();
    if (!ownRow) ImGui::SetCursorPos(corner);
    if (!m_system) { DrawEmpty(); return; }

    DrawToolbar(ownRow ? width : width - modes - 12.0f * s);
    RunShortcut();
    const float gap = ImGui::GetStyle().ItemSpacing.x, row = ImGui::GetFrameHeightWithSpacing();
    const ImVec2 room = ImGui::GetContentRegionAvail();
    const float timeline = std::min(24.0f * s + static_cast<float>(m_system->emitters.size()) * 17.0f * s, std::clamp(room.y * 0.18f, 76.0f * s, 160.0f * s));
    const auto column = [&](const char* id, ImVec2 size, auto&& draw) {
        ImGui::BeginDisabled(m_locked);
        if (ImGui::BeginChild(id, size)) draw();
        ImGui::EndChild();
        ImGui::EndDisabled();
    };
    if (room.x > 820.0f * s) {
        const float left = std::clamp(room.x * 0.19f, 190.0f * s, 260.0f * s), right = std::clamp(room.x * 0.31f, 320.0f * s, 460.0f * s), middle = room.x - left - right - gap * 2.0f;
        column("Layers", ImVec2(left, 0.0f), [&] {
            DrawLayers(std::max(room.y * 0.5f, 170.0f * s));
            DrawSystemSettings();
        });
        ImGui::SameLine();
        if (ImGui::BeginChild("Preview", ImVec2(middle, 0.0f))) {
            const float height = ImGui::GetContentRegionAvail().y, curve = std::clamp(height * 0.33f, 128.0f * s, 330.0f * s);
            DrawPreview(ImVec2(middle, std::max(120.0f * s, height - curve - timeline - row - ImGui::GetStyle().ItemSpacing.y * 2.0f)), dt);
            DrawTransport();
            DrawTimeline(timeline);
            ImGui::BeginDisabled(m_locked);
            DrawCurvePanel(ImGui::GetContentRegionAvail().y);
            ImGui::EndDisabled();
        }
        ImGui::EndChild();
        ImGui::SameLine();
        column("Inspector", ImVec2(0.0f, 0.0f), [&] { DrawInspector(); });
    } else { // Docked in a narrow place
        DrawPreview(ImVec2(room.x, std::clamp(room.y * 0.34f, 110.0f * s, 360.0f * s)), dt);
        DrawTransport();
        if (ImGui::BeginTabBar("Parts")) {
            const auto tab = [&](const char* name, auto&& draw) {
                if (!ImGui::BeginTabItem(name)) return;
                column(name, ImVec2(0.0f, 0.0f), draw);
                ImGui::EndTabItem();
            };
            tab("Layers", [&] { DrawLayers(190.0f * s); DrawSystemSettings(); });
            tab("Settings", [&] { DrawInspector(); });
            tab("Curves", [&] { DrawCurvePanel(ImGui::GetContentRegionAvail().y); });
            tab("Timeline", [&] { DrawTimeline(ImGui::GetContentRegionAvail().y); });
            ImGui::EndTabBar();
        }
    }
}

void VfxStudioPanel::DrawToolbar(float width) {
    World& w = m_app->ActiveWorld();
    const float s = UiScale(), left = ImGui::GetCursorScreenPos().x;
    const std::string name = IsDraft() ? m_draftName : w.Registry().get<InstanceComponent>(m_entity).name;
    ImGui::AlignTextToFramePadding();
    IconText(Icon::Vfx, ImGui::GetColorU32(IconColorOnTheme(IconColor(ClassType::VfxSystem, false))));
    ImGui::SetNextItemWidth(std::clamp(width - (IsDraft() ? 420.0f : 300.0f) * s, 90.0f * s, 190.0f * s));
    if (ImGui::BeginCombo("##System", name.c_str())) {
        for (const entt::entity e : w.Registry().view<VfxSystemComponent>()) {
            ImGui::PushID(static_cast<int>(entt::to_integral(e)));
            const entt::entity parent = w.Registry().get<HierarchyComponent>(e).parent;
            const std::string label = w.Registry().get<InstanceComponent>(e).name + (w.IsValid(parent) && parent != w.GetWorkspace() ? "  (" + w.Registry().get<InstanceComponent>(parent).name + ")" : "");
            if (ImGui::Selectable(label.c_str(), e == m_entity)) m_app->Select(e);
            ImGui::PopID();
        }
        ImGui::EndCombo();
    }
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", IsDraft() ? "Not in the scene yet. Choose another one here" : "The VfxSystem being edited");
    ImGui::SameLine();
    if (IsDraft()) {
        if (ImGui::Button("Put in Scene")) { PutInScene(*m_system, name); return; }
        ImGui::SameLine();
    }
    if (ImGui::Button("New")) { NewEffect(nullptr, "NewEffect"); return; }
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Adds another VfxSystem to the scene");
    ImGui::SameLine();
    ImGui::BeginDisabled(m_locked);
    if (ImGui::Button("Load Preset")) { m_presetFilter.clear(); ImGui::OpenPopup("Presets"); }
    DrawPresetMenu();
    ImGui::SameLine();
    const bool hasFile = IsOwnEffect(m_system->presetPath);
    if (PrimaryButton("Save")) {
        if (hasFile) { if (SavePreset(m_system->presetPath)) m_app->ShowPill("Saved " + m_system->presetPath); }
        else { m_saveName = m_system->presetPath.empty() ? name : EffectName(m_system->presetPath); m_openSaveAs = true; }
    }
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", hasFile ? ("Writes " + m_system->presetPath).c_str() : "Saves it as a preset file in this project");
    ImGui::SameLine();
    if (ImGui::Button("Save As...")) { m_saveName = hasFile ? AssetDisplayName(m_system->presetPath) : name; m_openSaveAs = true; }
    ImGui::EndDisabled();
    if (!m_system->presetPath.empty()) {
        ImGui::SameLine();
        const std::string from = hasFile ? m_system->presetPath : AssetDisplayName(m_system->presetPath);
        const ImVec2 at = ImGui::GetCursorScreenPos();
        const float end = left + width, y = at.y + ImGui::GetStyle().FramePadding.y;
        ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
        if (end - at.x > std::min(80.0f * s, ImGui::CalcTextSize(from.c_str()).x)) ImGui::RenderTextEllipsis(ImGui::GetWindowDrawList(), ImVec2(at.x, y), ImVec2(end, y + ImGui::GetTextLineHeight()), end, from.c_str(), nullptr, nullptr);
        ImGui::PopStyleColor();
        ImGui::Dummy(ImVec2(0.0f, 0.0f));
    }
}

void VfxStudioPanel::DrawPresetMenu() {
    const float s = UiScale();
    ImGui::SetNextWindowSizeConstraints(ImVec2(320.0f * s, 0.0f), ImVec2(320.0f * s, 460.0f * s));
    if (!ImGui::BeginPopup("Presets")) return;
    SearchField("Filter", "Search presets...", m_presetFilter, -1.0f);
    const auto matches = [&](const std::string& text) { return m_presetFilter.empty() || ContainsText(text, m_presetFilter); };
    std::string chosen;
    ImGui::SeparatorText("Built in");
    for (const VfxBuiltinPreset& p : VfxBuiltinPresets()) if (matches(p.title) || matches(p.name)) if (ImGui::Selectable(p.title)) chosen = p.name;
    if (m_app->m_project.IsOpen()) {
        const auto files = ListProjectAssets(m_app->m_project.Root(), AssetKind::VfxPreset);
        if (!files.empty()) ImGui::SeparatorText("In this project");
        for (const std::string& path : files) {
            if (!matches(path)) continue;
            if (ImGui::Selectable((AssetDisplayName(path) + "##" + path).c_str(), path == m_system->presetPath)) chosen = path;
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", path.c_str());
        }
    }
    if (!chosen.empty()) LoadPreset(chosen);
    ImGui::EndPopup();
}

void VfxStudioPanel::DrawSaveAs() {
    if (std::exchange(m_openSaveAs, false)) ImGui::OpenPopup("Save VFX Preset");
    CenterNextModal(400.0f);
    if (!ImGui::BeginPopupModal("Save VFX Preset", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) return;
    ImGui::TextUnformatted("Name");
    if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
    ImGui::SetNextItemWidth(-1.0f);
    const bool enter = ImGui::InputText("##Name", &m_saveName, ImGuiInputTextFlags_EnterReturnsTrue);
    std::string file = MakeSafeFileName(m_saveName);
    if (file.ends_with(".vfx.json")) file.resize(file.size() - 9);
    const std::string path = "assets/vfx/" + file + ".vfx.json";
    const auto full = m_app->m_project.IsOpen() ? m_app->m_project.ResolvePath(path) : std::nullopt;
    std::error_code ec;
    const CollabUser* busy = m_app->FileLockedByTeammate(path);
    if (!m_app->m_project.IsOpen()) ImGui::TextDisabled("Open a project first.");
    else if (busy) ImGui::TextColored(ImVec4(1.0f, 0.75f, 0.35f, 1.0f), "%s is editing that file.", busy->name.c_str());
    else if (full && std::filesystem::exists(*full, ec)) ImGui::TextColored(ImVec4(1.0f, 0.75f, 0.35f, 1.0f), "Replaces %s", path.c_str());
    else ImGui::TextDisabled("%s", file.empty() ? "Enter a name" : path.c_str());
    ImGui::Spacing();
    ImGui::BeginDisabled(file.empty() || !full || busy || !m_system);
    if (PrimaryButton("Save", Scaled(100.0f, 0.0f)) || (enter && !file.empty() && full && !busy && m_system)) {
        if (SavePreset(path)) m_app->ShowPill("Saved " + path);
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    if (ImGui::Button("Cancel", Scaled(100.0f, 0.0f)) || ImGui::IsKeyPressed(ImGuiKey_Escape, false)) ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
}

void VfxStudioPanel::DrawEmpty() {
    const float s = UiScale(), full = ImGui::GetContentRegionAvail().x, modes = full < 640.0f * s ? 0.0f : ModesWidth() + 12.0f * s, button = ImGui::CalcTextSize("Empty Effect").x + 28.0f * s;
    if (ImGui::Button("Empty Effect", ImVec2(button, 0.0f))) { NewEffect(nullptr, "NewEffect"); return; }
    ImGui::SameLine(0.0f, 10.0f * s);
    SearchField("Find", "Or start from one of these", m_gallery.Search(), std::min(full - modes - button - 10.0f * s, 320.0f * s));
    m_gallery.DrawCategories();
    const VfxGallery::Result result = m_gallery.Draw(m_app->m_vfx, m_app->m_project, m_app->m_appliedGraphics, m_app->m_fonts, false);
    if (result.card) NewEffect(&result.card->effect, EffectName(result.card->key));
}

// ----------------------------------------------------------------- presets ---

void VfxStudioPanel::NewEffect(const VfxSystemComponent* preset, const std::string& name) {
    VfxSystemComponent c;
    if (preset) c = *preset;
    else c.emitters.push_back(MakeLayer(LayerKind::Glow));
    PutInScene(std::move(c), name);
    m_preview = entt::null;
}

bool VfxStudioPanel::PutInScene(VfxSystemComponent effect, const std::string& name, const ImVec2* mouse) {
    StudioApp& app = *m_app;
    World& w = app.ActiveWorld();
    const MeshBounds bounds = app.GetMeshBounds();
    const float height = StandingHeight(effect);
    entt::entity parent = w.GetWorkspace();
    glm::vec3 at(0.0f);

    const entt::entity chosen = app.Selected();
    OrientedBox box;
    if (!mouse && w.IsValid(chosen) && w.Registry().any_of<PartComponent, MeshPartComponent>(chosen) && !app.LockedByTeammate(chosen) && GetInstanceBox(w, chosen, bounds, box) &&
        std::max(box.half.x, box.half.z) < 12.0f) { // On top of it. A floor is no thing to attach it to
        parent = chosen;
        const auto axes = box.Axes();
        at = box.center + glm::vec3(0.0f, std::abs(axes[0].y) * box.half.x + std::abs(axes[1].y) * box.half.y + std::abs(axes[2].y) * box.half.z + height, 0.0f);
    } else {
        const std::vector<BuildObstacle> obstacles = CollectObstacles(w, {}, bounds);
        const float aspect = app.m_lastViewportSize.x / std::max(app.m_lastViewportSize.y, 1.0f);
        const Ray ray = mouse ? StudioApp::RayAt({app.m_lastViewportMin, app.m_lastViewportSize, app.m_camera.GetViewMatrix(), app.m_camera.GetProjectionMatrix(aspect)}, *mouse)
                              : Ray{app.m_camera.position, app.m_camera.GetForward()};
        const float reach = mouse ? 600.0f : 60.0f;
        const auto hit = RaycastScene(w, ray, obstacles);
        if (hit && hit->distance < reach) {
            at = hit->point + (hit->normal.y > 0.5f ? glm::vec3(0.0f, height, 0.0f) : hit->normal * 0.3f);
        } else if (mouse && ray.direction.y < -0.02f && ray.origin.y > 0.0f && ray.origin.y / -ray.direction.y < reach) { // Where there is no baseplate
            at = ray.origin - ray.direction * (ray.origin.y / ray.direction.y) + glm::vec3(0.0f, height, 0.0f);
        } else { // A few studs ahead, on whatever is below
            const glm::vec3 ahead = ray.direction * glm::vec3(1.0f, 0.0f, 1.0f);
            at = ray.origin + (glm::length(ahead) > 0.01f ? glm::normalize(ahead) : glm::vec3(0.0f, 0.0f, -1.0f)) * 12.0f;
            const auto ground = RaycastScene(w, {at, glm::vec3(0.0f, -1.0f, 0.0f)}, obstacles);
            at.y = (ground ? ground->point.y : 0.0f) + height;
        }
    }

    std::string free = name; // Scripts find it by its name
    for (int i = 2; w.FindFirstChild(parent, free) != entt::null; ++i) free = name + std::to_string(i);
    effect.playing = true;
    effect.autoDestroy = false;
    uint64_t uuid = 0;
    app.RecordEdit("Add Effect", [&] {
        const entt::entity e = w.CreateInstance(ClassType::VfxSystem, free, parent);
        uuid = w.GetUuid(e);
        app.m_undo.TrackCreated(uuid);
        w.Registry().get<VfxSystemComponent>(e) = std::move(effect);
        w.SetWorldTransform(e, at, glm::quat(1.0f, 0.0f, 0.0f, 0.0f));
        app.Select(e);
    });
    if (IsDraft()) m_draftPlaced = uuid;
    m_added = uuid;
    app.ShowPill(VfxDisplayName(free) + (parent == w.GetWorkspace() ? " is in your scene" : " is on " + w.Registry().get<InstanceComponent>(parent).name) + (app.m_isPlaying ? " until you press Stop" : ""));
    return true;
}

void VfxStudioPanel::LoadPreset(const std::string& pathOrName) {
    VfxSystemComponent loaded;
    if (!LoadVfxPresetFile(pathOrName, loaded)) { m_app->ShowPill("Could not read " + pathOrName); return; }
    Edit("Load VFX Preset");
    KeepPlace(*m_system, loaded);
    *m_system = std::move(loaded);
    m_layer = 0;
    m_solo.assign(m_system->emitters.size(), 0);
    m_curveState = {};
    m_colorStop = -1;
    ResetEffect();
}

bool VfxStudioPanel::SavePreset(const std::string& path) {
    std::error_code ec;
    if (const auto full = m_app->m_project.ResolvePath(path)) std::filesystem::create_directories(full->parent_path(), ec);
    VfxSystemComponent saved = *m_system;
    if (saved.placeHeight <= 0.0f && saved.sizeScale > 0.0f) saved.placeHeight = StandingHeight(saved) / saved.sizeScale; // The name it had said that before
    if (!SaveVfxPresetFile(path, saved)) { Logger::Error("Could not write " + path); return false; }
    if (m_system->presetPath != path || m_system->placeHeight != saved.placeHeight) {
        Edit("Save VFX Preset");
        m_system->presetPath = path;
        m_system->placeHeight = saved.placeHeight;
    }
    if (IsDraft()) m_draftName = EffectName(path);
    m_basePath.clear();
    m_app->OnAssetChanged(path);
    m_app->m_collab.FilesChanged();
    m_gallery.Refresh();
    return true;
}

// ------------------------------------------------------------------ layers ---

std::string VfxStudioPanel::FreeLayerName(const std::string& wanted) const {
    std::string base = wanted.empty() ? "Layer" : wanted, name = base;
    for (int i = 2; std::any_of(m_system->emitters.begin(), m_system->emitters.end(), [&](const VfxEmitterConfig& e) { return e.name == name; }); ++i) name = base + " " + std::to_string(i);
    return name;
}

void VfxStudioPanel::AddLayer(VfxEmitterConfig layer, const char* name) {
    Edit(name);
    layer.name = FreeLayerName(layer.name);
    const int at = m_system->emitters.empty() ? 0 : m_layer + 1;
    m_system->emitters.insert(m_system->emitters.begin() + at, std::move(layer));
    m_solo.insert(m_solo.begin() + at, 0);
    m_layer = at;
    m_colorStop = -1;
}

void VfxStudioPanel::DeleteLayer(int index) {
    if (index < 0 || index >= static_cast<int>(m_system->emitters.size())) return;
    Edit("Delete Layer");
    m_system->emitters.erase(m_system->emitters.begin() + index);
    m_solo.erase(m_solo.begin() + index);
    if (m_layer > index || m_layer >= static_cast<int>(m_system->emitters.size())) m_layer = std::max(0, m_layer - 1);
    m_renaming = -1;
}

void VfxStudioPanel::MoveLayer(int from, int to) {
    const int n = static_cast<int>(m_system->emitters.size());
    if (from == to || from < 0 || to < 0 || from >= n || to >= n) return;
    Edit("Reorder Layers");
    const auto move = [&](auto& list) {
        if (from < to) std::rotate(list.begin() + from, list.begin() + from + 1, list.begin() + to + 1);
        else std::rotate(list.begin() + to, list.begin() + from, list.begin() + from + 1);
    };
    move(m_system->emitters);
    move(m_solo);
    m_layer = to;
}

void VfxStudioPanel::RenameLayer(int index, const std::string& name) {
    VfxEmitterConfig& e = m_system->emitters[static_cast<size_t>(index)];
    if (name.empty() || name == e.name) return;
    Edit("Rename Layer");
    const std::string old = std::exchange(e.name, std::string()), free = FreeLayerName(name);
    e.name = free;
    for (VfxEmitterConfig& other : m_system->emitters) for (VfxSubEmitter& sub : other.subEmitters) if (sub.target == old) sub.target = free;
}

void VfxStudioPanel::DrawLayers(float height) {
    const float s = UiScale(), frame = ImGui::GetFrameHeight();
    int remove = -1, duplicate = -1, moveFrom = -1, moveTo = -1;
    ImGui::PushFont(m_app->m_fonts.bold, 0.0f);
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted("Layers");
    ImGui::PopFont();
    ImGui::SameLine(ImGui::GetContentRegionAvail().x + ImGui::GetCursorPosX() - frame * 3.0f - 4.0f * s);
    if (IconButton("Add", Icon::Plus, "Add a layer")) ImGui::OpenPopup("AddLayer");
    ImGui::SameLine(0.0f, 2.0f * s);
    ImGui::BeginDisabled(m_system->emitters.empty());
    if (IconButton("Copy", Icon::Duplicate, "Duplicate")) duplicate = m_layer;
    ImGui::SameLine(0.0f, 2.0f * s);
    if (IconButton("Remove", Icon::Delete, "Delete")) remove = m_layer;
    ImGui::EndDisabled();

    if (ImGui::BeginPopup("AddLayer")) {
        for (int i = 0; i < static_cast<int>(LayerKind::Count); ++i) {
            const VfxEmitterConfig layer = MakeLayer(static_cast<LayerKind>(i));
            const ImVec2 at = ImGui::GetCursorScreenPos();
            if (ImGui::MenuItem((std::string("      ") + kLayerKinds[i]).c_str())) AddLayer(layer, "Add Layer");
            DrawLayerIcon(ImGui::GetWindowDrawList(), layer, ImVec2(at.x + 10.0f * s, at.y + ImGui::GetTextLineHeight() * 0.5f), 14.0f * s, ImGui::GetColorU32(ImGuiCol_Text));
        }
        ImGui::Separator();
        if (ImGui::MenuItem("Paste Layer")) PasteLayer();
        ImGui::EndPopup();
    }

    if (ImGui::BeginChild("List", ImVec2(0.0f, height - frame - ImGui::GetStyle().ItemSpacing.y * 2.0f), ImGuiChildFlags_FrameStyle)) {
        const bool anySolo = std::any_of(m_solo.begin(), m_solo.end(), [](char v) { return v != 0; });
        for (int i = 0; i < static_cast<int>(m_system->emitters.size()); ++i) {
            VfxEmitterConfig& e = m_system->emitters[static_cast<size_t>(i)];
            ImGui::PushID(i);
            const ImVec2 at = ImGui::GetCursorScreenPos();
            const float width = ImGui::GetContentRegionAvail().x, buttons = frame * 0.78f * 2.0f + 8.0f * s;
            if (ImGui::Selectable("##Row", i == m_layer, ImGuiSelectableFlags_AllowOverlap, ImVec2(0.0f, frame))) {
                if (m_layer != i) { m_colorStop = -1; m_curveState = {}; }
                m_layer = i;
            }
            const bool dimmed = !e.enabled || (anySolo && !m_solo[static_cast<size_t>(i)]);
            if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) { m_renaming = i; m_renameFocus = true; m_renameText = e.name; }
            if (ImGui::BeginDragDropSource()) {
                ImGui::SetDragDropPayload(kLayerPayload, &i, sizeof(i));
                ImGui::TextUnformatted(e.name.c_str());
                ImGui::EndDragDropSource();
            }
            if (ImGui::BeginDragDropTarget()) {
                if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload(kLayerPayload)) { moveFrom = *static_cast<const int*>(payload->Data); moveTo = i; }
                ImGui::EndDragDropTarget();
            }
            if (ImGui::BeginPopupContextItem("Menu")) {
                m_layer = i;
                if (ImGui::MenuItem("Rename")) { m_renaming = i; m_renameFocus = true; m_renameText = e.name; }
                if (ImGui::MenuItem("Duplicate")) duplicate = i;
                if (ImGui::MenuItem("Copy Layer")) CopyLayer();
                if (ImGui::MenuItem("Paste Layer")) { PasteLayer(); ImGui::EndPopup(); ImGui::PopID(); break; }
                ImGui::Separator();
                if (ImGui::MenuItem("Move Up", nullptr, false, i > 0)) { moveFrom = i; moveTo = i - 1; }
                if (ImGui::MenuItem("Move Down", nullptr, false, i + 1 < static_cast<int>(m_system->emitters.size()))) { moveFrom = i; moveTo = i + 1; }
                ImGui::Separator();
                if (ImGui::MenuItem("Delete")) remove = i;
                ImGui::EndPopup();
            }
            ImDrawList* draw = ImGui::GetWindowDrawList();
            const float alpha = dimmed ? 0.38f : 1.0f;
            glm::vec4 tint = EvaluateGradient(e.colorOverLife, 0.25f);
            tint /= std::max({tint.r, tint.g, tint.b, 1.0f});
            draw->AddRectFilled(ImVec2(at.x + 1.0f * s, at.y + 3.0f * s), ImVec2(at.x + 4.0f * s, at.y + frame - 3.0f * s), ImGui::GetColorU32(ImVec4(tint.r, tint.g, tint.b, alpha)), 2.0f * s);
            const ImU32 text = Blend(ImGui::GetColorU32(ImGuiCol_Text), alpha);
            DrawLayerIcon(draw, e, ImVec2(at.x + 15.0f * s, at.y + frame * 0.5f), 14.0f * s, text);
            const float nameX = at.x + 27.0f * s, countX = at.x + width - buttons - 4.0f * s;
            if (m_renaming == i) {
                ImGui::SetCursorScreenPos(ImVec2(nameX, at.y));
                ImGui::SetNextItemWidth(countX - nameX);
                if (std::exchange(m_renameFocus, false)) ImGui::SetKeyboardFocusHere();
                ImGui::InputText("##Rename", &m_renameText, ImGuiInputTextFlags_AutoSelectAll);
                if (ImGui::IsItemDeactivated()) {
                    if (!ImGui::IsKeyPressed(ImGuiKey_Escape, false)) RenameLayer(i, m_renameText);
                    m_renaming = -1;
                }
            } else {
                char count[16];
                std::snprintf(count, sizeof(count), "%d", m_app->m_vfx.GetLayerParticles(m_world, m_preview, i));
                const float countWidth = ImGui::CalcTextSize(count).x;
                ImGui::RenderTextEllipsis(draw, ImVec2(nameX, at.y + ImGui::GetStyle().FramePadding.y), ImVec2(countX - countWidth - 6.0f * s, at.y + frame), countX - countWidth - 6.0f * s, e.name.c_str(), nullptr, nullptr);
                draw->AddText(ImVec2(countX - countWidth, at.y + ImGui::GetStyle().FramePadding.y), Blend(ImGui::GetColorU32(ImGuiCol_TextDisabled), alpha), count);
            }
            ImGui::SetCursorScreenPos(ImVec2(at.x + width - buttons, at.y));
            if (LetterButton("M", !e.enabled, ImVec4(0.96f, 0.45f, 0.42f, 1.0f), e.enabled ? "Mute: turns the layer off, also in the game" : "Muted: click to turn it on")) { Edit("Mute Layer"); e.enabled = !e.enabled; }
            ImGui::SetCursorScreenPos(ImVec2(at.x + width - buttons + frame * 0.78f + 3.0f * s, at.y));
            if (LetterButton("S", m_solo[static_cast<size_t>(i)] != 0, ImVec4(0.98f, 0.80f, 0.32f, 1.0f), "Solo: shows only this layer in the preview")) m_solo[static_cast<size_t>(i)] ^= 1;
            ImGui::SetCursorScreenPos(ImVec2(at.x, at.y + frame + 2.0f * s));
            ImGui::Dummy(ImVec2(0.0f, 0.0f));
            ImGui::PopID();
        }
        if (m_system->emitters.empty()) ImGui::TextDisabled("Add a layer with +");
    }
    ImGui::EndChild();
    if (duplicate >= 0) { m_layer = duplicate; AddLayer(m_system->emitters[static_cast<size_t>(duplicate)], "Duplicate Layer"); }
    if (remove >= 0) DeleteLayer(remove);
    if (moveFrom >= 0) MoveLayer(moveFrom, moveTo);
}

// ----------------------------------------------------------------- preview ---

float VfxStudioPanel::Length() const {
    if (m_system->looping) return std::max(m_system->duration, 0.1f);
    float tail = 0.0f;
    for (const VfxEmitterConfig& e : m_system->emitters) if (e.enabled) tail = std::max(tail, LongestLife(e));
    return std::max(m_system->duration + tail, 0.1f);
}

float VfxStudioPanel::Cursor() const { return m_system->looping ? std::fmod(m_time, Length()) : std::min(m_time, Length()); }

float VfxStudioPanel::LayerAge() const {
    if (m_system->emitters.empty()) return -1.0f;
    const VfxEmitterConfig& e = m_system->emitters[static_cast<size_t>(m_layer)];
    const float life = std::max((e.lifetimeMin + e.lifetimeMax) * 0.5f, 0.05f), age = Cursor() - e.startDelay;
    return age < 0.0f ? -1.0f : std::fmod(age, life) / life;
}

void VfxStudioPanel::PlacePreview(float t) {
    auto& transform = m_world.Registry().get<TransformComponent>(m_preview);
    transform.position = {0.0f, m_height, 0.0f};
    transform.rotation = m_turn;
    if (m_move == Move::Circle) {
        const float a = t * 2.6f;
        transform.position += glm::vec3(std::cos(a) * 2.5f, 0.0f, std::sin(a) * 2.5f);
        transform.rotation = glm::angleAxis(-a, glm::vec3(0, 1, 0)) * m_turn;
    } else if (m_move == Move::Line) {
        transform.position.x += 3.5f * std::sin(t * 2.2f);
    } else if (m_move == Move::Turn) {
        transform.rotation = glm::angleAxis(t * 1.8f, glm::vec3(0, 1, 0)) * m_turn;
    }
    m_world.MarkTransformDirty(m_preview);
}

void VfxStudioPanel::SyncPreview() {
    World& w = m_app->ActiveWorld();
    if (m_preview == entt::null) {
        m_app->m_vfx.ClearWorldRuntime(&m_world);
        m_world.ResetEmpty();
        m_preview = m_world.CreateInstance(ClassType::VfxSystem, "Preview", m_world.GetWorkspace());
        m_app->m_vfx.SetFloor(m_world, 0.0f);
        m_shown = m_simulated = {};
    }
    const glm::mat4 place = IsDraft() ? glm::mat4(1.0f) : w.GetWorldMatrix(m_entity);
    const glm::vec3 origin(place[3]);
    glm::mat3 turn(place);
    for (int i = 0; i < 3; ++i) turn[i] /= std::max(glm::length(turn[i]), 1e-6f);
    const float size = std::max(m_system->sizeScale, 0.01f), usual = StandingHeight(*m_system);
    if (m_needsFrame) {
        m_turn = glm::normalize(glm::quat_cast(turn));
        m_height = IsDraft() ? usual : std::clamp(origin.y, 0.0f, 12.0f);
        if (!m_advanced && !IsDraft()) { // As high above the ground as it is in the scene
            const auto below = RaycastScene(w, {origin + glm::vec3(0.0f, 0.05f, 0.0f), glm::vec3(0.0f, -1.0f, 0.0f)}, CollectObstacles(w, {}, m_app->GetMeshBounds()));
            const float distance = below ? below->distance - 0.05f : origin.y;
            m_height = distance >= 0.0f && distance < std::max(6.0f, usual * 2.5f) ? distance : usual;
        }
    } else if (size != m_size) { // The camera moves back a little, so that it still looks bigger
        const float grown = size / m_size;
        const glm::vec3 before(0.0f, m_height, 0.0f);
        if (IsDraft()) m_height = usual;
        m_camera.center = glm::vec3(0.0f, m_height, 0.0f) + (m_camera.center - before) * grown;
        m_camera.distance = std::clamp(m_camera.distance * std::pow(grown, 0.86f), 0.5f, 120.0f);
        m_camera = AboveFloor(m_camera);
    }
    m_size = size;

    // The same effect alone in an empty world: places outside of it become points around it
    VfxSystemComponent c = *m_system;
    const auto bring = [&](VfxAnchor& a) {
        if (a.kind == VfxAnchorKind::Instance) {
            const entt::entity e = w.FindByUuid(a.instance);
            if (e == entt::null) return;
            glm::mat4 m;
            if (a.bone.empty() || !m_app->m_anim.GetBoneWorldMatrix(w, e, a.bone, m)) m = w.GetWorldMatrix(e);
            for (int i = 0; i < 3; ++i) m[i] /= std::max(glm::length(glm::vec3(m[i])), 1e-6f);
            a.offset = glm::vec3(m * glm::vec4(a.offset, 1.0f));
            a.kind = VfxAnchorKind::Point;
        }
        if (a.kind == VfxAnchorKind::Point) a.offset += glm::vec3(0.0f, m_height, 0.0f) - origin;
    };
    c.attachBone.clear();
    c.presetPath.clear();
    c.playing = true;
    c.autoDestroy = false;
    c.speedScale = 1.0f; // The clock of the preview runs faster instead
    if (c.hasTarget) bring(c.target);
    const bool anySolo = std::any_of(m_solo.begin(), m_solo.end(), [](char v) { return v != 0; });
    for (size_t i = 0; i < c.emitters.size(); ++i) {
        VfxEmitterConfig& e = c.emitters[i];
        bring(e.origin);
        bring(e.beamStart);
        bring(e.beamEnd);
        for (VfxForce& f : e.forces) bring(f.anchor);
        if (anySolo && !m_solo[i]) e.properties[VfxProperty::Opacity] = VfxValue(0.0f); // Hidden, but its sub-emitters still work
        if (i < m_lit.size() && !m_lit[i]) {
            VfxValue& opacity = e.properties[VfxProperty::Opacity];
            opacity.a *= 0.02f;
            opacity.b *= 0.02f;
            for (VfxCurveKey& key : opacity.curve) key.value *= 0.02f;
        }
    }
    if (c == m_shown) return;
    m_shown = c;
    VfxSystemComponent& shown = m_world.Registry().get<VfxSystemComponent>(m_preview);
    shown = c;
    c.brightness = 1.0f;
    c.tint = glm::vec3(1.0f);
    c.tintStrength = 0.0f;
    for (VfxEmitterConfig& e : c.emitters) {
        e.properties[VfxProperty::Opacity] = VfxValue(1.0f);
        e.colorOverLife.clear();
    }
    if (c == m_simulated) return; // Only looks different, its particles are in the same places
    m_simulated = std::move(c);
    m_app->m_vfx.Reset(m_world, m_preview);
    m_steps = 0;
    if (m_system->looping) { // Less to calculate again
        const float length = Length(), full = length * std::max(1.0f, std::ceil(FillSeconds(*m_system) / length));
        if (m_time > full + length) m_time = std::fmod(m_time, length) + full;
    }
}

void VfxStudioPanel::StepPreview() {
    const int target = static_cast<int>(std::lround(m_time * 60.0f));
    if (target < m_steps) {
        m_app->m_vfx.Reset(m_world, m_preview);
        m_steps = 0;
    }
    if (m_steps == 0) { PlacePreview(0.0f); m_world.UpdateTransforms(); m_app->m_vfx.Simulate(m_world, m_preview, 0.0f); }
    while (m_steps < target) {
        ++m_steps;
        const float t = static_cast<float>(m_steps) / 60.0f;
        PlacePreview(t);
        m_world.UpdateTransforms();
        m_app->m_vfx.Simulate(m_world, m_preview, t);
    }
    m_app->m_vfx.Simulate(m_world, m_preview, static_cast<float>(m_steps) / 60.0f); // New colors, also while it is paused
}

// Moves the camera so that everything the effect does fits
void VfxStudioPanel::FramePreview(float aspect) {
    const bool fills = !m_advanced && m_system->looping;
    const float from = fills ? FillSeconds(*m_system) : 0.0f, wanted = fills ? std::max(m_time, from) : m_time;
    const float length = std::min(m_advanced || m_system->looping ? Length() : VisibleSeconds(*m_system), 6.0f);
    const auto play = [&](int looks, auto&& look) {
        for (int i = 1; i <= looks; ++i) {
            m_time = from + length * static_cast<float>(i) / static_cast<float>(looks);
            StepPreview();
            look();
        }
    };
    VfxFraming framing;
    play(8, [&] {
        glm::vec3 low, high;
        if (m_app->m_vfx.GetBounds(m_world, m_preview, low, high)) framing.Add(low, high);
    });
    const float around = RoomAround(*m_system);
    m_camera = framing.Camera(aspect, m_height, around > 0.0f ? around : 1e9f);
    if (around <= 0.0f) {
        const VfxBackdrop backdrop = BackdropFor(*m_system);
        for (const int looks : {12, 10}) { // Again from nearer, where things in front are bigger
            VfxSnaps snaps;
            play(looks, [&] { m_stage.Snap(snaps, m_app->m_vfx, m_world, m_camera, aspect, backdrop, m_app->m_appliedGraphics, m_time); });
            VfxSight sight;
            for (const VfxSight& one : snaps.Compare()) sight.Add(one);
            m_camera = sight.Closer(m_camera, m_advanced ? 0.80f : 0.74f, 0.01f);
        }
    }
    m_time = wanted;
    StepPreview();
}

void VfxStudioPanel::PlayPreview(ImVec2 size, float dt) {
    SyncPreview();
    if (std::exchange(m_needsFrame, false)) FramePreview(size.x / std::max(size.y, 1.0f));
    if (m_playing) {
        m_time += dt * m_speed * std::clamp(m_system->speedScale, 0.0f, 10.0f);
        const bool nothing = m_app->m_vfx.GetTotalActiveParticles(m_world, m_preview) == 0;
        m_emptyFor = !m_system->looping && m_time > (m_advanced ? m_system->duration : 0.1f) && nothing ? m_emptyFor + dt : 0.0f;
        if (!m_system->looping && (m_time >= Length() || m_emptyFor > 0.35f)) {
            m_emptyFor = 0.0f;
            if (m_loop) Restart();
            else m_playing = false;
        }
    }
    StepPreview();
}

void VfxStudioPanel::ShowPreview(ImVec2 size) {
    const float s = UiScale();
    const ImGuiIO& io = ImGui::GetIO();
    VfxBackdrop backdrop = BackdropFor(*m_system);
    LightingComponent light = StageLight(backdrop);
    if (m_advanced) { // The light of the scene
        light = m_app->ActiveWorld().GetLightingSettings();
        if (!m_bloom) light.bloomEnabled = false;
        backdrop = {glm::vec3(0.030f, 0.034f, 0.045f), glm::vec3(0.011f, 0.012f, 0.017f)};
        if (m_backdrop == 1) backdrop = {glm::vec3(0.21f), glm::vec3(0.12f)};
        if (m_backdrop == 2) backdrop = {glm::vec3(0.80f, 0.84f, 0.90f), glm::vec3(0.50f, 0.52f, 0.56f)};
        if (m_backdrop == 3) backdrop = {shaderlib::Lin(light.skyZenithColor), shaderlib::Lin(light.skyHorizonColor) * 0.8f};
        backdrop.floor = m_grid ? VfxFloor::Grid : VfxFloor::None;
    }
    m_stage.Render(&m_app->m_vfx, m_world, m_target, std::max(8, static_cast<int>(size.x)), std::max(8, static_cast<int>(size.y)), m_camera, backdrop, light, m_app->m_appliedGraphics, m_time, m_advanced ? 1e9f : 280000.0f);

    const float round = (m_advanced ? 5.0f : 10.0f) * s;
    const ImVec2 min = ImGui::GetCursorScreenPos(), max(min.x + size.x, min.y + size.y);
    ImDrawList* draw = ImGui::GetWindowDrawList();
    draw->AddImageRounded(static_cast<ImTextureID>(static_cast<uintptr_t>(m_target.GetColorTexture())), min, max, ImVec2(0.0f, 1.0f), ImVec2(1.0f, 0.0f), IM_COL32_WHITE, round);
    draw->AddRect(min, max, ImGui::GetColorU32(ImGuiCol_Border), round);
    ImGui::SetNextItemAllowOverlap();
    ImGui::InvisibleButton("View", size, ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight | ImGuiButtonFlags_MouseButtonMiddle);
    if (ImGui::IsItemActive()) {
        if (ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
            m_camera.yaw -= io.MouseDelta.x * 0.008f / s;
            m_camera.pitch = std::clamp(m_camera.pitch + io.MouseDelta.y * 0.008f / s, m_advanced ? -0.2f : 0.02f, 1.5f);
        } else {
            const glm::vec3 right(std::cos(m_camera.yaw), 0.0f, -std::sin(m_camera.yaw));
            const float step = m_camera.distance * 0.0009f * 900.0f / std::max(size.y, 1.0f);
            m_camera.center += (-right * io.MouseDelta.x + glm::vec3(0, 1, 0) * io.MouseDelta.y) * step;
        }
    }
    if (ImGui::IsItemHovered()) {
        ImGui::SetItemKeyOwner(ImGuiKey_MouseWheelY);
        if (io.MouseWheel != 0.0f) m_camera.distance = std::clamp(m_camera.distance * std::pow(0.88f, io.MouseWheel), 0.5f, 120.0f);
        if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) m_needsFrame = true;
    }
}

void VfxStudioPanel::DrawPreview(ImVec2 size, float dt) {
    const float s = UiScale();
    PlayPreview(size, dt);
    const ImVec2 min = ImGui::GetCursorScreenPos(), max(min.x + size.x, min.y + size.y);
    ImDrawList* draw = ImGui::GetWindowDrawList();
    ShowPreview(size);

    char text[64];
    std::snprintf(text, sizeof(text), "%d particles", m_app->m_vfx.GetTotalActiveParticles(m_world, m_preview));
    const float pad = 8.0f * s;
    const auto pill = [&](ImVec2 at, const char* label) {
        const ImVec2 extent = ImGui::CalcTextSize(label);
        draw->AddRectFilled(at, ImVec2(at.x + extent.x + pad * 1.4f, at.y + extent.y + pad * 0.7f), IM_COL32(12, 13, 18, 170), 5.0f * s);
        draw->AddText(ImVec2(at.x + pad * 0.7f, at.y + pad * 0.35f), IM_COL32(230, 232, 240, 255), label);
    };
    pill(ImVec2(min.x + pad, min.y + pad), text);
    if (ImGui::IsItemHovered() && !ImGui::IsItemActive()) pill(ImVec2(min.x + pad, max.y - pad * 1.7f - ImGui::GetTextLineHeight()), "Drag: turn    Right-drag: move    Wheel: zoom    Double-click: show everything");

    // Options in the corner
    const ImVec2 after = ImGui::GetCursorScreenPos();
    ImGui::SetCursorScreenPos(ImVec2(max.x - ImGui::GetFrameHeight() - pad, min.y + pad));
    if (IconButton("Options", Icon::Settings, "Preview options", false, IM_COL32(230, 232, 240, 255))) ImGui::OpenPopup("PreviewOptions");
    if (ImGui::BeginPopup("PreviewOptions")) {
        static constexpr const char* kBackdrops[] = {"Dark", "Gray", "Bright", "Scene Sky"};
        static constexpr const char* kMoves[] = {"Stand Still", "Circle", "Side to Side", "Turn Around"};
        ImGui::SetNextItemWidth(140.0f * s);
        ImGui::Combo("Background", &m_backdrop, kBackdrops, 4);
        int move = static_cast<int>(m_move);
        ImGui::SetNextItemWidth(140.0f * s);
        if (ImGui::Combo("Movement", &move, kMoves, 4)) { m_move = static_cast<Move>(move); Restart(); }
        ImGui::SetNextItemWidth(140.0f * s);
        if (ImGui::DragFloat("Height", &m_height, 0.02f, 0.0f, 12.0f, "%.2f studs", ImGuiSliderFlags_AlwaysClamp)) m_shown = {};
        ToggleSwitch("Floor grid", m_grid);
        ToggleSwitch("Bloom", m_bloom);
        ImGui::EndPopup();
    }
    ImGui::SetCursorScreenPos(after);
    ImGui::Dummy(ImVec2(0.0f, 0.0f));
}

void VfxStudioPanel::DrawTransport() {
    const float s = UiScale();
    if (IconButton("Restart", Icon::Refresh, "From the start")) { Restart(); m_playing = true; }
    ImGui::SameLine(0.0f, 2.0f * s);
    if (IconButton("Play", m_playing ? Icon::Pause : Icon::Play, m_playing ? "Pause" : "Play")) {
        if (!m_playing && !m_system->looping && m_time >= Length() - 0.02f) Restart();
        m_playing = !m_playing;
    }
    ImGui::SameLine(0.0f, 2.0f * s);
    ImGui::BeginDisabled(m_system->emitters.empty());
    if (IconButton("Burst", Icon::Vfx, "Burst of 24 from the selected layer")) m_app->m_vfx.Burst(m_world, m_preview, 24, m_system->emitters[static_cast<size_t>(m_layer)].name);
    ImGui::EndDisabled();
    ImGui::SameLine(0.0f, 2.0f * s);
    ImGui::BeginDisabled(m_system->looping);
    if (IconButton("Loop", Icon::Turn, m_system->looping ? "This effect loops by itself" : "Play it again and again here", m_loop || m_system->looping)) m_loop = !m_loop;
    ImGui::EndDisabled();
    ImGui::SameLine(0.0f, 10.0f * s);
    ImGui::AlignTextToFramePadding();
    ImGui::Text("%.2f", static_cast<double>(Cursor()));
    ImGui::SameLine(0.0f, 0.0f);
    ImGui::TextDisabled(" / %.2f s", static_cast<double>(Length()));
    const float width = 86.0f * s;
    ImGui::SameLine(ImGui::GetContentRegionAvail().x + ImGui::GetCursorPosX() - width);
    ImGui::SetNextItemWidth(width);
    char now[16];
    std::snprintf(now, sizeof(now), "%gx", static_cast<double>(m_speed));
    if (ImGui::BeginCombo("##Speed", now)) {
        for (const float speed : {0.1f, 0.25f, 0.5f, 1.0f, 2.0f}) {
            std::snprintf(now, sizeof(now), "%gx", static_cast<double>(speed));
            if (ImGui::Selectable(now, speed == m_speed)) m_speed = speed;
        }
        ImGui::EndCombo();
    }
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Speed of the preview");
}

void VfxStudioPanel::DrawTimeline(float height) {
    const float s = UiScale(), ruler = 20.0f * s, row = 17.0f * s, names = 96.0f * s;
    const ImGuiStyle& style = ImGui::GetStyle();
    const float length = Length();
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
    const bool open = ImGui::BeginChild("Timeline", ImVec2(0.0f, height), ImGuiChildFlags_FrameStyle);
    ImGui::PopStyleVar();
    if (open) {
        ImDrawList* draw = ImGui::GetWindowDrawList();
        const ImVec2 min = ImGui::GetCursorScreenPos();
        const float width = ImGui::GetContentRegionAvail().x;
        const float left = min.x + names, right = min.x + width - 10.0f * s, tall = ruler + row * static_cast<float>(m_system->emitters.size());
        const auto xOf = [&](float t) { return left + (right - left) * std::clamp(t / length, 0.0f, 1.0f); };

        ImGui::InvisibleButton("Scrub", ImVec2(width, std::max(tall, ruler + row)));
        const ImVec2 mouse = ImGui::GetMousePos();
        if (ImGui::IsItemActive() && ImGui::GetIO().MouseClickedPos[0].x >= left - 4.0f * s) {
            m_time = std::clamp((mouse.x - left) / std::max(right - left, 1.0f), 0.0f, 0.9999f) * length;
            m_playing = false;
        } else if (ImGui::IsItemClicked() && mouse.y > min.y + ruler) {
            m_layer = std::clamp(static_cast<int>((mouse.y - min.y - ruler) / row), 0, std::max(0, static_cast<int>(m_system->emitters.size()) - 1));
        }

        const ImU32 dim = ImGui::GetColorU32(ImGuiCol_TextDisabled), line = ImGui::GetColorU32(WithAlpha(style.Colors[ImGuiCol_Text], 0.10f));
        const float fontSize = ImGui::GetFontSize() * 0.82f;
        float step = 0.1f;
        for (const float wide : {0.1f, 0.25f, 0.5f, 1.0f, 2.0f, 5.0f, 10.0f}) { step = wide; if (length / wide * 44.0f * s < right - left) break; }
        for (float t = 0.0f; t <= length + step * 0.01f; t += step) {
            const float x = xOf(t);
            draw->AddLine(ImVec2(x, min.y + ruler - 5.0f * s), ImVec2(x, min.y + tall), line);
            char text[16];
            std::snprintf(text, sizeof(text), "%gs", std::round(static_cast<double>(t) * 100.0) / 100.0);
            if (x + 26.0f * s < right + 10.0f * s) draw->AddText(nullptr, fontSize, ImVec2(x + 3.0f * s, min.y + 2.0f * s), dim, text);
        }
        if (!m_system->looping) { // After the duration nothing new spawns
            const float x = xOf(m_system->duration);
            draw->AddRectFilled(ImVec2(x, min.y), ImVec2(right, min.y + tall), IM_COL32(0, 0, 0, 40));
        }
        for (size_t i = 0; i < m_system->emitters.size(); ++i) {
            const VfxEmitterConfig& e = m_system->emitters[i];
            const float y = min.y + ruler + row * static_cast<float>(i), alpha = e.enabled ? 1.0f : 0.35f;
            if (static_cast<int>(i) == m_layer) draw->AddRectFilled(ImVec2(min.x, y), ImVec2(min.x + width, y + row), ImGui::GetColorU32(ImGuiCol_Header, 0.55f));
            draw->PushClipRect(ImVec2(min.x, y), ImVec2(left - 6.0f * s, y + row), true);
            draw->AddText(nullptr, fontSize, ImVec2(min.x + 6.0f * s, y + (row - fontSize) * 0.5f), Blend(ImGui::GetColorU32(ImGuiCol_Text), alpha), e.name.c_str());
            draw->PopClipRect();
            glm::vec4 c = EvaluateGradient(e.colorOverLife, 0.25f);
            c /= std::max({c.r, c.g, c.b, 1.0f});
            const ImU32 color = ImGui::GetColorU32(ImVec4(c.r * 0.85f + 0.1f, c.g * 0.85f + 0.1f, c.b * 0.85f + 0.1f, 0.75f * alpha)), strong = Blend(color | 0xFF000000u, alpha);
            const float top = y + 3.5f * s, bottom = y + row - 3.5f * s;
            const float from = e.startDelay, to = e.emitTime > 0.0f ? std::min(e.startDelay + e.emitTime, m_system->duration) : m_system->duration;
            if (e.spawnRate > 0.0f || e.spawnPerMeter > 0.0f || e.rendererType == VfxRendererType::Ribbon || (e.rendererType == VfxRendererType::Beam && e.beamContinuous))
                draw->AddRectFilled(ImVec2(xOf(from), top), ImVec2(std::max(xOf(to), xOf(from) + 2.0f), bottom), color, 3.0f * s);
            for (const VfxBurst& b : e.bursts) {
                const int cycles = b.cycles > 0 ? std::min(b.cycles, 200) : 200;
                for (int k = 0; k < cycles; ++k) {
                    const float t = from + b.time + static_cast<float>(k) * std::max(b.interval, 0.01f);
                    if (t > to) break;
                    const float x = xOf(t);
                    draw->AddRectFilledMultiColor(ImVec2(x, top), ImVec2(std::min(xOf(t + LongestLife(e)), right), bottom), Blend(color, 0.7f), Blend(color, 0.0f), Blend(color, 0.0f), Blend(color, 0.7f));
                    draw->AddRectFilled(ImVec2(x - 1.0f * s, top - 1.0f * s), ImVec2(x + 2.0f * s, bottom + 1.0f * s), strong, 1.0f);
                }
            }
            if (!SpawnsItself(e)) draw->AddText(nullptr, fontSize, ImVec2(left + 3.0f * s, y + (row - fontSize) * 0.5f), Blend(dim, 0.8f), "spawned by another layer");
        }
        const float x = xOf(Cursor());
        const ImU32 head = IM_COL32(255, 190, 80, 255);
        draw->AddLine(ImVec2(x, min.y + 6.0f * s), ImVec2(x, min.y + std::max(tall, ruler + row)), head, 1.5f * s);
        draw->AddTriangleFilled(ImVec2(x - 5.0f * s, min.y + 2.0f * s), ImVec2(x + 5.0f * s, min.y + 2.0f * s), ImVec2(x, min.y + 10.0f * s), head);
    }
    ImGui::EndChild();
}

} // namespace velvet

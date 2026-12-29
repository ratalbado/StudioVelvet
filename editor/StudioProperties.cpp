// StudioApp: the Properties panel. Shows the Instance that was selected last; changes go to every
// selected Instance that has the same property.

#include "editor/StudioApp.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <type_traits>

#include <glm/gtc/type_ptr.hpp>

#include <imgui_internal.h>
#include <imgui_stdlib.h>

#include "engine/core/Paths.hpp"
#include "engine/vfx/VfxSerializer.hpp"
#include "engine/ecs/AeroShowcase.hpp"
#include "engine/scene/SceneSerializer.hpp"
#include "engine/core/Json.hpp"
#include "engine/core/Paths.hpp"

namespace velvet {

namespace {

constexpr const char* kDragDropAssetPayload = "VELVET_ASSET_PATH";

bool EditColor(glm::vec3& v) { return ImGui::ColorEdit3("##v", glm::value_ptr(v), ImGuiColorEditFlags_DisplayHex); }
bool EditBool(bool& v) { return ToggleSwitch("##v", v); }

bool AssetPathMatchesKind(const std::string& path, AssetKind kind) {
    std::string low = path;
    for (char& c : low) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    switch (kind) {
        case AssetKind::Audio:     return low.ends_with(".wav") || low.ends_with(".mp3") || low.ends_with(".ogg") || low.ends_with(".flac");
        case AssetKind::Model:     return low.ends_with(".glb") || low.ends_with(".gltf");
        case AssetKind::VfxPreset: return low.ends_with(".vfx.json");
        case AssetKind::Ui:        return low.ends_with(".rml") || low.ends_with(".rcss");
        case AssetKind::Script:    return low.ends_with(".lua") || low.ends_with(".luau");
        case AssetKind::Shader:    return low.ends_with(".vert") || low.ends_with(".frag") || low.ends_with(".glsl");
        case AssetKind::Texture:   return low.ends_with(".png") || low.ends_with(".jpg") || low.ends_with(".jpeg") || low.ends_with(".tga") || low.ends_with(".bmp");
    }
    return false;
}

} // namespace
#include "LightingStudio.inl"

// Zero-path Asset Picker: dropdown of project assets by clean display name + drag-drop target + 1-click Import button.
bool StudioApp::DrawAssetPicker(std::string& value, AssetKind kind, bool allowBuiltIns) {
    const float s = UiScale();
    const bool canDialog = HasFileDialogs() && m_project.IsOpen();
    const float btnW = canDialog ? (ImGui::GetFrameHeight() + 4.0f * s) : 0.0f;
    const float comboW = std::max(60.0f * s, ImGui::CalcItemWidth() - btnW);

    bool changed = false;
    const std::string preview = AssetDisplayName(value);

    ImGui::SetNextItemWidth(comboW);
    if (ImGui::BeginCombo("##v", preview.c_str(), ImGuiComboFlags_HeightLarge)) {
        static std::string pickerFilter;
        if (ImGui::IsWindowAppearing()) pickerFilter.clear();
        const auto assets = m_project.IsOpen() ? ListProjectAssets(m_project.Root(), kind) : std::vector<std::string>{};
        if (assets.size() > 8) {
            ImGui::SetNextItemWidth(-1.0f);
            ImGui::InputTextWithHint("##Filter", "Search...", &pickerFilter);
            ImGui::Separator();
        }

        if (ImGui::Selectable("None", value.empty())) {
            value.clear();
            changed = true;
        }

        if (allowBuiltIns && kind == AssetKind::Model) {
            if (ImGui::Selectable("Built-in Hero", value == "__procedural_hero__")) {
                value = "__procedural_hero__";
                changed = true;
            }
        }
        if (allowBuiltIns && kind == AssetKind::VfxPreset) {
            const VfxBuiltinPreset* current = FindVfxBuiltinPreset(value);
            for (const VfxBuiltinPreset& preset : VfxBuiltinPresets()) {
                if (!pickerFilter.empty() && !ContainsText(preset.title, pickerFilter) && !ContainsText(preset.name, pickerFilter)) continue;
                if (ImGui::Selectable((std::string("Built-in ") + preset.name).c_str(), current == &preset)) { value = preset.name; changed = true; }
                if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", preset.title);
            }
        }

        if (!assets.empty()) ImGui::Separator();
        for (size_t i = 0; i < assets.size(); ++i) {
            const std::string& rel = assets[i];
            const std::string display = AssetDisplayName(rel);
            if (!pickerFilter.empty() && !ContainsText(display, pickerFilter) && !ContainsText(rel, pickerFilter)) continue;
            ImGui::PushID(static_cast<int>(i));
            const bool selected = (value == rel) || (!value.empty() && ResolveAssetPath(value, kind) == rel);
            if (kind == AssetKind::Audio) {
                if (IconButton("PlayItem", Icon::Play, "Preview sound")) {
                    m_audio.PlayOneShot(&ActiveWorld(), rel);
                }
                ImGui::SameLine();
            }
            if (ImGui::Selectable(display.c_str(), selected)) {
                value = rel;
                changed = true;
            }
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", rel.c_str());
            ImGui::PopID();
        }

        if (canDialog) {
            ImGui::Separator();
            if (ImGui::Selectable("+ Import new file from PC...")) {
                const auto picked = PickAssetFile(kind);
                if (!picked.empty()) {
                    const std::string imported = ImportFile(picked, AssetFolder(kind));
                    if (!imported.empty()) {
                        value = imported;
                        changed = true;
                    }
                }
            }
        }
        ImGui::EndCombo();
    }

    if (ImGui::IsItemHovered()) {
        if (value.empty()) ImGui::SetTooltip("Pick an asset, drop from Asset Browser, or click the folder button to import");
        else ImGui::SetTooltip("%s\n(Click to change or drop from Asset Browser)", value.c_str());
    }

    // Drag-and-drop from Asset Browser directly onto this property!
    if (ImGui::BeginDragDropTarget()) {
        if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload(kDragDropAssetPayload)) {
            const std::string dropped(static_cast<const char*>(payload->Data));
            if (AssetPathMatchesKind(dropped, kind)) {
                value = dropped;
                changed = true;
            }
        }
        ImGui::EndDragDropTarget();
    }

    if (canDialog) {
        ImGui::SameLine(0.0f, 4.0f * s);
        if (IconButton("ImportBtn", Icon::Folder, "Import from PC & assign")) {
            const auto picked = PickAssetFile(kind);
            if (!picked.empty()) {
                const std::string imported = ImportFile(picked, AssetFolder(kind));
                if (!imported.empty()) {
                    value = imported;
                    changed = true;
                }
            }
        }
    }
    return changed;
}

bool StudioApp::BeginPropertyGroup(const char* title, std::initializer_list<const char*> rows, bool open) {
    const bool filtering = !m_propertyFilter.empty();
    if (filtering) {
        const bool any = ContainsText(title, m_propertyFilter) || std::any_of(rows.begin(), rows.end(), [&](const char* r) { return ContainsText(r, m_propertyFilter); });
        if (!any) return false;
        ImGui::SetNextItemOpen(true);
    }
    ImGui::PushFont(m_fonts.bold, 0.0f);
    const bool visible = ImGui::CollapsingHeader(title, open ? ImGuiTreeNodeFlags_DefaultOpen : 0);
    ImGui::PopFont();
    m_groupMatches = filtering && ContainsText(title, m_propertyFilter);
    if (!visible) return false;
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(6.0f * UiScale(), 3.0f * UiScale()));
    if (!ImGui::BeginTable(title, 2, ImGuiTableFlags_RowBg | ImGuiTableFlags_Resizable | ImGuiTableFlags_NoSavedSettings)) { ImGui::PopStyleVar(); return false; }
    ImGui::TableSetupColumn("Name", ImGuiTableColumnFlags_WidthStretch, 0.40f);
    ImGui::TableSetupColumn("Value", ImGuiTableColumnFlags_WidthStretch, 0.60f);
    return true;
}

void StudioApp::EndPropertyGroup() {
    ImGui::EndTable();
    ImGui::PopStyleVar();
    ImGui::Spacing();
}

bool StudioApp::BeginPropertyRow(const char* label, bool mixed) {
    if (!m_propertyFilter.empty() && !m_groupMatches && !ContainsText(label, m_propertyFilter)) return false;
    ImGui::TableNextRow();
    ImGui::TableNextColumn();
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(label);
    if (ImGui::IsItemHovered() && ImGui::CalcTextSize(label).x > ImGui::GetColumnWidth()) ImGui::SetTooltip("%s", label);
    if (mixed) {
        ImGui::SameLine(0.0f, 4.0f * UiScale());
        ImGui::TextDisabled("*");
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("The selected Instances have different values");
    }
    ImGui::TableNextColumn();
    ImGui::PushID(label);
    ImGui::SetNextItemWidth(-(ImGui::GetFrameHeight() + 2.0f * UiScale())); // Room for the reset button
    ImGui::PushItemFlag(ImGuiItemFlags_MixedValue, mixed);
    return true;
}

bool StudioApp::EndPropertyRow(bool canReset, const char* label) {
    ImGui::PopItemFlag();
    bool reset = false;
    if (canReset) {
        ImGui::SameLine();
        ImGui::SetCursorPosX(ImGui::GetCursorPosX() + std::max(ImGui::GetContentRegionAvail().x - ImGui::GetFrameHeight(), 0.0f));
        reset = IconButton("Reset", Icon::Reset, "Back to the default", false, ImGui::GetColorU32(ImGuiCol_TextDisabled));
        if (reset) m_editName = std::string("Reset ") + label;
    }
    ImGui::PopID();
    return reset;
}

template <typename C, typename T, typename Draw>
bool StudioApp::PropertyRow(const char* label, T C::*member, Draw&& draw) {
    World& w = ActiveWorld();
    const entt::entity primary = Selected();
    T value = w.Registry().get<C>(primary).*member;
    const T before = value, standard = C{}.*member;

    std::vector<entt::entity> targets{primary};
    bool mixed = false;
    if (m_selection.Count() > 1) {
        for (const entt::entity e : m_selection.Entities(w)) {
            const C* other = e == primary ? nullptr : w.Registry().try_get<C>(e);
            if (!other || LockedByTeammate(e)) continue;
            targets.push_back(e);
            mixed |= other->*member != before;
        }
    }
    if (!BeginPropertyRow(label, mixed)) return false;
    bool changed = draw(value);
    bool whole = true; // Or only the numbers that were changed
    if constexpr (std::is_same_v<C, TransformComponent> && std::is_same_v<T, glm::vec3>) whole = false;
    if (changed) m_editName = std::string("Change ") + label;
    if (EndPropertyRow(mixed || before != standard, label)) { value = standard; changed = whole = true; }
    if (!changed) return false;

    for (const entt::entity e : targets) {
        T& field = w.Registry().get<C>(e).*member;
        if constexpr (std::is_same_v<T, glm::vec3>) {
            for (int i = 0; i < 3; ++i) if (whole || value[i] != before[i]) field[i] = value[i];
        } else {
            field = value;
        }
    }
    return true;
}

// -----------------------------------------------------------------------------

void StudioApp::DrawPropertiesPanel() {
    if (!BeginPanel("Properties")) { ImGui::End(); return; }
    m_fieldsHovered |= ImGui::IsWindowHovered(ImGuiHoveredFlags_RootAndChildWindows | ImGuiHoveredFlags_AllowWhenBlockedByActiveItem);
    World& w = ActiveWorld();
    if (m_selection.Version() != m_propertiesShown) {
        // A text field still in use would put its text into the newly selected Instance
        m_propertiesShown = m_selection.Version();
        ImGuiContext& g = *ImGui::GetCurrentContext();
        if (g.ActiveIdWindow && g.ActiveIdWindow->RootWindow == ImGui::GetCurrentWindow()->RootWindow) ImGui::ClearActiveID();
        g.InputTextDeactivatedState.ID = 0;
    }
    const entt::entity entity = Selected();
    if (!w.IsValid(entity)) {
        ImGui::TextDisabled("Select something to see its properties.");
        ImGui::End();
        return;
    }

    const auto& inst = w.Registry().get<InstanceComponent>(entity);
    ImGui::AlignTextToFramePadding();
    IconText(IconFor(inst.classType), ImGui::GetColorU32(IconColor(inst.classType, m_themes.Current().IsLight())));
    ImGui::PushFont(m_fonts.bold, 0.0f);
    if (m_selection.Count() > 1) ImGui::Text("%zu selected", m_selection.Count()); else ImGui::TextUnformatted(inst.name.c_str());
    ImGui::PopFont();
    ImGui::SameLine();
    ImGui::TextDisabled("%s", ClassTypeToString(inst.classType));
    SearchField("Properties", "Search", m_propertyFilter, -1.0f);

    const CollabUser* lockedBy = LockedByTeammate(entity);
    if (lockedBy) ImGui::TextColored(ImVec4(lockedBy->color.r, lockedBy->color.g, lockedBy->color.b, 1.0f), "%s is editing this", lockedBy->name.c_str());
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
    if (ImGui::BeginChild("Rows")) {
        ImGui::PopStyleVar();
        ImGui::BeginDisabled(lockedBy != nullptr);
        ImGui::PushID(reinterpret_cast<const void*>(static_cast<uintptr_t>(w.GetUuid(entity)))); // Fields of different Instances never mix
        DrawPropertyRows(w, entity);
        ImGui::PopID();
        ImGui::EndDisabled();
    } else {
        ImGui::PopStyleVar();
    }
    ImGui::EndChild();
    ImGui::End();
}

void StudioApp::DrawPropertyRows(World& w, entt::entity entity) {
    auto& reg = w.Registry();
    const float s = UiScale();
    auto number = [](float speed, float low, float high, const char* format = "%.2f") {
        return [=](float& v) { return ImGui::DragFloat("##v", &v, speed, low, high, format, ImGuiSliderFlags_AlwaysClamp); };
    };
    auto slider = [](float low, float high, const char* format = "%.2f") {
        return [=](float& v) { return ImGui::SliderFloat("##v", &v, low, high, format, ImGuiSliderFlags_AlwaysClamp); };
    };
    auto each = [&](auto&& fn) { for (const entt::entity e : m_selection.Entities(w)) if (!LockedByTeammate(e)) fn(e); };

    // --- Data ---
    if (BeginPropertyGroup("Data", {"Name", "ClassName", "Parent"})) {
        const bool fixed = w.IsProtectedService(entity);
        if (BeginPropertyRow("Name")) {
            std::string name = reg.get<InstanceComponent>(entity).name;
            ImGui::BeginDisabled(fixed);
            if (ImGui::InputText("##v", &name) && !fixed) {
                each([&](entt::entity e) { if (!w.IsProtectedService(e)) reg.get<InstanceComponent>(e).name = name; });
                m_editName = "Rename";
            }
            ImGui::EndDisabled();
            EndPropertyRow(false, "Name");
        }
        if (BeginPropertyRow("ClassName")) { ImGui::TextDisabled("%s", ClassTypeToString(reg.get<InstanceComponent>(entity).classType)); EndPropertyRow(false, "ClassName"); }
        if (BeginPropertyRow("Parent")) {
            const entt::entity parent = reg.get<HierarchyComponent>(entity).parent;
            ImGui::TextDisabled("%s", w.IsValid(parent) ? reg.get<InstanceComponent>(parent).name.c_str() : "None");
            EndPropertyRow(false, "Parent");
        }
        EndPropertyGroup();
    }

    // --- Transform ---
    if (reg.any_of<LightComponent, PartComponent, MeshPartComponent, VfxSystemComponent, SoundComponent, TerrainComponent>(entity) && reg.all_of<TransformComponent>(entity) &&
        BeginPropertyGroup("Transform", {"Position", "Rotation", "Size"}))
    {
        auto vector = [](float speed, float low = 0.0f, float high = 0.0f) {
            return [=](glm::vec3& v) { return ImGui::DragFloat3("##v", glm::value_ptr(v), speed, low, high, "%.2f", low < high ? ImGuiSliderFlags_AlwaysClamp : 0); };
        };
        bool moved = PropertyRow("Position", &TransformComponent::position, vector(0.1f));

        // Angles as they were typed. The same rotation can be written in several ways, and reading
        // it back after every change would make the numbers jump.
        const glm::quat rotation = reg.get<TransformComponent>(entity).rotation;
        if (m_angleOwner != w.GetUuid(entity) || std::abs(glm::dot(rotation, m_angleRotation)) < 0.999999f) {
            m_angleOwner = w.GetUuid(entity);
            m_angles = reg.get<TransformComponent>(entity).GetEulerDegrees();
            for (int i = 0; i < 3; ++i) m_angles[i] = std::round(m_angles[i] * 1000.0f) / 1000.0f + 0.0f; // No -0.00
        }
        m_angleRotation = rotation;
        if (!reg.all_of<TerrainComponent>(entity) && BeginPropertyRow("Rotation")) { // A Terrain always lies flat
            const glm::vec3 before = m_angles;
            bool changed = ImGui::DragFloat3("##v", glm::value_ptr(m_angles), 0.5f, 0.0f, 0.0f, "%.2f");
            if (changed) m_editName = "Change Rotation";
            const bool reset = EndPropertyRow(std::abs(rotation.w) < 0.999999f, "Rotation");
            if (reset) m_angles = glm::vec3(0.0f);
            if (changed || reset) {
                each([&](entt::entity e) {
                    auto* tr = reg.try_get<TransformComponent>(e);
                    if (!tr) return;
                    glm::vec3 angles = e == entity || reset ? m_angles : tr->GetEulerDegrees();
                    for (int i = 0; i < 3; ++i) if (m_angles[i] != before[i]) angles[i] = m_angles[i];
                    tr->SetEulerDegrees(angles);
                });
                m_angleRotation = reg.get<TransformComponent>(entity).rotation;
                moved = true;
            }
        }
        bool sized = false;
        if (reg.all_of<PartComponent>(entity)) sized = PropertyRow("Size", &TransformComponent::size, vector(0.1f, 0.05f, 2048.0f));
        if (moved || sized) {
            each([&](entt::entity e) {
                if (!reg.all_of<TransformComponent>(e)) return;
                w.MarkTransformDirty(e);
                if (m_isPlaying && reg.all_of<PhysicsBodyComponent>(e)) m_physics.SyncEntityTransform(w, e, sized);
            });
        }
        EndPropertyGroup();
    }

    // --- Terrain ---
    if (reg.all_of<TerrainComponent>(entity) && BeginPropertyGroup("Terrain", {"WorldSize", "MaxHeight", "WaterEnabled", "WaterLevel", "Detail"})) {
        const auto& terrain = reg.get<TerrainComponent>(entity);
        PropertyRow("WorldSize", &TerrainComponent::worldSize, number(1.0f, kMinTerrainSize, kMaxTerrainSize));
        PropertyRow("MaxHeight", &TerrainComponent::maxHeight, number(0.5f, kMinTerrainHeight, kMaxTerrainHeight));
        PropertyRow("WaterEnabled", &TerrainComponent::waterEnabled, [](bool& v) { return ImGui::Checkbox("##v", &v); });
        const float bottom = w.GetWorldMatrix(entity)[3].y;
        PropertyRow("WaterLevel", &TerrainComponent::waterLevel, slider(bottom, bottom + terrain.maxHeight));
        if (BeginPropertyRow("Detail")) {
            const int side = terrain.grid ? terrain.grid->Resolution() : 0;
            ImGui::TextDisabled("%d x %d, %.2f apart", side, side, terrain.worldSize / static_cast<float>(std::max(side - 1, 1)));
            EndPropertyRow(false, "Detail");
        }
        EndPropertyGroup();
    }

    // --- Appearance ---
    if (reg.all_of<PartComponent>(entity) && BeginPropertyGroup("Appearance", {"Color", "Shape", "Vertex Shader", "Fragment Shader"})) {
        PropertyRow("Color", &PartComponent::color, EditColor);
        PropertyRow("Shape", &PartComponent::shape, [](int& v) {
            const char* shapes[] = {"Ball", "Block", "Cylinder", "Wedge"};
            int idx = std::clamp(v, 0, 3);
            if (!ImGui::Combo("##v", &idx, shapes, 4)) return false;
            v = idx;
            return true;
        });
        PropertyRow("Vertex Shader", &PartComponent::customVertPath, [&](std::string& v) { return DrawAssetPicker(v, AssetKind::Shader); });
        PropertyRow("Fragment Shader", &PartComponent::customFragPath, [&](std::string& v) { return DrawAssetPicker(v, AssetKind::Shader); });
        EndPropertyGroup();
    }
    if (reg.all_of<MeshPartComponent>(entity) && BeginPropertyGroup("Appearance", {"Mesh", "MeshPath"})) {
        if (PropertyRow("Mesh", &MeshPartComponent::meshPath, [&](std::string& v) { return DrawAssetPicker(v, AssetKind::Model, true); })) {
            each([&](entt::entity e) {
                if (auto* mp = reg.try_get<MeshPartComponent>(e)) {
                    m_anim.ReloadMesh(mp->meshPath);
                    if (auto* anim = reg.try_get<AnimatorComponent>(e)) anim->currentClip.clear();
                    if (m_isPlaying) m_physics.SyncEntityTransform(w, e, true);
                }
            });
        }
        EndPropertyGroup();
    }
    if(reg.all_of<LightComponent>(entity) && BeginPropertyGroup("Light",{
#define FIELD(T,m,N,g,lo,hi,d) #N,
#include "engine/ecs/Light.inc"
#undef FIELD
    })){
#define FIELD(T,m,N,g,lo,hi,d) PropertyRow(#N,&LightComponent::m,[](T& v){return DrawValue(#N,v,lo,hi);});
#include "engine/ecs/Light.inc"
#undef FIELD
        EndPropertyGroup();
    }
    if(reg.all_of<PartComponent>(entity) && BeginPropertyGroup("Surface",{
#define FIELD(T,m,N,g,lo,hi,d) #N,
#include "engine/ecs/Surface.inc"
#undef FIELD
    })){
        // Choosing a material sets all the values under it, for every selected Part
#define FIELD(T,m,N,g,lo,hi,d) if (PropertyRow(#N,&PartComponent::m,[](T& v){return DrawValue(#N,v,lo,hi);}) && !std::strcmp(#N,"Material")) \
        each([&](entt::entity e) { if (auto* p = reg.try_get<PartComponent>(e)) ApplyMaterial(*p, FindMaterial(p->material)); });
#include "engine/ecs/Surface.inc"
#undef FIELD
        EndPropertyGroup();
    }
    if(reg.all_of<LightingComponent>(entity)){
        if(ImGui::Button("Open Lighting Studio",ImVec2(-1,0))) m_showLighting=true;
        for(int section=1;section<int(std::size(groups));++section){
            if(!BeginPropertyGroup(groups[section],{
#define FIELD(T,m,N,g,lo,hi,d) #N,
#include "engine/ecs/Lighting.inc"
#undef FIELD
            },false)) continue;
#define FIELD(T,m,N,g,lo,hi,d) if(section==g && PropertyRow(#N,&LightingComponent::m,[](T& v){return DrawValue(#N,v,lo,hi);})) AfterEdit(reg.get<LightingComponent>(entity),#N);
#include "engine/ecs/Lighting.inc"
#undef FIELD
            EndPropertyGroup();
        }
    }

    // --- Physics ---
    if (reg.all_of<PhysicsBodyComponent>(entity) && BeginPropertyGroup("Physics", {"Anchored", "CanCollide", "Friction", "Bounciness"})) {
        using P = PhysicsBodyComponent;
        bool changed = PropertyRow("Anchored", &P::anchored, EditBool);
        changed |= PropertyRow("CanCollide", &P::canCollide, EditBool);
        changed |= PropertyRow("Friction", &P::friction, slider(0.0f, 2.0f));
        changed |= PropertyRow("Bounciness", &P::restitution, slider(0.0f, 1.0f));
        if (changed && m_isPlaying) each([&](entt::entity e) { if (reg.all_of<P>(e)) m_physics.SyncEntityPhysicsProps(w, e); });
        EndPropertyGroup();
    }

    // --- Behavior ---
    if (reg.all_of<PartComponent>(entity) && BeginPropertyGroup("Behavior", {"Locked"})) {
        PropertyRow("Locked", &PartComponent::locked, EditBool);
        EndPropertyGroup();
    }
    if (reg.all_of<AnimatorComponent>(entity) && BeginPropertyGroup("Behavior", {"Animation", "Speed", "Looped"})) {
        auto& anim = reg.get<AnimatorComponent>(entity);
        if (BeginPropertyRow("Animation")) {
            if (ImGui::BeginCombo("##v", anim.currentClip.empty() ? "None" : anim.currentClip.c_str())) {
                for (const std::string& clip : m_anim.GetAnimations(w, entity)) {
                    if (ImGui::Selectable(clip.c_str(), clip == anim.currentClip)) { m_anim.PlayAnimation(w, entity, clip, 0.25f, anim.speed, anim.looped); m_editName = "Change Animation"; }
                }
                ImGui::EndCombo();
            }
            EndPropertyRow(false, "Animation");
        }
        PropertyRow("Speed", &AnimatorComponent::speed, slider(0.0f, 3.0f, "%.2fx"));
        PropertyRow("Looped", &AnimatorComponent::looped, EditBool);
        EndPropertyGroup();
    }
    if (reg.all_of<SoundComponent>(entity) && BeginPropertyGroup("Behavior", {"Audio", "AudioPath", "Group", "Volume", "Pitch", "Looped", "PlayOnStart", "Spatial3D", "MinDistance", "MaxDistance"})) {
        using A = SoundComponent;
        if (m_propertyFilter.empty() && BeginPropertyRow("Preview")) {
            if (IconButton("Play", Icon::Play, "Play")) m_audio.Play(w, entity);
            ImGui::SameLine(); if (IconButton("Pause", Icon::Pause, "Pause")) m_audio.Pause(w, entity);
            ImGui::SameLine(); if (IconButton("Stop", Icon::Stop, "Stop")) m_audio.Stop(w, entity);
            EndPropertyRow(false, "Preview");
        }
        PropertyRow("Audio", &A::audioPath, [&](std::string& v) { return DrawAssetPicker(v, AssetKind::Audio); });
        PropertyRow("Group", &A::group, [](std::string& v) {
            const char* groups[] = {"BGM", "SFX", "Voice"};
            int index = v == "BGM" ? 0 : v == "Voice" ? 2 : 1;
            if (!ImGui::Combo("##v", &index, groups, 3)) return false;
            v = groups[index];
            return true;
        });
        PropertyRow("Volume", &A::volume, slider(0.0f, 2.0f));
        PropertyRow("Pitch", &A::pitch, slider(0.25f, 3.0f, "%.2fx"));
        PropertyRow("Looped", &A::looped, EditBool);
        PropertyRow("PlayOnStart", &A::playOnStart, EditBool);
        PropertyRow("Spatial3D", &A::spatial3D, EditBool);
        if (reg.get<A>(entity).spatial3D) {
            PropertyRow("MinDistance", &A::minDistance, number(0.25f, 0.1f, 100.0f));
            PropertyRow("MaxDistance", &A::maxDistance, number(0.5f, 0.5f, 500.0f));
        }
        EndPropertyGroup();
    }
    if (reg.all_of<SoundServiceComponent>(entity) && BeginPropertyGroup("Behavior", {"MasterVolume", "BGMVolume", "SFXVolume", "VoiceVolume"})) {
        PropertyRow("MasterVolume", &SoundServiceComponent::masterVolume, slider(0.0f, 2.0f));
        PropertyRow("BGMVolume", &SoundServiceComponent::bgmVolume, slider(0.0f, 2.0f));
        PropertyRow("SFXVolume", &SoundServiceComponent::sfxVolume, slider(0.0f, 2.0f));
        PropertyRow("VoiceVolume", &SoundServiceComponent::voiceVolume, slider(0.0f, 2.0f));
        EndPropertyGroup();
    }
    if (reg.all_of<ScreenGuiComponent>(entity) && BeginPropertyGroup("Behavior", {"Document", "DocumentPath", "Enabled", "ZIndex"})) {
        if (PropertyRow("Document", &ScreenGuiComponent::documentPath, [&](std::string& v) { return DrawAssetPicker(v, AssetKind::Ui); })) {
            m_ui.ReloadAll(w);
        }
        PropertyRow("Enabled", &ScreenGuiComponent::enabled, EditBool);
        PropertyRow("ZIndex", &ScreenGuiComponent::zIndex, [](int& v) { return ImGui::DragInt("##v", &v, 1.0f, -100, 100, "%d", ImGuiSliderFlags_AlwaysClamp); });
        if (m_propertyFilter.empty() && BeginPropertyRow("")) {
            if (ImGui::Button("Reload UI files")) m_ui.ReloadAll(w);
            EndPropertyRow(false, "");
        }
        EndPropertyGroup();
    }
    if (reg.all_of<ScriptComponent>(entity)) {
        const bool isModule = reg.get<InstanceComponent>(entity).classType == ClassType::ModuleScript;
        if (BeginPropertyGroup("Behavior", isModule ? std::initializer_list<const char*>{"Script File", "External File"} : std::initializer_list<const char*>{"Enabled", "Script File", "External File"})) {
            if (!isModule) PropertyRow("Enabled", &ScriptComponent::enabled, EditBool);
            PropertyRow("Script File", &ScriptComponent::filePath, [&](std::string& v) { return DrawAssetPicker(v, AssetKind::Script); });
            if (m_propertyFilter.empty() && BeginPropertyRow("")) {
                if (ImGui::Button("Open in Script Editor")) { m_activeScript = entity; m_activeFile = -1; m_focusScriptEditor = true; }
                EndPropertyRow(false, "");
            }
            EndPropertyGroup();
        }
    }
    if (auto* vfx = reg.try_get<VfxSystemComponent>(entity)) DrawVfxInspector(w, entity, *vfx);

    // --- CollectionService Tags ---
    if (!w.IsProtectedService(entity)) {
        auto* tc = reg.try_get<TagsComponent>(entity);
        if (BeginPropertyGroup("Tags", {"Tags", "CollectionService"}, tc != nullptr && !tc->tags.empty())) {
        if (BeginPropertyRow("Tags")) {
            if (tc && !tc->tags.empty()) {
                std::string toRemove;
                for (size_t i = 0; i < tc->tags.size(); ++i) {
                    if (i > 0) ImGui::SameLine();
                    ImGui::PushID(static_cast<int>(i));
                    if (ImGui::SmallButton((tc->tags[i] + " x").c_str())) toRemove = tc->tags[i];
                    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Remove tag '%s'", tc->tags[i].c_str());
                    ImGui::PopID();
                }
                if (!toRemove.empty()) {
                    each([&](entt::entity e) {
                        if (auto* t = reg.try_get<TagsComponent>(e)) {
                            t->tags.erase(std::remove(t->tags.begin(), t->tags.end(), toRemove), t->tags.end());
                        }
                    });
                    m_editName = "Remove Tag";
                }
            } else {
                ImGui::TextDisabled("None");
            }
            EndPropertyRow(false, "Tags");
        }
        if (BeginPropertyRow("Add Tag")) {
            static std::string newTag;
            ImGui::SetNextItemWidth(-(ImGui::GetFrameHeight() + 6.0f * s));
            bool add = ImGui::InputTextWithHint("##NewTag", "e.g. Enemy", &newTag, ImGuiInputTextFlags_EnterReturnsTrue);
            ImGui::SameLine();
            add |= IconButton("AddTagBtn", Icon::Plus, "Add CollectionService tag");
            if (add && !newTag.empty()) {
                const std::string tagToAdd = newTag;
                each([&](entt::entity e) {
                    auto& t = reg.get_or_emplace<TagsComponent>(e);
                    if (std::find(t.tags.begin(), t.tags.end(), tagToAdd) == t.tags.end()) {
                        t.tags.push_back(tagToAdd);
                    }
                });
                newTag.clear();
                m_editName = "Add Tag";
            }
            EndPropertyRow(false, "Add Tag");
        }
        EndPropertyGroup();
        }
    }

    ImGui::Dummy(ImVec2(1.0f, 8.0f * s));
}

void StudioApp::DrawVfxInspector(World& w, entt::entity entity, VfxSystemComponent& vfx) {
    if (BeginPropertyGroup("Look", {"Size", "Speed", "Amount", "Brightness", "Tint", "TintStrength"})) {
        const auto times = [](float low, float high) {
            return [=](float& v) { return ImGui::DragFloat("##v", &v, 0.01f, low, high, "%.2fx", ImGuiSliderFlags_AlwaysClamp); };
        };
        PropertyRow("Size", &VfxSystemComponent::sizeScale, times(0.05f, 20.0f));
        PropertyRow("Speed", &VfxSystemComponent::speedScale, times(0.0f, 10.0f));
        PropertyRow("Amount", &VfxSystemComponent::amountScale, times(0.0f, 20.0f));
        PropertyRow("Brightness", &VfxSystemComponent::brightness, times(0.0f, 20.0f));
        if (PropertyRow("Tint", &VfxSystemComponent::tint, EditColor)) { // A color must show, and without one it has its own colors again
            for (const entt::entity e : m_selection.Entities(w)) {
                auto* c = w.Registry().try_get<VfxSystemComponent>(e);
                if (!c || LockedByTeammate(e)) continue;
                if (c->tint == glm::vec3(1.0f)) c->tintStrength = 0.0f;
                else if (c->tintStrength <= 0.0f) c->tintStrength = 1.0f;
            }
        }
        PropertyRow("TintStrength", &VfxSystemComponent::tintStrength, [](float& v) { return ImGui::SliderFloat("##v", &v, 0.0f, 1.0f, "%.2f", ImGuiSliderFlags_AlwaysClamp); });
        EndPropertyGroup();
    }
    if (BeginPropertyGroup("Behavior", {"Looping", "Duration", "AttachBone", "Preset"})) {
        if (m_propertyFilter.empty() && BeginPropertyRow("Preview")) {
            if (IconButton("Play", vfx.playing ? Icon::Pause : Icon::Play, vfx.playing ? "Pause" : "Play")) { if (vfx.playing) m_vfx.Stop(w, entity); else m_vfx.Play(w, entity); }
            ImGui::SameLine(); if (IconButton("Burst", Icon::Vfx, "Burst")) m_vfx.Burst(w, entity, 24);
            ImGui::SameLine(); if (IconButton("Restart", Icon::Refresh, "Start again")) m_vfx.Reset(w, entity);
            ImGui::SameLine(); ImGui::TextDisabled("%d", m_vfx.GetTotalActiveParticles(w, entity));
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("Particles alive");
            EndPropertyRow(false, "Preview");
        }
        PropertyRow("Looping", &VfxSystemComponent::looping, EditBool);
        PropertyRow("Duration", &VfxSystemComponent::duration, [](float& v) { return ImGui::DragFloat("##v", &v, 0.1f, 0.1f, 30.0f, "%.2f s", ImGuiSliderFlags_AlwaysClamp); });
        const entt::entity parent = w.Registry().get<HierarchyComponent>(entity).parent;
        const auto bones = w.IsValid(parent) ? m_anim.GetBoneNames(w, parent) : std::vector<std::string>{};
        PropertyRow("AttachBone", &VfxSystemComponent::attachBone, [&](std::string& v) {
            if (bones.empty()) return ImGui::InputTextWithHint("##v", "e.g. WeaponTip", &v);
            bool changed = false;
            if (ImGui::BeginCombo("##v", v.empty() ? "None" : v.c_str())) {
                if (ImGui::Selectable("None", v.empty())) { v.clear(); changed = true; }
                for (const std::string& bone : bones) if (ImGui::Selectable(bone.c_str(), bone == v)) { v = bone; changed = true; }
                ImGui::EndCombo();
            }
            return changed;
        });
        if (PropertyRow("Preset", &VfxSystemComponent::presetPath, [&](std::string& v) { return DrawAssetPicker(v, AssetKind::VfxPreset, true); })) {
            VfxSystemComponent loaded;
            if (!vfx.presetPath.empty() && LoadVfxPresetFile(vfx.presetPath, loaded)) {
                loaded.attachBone = vfx.attachBone;
                vfx = std::move(loaded);
                m_selectedEmitterIdx = 0;
                m_vfx.Reset(w, entity);
                m_editName = "Change VFX Preset";
            }
        }
        if (m_propertyFilter.empty() && BeginPropertyRow("")) {
            if (ImGui::Button("Open VFX Studio")) m_vfxStudio.Open(w.GetUuid(entity));
            EndPropertyRow(false, "");
        }
        EndPropertyGroup();
    }

    if (vfx.emitters.empty() || !BeginPropertyGroup("Emitters", {"Glow", "SpawnRate"})) return;
    for (int i = 0; i < static_cast<int>(vfx.emitters.size()); ++i) {
        VfxEmitterConfig& e = vfx.emitters[static_cast<size_t>(i)];
        ImGui::PushID(i);
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        ImGui::AlignTextToFramePadding();
        if (ImGui::Selectable(e.name.empty() ? "(no name)" : e.name.c_str(), i == m_selectedEmitterIdx, ImGuiSelectableFlags_AllowOverlap)) m_selectedEmitterIdx = i;
        ImGui::TableNextColumn();
        if (EditBool(e.enabled)) m_editName = "Change emitter";
        ImGui::PopID();
    }
    m_selectedEmitterIdx = std::clamp(m_selectedEmitterIdx, 0, static_cast<int>(vfx.emitters.size()) - 1);
    VfxEmitterConfig& e = vfx.emitters[static_cast<size_t>(m_selectedEmitterIdx)];
    const VfxEmitterConfig standard;
    auto row = [&](const char* label, auto& field, const auto& normal, auto&& draw) {
        if (!BeginPropertyRow(label)) return;
        if (draw(field)) m_editName = std::string("Change ") + label;
        if (EndPropertyRow(field != normal, label)) field = normal;
    };
    ImGui::PushID(m_selectedEmitterIdx + 1000);
    row("Glow", e.emissiveBoost, standard.emissiveBoost, [](float& v) { return ImGui::DragFloat("##v", &v, 0.1f, 0.1f, 12.0f, "%.2fx", ImGuiSliderFlags_AlwaysClamp); });
    row("SpawnRate", e.spawnRate, standard.spawnRate, [](float& v) { return ImGui::DragFloat("##v", &v, 1.0f, 0.0f, 500.0f, "%.0f", ImGuiSliderFlags_AlwaysClamp); });

    ImGui::PopID();
    EndPropertyGroup();
}

} // namespace velvet

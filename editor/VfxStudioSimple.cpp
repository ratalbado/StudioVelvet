// The simple mode of the "VFX Studio" window: the gallery, and one effect with a few big controls.

#include "editor/VfxStudioPanel.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>

#include <imgui_internal.h>
#include <imgui_stdlib.h>

#include "editor/GameExporter.hpp"
#include "editor/StudioApp.hpp"
#include "engine/core/Paths.hpp"
#include "engine/vfx/VfxAdjust.hpp"
#include "engine/vfx/VfxSerializer.hpp"

namespace velvet {

namespace {

constexpr float kLeast = 0.25f, kMost = 4.0f; // Of the sliders. Typed numbers may go farther

struct NamedColor { const char* name; glm::vec3 color; };
constexpr NamedColor kColors[] = {
    {"Red", {0.96f, 0.20f, 0.17f}},   {"Orange", {1.00f, 0.52f, 0.12f}}, {"Gold", {1.00f, 0.80f, 0.22f}},
    {"Green", {0.36f, 0.86f, 0.30f}}, {"Cyan", {0.20f, 0.90f, 0.88f}},   {"Blue", {0.22f, 0.48f, 1.00f}},
    {"Purple", {0.60f, 0.32f, 1.00f}}, {"Pink", {1.00f, 0.40f, 0.76f}},  {"White", {1.00f, 1.00f, 1.00f}},
};

// Layers whose own name says little, and small ones that belong to a bigger one. Those with the same name
// are one part. `with`: only in an effect that has this layer, too
struct PartAlias { const char* layer; const char* part; const char* with; };
constexpr PartAlias kPartNames[] = {
    {"Fire", "Explosion", "Flash"}, {"Flash", "Explosion", "Fire"}, {"Dust", "Smoke", "Smoke"}, {"Chunk Fire", "Chunks", ""},
    {"FireTrail", "Trail", ""}, {"TrailEmbers", "Trail", ""}, {"SparkHit", "Sparks", ""}, {"Debris", "Sparks", "SparkHit"}, {"Shockwave", "Shock Wave", ""}, {"ShockwaveRing", "Shock Wave", ""},
    {"Log 1", "Logs", ""}, {"Log 2", "Logs", ""}, {"Log 3", "Logs", ""}, {"Hot Core", "Flames", ""},
    {"Embers", "Glowing Bits", ""}, {"CurlEmbers", "Glowing Bits", ""}, {"Motes", "Tiny Lights", ""}, {"Wisps", "Thin Smoke", ""},
    {"Haze", "Hot Air", ""}, {"Abyss", "Dark Middle", ""}, {"InnerSwirl", "Swirl", ""}, {"Rim", "Edge", ""},
    {"MainBolt", "Lightning", ""}, {"Tendrils", "Small Lightning", ""}, {"StartFlare", "Bright Ends", ""}, {"EndFlare", "Bright Ends", ""}, {"EndSparks", "Sparks", ""},
    {"SwordRibbon", "Trail", ""}, {"EnergySlashArc", "Slash", ""}, {"BouncingSparks", "Sparks", ""}, {"ImpactMicroFlash", "Flash", ""}, {"Shade", "Shadow", ""},
    {"PopDroplets", "Popping", ""}, {"PopRing", "Popping", ""}, {"StreamA", "Bubbles", ""}, {"StreamB", "Bubbles", ""}, {"StreamC", "Bubbles", ""}, {"Fizz", "Tiny Bubbles", ""},
    {"Crown", "Splash", ""}, {"Spray", "Fine Drops", ""}, {"Gold Rocket", "Gold Firework", ""}, {"Gold Stars", "Gold Firework", ""}, {"Pink Rocket", "Pink Firework", ""},
    {"Pink Stars", "Pink Firework", ""}, {"Blue Rocket", "Blue Firework", ""}, {"Blue Stars", "Blue Firework", ""}, {"Crackle", "Twinkle", ""},
};

ImU32 ToU32(const glm::vec3& c, float alpha = 1.0f) { return ImGui::GetColorU32(ImVec4(c.x, c.y, c.z, alpha)); }

// The color that stands out in a layer, for dots and circles
glm::vec3 MainColor(const VfxEmitterConfig& e, const vfx::Tint& tint = {}) {
    glm::vec3 best(0.5f);
    float score = -1.0f;
    for (const float t : {0.15f, 0.35f, 0.6f}) {
        const glm::vec4 c = EvaluateGradient(e.colorOverLife, t);
        const glm::vec3 linear = vfx::Retint(vfx::LinearHdr(glm::vec3(c)), tint);
        const float high = std::max({linear.x, linear.y, linear.z, 0.0001f}), low = std::min({linear.x, linear.y, linear.z});
        const float now = c.a * (0.3f + (high - low) / high);
        if (now > score) { score = now; best = vfx::SrgbHdr(linear / std::max(high, 1.0f)); }
    }
    return glm::clamp(best, 0.0f, 1.0f);
}

std::vector<glm::vec3> MainColors(const VfxSystemComponent& c) {
    std::vector<glm::vec3> out;
    for (const VfxEmitterConfig& e : c.emitters) {
        if (e.blendMode == VfxBlendMode::Distortion || e.blendMode == VfxBlendMode::Multiply || out.size() >= 4) continue;
        const glm::vec3 color = MainColor(e);
        if (std::none_of(out.begin(), out.end(), [&](const glm::vec3& other) { return glm::distance(other, color) < 0.22f; })) out.push_back(color);
    }
    if (out.empty()) out.push_back(glm::vec3(0.6f));
    return out;
}

// Gives `to` the colors of `from`, turned into another color. How see-through they are stays
void Recolor(VfxEmitterConfig& to, const VfxEmitterConfig& from, const vfx::Tint& tint) {
    const auto turned = [&](const glm::vec3& srgb) { return tint.strength > 0.0f ? vfx::SrgbHdr(vfx::Retint(vfx::LinearHdr(srgb), tint)) : srgb; };
    const std::vector<VfxColorStop>& stops = from.colorOverLife.size() == to.colorOverLife.size() ? from.colorOverLife : to.colorOverLife;
    for (size_t i = 0; i < to.colorOverLife.size(); ++i) to.colorOverLife[i].rgba = glm::vec4(turned(glm::vec3(stops[i].rgba)), to.colorOverLife[i].rgba.a);
    to.dissolveEdgeColor = turned(from.dissolveEdgeColor);
}

const VfxEmitterConfig* FindLayer(const VfxSystemComponent* c, const std::string& name) {
    if (c) for (const VfxEmitterConfig& e : c->emitters) if (e.name == name) return &e;
    return nullptr;
}

bool HasColor(const VfxEmitterConfig& e) { return e.blendMode != VfxBlendMode::Distortion && !e.colorOverLife.empty(); }

struct Part { std::string name; std::vector<size_t> layers; };
std::vector<Part> PartsOf(const VfxSystemComponent& c) {
    std::vector<Part> parts;
    for (size_t i = 0; i < c.emitters.size(); ++i) {
        const std::string& layer = c.emitters[i].name;
        const auto known = std::find_if(std::begin(kPartNames), std::end(kPartNames), [&](const PartAlias& a) { return layer == a.layer && (!*a.with || FindLayer(&c, a.with)); });
        const std::string name = known != std::end(kPartNames) ? known->part : VfxDisplayName(layer);
        auto part = std::find_if(parts.begin(), parts.end(), [&](const Part& p) { return p.name == name; });
        if (part == parts.end()) part = parts.insert(part, {name, {}});
        part->layers.push_back(i);
    }
    return parts;
}

// The same effect, but visible for `seconds`
VfxSystemComponent Lasting(const VfxSystemComponent& c, float seconds) {
    const auto stretched = [&](float k) {
        VfxSystemComponent out = c;
        out.duration = std::clamp(out.duration * k, 0.05f, 120.0f);
        for (VfxEmitterConfig& e : out.emitters) {
            e.startDelay *= k;
            e.emitTime *= k;
            for (VfxBurst& b : e.bursts) { b.time *= k; b.interval *= k; }
            if (!KeepsSpawning(e)) { e.lifetimeMin *= k; e.lifetimeMax *= k; } // Flames would get taller, a cloud of smoke just stays longer
        }
        return out;
    };
    float low = 0.02f, high = 60.0f;
    for (int i = 0; i < 24; ++i) {
        const float k = std::sqrt(low * high);
        (VisibleSeconds(stretched(k)) < seconds ? low : high) = k;
    }
    return stretched(high);
}

// What a control does. Below it or above, and never while it is used
void Hint(const char* text) {
    if (!ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort) || ImGui::IsItemActive() || ImGui::IsMouseDown(ImGuiMouseButton_Left)) return;
    const float gap = 6.0f * UiScale();
    const ImVec2 low = ImGui::GetItemRectMin(), high = ImGui::GetItemRectMax(), pad = ImGui::GetStyle().WindowPadding, words = ImGui::CalcTextSize(text), size(words.x + pad.x * 2.0f, words.y + pad.y * 2.0f);
    const ImGuiViewport* screen = ImGui::GetWindowViewport();
    const ImVec2 end(screen->Pos.x + screen->Size.x, screen->Pos.y + screen->Size.y);
    ImGui::SetNextWindowPos(ImVec2(std::max(screen->Pos.x, std::min(low.x, end.x - size.x)), high.y + gap + size.y > end.y ? low.y - gap - size.y : high.y + gap));
    ImGui::SetTooltip("%s", text);
}

struct ColorPick { enum { None, Original, Color } what = None; glm::vec3 color{1.0f}; };

// Round colors: the original ones, a few nice ones and a picker for all others. `now` is negative if there is no single one
ColorPick Swatches(const std::vector<glm::vec3>& originals, bool isOriginal, const glm::vec3& now) {
    const float s = UiScale(), gap = 5.0f * s;
    const int count = static_cast<int>(std::size(kColors)) + 2;
    const float full = ImGui::GetContentRegionAvail().x;
    const auto sizeOf = [&](int inRow) { return std::floor(std::min((full - gap * static_cast<float>(inRow - 1)) / static_cast<float>(inRow), 34.0f * s)); };
    const int inRow = sizeOf(count) < 21.0f * s ? (count + 1) / 2 : count;
    const float size = std::min(sizeOf(inRow), inRow < count ? 28.0f * s : 34.0f * s), r = size * 0.5f;
    int drawn = 0;
    ImDrawList* draw = ImGui::GetWindowDrawList();
    ColorPick pick;
    bool named = false;
    const auto circle = [&](const char* name, bool chosen, auto&& paint) {
        if (drawn++ % inRow) ImGui::SameLine(0.0f, gap);
        const ImVec2 at = ImGui::GetCursorScreenPos(), mid(at.x + r, at.y + r);
        const bool pressed = ImGui::InvisibleButton(name, ImVec2(size, size));
        const float grown = Animate(ImGui::GetItemID(), ImGui::IsItemHovered());
        paint(mid, r * (chosen ? 0.70f : 0.84f + 0.12f * grown));
        if (chosen) draw->AddCircle(mid, r * 0.93f, ImGui::GetColorU32(ImGuiCol_CheckMark), 32, 2.0f * s);
        Hint(name);
        return pressed;
    };
    const auto wedges = [&](ImVec2 mid, float radius, int n, auto&& color) {
        for (int i = 0; i < n; ++i) {
            const float from = (static_cast<float>(i) / static_cast<float>(n) - 0.25f) * 6.28319f, to = from + 6.28319f / static_cast<float>(n);
            draw->PathLineTo(mid);
            draw->PathArcTo(mid, radius, from, to + (n > 1 ? 0.03f : 0.0f), 32 / n + 2);
            draw->PathFillConvex(color(i));
        }
    };
    if (circle("Original colors", isOriginal, [&](ImVec2 mid, float radius) {
            if (originals.size() == 1) draw->AddCircleFilled(mid, radius, ToU32(originals[0]), 32);
            else wedges(mid, radius, static_cast<int>(originals.size()), [&](int i) { return ToU32(originals[static_cast<size_t>(i)]); });
        })) pick.what = ColorPick::Original;
    for (const NamedColor& c : kColors) {
        const bool chosen = !isOriginal && glm::distance(c.color, now) < 0.01f;
        named |= chosen;
        if (circle(c.name, chosen, [&](ImVec2 mid, float radius) { draw->AddCircleFilled(mid, radius, ToU32(c.color), 32); })) { pick.what = ColorPick::Color; pick.color = c.color; }
    }
    const bool own = !isOriginal && !named && now.x >= 0.0f;
    if (circle("Any color", own, [&](ImVec2 mid, float radius) {
            wedges(mid, radius, 12, [](int i) { ImVec4 c(0, 0, 0, 1); ImGui::ColorConvertHSVtoRGB(static_cast<float>(i) / 12.0f, 0.75f, 1.0f, c.x, c.y, c.z); return ImGui::GetColorU32(c); });
            draw->AddCircleFilled(mid, radius * 0.45f, own ? ToU32(now) : ImGui::GetColorU32(ImGuiCol_PopupBg), 24);
        })) ImGui::OpenPopup("AnyColor");
    if (ImGui::BeginPopup("AnyColor")) {
        // Hue, saturation and brightness stay as they are while it is open: black and white have no hue of their own
        ImGuiStorage& kept = *ImGui::GetStateStorage();
        const ImGuiID id = ImGui::GetID("Hsv");
        glm::vec3 hsv(kept.GetFloat(id), kept.GetFloat(id + 1), kept.GetFloat(id + 2));
        if (ImGui::IsWindowAppearing()) {
            const glm::vec3 start = isOriginal || now.x < 0.0f ? originals[0] : now;
            ImGui::ColorConvertRGBtoHSV(start.x, start.y, start.z, hsv.x, hsv.y, hsv.z);
        }
        const float hue = hsv.x;
        ImGui::SetNextItemWidth(210.0f * s);
        if (ImGui::ColorPicker3("##Color", &hsv.x, ImGuiColorEditFlags_InputHSV | ImGuiColorEditFlags_PickerHueWheel | ImGuiColorEditFlags_NoSidePreview | ImGuiColorEditFlags_NoInputs | ImGuiColorEditFlags_NoLabel)) {
            if (hsv.x != hue && std::min(hsv.y, hsv.z) < 0.02f) hsv.y = hsv.z = 1.0f; // A hue is meant to be seen
            pick.what = ColorPick::Color;
            ImGui::ColorConvertHSVtoRGB(hsv.x, hsv.y, hsv.z, pick.color.x, pick.color.y, pick.color.z);
        }
        for (int i = 0; i < 3; ++i) kept.SetFloat(id + static_cast<ImGuiID>(i), hsv[i]);
        ImGui::EndPopup();
    }
    return pick;
}

bool BackButton(const char* label) {
    const float s = UiScale(), height = ImGui::GetFrameHeight(), width = ImGui::CalcTextSize(label, nullptr, true).x + height + 14.0f * s;
    const ImVec2 at = ImGui::GetCursorScreenPos();
    const bool pressed = ImGui::InvisibleButton(label, ImVec2(width, height));
    const float warm = Animate(ImGui::GetItemID(), ImGui::IsItemHovered());
    ImDrawList* draw = ImGui::GetWindowDrawList();
    draw->AddRectFilled(at, ImVec2(at.x + width, at.y + height), ImGui::GetColorU32(ImGuiCol_Text, 0.07f + 0.08f * warm), height * 0.5f);
    const ImU32 color = ImGui::GetColorU32(ImGuiCol_Text);
    const ImVec2 mid(at.x + height * 0.52f, at.y + height * 0.5f), arrow[] = {{mid.x + 2.0f * s, mid.y - 4.5f * s}, {mid.x - 2.5f * s, mid.y}, {mid.x + 2.0f * s, mid.y + 4.5f * s}};
    draw->AddPolyline(arrow, 3, color, 0, 1.8f * s);
    draw->AddText(ImVec2(at.x + height * 0.85f, at.y + (height - ImGui::GetFontSize()) * 0.5f), color, label, ImGui::FindRenderedTextEnd(label));
    return pressed;
}

float NamesWidth() { return std::max(ImGui::CalcTextSize("Brightness").x, ImGui::CalcTextSize("How long").x) + 14.0f * UiScale(); } // Of the sliders

// Big and bold, with dots at the end if there is no room for it
void Heading(const std::string& text, ImFont* font, float scale, float width) {
    ImGui::PushFont(font, ImGui::GetStyle().FontSizeBase * scale);
    const ImVec2 at = ImGui::GetCursorScreenPos();
    const float height = ImGui::GetFontSize();
    ImGui::RenderTextEllipsis(ImGui::GetWindowDrawList(), at, ImVec2(at.x + width, at.y + height * 1.2f), at.x + width, text.c_str(), nullptr, nullptr);
    ImGui::PopFont();
    ImGui::Dummy(ImVec2(width, height));
}

// `workspace.Castle["Magic Fire"]`, or with GetService for things that are somewhere else
std::string ScriptPath(World& w, entt::entity e) {
    static constexpr const char* kWords[] = {"and", "break", "do", "else", "elseif", "end", "false", "for", "function", "if", "in", "local", "nil", "not", "or", "repeat", "return", "then", "true", "until", "while"};
    std::string path;
    for (; w.IsValid(e); e = w.Registry().get<HierarchyComponent>(e).parent) {
        const InstanceComponent& instance = w.Registry().get<InstanceComponent>(e);
        if (e == w.GetWorkspace()) return "workspace" + path;
        if (w.Registry().get<HierarchyComponent>(e).parent == w.GetDataModel()) return std::string("game:GetService(\"") + ClassTypeToString(instance.classType) + "\")" + path;
        const std::string& name = instance.name;
        const bool plain = !name.empty() && !std::isdigit(static_cast<unsigned char>(name[0])) && std::none_of(std::begin(kWords), std::end(kWords), [&](const char* word) { return name == word; }) &&
                           std::all_of(name.begin(), name.end(), [](unsigned char c) { return std::isalnum(c) || c == '_'; });
        std::string quoted;
        for (const char c : name) quoted += c == '"' || c == '\\' ? std::string("\\") + c : c == '\n' ? std::string("\\n") : std::string(1, c);
        path = (plain ? "." + name : "[\"" + quoted + "\"]") + path;
    }
    return path;
}

} // namespace

// ------------------------------------------------------------------ gallery ---

void VfxStudioPanel::DrawSimple(float dt) {
    if (m_view == View::Gallery || !m_system) { m_shortcut = Action::Count; DrawGallery(); return; }
    RunShortcut();
    DrawEffect(dt);
}

void VfxStudioPanel::PickCard(VfxGallery::Card& card) {
    const std::string name = EffectName(card.key);
    if (!m_swap || !m_system) { OpenDraft(card.effect, name); return; }
    if (m_locked) { m_app->ShowPill("A teammate is editing this effect right now"); return; }
    if (m_app->Selected() != m_entity) m_app->Select(m_entity);
    Edit("Choose Another Effect");
    // It keeps its place, and a name that somebody chose
    std::string& own = m_app->ActiveWorld().Registry().get<InstanceComponent>(m_entity).name;
    const std::string plain = own.substr(0, own.find_last_not_of("0123456789") + 1);
    if (plain == EffectName(m_system->presetPath) || FindVfxBuiltinPreset(plain)) own = name;
    VfxSystemComponent next = card.effect;
    KeepPlace(*m_system, next);
    *m_system = std::move(next);
    ResetEffect();
    m_basePath.clear();
    m_swap = 0;
    m_view = View::Effect;
}

void VfxStudioPanel::DrawGallery() {
    StudioApp& app = *m_app;
    const float s = UiScale(), modes = ModesWidth(), line = ImGui::GetFrameHeight();
    const ImVec2 corner = ImGui::GetCursorPos(), room = ImGui::GetContentRegionAvail();
    const bool wide = room.x > 640.0f * s, low = room.y < 560.0f * s;
    if (m_swap && BackButton("Back")) { m_swap = 0; m_view = View::Effect; }
    if (m_swap) ImGui::SameLine(0.0f, 10.0f * s);
    const float search = wide ? 230.0f * s : 0.0f, left = ImGui::GetCursorPosX();
    ImGui::SetCursorPosY(corner.y + (line - ImGui::GetFontSize() * 1.35f) * 0.5f);
    Heading(m_swap ? (wide ? "Choose another effect" : "Choose another") : "Pick an effect", app.m_fonts.bold, 1.35f, corner.x + room.x - left - modes - search - 20.0f * s);
    if (wide) {
        ImGui::SetCursorPos(ImVec2(corner.x + room.x - modes - search - 10.0f * s, corner.y));
        SearchField("Find", "Search", m_gallery.Search(), search);
    }
    ImGui::SetCursorPos(ImVec2(corner.x + room.x - modes, corner.y));
    DrawModes();
    if (!wide && low) {
        m_gallery.DrawCategories(room.x * 0.5f - ImGui::GetStyle().ItemSpacing.x);
        ImGui::SameLine();
    }
    if (!wide) SearchField("Find", "Search", m_gallery.Search(), -1.0f);
    if (wide || !low) m_gallery.DrawCategories();

    World& w = app.ActiveWorld();
    const entt::entity added = m_added ? w.FindByUuid(m_added) : entt::null;
    if (added == entt::null) m_added = 0;
    const float bar = m_added ? line * 1.25f + ImGui::GetStyle().ItemSpacing.y : 0.0f;
    VfxGallery::Result result;
    if (ImGui::BeginChild("Gallery", ImVec2(0.0f, ImGui::GetContentRegionAvail().y - bar))) result = m_gallery.Draw(app.m_vfx, app.m_project, app.m_appliedGraphics, app.m_fonts, m_swap == 0);
    ImGui::EndChild();
    if (m_added) { // What comes next
        const ImVec2 at = ImGui::GetCursorScreenPos(), end(at.x + room.x, at.y + line * 1.25f);
        const ImVec4 accent = ImGui::GetStyleColorVec4(ImGuiCol_CheckMark);
        ImDrawList* draw = ImGui::GetWindowDrawList();
        draw->AddRectFilled(at, end, ImGui::GetColorU32(WithAlpha(accent, 0.16f)), 8.0f * s);
        DrawIcon(draw, Icon::Check, ImVec2(at.x + 18.0f * s, (at.y + end.y) * 0.5f), 16.0f * s, ImGui::GetColorU32(accent));
        const float button = ImGui::CalcTextSize("Change it").x + 28.0f * s, y = at.y + (line * 1.25f - ImGui::GetFontSize()) * 0.5f;
        const std::string text = VfxDisplayName(w.Registry().get<InstanceComponent>(added).name) + " is in your scene";
        ImGui::RenderTextEllipsis(draw, ImVec2(at.x + 34.0f * s, y), ImVec2(end.x - button - 12.0f * s, end.y), end.x - button - 12.0f * s, text.c_str(), nullptr, nullptr);
        ImGui::SetCursorScreenPos(ImVec2(end.x - button - 4.0f * s, at.y + line * 0.125f));
        if (PrimaryButton("Change it", ImVec2(button, line))) { app.Select(added); ShowEffect(m_added); return; }
    }

    if (m_gallery.IsDragging()) ShowSceneView(false); // Somewhere to drop it
    if (result.pick == VfxGallery::Pick::Open) PickCard(*result.card);
    else UseCard(result);
}

// Straight into the scene, the gallery stays for the next one
void VfxStudioPanel::UseCard(const VfxGallery::Result& result) {
    if (!result.card) return;
    StudioApp& app = *m_app;
    World& w = app.ActiveWorld();
    const ImVec2 mouse = ImGui::GetMousePos(), low = app.m_lastViewportMin, high(low.x + app.m_lastViewportSize.x, low.y + app.m_lastViewportSize.y);
    const bool drop = result.pick == VfxGallery::Pick::Drop;
    if (drop && (mouse.x < low.x || mouse.y < low.y || mouse.x > high.x || mouse.y > high.y)) return;
    PutInScene(result.card->effect, EffectName(result.card->key), drop ? &mouse : nullptr);
    m_selected = w.IsValid(app.Selected()) ? w.GetUuid(app.Selected()) : 0;
}

// --------------------------------------------------------------- one effect ---

std::string VfxStudioPanel::Title() const {
    if (!IsDraft()) return VfxDisplayName(m_app->ActiveWorld().Registry().get<InstanceComponent>(m_entity).name);
    const VfxBuiltinPreset* builtin = FindVfxBuiltinPreset(m_draft.presetPath);
    return builtin ? builtin->title : VfxDisplayName(m_draftName);
}

const VfxSystemComponent* VfxStudioPanel::Base() {
    if (m_basePath != m_system->presetPath) {
        m_basePath = m_system->presetPath;
        std::error_code ec;
        const auto file = m_app->m_project.IsOpen() && !m_basePath.empty() ? m_app->m_project.ResolvePath(m_basePath) : std::nullopt;
        m_hasBase = file && std::filesystem::exists(*file, ec) && LoadVfxPresetFile(m_basePath, m_base);
        if (const VfxBuiltinPreset* builtin = FindVfxBuiltinPreset(m_basePath)) { m_base = builtin->create(); m_hasBase = true; }
    }
    return m_hasBase ? &m_base : nullptr;
}

bool VfxStudioPanel::IsChanged() {
    const VfxSystemComponent& c = *m_system;
    const VfxSystemComponent* base = Base();
    if (!base) return c.sizeScale != 1.0f || c.speedScale != 1.0f || c.amountScale != 1.0f || c.brightness != 1.0f || c.tintStrength != 0.0f;
    VfxSystemComponent now = c;
    KeepPlace(*base, now);
    now.presetPath = base->presetPath;
    now.localOffset = base->localOffset;
    now.playing = base->playing;
    now.autoDestroy = base->autoDestroy;
    now.placeHeight = base->placeHeight;
    now.params = base->params;
    return !(now == *base);
}

void VfxStudioPanel::ResetChanges() {
    Edit("Undo All Changes");
    VfxSystemComponent& c = *m_system;
    if (const VfxSystemComponent* base = Base()) {
        VfxSystemComponent next = *base;
        KeepPlace(c, next);
        next.localOffset = c.localOffset;
        next.presetPath = c.presetPath;
        next.playing = c.playing;
        next.autoDestroy = c.autoDestroy;
        next.placeHeight = c.placeHeight;
        next.params = c.params;
        c = std::move(next);
    } else {
        c.sizeScale = c.speedScale = c.amountScale = c.brightness = 1.0f;
        c.tint = glm::vec3(1.0f);
        c.tintStrength = 0.0f;
    }
    ResetEffect();
}

void VfxStudioPanel::DrawEffect(float dt) {
    const float s = UiScale(), modes = ModesWidth(), gap = ImGui::GetStyle().ItemSpacing.x;
    const ImVec2 corner = ImGui::GetCursorPos();
    const float full = ImGui::GetContentRegionAvail().x;
    if (BackButton("All effects")) { ShowGallery(); return; }
    ImGui::SetCursorPos(ImVec2(corner.x + full - modes, corner.y));
    DrawModes();
    ImGui::Dummy(ImVec2(0.0f, 1.0f * s));

    const ImVec2 room = ImGui::GetContentRegionAvail();
    const bool narrow = room.x <= (room.y < 460.0f * s ? 580.0f : 700.0f) * s; // Without much height, side by side is better
    m_low = room.y < (narrow ? 560.0f : 420.0f) * s;
    if (!narrow) {
        const float column = std::clamp(room.x * 0.32f, 320.0f * s, 400.0f * s), stage = room.x - column - gap * 1.5f;
        ImGui::BeginGroup();
        DrawSimplePreview(ImVec2(stage, std::max(80.0f * s, room.y)), dt);
        ImGui::EndGroup();
        ImGui::SameLine(0.0f, gap * 1.5f);
    } else { // The controls below it get at least 190
        DrawSimplePreview(ImVec2(room.x, std::max(90.0f * s, std::min({room.y * 0.40f, room.x * 0.72f, room.y - 250.0f * s}))), dt);
    }
    if (ImGui::BeginChild("Look", ImVec2(0.0f, 0.0f), 0, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse)) DrawLook();
    ImGui::EndChild();
}

void VfxStudioPanel::DrawSimplePreview(ImVec2 size, float dt) {
    const float s = UiScale(), pad = 10.0f * s;
    PlayPreview(size, dt);
    const ImVec2 min = ImGui::GetCursorScreenPos(), max(min.x + size.x, min.y + size.y);
    ShowPreview(size);
    ImDrawList* draw = ImGui::GetWindowDrawList();
    const char* hint = "Drag to look around, scroll to zoom";
    const ImVec2 extent = ImGui::CalcTextSize(hint);
    const float shown = Animate(ImGui::GetItemID(), ImGui::IsItemHovered() && !ImGui::IsItemActive(), 6.0f);
    if (shown > 0.02f && extent.x + pad * 4.0f + ImGui::GetFrameHeight() < size.x) {
        const ImVec2 at(min.x + pad, max.y - pad - extent.y - pad);
        draw->AddRectFilled(at, ImVec2(at.x + extent.x + pad * 1.6f, at.y + extent.y + pad), IM_COL32(8, 9, 14, static_cast<int>(150.0f * shown)), 8.0f * s);
        draw->AddText(ImVec2(at.x + pad * 0.8f, at.y + pad * 0.5f), IM_COL32(235, 238, 245, static_cast<int>(230.0f * shown)), hint);
    }
    if (!m_system->looping) {
        const ImVec2 after = ImGui::GetCursorScreenPos();
        ImGui::SetCursorScreenPos(ImVec2(max.x - pad - ImGui::GetFrameHeight(), min.y + pad));
        if (IconButton("Again", Icon::Refresh, "Play it again", false, IM_COL32(235, 238, 245, 255))) Restart();
        ImGui::SetCursorScreenPos(after);
        ImGui::Dummy(ImVec2(0.0f, 0.0f));
    }
}

// The column beside or below the preview
void VfxStudioPanel::DrawLook() {
    const float s = UiScale(), line = ImGui::GetFrameHeight(), gap = ImGui::GetStyle().ItemSpacing.y;
    const float buttons = line * 1.35f + gap + (m_low ? 0.0f : line * 1.1f + gap); // Those that are always in view
    if (ImGui::BeginChild("Controls", ImVec2(0.0f, ImGui::GetContentRegionAvail().y - buttons))) {
        const float full = ImGui::GetContentRegionAvail().x, button = IsDraft() ? 0.0f : ImGui::CalcTextSize("Change effect").x + 20.0f * s;
        const ImVec2 at = ImGui::GetCursorPos();
        Heading(Title(), m_app->m_fonts.bold, 1.45f, full - button - 10.0f * s);
        const ImVec2 below = ImGui::GetCursorPos();
        ImGui::BeginDisabled(m_locked);
        if (!IsDraft()) {
            ImGui::SetCursorPos(ImVec2(at.x + full - button, at.y));
            if (ImGui::Button("Change effect", ImVec2(button, 0.0f))) { m_swap = m_uuid; m_view = View::Gallery; }
            ImGui::SetCursorPos(below);
            const float size = ImGui::GetFontSize();
            const ImVec2 icon = ImGui::GetCursorScreenPos();
            DrawIcon(ImGui::GetWindowDrawList(), Icon::Check, ImVec2(icon.x + size * 0.5f, icon.y + size * 0.5f), size, ImGui::GetColorU32(ImGuiCol_CheckMark));
            ImGui::SetCursorPosX(below.x + size * 1.35f);
            ImGui::TextUnformatted("It is in your scene");
        } else {
            ImGui::TextDisabled("Not in your scene yet");
        }
        ImGui::Dummy(ImVec2(0.0f, 2.0f * s));
        if (m_view == View::Effect) {
            DrawColors();
            const auto look = [&](const char* label, const char* help, float& v) { Slider(label, help, v, kLeast, kMost, 1.0f, "%gx"); };
            look("Size", "Makes the whole effect bigger or smaller", m_system->sizeScale);
            look("Speed", "Plays it faster or slower", m_system->speedScale);
            look("Amount", "More or fewer of everything", m_system->amountScale);
            look("Brightness", "How bright it shines", m_system->brightness);
            DrawTime();
            DrawParts();
            if (m_low) { ImGui::Dummy(ImVec2(0.0f, 2.0f * s)); DrawMoreButtons(); }
        }
        ImGui::EndDisabled();
        ImGui::Dummy(ImVec2(0.0f, 2.0f * s));
        DrawScript();
    }
    ImGui::EndChild();
    DrawMainButton();
}

// A big slider: name, track and number. A double-click puts it back to `middle`, if there is one
bool VfxStudioPanel::Slider(const char* label, const char* help, float& v, float low, float high, float middle, const char* format) {
    const float s = UiScale(), height = std::max(ImGui::GetFrameHeight(), 30.0f * s), full = ImGui::GetContentRegionAvail().x;
    const float names = NamesWidth(), number = ImGui::CalcTextSize("0.88x").x + 20.0f * s, track = full - names - number - 8.0f * s, r = 8.5f * s;
    const float before = v;
    ImGui::PushID(label);
    const ImVec2 at = ImGui::GetCursorScreenPos();
    const float y = at.y + height * 0.5f;
    ImDrawList* draw = ImGui::GetWindowDrawList();
    draw->AddText(ImVec2(at.x, y - ImGui::GetFontSize() * 0.5f), ImGui::GetColorU32(ImGuiCol_Text), label);

    ImGui::SetCursorScreenPos(ImVec2(at.x + names, at.y));
    ImGui::InvisibleButton("Track", ImVec2(track, height));
    const bool held = ImGui::IsItemActive(), over = ImGui::IsItemHovered();
    const float left = at.x + names + r, right = at.x + names + track - r, range = std::log(high / low);
    const auto placeOf = [&](float value) { return std::clamp(std::log(std::max(value, 1e-6f) / low) / range, 0.0f, 1.0f); };
    if (held && middle > 0.0f && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
        v = middle;
        ImGui::ClearActiveID();
    } else if (held && (ImGui::IsItemActivated() || ImGui::GetIO().MouseDelta.x != 0.0f)) {
        const float t = std::clamp((ImGui::GetIO().MousePos.x - left) / std::max(right - left, 1.0f), 0.0f, 1.0f);
        v = low * std::exp(t * range);
        v = std::round(v * (v < 10.0f ? 20.0f : 10.0f)) / (v < 10.0f ? 20.0f : 10.0f);
        if (middle > 0.0f && std::abs(t - placeOf(middle)) < 0.03f) v = middle;
        v = std::clamp(v, low, high);
    }
    Hint(middle > 0.0f ? (std::string(help) + ". Double-click: back to normal").c_str() : help);
    const float x = left + (right - left) * placeOf(v), start = middle > 0.0f ? left + (right - left) * placeOf(middle) : left;
    const ImVec4 accent = ImGui::GetStyleColorVec4(ImGuiCol_CheckMark);
    const float thick = 2.5f * s, warm = Animate(ImGui::GetID("Track"), over || held);
    draw->AddRectFilled(ImVec2(left - thick, y - thick), ImVec2(right + thick, y + thick), ImGui::GetColorU32(ImGuiCol_Text, 0.14f), thick);
    if (middle > 0.0f) draw->AddRectFilled(ImVec2(start - 1.0f * s, y - 7.0f * s), ImVec2(start + 1.0f * s, y + 7.0f * s), ImGui::GetColorU32(ImGuiCol_Text, 0.30f), 1.0f);
    draw->AddRectFilled(ImVec2(std::min(x, start), y - thick), ImVec2(std::max(x, start), y + thick), ImGui::GetColorU32(accent), thick);
    if (warm > 0.01f) draw->AddCircleFilled(ImVec2(x, y), r * (1.0f + 0.55f * warm), ImGui::GetColorU32(WithAlpha(accent, 0.25f * warm)), 32);
    draw->AddCircleFilled(ImVec2(x, y), r, ImGui::GetColorU32(Mix(accent, ImVec4(1.0f, 1.0f, 1.0f, 1.0f), 0.86f)), 32);
    draw->AddCircle(ImVec2(x, y), r, ImGui::GetColorU32(accent), 32, 1.5f * s);

    ImGui::SetCursorScreenPos(ImVec2(at.x + full - number, at.y + (height - ImGui::GetFrameHeight()) * 0.5f));
    ImGui::PushStyleColor(ImGuiCol_FrameBg, ImGui::GetColorU32(ImGuiCol_Text, 0.05f));
    ImGui::PushStyleColor(ImGuiCol_Border, IM_COL32(0, 0, 0, 0));
    ImGui::SetNextItemWidth(number);
    if (ImGui::InputFloat("##Number", &v, 0.0f, 0.0f, format)) v = std::clamp(v, low * 0.2f, high * 5.0f);
    Hint("Click to type a number");
    ImGui::PopStyleColor(2);
    ImGui::SetCursorScreenPos(ImVec2(at.x, at.y + height + 2.0f * s));
    ImGui::Dummy(ImVec2(0.0f, 0.0f));
    ImGui::PopID();
    if (v == before) return false;
    m_app->m_editName = std::string("Change ") + label;
    return true;
}

void VfxStudioPanel::DrawColors() {
    VfxSystemComponent& c = *m_system;
    const VfxSystemComponent* base = Base();
    bool original = c.tintStrength <= 0.0f;
    if (base) for (const VfxEmitterConfig& e : c.emitters) if (const VfxEmitterConfig* from = FindLayer(base, e.name)) original &= e.colorOverLife == from->colorOverLife;
    const ColorPick pick = Swatches(MainColors(base ? *base : c), original, c.tintStrength > 0.0f ? c.tint : glm::vec3(-1.0f));
    ImGui::Dummy(ImVec2(0.0f, 2.0f * UiScale()));
    if (pick.what == ColorPick::None) return;
    Edit("Change Color");
    c.tint = pick.what == ColorPick::Color ? pick.color : glm::vec3(1.0f);
    c.tintStrength = pick.what == ColorPick::Color ? 1.0f : 0.0f;
    for (VfxEmitterConfig& e : c.emitters) if (const VfxEmitterConfig* from = FindLayer(base, e.name)) Recolor(e, *from, {}); // Parts with their own color, too
}

void VfxStudioPanel::ColorPart(const std::vector<size_t>& layers, const glm::vec3* color) {
    VfxSystemComponent& c = *m_system;
    Edit("Change Color");
    if (c.tintStrength > 0.0f) { // The color of the whole effect moves into its parts first, so that this one can be different
        const vfx::Tint tint = vfx::TintOf(c);
        for (VfxEmitterConfig& e : c.emitters) Recolor(e, e, tint);
        c.tintStrength = 0.0f;
        c.tint = glm::vec3(1.0f);
    }
    for (const size_t i : layers) {
        VfxEmitterConfig& e = c.emitters[i];
        const VfxEmitterConfig* from = FindLayer(Base(), e.name);
        VfxSystemComponent alone;
        alone.emitters = {from ? *from : e};
        if (color) { alone.tint = *color; alone.tintStrength = 1.0f; }
        Recolor(e, alone.emitters[0], vfx::TintOf(alone));
    }
}

void VfxStudioPanel::DrawTime() {
    VfxSystemComponent& c = *m_system;
    const float s = UiScale(), x = ImGui::GetCursorPosX();
    if (!ImGui::IsAnyItemActive()) m_stretched = c;
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted("Repeat");
    Hint("Plays again and again");
    ImGui::SameLine(x + NamesWidth());
    if (ToggleSwitch("##Repeat", c.looping)) { m_app->m_editName = "Change Repeat"; Restart(); }
    ImGui::SameLine(0.0f, 10.0f * s);
    ImGui::TextDisabled("%s", c.looping ? "Plays all the time" : "Plays once");
    if (!c.looping) {
        const float speed = std::max(c.speedScale, 0.01f);
        float seconds = std::round(VisibleSeconds(c) / speed * 20.0f) / 20.0f;
        if (Slider("How long", "Seconds until nothing is left of it", seconds, 0.2f, 20.0f, 0.0f, "%gs")) {
            const VfxSystemComponent next = Lasting(m_stretched, seconds * speed);
            c.duration = next.duration;
            for (size_t i = 0; i < c.emitters.size() && i < next.emitters.size(); ++i) {
                VfxEmitterConfig& e = c.emitters[i];
                const VfxEmitterConfig& to = next.emitters[i];
                e.startDelay = to.startDelay;
                e.emitTime = to.emitTime;
                e.bursts = to.bursts;
                e.lifetimeMin = to.lifetimeMin;
                e.lifetimeMax = to.lifetimeMax;
            }
        }
    }
    ImGui::Dummy(ImVec2(0.0f, 3.0f * s));
}

void VfxStudioPanel::DrawParts() {
    VfxSystemComponent& c = *m_system;
    const float s = UiScale(), full = ImGui::GetContentRegionAvail().x, height = ImGui::GetFrameHeight() * 1.12f;
    const vfx::Tint tint = vfx::TintOf(c);
    const std::vector<Part> parts = PartsOf(c);
    m_lit.clear();
    ImGui::PushFont(m_app->m_fonts.bold, 0.0f);
    ImGui::TextUnformatted("Parts");
    ImGui::PopFont();
    ImDrawList* draw = ImGui::GetWindowDrawList();
    for (int i = 0; i < static_cast<int>(parts.size()); ++i) {
        const Part& part = parts[static_cast<size_t>(i)];
        const auto light = [&] {
            m_lit.assign(c.emitters.size(), 0);
            for (const size_t layer : part.layers) m_lit[layer] = 1;
        };
        bool on = std::any_of(part.layers.begin(), part.layers.end(), [&](size_t layer) { return c.emitters[layer].enabled; });
        auto colored = part.layers.end(); // The brightest one stands for all, not the dark stones among the sparks
        float brightest = -1.0f;
        for (auto layer = part.layers.begin(); layer != part.layers.end(); ++layer) {
            if (!HasColor(c.emitters[*layer])) continue;
            const glm::vec3 color = MainColor(c.emitters[*layer], tint);
            const float light = std::max({color.r, color.g, color.b});
            if (light > brightest + 0.2f) { brightest = light; colored = layer; }
        }
        ImGui::PushID(i);
        const ImVec2 at = ImGui::GetCursorScreenPos(), end(at.x + full, at.y + height);
        const float knob = ImGui::GetFrameHeight() * 0.78f * 1.8f, dot = 9.0f * s, y = at.y + height * 0.5f;
        const bool over = ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem) && ImGui::IsMouseHoveringRect(at, end);
        if (over && on) light();
        const float warm = Animate(ImGui::GetID("Row"), over);
        draw->AddRectFilled(at, ImVec2(end.x, end.y - 2.0f * s), ImGui::GetColorU32(ImGuiCol_Text, 0.035f + 0.05f * warm), 6.0f * s);
        const float nameEnd = end.x - knob - dot * 2.0f - 30.0f * s;
        ImGui::PushStyleVar(ImGuiStyleVar_Alpha, ImGui::GetStyle().Alpha * (on ? 1.0f : 0.45f));
        ImGui::RenderTextEllipsis(draw, ImVec2(at.x + 10.0f * s, y - ImGui::GetFontSize() * 0.5f - 1.0f * s), ImVec2(nameEnd, end.y), nameEnd, part.name.c_str(), nullptr, nullptr);
        if (colored != part.layers.end()) {
            ImGui::SetCursorScreenPos(ImVec2(end.x - knob - dot * 2.0f - 22.0f * s, at.y));
            if (ImGui::InvisibleButton("Color", ImVec2(dot * 2.0f + 8.0f * s, height))) ImGui::OpenPopup("PartColor");
            const float grown = Animate(ImGui::GetItemID(), ImGui::IsItemHovered());
            const ImVec2 mid(end.x - knob - dot - 18.0f * s, y - 1.0f * s);
            draw->AddCircleFilled(mid, dot * (0.82f + 0.14f * grown), ToU32(MainColor(c.emitters[*colored], tint)), 24);
            draw->AddCircle(mid, dot * (0.82f + 0.14f * grown), ImGui::GetColorU32(ImGuiCol_Text, 0.35f), 24, 1.0f * s);
            Hint("Color of this part");
        }
        ImGui::PopStyleVar();
        ImGui::SetCursorScreenPos(ImVec2(end.x - knob - 8.0f * s, at.y + (height - 2.0f * s - ImGui::GetFrameHeight()) * 0.5f));
        if (ToggleSwitch("##On", on)) {
            for (const size_t layer : part.layers) c.emitters[layer].enabled = on;
            m_app->m_editName = on ? "Turn Part On" : "Turn Part Off";
        }
        if (ImGui::BeginPopup("PartColor")) {
            if (on) light();
            ImGui::TextUnformatted(part.name.c_str());
            std::vector<glm::vec3> before;
            bool original = c.tintStrength <= 0.0f;
            for (const size_t layer : part.layers) {
                const VfxEmitterConfig& e = c.emitters[layer];
                const VfxEmitterConfig* from = FindLayer(Base(), e.name);
                original &= !from || from->colorOverLife == e.colorOverLife;
                if (HasColor(e) && before.size() < 4) before.push_back(MainColor(from ? *from : e));
            }
            if (ImGui::BeginChild("Row", ImVec2(330.0f * s, 34.0f * s))) {
                const ColorPick pick = Swatches(before, original, m_partColor == i ? m_partNow : MainColor(c.emitters[*colored], tint));
                if (pick.what != ColorPick::None) {
                    ColorPart(part.layers, pick.what == ColorPick::Color ? &pick.color : nullptr);
                    m_partColor = pick.what == ColorPick::Color ? i : -1;
                    m_partNow = pick.color;
                }
            }
            ImGui::EndChild();
            ImGui::EndPopup();
        }
        ImGui::SetCursorScreenPos(ImVec2(at.x, end.y));
        ImGui::Dummy(ImVec2(0.0f, 0.0f));
        ImGui::PopID();
    }
}

// What to do next
void VfxStudioPanel::DrawMainButton() {
    const ImVec2 size(ImGui::GetContentRegionAvail().x, ImGui::GetFrameHeight() * 1.35f);
    ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 8.0f * UiScale());
    ImGui::PushFont(m_app->m_fonts.bold, ImGui::GetStyle().FontSizeBase * 1.08f);
    const bool draft = IsDraft(), pressed = PrimaryButton(draft ? "Put in scene" : "Show in 3D view", size);
    ImGui::PopFont();
    ImGui::PopStyleVar();
    if (pressed && draft) {
        PutInScene(m_draft, m_draftName);
        return;
    }
    if (pressed) {
        m_app->Select(m_entity);
        m_app->FocusSelected();
        ShowSceneView(true);
    }
    if (!m_low) DrawMoreButtons();
}

void VfxStudioPanel::DrawMoreButtons() {
    const float s = UiScale(), full = ImGui::GetContentRegionAvail().x, gap = 8.0f * s, half = std::floor((full - gap) * 0.5f), height = ImGui::GetFrameHeight() * 1.1f;
    ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 8.0f * s);
    ImGui::BeginDisabled(m_locked);
    if (ImGui::Button("Save as my effect", ImVec2(half, height))) {
        m_saveName = IsOwnEffect(m_system->presetPath) ? EffectName(m_system->presetPath) : "My " + Title();
        m_openSaveMine = true;
    }
    Hint("Keeps it under \"My Effects\", for other places and scripts");
    ImGui::SameLine(0.0f, gap);
    ImGui::BeginDisabled(!IsChanged());
    if (ImGui::Button("Undo all my changes", ImVec2(full - half - gap, height))) ResetChanges();
    ImGui::EndDisabled();
    ImGui::EndDisabled();
    ImGui::PopStyleVar();
}

// Lines to copy into a script. Closed at first, not everybody needs them
void VfxStudioPanel::DrawScript() {
    const float s = UiScale(), pad = 9.0f * s, button = ImGui::GetFrameHeight(), full = ImGui::GetContentRegionAvail().x;
    if (!ImGui::TreeNodeEx("Use it in a script", ImGuiTreeNodeFlags_SpanAvailWidth | ImGuiTreeNodeFlags_FramePadding | ImGuiTreeNodeFlags_NoTreePushOnOpen)) return;
    const bool opened = ImGui::IsItemToggledOpen();
    int row = 0;
    const auto line = [&](const char* text, const std::string& code) {
        ImGui::PushID(row);
        ImGui::TextDisabled("%s", text);
        ImFont* font = m_app->m_fonts.code;
        const float size = ImGui::GetFontSize(), room = full - pad * 2.0f - button;
        const float tall = std::max(font->CalcTextSizeA(size, FLT_MAX, room, code.c_str()).y + pad * 1.2f, button + 2.0f * s);
        const ImVec2 at = ImGui::GetCursorScreenPos();
        ImDrawList* draw = ImGui::GetWindowDrawList();
        draw->AddRectFilled(at, ImVec2(at.x + full, at.y + tall), ImGui::GetColorU32(ImGuiCol_Text, 0.06f), 6.0f * s);
        draw->AddText(font, size, ImVec2(at.x + pad, at.y + pad * 0.6f), ImGui::GetColorU32(ImGuiCol_Text), code.c_str(), nullptr, room);
        ImGui::SetCursorScreenPos(ImVec2(at.x + full - button - 2.0f * s, at.y + 1.0f * s));
        const bool copied = m_copiedLine == row && ImGui::GetTime() - m_copiedAt < 1.6;
        if (IconButton("Copy", copied ? Icon::Check : Icon::Copy, copied ? "Copied" : "Copy", copied)) { ImGui::SetClipboardText(code.c_str()); m_copiedAt = ImGui::GetTime(); m_copiedLine = row; }
        ImGui::SetCursorScreenPos(at);
        ImGui::Dummy(ImVec2(full, tall + 2.0f * s));
        ImGui::PopID();
        ++row;
    };
    const bool own = IsOwnEffect(m_system->presetPath);
    if (!IsDraft()) {
        const std::string path = ScriptPath(m_app->ActiveWorld(), m_entity);
        line("Play it", path + ":Play()");
        line("Stop it", path + ":Stop()");
    }
    if (IsDraft() && IsChanged()) {
        ImGui::PushTextWrapPos(0.0f);
        ImGui::TextDisabled("Put it in your scene or save it first. Then a script can play it.");
        ImGui::PopTextWrapPos();
    } else if (IsDraft() || own) {
        line("Play a new one somewhere", "game:GetService(\"VfxService\"):SpawnPreset(\"" + (own ? EffectName(m_system->presetPath) : Title()) + "\", Vector3.new(0, 5, 0))");
    }
    if (opened) ImGui::SetScrollHereY(1.0f);
}

void VfxStudioPanel::DrawSimpleSaveAs() {
    if (std::exchange(m_openSaveMine, false)) ImGui::OpenPopup("Save as my effect");
    CenterNextModal(380.0f);
    if (!ImGui::BeginPopupModal("Save as my effect", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) return;
    ImGui::TextUnformatted("Give it a name");
    if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
    ImGui::SetNextItemWidth(-1.0f);
    const bool enter = ImGui::InputText("##Name", &m_saveName, ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_AutoSelectAll);
    const std::string file = MakeSafeFileName(m_saveName), path = "assets/vfx/" + file + ".vfx.json";
    const auto full = m_app->m_project.IsOpen() ? m_app->m_project.ResolvePath(path) : std::nullopt;
    const CollabUser* busy = m_app->FileLockedByTeammate(path);
    std::error_code ec;
    const ImVec4 warning(1.0f, 0.75f, 0.35f, 1.0f);
    if (!m_app->m_project.IsOpen()) ImGui::TextDisabled("Open a project first.");
    else if (busy) ImGui::TextColored(warning, "%s is changing that one right now.", busy->name.c_str());
    else if (full && std::filesystem::exists(*full, ec)) ImGui::TextColored(warning, "You have one with this name. It will be replaced.");
    else ImGui::TextDisabled("You will find it under \"My Effects\".");
    ImGui::Spacing();
    const bool ready = !file.empty() && full && !busy && m_system;
    ImGui::BeginDisabled(!ready);
    if (PrimaryButton("Save", Scaled(110.0f, 0.0f)) || (enter && ready)) {
        if (SavePreset(path)) m_app->ShowPill("Saved under \"My Effects\"");
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    if (ImGui::Button("Cancel", Scaled(110.0f, 0.0f)) || ImGui::IsKeyPressed(ImGuiKey_Escape, false)) ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
}

} // namespace velvet

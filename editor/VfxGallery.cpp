#include "editor/VfxGallery.hpp"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <utility>

#include <imgui_internal.h>

#include "editor/ui/ThemeManager.hpp"
#include "editor/ui/Widgets.hpp"
#include "engine/core/Paths.hpp"
#include "engine/vfx/VfxSerializer.hpp"
#include "engine/vfx/VfxSystem.hpp"

namespace velvet {

namespace {

constexpr const char* kFolder = "assets/vfx";
constexpr int kPicturesPerFrame = 3;                  // Besides the one under the mouse
constexpr float kPlayBudget = 1.2f, kLoadBudget = 2.2f; // Milliseconds per frame
constexpr float kBefore = 0.12f, kAfter = 0.4f;       // Seconds around the best moment that a card shows again and again
constexpr int kLooks = 18;                             // At an effect, to find the camera for it

// "MyFire" -> "My Fire"
std::string Spaced(const std::string& name) {
    std::string out;
    for (size_t i = 0; i < name.size(); ++i) {
        const auto upper = [&](size_t at) { return at < name.size() && std::isupper(static_cast<unsigned char>(name[at])) != 0; };
        if (i > 0 && upper(i) && name[i - 1] != ' ' && (!upper(i - 1) || (i + 1 < name.size() && !upper(i + 1) && std::isalpha(static_cast<unsigned char>(name[i + 1]))))) out += ' ';
        out += name[i] == '_' ? ' ' : name[i];
    }
    return out;
}

} // namespace

std::string VfxDisplayName(const std::string& name) {
    const std::string spaced = Spaced(name);
    return spaced.empty() ? "Effect" : spaced;
}

// -------------------------------------------------------------------- cards ---

void VfxGallery::Forget(VfxManager& vfx, Card& card) {
    vfx.ClearWorldRuntime(&card.world);
    if (card.texture) glDeleteTextures(1, &card.texture);
    card.texture = 0;
    card.snaps.Clear();
}

void VfxGallery::Shutdown(VfxManager& vfx) {
    for (Card& card : m_cards) Forget(vfx, card);
    m_cards.clear();
    m_visible.clear();
    m_hovered = m_dragged = nullptr;
    m_listed = false;
    m_target.Destroy();
    m_stage.Destroy();
}

void VfxGallery::List(VfxManager& vfx, const Project& project) {
    const std::string root = project.IsOpen() ? PathToUtf8(project.Root()) : std::string();
    if (ImGui::GetTime() >= m_nextLook) { // A teammate or another program may have added a file
        m_nextLook = ImGui::GetTime() + 2.0;
        std::error_code ec;
        const auto time = project.IsOpen() ? std::filesystem::last_write_time(project.Root() / kFolder, ec) : std::filesystem::file_time_type{};
        if (!ec && time != m_folderTime) { m_folderTime = time; m_listed = false; }
    }
    if (m_listed && root == m_root) return;
    m_listed = true;
    m_root = root;

    // Those of the project first, then the built-in ones
    std::vector<std::string> files = project.IsOpen() ? ListProjectAssets(project.Root(), AssetKind::VfxPreset) : std::vector<std::string>{};
    while (!m_cards.empty() && m_cards.front().category == kMine) { Forget(vfx, m_cards.front()); m_cards.pop_front(); }
    if (m_cards.empty()) {
        for (const VfxBuiltinPreset& p : VfxBuiltinPresets()) {
            Card& card = m_cards.emplace_back();
            card.key = p.name;
            card.title = p.title;
            card.category = static_cast<int>(p.category);
            card.effect = p.create();
            card.loaded = true;
        }
    }
    std::sort(files.begin(), files.end(), std::greater<>());
    for (const std::string& path : files) {
        Card& card = m_cards.emplace_front();
        card.key = path;
        card.title = VfxDisplayName(EffectName(path));
        card.shown = false; // Until it is known that it is not just a copy
    }
    m_visible.clear();
    m_hovered = m_dragged = nullptr;
}

void VfxGallery::Load(Card& card) {
    card.loaded = true;
    if (!LoadVfxPresetFile(card.key, card.effect) || card.effect.emitters.empty()) return;
    // New projects come with copies of the built-in effects. Those are here already. What somebody saved has a placeHeight
    std::string name = EffectName(card.key);
    std::erase(name, '_');
    const VfxBuiltinPreset* builtin = FindVfxBuiltinPreset(name);
    card.shown = !builtin || SerializeVfxSystemToJson(card.effect) != SerializeVfxSystemToJson(builtin->create());
}

// ----------------------------------------------------------------- pictures ---

// Gets an effect going and looks how much room it needs, a little in every frame. True = ready for a picture.
// False with time left = its pictures are still on their way
bool VfxGallery::Prepare(VfxManager& vfx, const GraphicsSettings& graphics, Card& card, float aspect) {
    if (card.entity == entt::null) {
        card.world.ResetEmpty();
        card.entity = card.world.CreateInstance(ClassType::VfxSystem, "Effect", card.world.GetWorkspace());
        VfxSystemComponent c = card.effect;
        c.playing = true;
        c.autoDestroy = c.hasTarget = false;
        c.prewarm = 0.0f; // Done here instead, spread over several frames
        c.attachBone.clear();
        for (VfxEmitterConfig& e : c.emitters) e.beamFlicker = std::min(e.beamFlicker, 3.0f); // Many small flashes at once are hard on the eyes
        if (!c.seed) c.seed = 8; // The same picture every time
        c.speedScale = 1.0f; // The clock of the card runs faster instead
        card.length = VisibleSeconds(c);
        card.fill = std::max(card.effect.looping ? card.effect.prewarm : 0.0f, FillSeconds(c));
        card.backdrop = BackdropFor(c);
        card.around = RoomAround(c);
        card.world.Registry().get<VfxSystemComponent>(card.entity) = std::move(c);
        card.world.Registry().get<TransformComponent>(card.entity).position = {0.0f, StandingHeight(card.effect), 0.0f};
        card.world.MarkTransformDirty(card.entity);
        card.world.UpdateTransforms();
        vfx.SetFloor(card.world, 0.0f);
        card.time = 0.0f;
    }
    const bool looping = card.effect.looping;
    const float span = looping ? std::clamp(card.effect.duration, 1.0f, 6.0f) : std::min(card.length, 8.0f);
    while (card.step != Step::Ready) { // Where its particles get to, then what one sees of them, then the same from nearer
        const bool measures = card.step == Step::Measure, near = card.step == Step::Check && card.moment;
        const int looks = card.step == Step::Check ? 6 : kLooks;
        if (card.looked < looks) {
            const float from = near ? std::max(card.best - 0.15f, 0.0f) : looping ? card.fill + (measures ? 0.0f : span) : 0.0f;
            const float wanted = from + (near ? 0.5f : span) * static_cast<float>(card.looked + 1) / static_cast<float>(looks);
            card.time = std::max(card.time, std::min(card.time + 0.1f, wanted));
            vfx.Simulate(card.world, card.entity, card.time);
            if (card.time >= wanted) {
                ++card.looked;
                if (glm::vec3 low, high; measures && vfx.GetBounds(card.world, card.entity, low, high)) card.framing.Add(low, high);
                if (!measures) {
                    m_stage.Snap(card.snaps, vfx, card.world, card.camera, aspect, card.backdrop, graphics, card.time);
                    card.snapped.push_back(card.time);
                    --m_snapsLeft;
                }
            }
        } else if (measures) {
            card.looked = 0;
            card.camera = card.framing.Camera(aspect, StandingHeight(card.effect), card.around > 0.0f ? card.around : 1e9f);
            card.step = card.around > 0.0f ? Step::Ready : Step::Look;
            if (!looping) StartAt(vfx, card, 0.0f);
        } else if (card.snaps.HaveArrived()) {
            card.looked = 0;
            Frame(card);
            if (card.moment) StartAt(vfx, card, card.step == Step::Ready ? card.best : card.best - 0.15f);
        } else {
            return false;
        }
        if (card.step != Step::Ready && (!HasTime() || m_snapsLeft <= 0)) return false;
    }
    return true;
}

// Moves the camera of a card to what can be seen in the pictures of it
void VfxGallery::Frame(Card& card) {
    const std::vector<VfxSight> pictures = card.snaps.Compare();
    const bool first = card.step == Step::Look, looping = card.effect.looping;
    if (first) { // Many are over soon. Their cards stay near the moment with the most to see
        std::vector<std::pair<float, float>> sorted; // How much there is, and when
        for (size_t i = 0; i < pictures.size(); ++i) sorted.emplace_back(pictures[i].light, card.snapped[i]);
        std::sort(sorted.begin(), sorted.end());
        const bool steady = std::any_of(card.effect.emitters.begin(), card.effect.emitters.end(), [](const VfxEmitterConfig& e) { return e.enabled && e.spawnRate > 0.0f && e.emitTime <= 0.0f; });
        card.best = sorted.back().second;
        for (size_t i = pictures.size(); i-- > 0;) if (pictures[i].light > sorted.back().first * 0.75f) card.best = card.snapped[i]; // The earliest good one is the clearest
        card.moment = !looping || sorted[sorted.size() * 3 / 10].first < sorted.back().first * (steady ? 0.12f : 0.55f);
    }
    VfxSight seen;
    for (size_t i = 0; i < pictures.size(); ++i) if (!card.moment || !first || (card.snapped[i] > card.best - 0.2f && card.snapped[i] < card.best + 0.4f)) seen.Add(pictures[i]);
    // A cloud should not be cut off, of many small things a few may be
    const auto covered = static_cast<float>(std::count_if(seen.covered.begin(), seen.covered.end(), [](float c) { return c >= 0.035f; })) / static_cast<float>(std::max(seen.covered.size(), size_t{1}));
    const float cut = card.moment ? 0.04f : glm::mix(0.06f, 0.015f, glm::smoothstep(0.15f, 0.45f, covered));
    const VfxCamera before = std::exchange(card.camera, seen.Closer(card.camera, 0.78f, cut));
    if (!first && !card.moment) { // It drifts, so something between both
        card.camera.center = glm::mix(before.center, card.camera.center, 0.6f);
        card.camera.distance = std::max(glm::mix(before.distance, card.camera.distance, 0.7f), card.camera.distance);
    }
    if (first && looping && card.moment) card.best = std::fmod(card.best, std::max(card.effect.duration, 0.1f));
    card.snapped.clear();
    card.step = first ? Step::Check : Step::Ready;
}

void VfxGallery::StartAt(VfxManager& vfx, Card& card, float time) {
    vfx.Reset(card.world, card.entity);
    card.time = std::max(time, 0.0f);
}

void VfxGallery::Paint(VfxManager& vfx, const GraphicsSettings& graphics, Card& card, int width, int height) {
    const double now = ImGui::GetTime();
    const float passed = (card.texture ? std::clamp(static_cast<float>(now - card.playedAt), 0.0f, 0.25f) : 0.0f) * std::clamp(card.effect.speedScale, 0.0f, 10.0f);
    card.playedAt = now;
    const bool whole = &card == m_hovered; // From start to end only under the mouse
    if (!card.moment || (whole && card.effect.looping)) {
        if (std::exchange(card.whole, whole) != whole && whole && card.moment) StartAt(vfx, card, 0.0f);
        card.time += passed;
        vfx.Simulate(card.world, card.entity, card.time);
        const float few = whole ? 0.0f : 0.3f;
        for (int i = 0; i < 20; ++i) { // Hardly anything to see: on to where there is more
            const int alive = vfx.GetTotalActiveParticles(card.world, card.entity);
            card.most = std::max(card.most, alive);
            if (static_cast<float>(alive) > static_cast<float>(card.most) * few) break;
            card.time += 0.05f;
            vfx.Simulate(card.world, card.entity, card.time);
        }
    } else {
        if (std::exchange(card.whole, whole) != whole) StartAt(vfx, card, whole ? 0.0f : card.best - kBefore);
        const float away = std::abs(card.time - card.best) / std::max(card.effect.speedScale, 0.01f);
        card.time += passed * (whole ? 1.0f : glm::mix(0.25f, 1.0f, glm::smoothstep(0.05f, 0.3f, away)));
        if (card.time > (whole || !card.effect.looping ? std::min(whole ? card.length : card.best + kAfter, card.length) : card.best + kAfter)) StartAt(vfx, card, whole ? 0.0f : card.best - kBefore);
        vfx.Simulate(card.world, card.entity, card.time);
    }
    m_stage.Render(&vfx, card.world, m_target, width, height, card.camera, card.backdrop, StageLight(card.backdrop), graphics, card.time);

    glActiveTexture(GL_TEXTURE0);
    if (!card.texture) {
        glGenTextures(1, &card.texture);
        card.pixelsX = card.pixelsY = 0;
    }
    glBindTexture(GL_TEXTURE_2D, card.texture);
    if (card.pixelsX != width || card.pixelsY != height) {
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGB8, width, height, 0, GL_RGB, GL_UNSIGNED_BYTE, nullptr);
        for (const GLenum filter : {GL_TEXTURE_MIN_FILTER, GL_TEXTURE_MAG_FILTER}) glTexParameteri(GL_TEXTURE_2D, filter, GL_LINEAR);
        for (const GLenum wrap : {GL_TEXTURE_WRAP_S, GL_TEXTURE_WRAP_T}) glTexParameteri(GL_TEXTURE_2D, wrap, GL_CLAMP_TO_EDGE);
        card.pixelsX = width;
        card.pixelsY = height;
    }
    m_target.BindDisplayTarget();
    glCopyTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 0, 0, width, height);
    m_target.Unbind();
    glBindTexture(GL_TEXTURE_2D, 0);
}

// A few pictures per frame: first the one under the mouse, then those without one, then the oldest
void VfxGallery::Work(VfxManager& vfx, const GraphicsSettings& graphics, int width, int height) {
    using namespace std::chrono;
    const auto rank = [&](const Card* c) { return c == m_hovered ? 0 : !c->texture ? 1 : 2; };
    std::stable_sort(m_visible.begin(), m_visible.end(), [&](const Card* a, const Card* b) {
        const int first = rank(a), second = rank(b);
        return first != second ? first < second : first == 2 && a->playedAt < b->playedAt;
    });
    const bool loading = std::any_of(m_visible.begin(), m_visible.end(), [](const Card* c) { return !c->texture; });
    const float budget = loading ? std::clamp(ImGui::GetIO().DeltaTime * 150.0f, kLoadBudget, kLoadBudget * 4.0f) : kPlayBudget; // Where every frame takes long, a little more is not felt
    m_until = steady_clock::now() + duration_cast<steady_clock::duration>(duration<float, std::milli>(budget));
    m_snapsLeft = static_cast<int>(budget * 4.0f);
    int painted = 0;
    for (Card* card : m_visible) {
        if (!Prepare(vfx, graphics, *card, static_cast<float>(width) / static_cast<float>(height))) {
            if (HasTime() && m_snapsLeft > 0) continue;
            break;
        }
        Paint(vfx, graphics, *card, width, height);
        if (card != m_hovered && ++painted >= kPicturesPerFrame) break;
        if (!HasTime()) break;
    }
}

// ------------------------------------------------------------------- window ---

bool VfxGallery::DrawCard(const UiFonts& fonts, Card& card, float width, float picture, bool adds, Result& result) {
    const float s = UiScale(), line = ImGui::GetFrameHeight(), round = 8.0f * s;
    const ImVec2 at = ImGui::GetCursorScreenPos(), end(at.x + width, at.y + picture);
    ImGui::PushID(card.key.c_str());
    ImGui::SetNextItemAllowOverlap();
    if (ImGui::InvisibleButton("Card", ImVec2(width, picture + line)) && !m_dragged) result = {Pick::Open, &card};
    const bool visible = ImGui::IsItemVisible(), over = ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenOverlappedByItem);
    const ImGuiID id = ImGui::GetItemID();
    ImDrawList* draw = ImGui::GetWindowDrawList();
    if (adds && ImGui::IsItemActive() && ImGui::IsMouseDragging(ImGuiMouseButton_Left)) m_dragged = &card;
    const float glow = Animate(id, over);
    if (visible) {
        const ImGuiStyle& style = ImGui::GetStyle();
        card.appear = card.texture ? std::min(card.appear + ImGui::GetIO().DeltaTime * 4.0f, 1.0f) : 0.0f;
        if (card.appear < 1.0f) { // Until the picture is there
            const float breathe = 0.5f + 0.5f * std::sin(static_cast<float>(ImGui::GetTime()) * 2.6f + at.x * 0.01f);
            draw->AddRectFilled(at, end, ImGui::GetColorU32(ImGuiCol_FrameBg), round);
            DrawIcon(draw, Icon::Vfx, ImVec2(at.x + width * 0.5f, at.y + picture * 0.5f), 26.0f * s, ImGui::GetColorU32(ImGuiCol_Text, 0.10f + 0.10f * breathe));
        }
        if (card.texture) {
            const float zoom = 0.025f * glow, fade = card.appear * card.appear * (3.0f - 2.0f * card.appear);
            draw->AddImageRounded(static_cast<ImTextureID>(static_cast<uintptr_t>(card.texture)), at, end, ImVec2(zoom, 1.0f - zoom), ImVec2(1.0f - zoom, zoom), IM_COL32(255, 255, 255, static_cast<int>(fade * 255.0f)), round);
        }
        draw->AddRect(at, end, ImGui::GetColorU32(ImGuiCol_Border), round);
        if (glow > 0.01f) draw->AddRect(at, end, ImGui::GetColorU32(WithAlpha(style.Colors[ImGuiCol_CheckMark], glow)), round, 0, 2.0f * s);
        ImGui::PushFont(fonts.bold, 0.0f);
        ImGui::RenderTextEllipsis(draw, ImVec2(at.x + 3.0f * s, end.y + 5.0f * s), ImVec2(end.x - 2.0f * s, end.y + line), end.x - 2.0f * s, card.title.c_str(), nullptr, nullptr);
        ImGui::PopFont();
    }

    if (over) m_hovered = &card;
    if (!adds) { ImGui::PopID(); return visible; }

    // Straight into the scene
    const float size = 28.0f * s, inset = 7.0f * s;
    ImGui::SetCursorScreenPos(ImVec2(end.x - size - inset, at.y + inset));
    if (ImGui::InvisibleButton("Add", ImVec2(size, size))) { result = {Pick::Add, &card}; card.addedAt = ImGui::GetTime(); }
    const bool overAdd = ImGui::IsItemHovered(), added = ImGui::GetTime() - card.addedAt < 1.6;
    const float lit = Animate(ImGui::GetItemID(), overAdd || added);
    if (visible) {
        const ImVec2 mid(end.x - inset - size * 0.5f, at.y + inset + size * 0.5f);
        const ImVec4 accent = ImGui::GetStyleColorVec4(ImGuiCol_CheckMark);
        draw->AddCircleFilled(mid, size * 0.5f, ImGui::GetColorU32(Mix(ImVec4(0.05f, 0.05f, 0.08f, 0.45f + 0.25f * glow), accent, lit)), 28);
        DrawIcon(draw, added ? Icon::Check : Icon::Plus, mid, 15.0f * s, IM_COL32(255, 255, 255, 235));
    }
    if (overAdd && !added && !m_dragged) ImGui::SetTooltip("Put in scene");
    ImGui::PopID();
    if (overAdd) m_hovered = &card;
    return visible;
}

void VfxGallery::DrawCategories(float width) {
    const float s = UiScale();
    const auto name = [](int category) { return category == kAll ? "All" : category == kMine ? "My Effects" : kVfxCategoryNames[category]; };
    const float pad = 13.0f * s, gapChips = 6.0f * s, room = width > 0.0f ? 0.0f : ImGui::GetContentRegionAvail().x;
    float total = 0.0f;
    for (int i = kAll; i <= kMine; ++i) total += ImGui::CalcTextSize(name(i)).x + pad * 2.0f + gapChips;
    if (total < room * 1.95f) {
        float used = 0.0f;
        for (int i = kAll; i <= kMine; ++i) {
            const float wide = ImGui::CalcTextSize(name(i)).x + pad * 2.0f;
            if (used > 0.0f && used + wide <= room) ImGui::SameLine(0.0f, gapChips); else used = 0.0f;
            used += wide + gapChips;
            const bool on = m_category == i;
            const ImVec4 accent = ImGui::GetStyleColorVec4(ImGuiCol_CheckMark), text = ImGui::GetStyleColorVec4(ImGuiCol_Text);
            ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, ImGui::GetFrameHeight() * 0.5f);
            ImGui::PushStyleColor(ImGuiCol_Button, on ? WithAlpha(accent, 0.28f) : WithAlpha(text, 0.06f));
            ImGui::PushStyleColor(ImGuiCol_ButtonHovered, on ? WithAlpha(accent, 0.38f) : WithAlpha(text, 0.13f));
            ImGui::PushStyleColor(ImGuiCol_ButtonActive, WithAlpha(accent, 0.45f));
            if (ImGui::Button(name(i), ImVec2(wide, 0.0f))) m_category = i;
            ImGui::PopStyleColor(3);
            ImGui::PopStyleVar();
        }
    } else {
        ImGui::SetNextItemWidth(width > 0.0f ? width : -1.0f);
        if (ImGui::BeginCombo("##Category", m_category == kAll ? "All effects" : name(m_category), ImGuiComboFlags_HeightLarge)) {
            for (int i = kAll; i <= kMine; ++i) if (ImGui::Selectable(i == kAll ? "All effects" : name(i), i == m_category)) m_category = i;
            ImGui::EndCombo();
        }
    }
}

VfxGallery::Result VfxGallery::Drag(const ImGuiWindow* over) {
    if (!m_dragged) return {};
    const float s = UiScale();
    if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) { // The button lets go as well, or it would open the card
        m_dragged = nullptr;
        ImGui::ClearActiveID();
        return {};
    }
    if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
        Card* card = std::exchange(m_dragged, nullptr);
        const bool back = over && ImGui::IsMouseHoveringRect(over->Pos, ImVec2(over->Pos.x + over->Size.x, over->Pos.y + over->Size.y), false);
        return back ? Result{} : Result{Pick::Drop, card};
    }
    if (!ImGui::BeginTooltip()) return {};
    if (m_dragged->texture) ImGui::Image(static_cast<ImTextureID>(static_cast<uintptr_t>(m_dragged->texture)), ImVec2(120.0f * s, 77.0f * s), ImVec2(0, 1), ImVec2(1, 0));
    ImGui::TextUnformatted("Drop it in the 3D view");
    ImGui::EndTooltip();
    return {};
}

VfxGallery::Result VfxGallery::Draw(VfxManager& vfx, const Project& project, const GraphicsSettings& graphics, const UiFonts& fonts, bool adds) {
    const float s = UiScale();
    Result result;
    List(vfx, project);
    for (Card& card : m_cards) if (!card.loaded) { Load(card); break; } // One file per frame
    ImGui::Dummy(ImVec2(0.0f, 2.0f * s));

    m_visible.clear();
    m_hovered = nullptr;
    float width = 0.0f, picture = 0.0f;
    if (ImGui::BeginChild("Pictures", ImVec2(0.0f, 0.0f))) {
        const float full = ImGui::GetContentRegionAvail().x - 2.0f * s, gap = 12.0f * s;
        const int columns = std::max(2, static_cast<int>((full + gap) / (196.0f * s + gap)));
        width = std::floor((full - gap * static_cast<float>(columns - 1)) / static_cast<float>(columns));
        picture = std::floor(width * 0.64f);
        const ImVec2 start = ImGui::GetCursorPos();
        const float row = picture + ImGui::GetFrameHeight() + gap * 0.8f;
        int i = 0, waiting = 0;
        for (Card& card : m_cards) {
            waiting += !card.loaded;
            if (!card.shown || (m_category != kAll && card.category != m_category)) continue;
            if (!m_search.empty() && !ContainsText(card.title, m_search) && !ContainsText(card.key, m_search) && !(card.category < kMine && ContainsText(kVfxCategoryNames[card.category], m_search))) continue;
            ImGui::SetCursorPos(ImVec2(start.x + static_cast<float>(i % columns) * (width + gap), start.y + static_cast<float>(i / columns) * row));
            if (DrawCard(fonts, card, width, picture, adds, result)) m_visible.push_back(&card);
            ++i;
        }
        ImGui::SetCursorPos(ImVec2(start.x, start.y + static_cast<float>((i + columns - 1) / columns) * row));
        ImGui::Dummy(ImVec2(0.0f, 0.0f));
        if (i == 0 && waiting == 0) {
            const auto centered = [&](const char* text, float y, bool bold) {
                ImGui::PushFont(bold ? fonts.bold : nullptr, bold ? ImGui::GetStyle().FontSizeBase * 1.25f : 0.0f);
                const ImVec2 size = ImGui::CalcTextSize(text, nullptr, false, full);
                ImGui::SetCursorPos(ImVec2(std::max(0.0f, (full - size.x) * 0.5f), y));
                ImGui::PushTextWrapPos(0.0f);
                if (bold) ImGui::TextUnformatted(text); else ImGui::TextDisabled("%s", text);
                ImGui::PopTextWrapPos();
                ImGui::PopFont();
            };
            const bool searching = !m_search.empty();
            centered(searching ? ("Nothing found for \"" + m_search + "\"").c_str() : "No effects of your own yet", 40.0f * s, true);
            centered(searching ? "Try another word" : "Open any effect, change it and press \"Save as my effect\".", 72.0f * s, false);
            const char* label = "Show all effects";
            const float button = ImGui::CalcTextSize(label).x + 32.0f * s;
            ImGui::SetCursorPos(ImVec2((full - button) * 0.5f, 108.0f * s));
            if (ImGui::Button(label, ImVec2(button, 0.0f))) Show(kAll);
        }
    }
    const ImGuiWindow* self = ImGui::GetCurrentWindow()->RootWindow;
    ImGui::EndChild();
    if (m_dragged) result = Drag(self);
    if (!m_visible.empty()) Work(vfx, graphics, std::clamp(static_cast<int>(width), 32, 480), std::clamp(static_cast<int>(picture), 20, 308));
    return result;
}

} // namespace velvet

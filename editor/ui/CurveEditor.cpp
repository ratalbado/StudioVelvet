#include "editor/ui/CurveEditor.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>

#include "editor/ui/ThemeManager.hpp"
#include "editor/ui/Widgets.hpp"

namespace velvet {

namespace {

constexpr float kMinGap = 0.001f; // Between two keys

float Distance(ImVec2 a, ImVec2 b) { return std::hypot(a.x - b.x, a.y - b.y); }

// The slope a key really has on one side, for its handles
float SlopeAt(const VfxCurve& c, size_t i, bool right) {
    const VfxCurveKey& k = c[i];
    if (k.mode == VfxKeyMode::Free) return right ? k.out : k.in;
    const float step = 0.002f * (right ? 1.0f : -1.0f), t = std::clamp(k.t + step, 0.0f, 1.0f);
    return std::abs(t - k.t) < 1e-6f ? 0.0f : (EvaluateCurve(c, t) - k.value) / (t - k.t);
}

// Steps of 1, 2 or 5 that split `range` into about four parts
float NiceStep(float range) {
    const float raw = std::max(range, 1e-6f) / 4.0f, power = std::pow(10.0f, std::floor(std::log10(raw))), part = raw / power;
    return power * (part < 1.5f ? 1.0f : part < 3.5f ? 2.0f : part < 7.5f ? 5.0f : 10.0f);
}

ImU32 DisplayColor(const glm::vec4& c, bool opaque) {
    const float top = std::max({c.r, c.g, c.b, 1.0f}); // Keeps the hue of colors brighter than white
    return ImGui::GetColorU32(ImVec4(std::max(c.r, 0.0f) / top, std::max(c.g, 0.0f) / top, std::max(c.b, 0.0f) / top, opaque ? 1.0f : std::clamp(c.a, 0.0f, 1.0f)));
}

void Checkerboard(ImDrawList* draw, ImVec2 min, ImVec2 max) {
    draw->AddRectFilled(min, max, IM_COL32(150, 150, 155, 255));
    const float size = std::max(3.0f, (max.y - min.y) / 3.0f);
    for (int y = 0; min.y + static_cast<float>(y) * size < max.y; ++y)
        for (int x = y & 1; min.x + static_cast<float>(x) * size < max.x; x += 2) {
            const ImVec2 at(min.x + static_cast<float>(x) * size, min.y + static_cast<float>(y) * size);
            draw->AddRectFilled(at, ImVec2(std::min(at.x + size, max.x), std::min(at.y + size, max.y)), IM_COL32(100, 100, 106, 255));
        }
}

} // namespace

void CurveRange(const VfxCurve& curve, float& low, float& high) {
    low = 0.0f;
    high = 0.0f;
    for (int i = 0; i <= 64; ++i) {
        const float v = EvaluateCurve(curve, static_cast<float>(i) / 64.0f);
        low = std::min(low, v);
        high = std::max(high, v);
    }
    if (high - low < 1e-4f) high = low + 1.0f;
    const float room = (high - low) * 0.12f;
    high += room;
    if (low < 0.0f) low -= room;
}

void DrawCurve(ImDrawList* draw, ImVec2 min, ImVec2 max, const VfxCurve& curve, float low, float high, ImU32 color, float thickness) {
    const int steps = std::clamp(static_cast<int>((max.x - min.x) / 3.0f), 12, 240);
    const float range = std::max(high - low, 1e-6f);
    const auto at = [&](float t) { return ImVec2(min.x + (max.x - min.x) * t, max.y - (max.y - min.y) * (EvaluateCurve(curve, t) - low) / range); };
    for (int i = 0; i <= steps; ++i) draw->PathLineTo(at(static_cast<float>(i) / static_cast<float>(steps)));
    draw->PathStroke(color, 0, thickness);
}

bool CurveEditor(const char* id, VfxCurve& curve, CurveEditorState& state, ImVec2 size, float low, float high, float playhead) {
    ImGui::PushID(id);
    const float s = UiScale();
    const ImGuiStyle& style = ImGui::GetStyle();
    const ImVec4 accent = style.Colors[ImGuiCol_CheckMark];
    ImDrawList* draw = ImGui::GetWindowDrawList();
    bool changed = false;

    const ImVec2 min = ImGui::GetCursorScreenPos(), max(min.x + size.x, min.y + size.y);
    ImGui::InvisibleButton("Canvas", size, ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight);
    const bool hovered = ImGui::IsItemHovered(), active = ImGui::IsItemActive();
    if (state.selected >= static_cast<int>(curve.size())) state.selected = -1;
    if (!active) state.dragging = 0;
    if (state.dragging == 0) CurveRange(curve, state.low, state.high);

    // The plot, with room for the numbers
    const ImVec2 from(min.x + 38.0f * s, min.y + 10.0f * s), to(max.x - 12.0f * s, max.y - 20.0f * s);
    const float range = std::max(state.high - state.low, 1e-6f);
    const auto toScreen = [&](float t, float v) { return ImVec2(from.x + (to.x - from.x) * t, to.y - (to.y - from.y) * (v - state.low) / range); };
    const auto toTime = [&](float x) { return std::clamp((x - from.x) / std::max(to.x - from.x, 1.0f), 0.0f, 1.0f); };
    const auto toValue = [&](float y) { return std::clamp(state.low + (to.y - y) / std::max(to.y - from.y, 1.0f) * range, low, high); };
    const float handle = 46.0f * s;
    const auto handleAt = [&](size_t i, bool right) {
        const ImVec2 at = toScreen(curve[i].t, curve[i].value);
        ImVec2 dir((to.x - from.x) * (right ? 1.0f : -1.0f), -(to.y - from.y) * SlopeAt(curve, i, right) / range * (right ? 1.0f : -1.0f));
        const float length = std::max(std::hypot(dir.x, dir.y), 1e-3f);
        return ImVec2(at.x + dir.x / length * handle, at.y + dir.y / length * handle);
    };
    const auto hasHandle = [&](size_t i, bool right) { return curve[i].mode != VfxKeyMode::Step && (right ? i + 1 < curve.size() : i > 0); };

    // What is under the mouse
    const ImVec2 mouse = ImGui::GetMousePos();
    int overKey = -1, overHandle = 0;
    if (hovered) {
        float best = 9.0f * s;
        for (size_t i = 0; i < curve.size(); ++i) {
            const float d = Distance(mouse, toScreen(curve[i].t, curve[i].value));
            if (d < best) { best = d; overKey = static_cast<int>(i); }
        }
        if (overKey < 0 && state.selected >= 0)
            for (const bool right : {false, true})
                if (hasHandle(static_cast<size_t>(state.selected), right) && Distance(mouse, handleAt(static_cast<size_t>(state.selected), right)) < 8.0f * s) overHandle = right ? 3 : 2;
    }

    const auto addKey = [&](float t, float v) {
        const auto place = std::upper_bound(curve.begin(), curve.end(), t, [](float a, const VfxCurveKey& k) { return a < k.t; });
        const VfxKeyMode mode = place != curve.begin() ? (place - 1)->mode : VfxKeyMode::Smooth;
        state.selected = static_cast<int>(curve.insert(place, {t, v, mode == VfxKeyMode::Free ? VfxKeyMode::Smooth : mode}) - curve.begin());
        changed = true;
    };
    const auto removeKey = [&](int i) {
        if (curve.size() < 2 || i < 0) return;
        curve.erase(curve.begin() + i);
        state.selected = -1;
        changed = true;
    };

    if (hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
        if (overHandle) {
            state.dragging = overHandle;
            const ImVec2 at = handleAt(static_cast<size_t>(state.selected), overHandle == 3);
            state.grab = ImVec2(at.x - mouse.x, at.y - mouse.y);
        } else if (overKey >= 0) {
            state.selected = overKey;
            state.dragging = 1;
            const ImVec2 at = toScreen(curve[static_cast<size_t>(overKey)].t, curve[static_cast<size_t>(overKey)].value);
            state.grab = ImVec2(at.x - mouse.x, at.y - mouse.y);
        } else if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
            addKey(toTime(mouse.x), toValue(mouse.y));
            state.dragging = 1;
            state.grab = ImVec2(0.0f, 0.0f);
        } else {
            state.selected = -1;
        }
    }
    if (hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Right) && overKey >= 0) {
        state.selected = overKey;
        ImGui::OpenPopup("Key");
    }
    if (state.dragging && state.selected >= 0 && ImGui::IsMouseDragging(ImGuiMouseButton_Left, 1.0f)) {
        const size_t i = static_cast<size_t>(state.selected);
        VfxCurveKey& k = curve[i];
        const VfxCurveKey before = k;
        const ImVec2 at(mouse.x + state.grab.x, mouse.y + state.grab.y);
        if (state.dragging == 1) {
            k.t = toTime(at.x);
            if (i > 0) k.t = std::max(k.t, curve[i - 1].t + kMinGap);
            if (i + 1 < curve.size()) k.t = std::min(k.t, curve[i + 1].t - kMinGap);
            k.value = toValue(at.y);
            if (ImGui::GetIO().KeyShift) { // Onto the grid
                k.t = std::clamp(std::round(k.t * 20.0f) / 20.0f, i > 0 ? curve[i - 1].t + kMinGap : 0.0f, i + 1 < curve.size() ? curve[i + 1].t - kMinGap : 1.0f);
                const float step = NiceStep(range) * 0.5f;
                k.value = std::clamp(std::round(k.value / step) * step, low, high);
            }
        } else {
            const bool right = state.dragging == 3;
            const ImVec2 key = toScreen(k.t, k.value);
            const float dx = right ? std::max(at.x - key.x, 2.0f) : std::min(at.x - key.x, -2.0f);
            const float slope = -(at.y - key.y) / dx * (to.x - from.x) / std::max(to.y - from.y, 1.0f) * range;
            if (k.mode != VfxKeyMode::Free) { k.in = SlopeAt(curve, i, false); k.out = SlopeAt(curve, i, true); k.mode = VfxKeyMode::Free; }
            if (!ImGui::GetIO().KeyAlt) k.in = k.out = slope; // Alt breaks the two sides apart
            else (right ? k.out : k.in) = slope;
        }
        changed |= !(k == before);
    }


    // ---- Drawing ----
    draw->AddRectFilled(min, max, ImGui::GetColorU32(style.Colors[ImGuiCol_FrameBg]), style.FrameRounding);
    draw->PushClipRect(min, max, true);
    const ImU32 line = ImGui::GetColorU32(WithAlpha(style.Colors[ImGuiCol_Text], 0.08f)), zero = ImGui::GetColorU32(WithAlpha(style.Colors[ImGuiCol_Text], 0.24f)), label = ImGui::GetColorU32(ImGuiCol_TextDisabled);
    const float fontSize = ImGui::GetFontSize() * 0.82f;
    char text[32];
    const float step = NiceStep(range);
    for (float v = std::ceil(state.low / step) * step; v <= state.high + step * 0.01f; v += step) {
        const float y = toScreen(0.0f, v).y;
        draw->AddLine(ImVec2(from.x, y), ImVec2(to.x, y), std::abs(v) < step * 0.01f ? zero : line);
        std::snprintf(text, sizeof(text), "%.4g", std::abs(v) < step * 0.01f ? 0.0 : static_cast<double>(v));
        const ImVec2 extent = ImGui::GetFont()->CalcTextSizeA(fontSize, FLT_MAX, 0.0f, text);
        draw->AddText(nullptr, fontSize, ImVec2(from.x - extent.x - 5.0f * s, y - extent.y * 0.5f), label, text);
    }
    for (int i = 0; i <= 10; ++i) {
        const float x = toScreen(static_cast<float>(i) * 0.1f, 0.0f).x;
        draw->AddLine(ImVec2(x, from.y), ImVec2(x, to.y), i % 5 ? line : ImGui::GetColorU32(WithAlpha(style.Colors[ImGuiCol_Text], 0.14f)));
        if (i % 5 == 0 || size.x > 420.0f * s) {
            std::snprintf(text, sizeof(text), "%.1f", static_cast<double>(i) * 0.1);
            const ImVec2 extent = ImGui::GetFont()->CalcTextSizeA(fontSize, FLT_MAX, 0.0f, text);
            draw->AddText(nullptr, fontSize, ImVec2(x - extent.x * 0.5f, to.y + 3.0f * s), label, text);
        }
    }
    // Filled below, so the shape reads at a glance
    const int columns = std::max(8, static_cast<int>((to.x - from.x) / (3.0f * s)));
    const float base = toScreen(0.0f, std::clamp(0.0f, state.low, state.high)).y;
    const ImU32 fill = ImGui::GetColorU32(WithAlpha(accent, 0.13f));
    for (int i = 0; i < columns; ++i) {
        const float a = static_cast<float>(i) / static_cast<float>(columns), b = static_cast<float>(i + 1) / static_cast<float>(columns);
        const ImVec2 p = toScreen(a, EvaluateCurve(curve, a)), q = toScreen(b, EvaluateCurve(curve, b));
        draw->AddRectFilled(ImVec2(p.x, std::min((p.y + q.y) * 0.5f, base)), ImVec2(q.x, std::max((p.y + q.y) * 0.5f, base)), fill);
    }
    DrawCurve(draw, from, to, curve, state.low, state.high, ImGui::GetColorU32(accent), 2.0f * s);
    if (playhead >= 0.0f && playhead <= 1.0f) {
        const ImVec2 at = toScreen(playhead, EvaluateCurve(curve, playhead));
        draw->AddLine(ImVec2(at.x, from.y), ImVec2(at.x, to.y), IM_COL32(255, 190, 80, 110), 1.0f * s);
        draw->AddCircleFilled(at, 3.0f * s, IM_COL32(255, 190, 80, 255));
    }
    const ImU32 white = ImGui::GetColorU32(ImGuiCol_Text), back = ImGui::GetColorU32(ImGuiCol_FrameBg);
    if (state.selected >= 0) {
        const size_t i = static_cast<size_t>(state.selected);
        for (const bool right : {false, true}) {
            if (!hasHandle(i, right)) continue;
            const ImVec2 at = handleAt(i, right);
            const bool over = overHandle == (right ? 3 : 2) || state.dragging == (right ? 3 : 2);
            draw->AddLine(toScreen(curve[i].t, curve[i].value), at, ImGui::GetColorU32(WithAlpha(style.Colors[ImGuiCol_Text], 0.45f)), 1.0f * s);
            draw->AddCircleFilled(at, (over ? 4.5f : 3.5f) * s, white);
        }
    }
    for (size_t i = 0; i < curve.size(); ++i) {
        const ImVec2 at = toScreen(curve[i].t, curve[i].value);
        const bool selected = static_cast<int>(i) == state.selected, over = static_cast<int>(i) == overKey;
        const float r = (selected || over ? 6.5f : 5.0f) * s;
        const ImVec2 points[] = {{at.x, at.y - r}, {at.x + r, at.y}, {at.x, at.y + r}, {at.x - r, at.y}};
        draw->AddConvexPolyFilled(points, 4, selected ? white : back);
        draw->AddPolyline(points, 4, ImGui::GetColorU32(accent), ImDrawFlags_Closed, 2.0f * s);
    }
    draw->PopClipRect();
    draw->AddRect(min, max, ImGui::GetColorU32(hovered || active ? ImGuiCol_CheckMark : ImGuiCol_Border, hovered || active ? 0.6f : 1.0f), style.FrameRounding);

    if (state.dragging == 1 && state.selected >= 0) {
        const VfxCurveKey& k = curve[static_cast<size_t>(state.selected)];
        ImGui::SetTooltip("%.3f  at  %.0f%% of life", static_cast<double>(k.value), static_cast<double>(k.t) * 100.0);
    } else if (overHandle || overKey >= 0) {
        ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
    }

    if (ImGui::BeginPopup("Key")) {
        if (state.selected >= 0) {
            VfxCurveKey& k = curve[static_cast<size_t>(state.selected)];
            const auto mode = [&](const char* name, VfxKeyMode m) {
                if (!ImGui::MenuItem(name, nullptr, k.mode == m) || k.mode == m) return;
                if (m == VfxKeyMode::Free) { k.in = SlopeAt(curve, static_cast<size_t>(state.selected), false); k.out = SlopeAt(curve, static_cast<size_t>(state.selected), true); }
                k.mode = m;
                changed = true;
            };
            mode("Smooth", VfxKeyMode::Smooth);
            mode("Linear", VfxKeyMode::Linear);
            mode("Free handles", VfxKeyMode::Free);
            mode("Step", VfxKeyMode::Step);
            ImGui::Separator();
            if (ImGui::MenuItem("Delete Key", "Del", false, curve.size() > 1)) removeKey(state.selected);
        }
        ImGui::EndPopup();
    }
    ImGui::PopID();
    return changed;
}

bool CurveToolbar(VfxCurve& curve, CurveEditorState& state, float low, float high) {
    const float s = UiScale(), height = ImGui::GetFrameHeight(), width = height * 1.4f, fields = 74.0f * s * 2.0f + 88.0f * s + 22.0f * s;
    const bool selected = state.selected >= 0 && state.selected < static_cast<int>(curve.size());
    bool changed = false;
    static constexpr std::pair<VfxCurvePreset, const char*> kShapes[] = {
        {VfxCurvePreset::Bell, "Bell"}, {VfxCurvePreset::EaseOut, "Ease Out"}, {VfxCurvePreset::Spike, "Spike"}, {VfxCurvePreset::Wave, "Wave"},
        {VfxCurvePreset::RampUp, "Ramp Up"}, {VfxCurvePreset::RampDown, "Ramp Down"}, {VfxCurvePreset::Flat, "Flat"}};
    ImDrawList* draw = ImGui::GetWindowDrawList();
    // Always one row, so the curve below does not jump: without room, the selected key takes the place of the shapes
    const float shapes = (width + 4.0f * s) * static_cast<float>(std::size(kShapes)) + ImGui::CalcTextSize("Smooth").x + ImGui::GetStyle().FramePadding.x * 2.0f;
    const bool both = ImGui::GetContentRegionAvail().x >= shapes + fields;
    if (both || !selected) {
        for (const auto& [shape, name] : kShapes) {
            ImGui::PushID(name);
            const ImVec2 at = ImGui::GetCursorScreenPos();
            if (ImGui::Button("##Shape", ImVec2(width, height))) {
                float bottom = curve.empty() ? 0.0f : curve.front().value, top = bottom; // As high as it was
                for (const VfxCurveKey& k : curve) { bottom = std::min(bottom, k.value); top = std::max(top, k.value); }
                if (top - bottom < 1e-4f) { bottom = std::min(0.0f, top); top = top > 0.0f ? top : bottom + 1.0f; }
                curve = MakeVfxCurve(shape, std::clamp(bottom, low, high), std::clamp(top, low, high));
                state.selected = -1;
                changed = true;
            }
            const float pad = 5.0f * s;
            DrawCurve(draw, ImVec2(at.x + pad, at.y + pad), ImVec2(at.x + width - pad, at.y + height - pad), MakeVfxCurve(shape, shape == VfxCurvePreset::Flat ? 0.5f : 0.0f, shape == VfxCurvePreset::Flat ? 0.5f : 1.0f),
                      0.0f, 1.0f, ImGui::GetColorU32(ImGuiCol_Text), 1.5f * s);
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", name);
            ImGui::PopID();
            ImGui::SameLine(0.0f, 4.0f * s);
        }
        if (ImGui::Button("Smooth")) {
            for (VfxCurveKey& k : curve) k.mode = VfxKeyMode::Smooth;
            changed = true;
        }
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Rounds the corners of all keys");
        if (both && selected) ImGui::SameLine(0.0f, 14.0f * s);
    }

    if (selected && state.selected >= 0) {
        const size_t i = static_cast<size_t>(state.selected);
        VfxCurveKey& k = curve[i];
        ImGui::SetNextItemWidth(74.0f * s);
        const float first = i > 0 ? curve[i - 1].t + kMinGap : 0.0f, last = i + 1 < curve.size() ? curve[i + 1].t - kMinGap : 1.0f;
        changed |= ImGui::DragFloat("##Time", &k.t, 0.002f, first, last, "t %.3f", ImGuiSliderFlags_AlwaysClamp);
        ImGui::SameLine(0.0f, 4.0f * s);
        ImGui::SetNextItemWidth(74.0f * s);
        changed |= ImGui::DragFloat("##Value", &k.value, (high - low) * 0.002f, low, high, "%.3f", ImGuiSliderFlags_AlwaysClamp);
        ImGui::SameLine(0.0f, 4.0f * s);
        ImGui::SetNextItemWidth(88.0f * s);
        static constexpr const char* kModes[] = {"Linear", "Smooth", "Free", "Step"};
        int mode = static_cast<int>(k.mode);
        if (ImGui::Combo("##Mode", &mode, kModes, 4)) {
            if (mode == static_cast<int>(VfxKeyMode::Free)) { k.in = SlopeAt(curve, i, false); k.out = SlopeAt(curve, i, true); }
            k.mode = static_cast<VfxKeyMode>(mode);
            changed = true;
        }
    }
    return changed;
}

// ---------------------------------------------------------------- gradients ---

void DrawGradient(ImDrawList* draw, ImVec2 min, ImVec2 max, const std::vector<VfxColorStop>& stops, bool alphaBelow) {
    const float split = alphaBelow ? min.y + (max.y - min.y) * 0.62f : max.y;
    Checkerboard(draw, ImVec2(min.x, alphaBelow ? split : min.y), max);
    const int columns = std::clamp(static_cast<int>((max.x - min.x) / 4.0f), 8, 160);
    ImU32 left = 0, leftSolid = 0;
    for (int i = 0; i <= columns; ++i) {
        const glm::vec4 c = EvaluateGradient(stops, static_cast<float>(i) / static_cast<float>(columns));
        const ImU32 right = DisplayColor(c, false), rightSolid = DisplayColor(c, true);
        if (i > 0) {
            const float x0 = min.x + (max.x - min.x) * static_cast<float>(i - 1) / static_cast<float>(columns), x1 = min.x + (max.x - min.x) * static_cast<float>(i) / static_cast<float>(columns);
            if (alphaBelow) draw->AddRectFilledMultiColor(ImVec2(x0, min.y), ImVec2(x1, split), leftSolid, rightSolid, rightSolid, leftSolid);
            draw->AddRectFilledMultiColor(ImVec2(x0, alphaBelow ? split : min.y), ImVec2(x1, max.y), left, right, right, left);
        }
        left = right;
        leftSolid = rightSolid;
    }
}

bool GradientBar(const char* id, std::vector<VfxColorStop>& stops, int& selected, float width, float playhead) {
    ImGui::PushID(id);
    const float s = UiScale(), pad = 7.0f * s, barHeight = 34.0f * s, markers = 18.0f * s;
    const ImGuiStyle& style = ImGui::GetStyle();
    ImDrawList* draw = ImGui::GetWindowDrawList();
    const ImVec2 min = ImGui::GetCursorScreenPos(), low(min.x + pad, min.y), high(min.x + width - pad, min.y + barHeight);
    bool changed = false;
    if (selected >= static_cast<int>(stops.size())) selected = -1;

    ImGui::InvisibleButton("Bar", ImVec2(width, barHeight + markers), ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight);
    const bool hovered = ImGui::IsItemHovered(), active = ImGui::IsItemActive();
    const ImVec2 mouse = ImGui::GetMousePos();
    const float t = std::clamp((mouse.x - low.x) / std::max(high.x - low.x, 1.0f), 0.0f, 1.0f);
    const auto xOf = [&](float at) { return low.x + (high.x - low.x) * at; };

    int over = -1;
    if (hovered) {
        float best = 8.0f * s;
        for (size_t i = 0; i < stops.size(); ++i) {
            const float d = std::abs(mouse.x - xOf(stops[i].t));
            if (d < best || (d < 8.0f * s && static_cast<int>(i) == selected)) { best = d; over = static_cast<int>(i); }
        }
        if (over >= 0 && mouse.y < high.y && best > 4.0f * s) over = -1; // Next to a marker, inside the bar: a new color
    }
    ImGuiStorage* storage = ImGui::GetStateStorage();
    const ImGuiID dragId = ImGui::GetID("Dragging");
    if (hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
        if (over < 0) {
            const VfxColorStop stop{t, EvaluateGradient(stops, t)};
            const auto place = std::upper_bound(stops.begin(), stops.end(), t, [](float a, const VfxColorStop& b) { return a < b.t; });
            over = static_cast<int>(stops.insert(place, stop) - stops.begin());
            changed = true;
        }
        selected = over;
        storage->SetBool(dragId, true);
    }
    if (!active) storage->SetBool(dragId, false);
    const bool wantsDelete = (hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Right) && over >= 0) ||
                             (hovered && selected >= 0 && !ImGui::GetIO().WantTextInput && ImGui::IsKeyPressed(ImGuiKey_Delete, false));
    if (wantsDelete && stops.size() > 1) {
        stops.erase(stops.begin() + (over >= 0 ? over : selected));
        selected = -1;
        changed = true;
    } else if (storage->GetBool(dragId) && selected >= 0 && ImGui::IsMouseDragging(ImGuiMouseButton_Left, 2.0f)) {
        VfxColorStop moved = stops[static_cast<size_t>(selected)];
        if (moved.t != t) { // Others may be passed
            moved.t = t;
            stops.erase(stops.begin() + selected);
            const auto place = std::upper_bound(stops.begin(), stops.end(), t, [](float a, const VfxColorStop& b) { return a < b.t; });
            selected = static_cast<int>(stops.insert(place, moved) - stops.begin());
            changed = true;
        }
    }

    DrawGradient(draw, low, high, stops, true);
    // Where it is brighter than white, a line shows by how much
    ImVec2 last;
    float brightest = 1.0f;
    for (const VfxColorStop& stop : stops) brightest = std::max({brightest, stop.rgba.r, stop.rgba.g, stop.rgba.b});
    if (brightest > 1.001f) {
        for (int i = 0; i <= 80; ++i) {
            const float at = static_cast<float>(i) / 80.0f;
            const glm::vec4 c = EvaluateGradient(stops, at);
            const float glow = std::max(std::max({c.r, c.g, c.b}) - 1.0f, 0.0f) / (brightest - 1.0f);
            const ImVec2 p(xOf(at), low.y + barHeight * 0.58f * (1.0f - glow * 0.9f));
            if (i > 0) { draw->AddLine(last, p, IM_COL32(0, 0, 0, 140), 3.0f * s); draw->AddLine(last, p, IM_COL32(255, 255, 255, 230), 1.3f * s); }
            last = p;
        }
    }
    draw->AddRect(low, high, ImGui::GetColorU32(ImGuiCol_Border), 2.0f * s);
    if (playhead >= 0.0f && playhead <= 1.0f) draw->AddLine(ImVec2(xOf(playhead), low.y), ImVec2(xOf(playhead), high.y), IM_COL32(255, 190, 80, 220), 1.5f * s);
    for (size_t i = 0; i < stops.size(); ++i) {
        const float x = xOf(stops[i].t), y = high.y + 1.0f * s, r = 6.0f * s;
        const bool isSelected = static_cast<int>(i) == selected;
        const ImU32 edge = ImGui::GetColorU32(isSelected ? style.Colors[ImGuiCol_CheckMark] : static_cast<int>(i) == over ? style.Colors[ImGuiCol_Text] : WithAlpha(style.Colors[ImGuiCol_Text], 0.55f));
        draw->AddTriangleFilled(ImVec2(x, y), ImVec2(x + r, y + r), ImVec2(x - r, y + r), edge);
        draw->AddRectFilled(ImVec2(x - r, y + r), ImVec2(x + r, y + r + 9.0f * s), edge, 1.5f * s);
        draw->AddRectFilled(ImVec2(x - r + 1.5f * s, y + r + 0.5f * s), ImVec2(x + r - 1.5f * s, y + r + 7.5f * s), DisplayColor(stops[i].rgba, true), 1.0f * s);
    }
    if (hovered && over < 0) ImGui::SetTooltip("Click to add a color");
    ImGui::PopID();
    return changed;
}

bool GradientStopFields(std::vector<VfxColorStop>& stops, int& selected) {
    if (selected < 0 || selected >= static_cast<int>(stops.size())) {
        ImGui::TextDisabled("Pick a marker to change its color");
        return false;
    }
    VfxColorStop& stop = stops[static_cast<size_t>(selected)];
    const float s = UiScale(), gap = 4.0f * s;
    ImGui::PushID("Stop");
    bool changed = false;
    float brightness = std::max({stop.rgba.r, stop.rgba.g, stop.rgba.b, 1.0f});
    glm::vec3 color = glm::vec3(stop.rgba) / brightness;
    const float each = (ImGui::GetContentRegionAvail().x - ImGui::GetFrameHeight() - gap * 3.0f) / 3.0f;
    bool edited = ImGui::ColorEdit3("##Color", &color.x, ImGuiColorEditFlags_NoInputs | ImGuiColorEditFlags_PickerHueWheel);
    ImGui::SameLine(0.0f, gap);
    ImGui::SetNextItemWidth(each);
    edited |= ImGui::DragFloat("##Brightness", &brightness, 0.03f, 1.0f, 50.0f, "HDR %.2fx", ImGuiSliderFlags_AlwaysClamp);
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Brighter than white. Feeds Bloom");
    if (edited) { stop.rgba = glm::vec4(color * brightness, stop.rgba.a); changed = true; }
    ImGui::SameLine(0.0f, gap);
    ImGui::SetNextItemWidth(each);
    changed |= ImGui::SliderFloat("##Alpha", &stop.rgba.a, 0.0f, 1.0f, "Alpha %.2f", ImGuiSliderFlags_AlwaysClamp);
    ImGui::SameLine(0.0f, gap);
    ImGui::SetNextItemWidth(each);
    const float first = selected > 0 ? stops[static_cast<size_t>(selected) - 1].t : 0.0f, last = selected + 1 < static_cast<int>(stops.size()) ? stops[static_cast<size_t>(selected) + 1].t : 1.0f;
    changed |= ImGui::DragFloat("##Place", &stop.t, 0.002f, first, last, "At %.3f", ImGuiSliderFlags_AlwaysClamp);
    ImGui::PopID();
    return changed;
}

} // namespace velvet

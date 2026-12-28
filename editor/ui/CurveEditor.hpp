#pragma once

// Editors for values over a particle's life: a spline with draggable keys and an HDR color gradient.

#include <vector>

#include <imgui.h>

#include "engine/vfx/VfxTypes.hpp"

namespace velvet {

struct CurveEditorState {
    int selected = -1;
    int dragging = 0;        // 1 = key, 2 = left tangent, 3 = right tangent
    ImVec2 grab{0.0f, 0.0f}; // From the mouse to what it holds
    float low = 0.0f, high = 1.0f; // Shown now. Follows the curve while nothing is dragged
};

// Double-click adds a key, right-click opens its menu, Delete removes it. Values stay within `low` and
// `high`. True when the curve changed. `playhead` below 0 is hidden.
bool CurveEditor(const char* id, VfxCurve& curve, CurveEditorState& state, ImVec2 size, float low, float high, float playhead = -1.0f);

// Shapes to start from, the smooth button and exact numbers for the selected key
bool CurveToolbar(VfxCurve& curve, CurveEditorState& state, float low, float high);

void DrawCurve(ImDrawList* draw, ImVec2 min, ImVec2 max, const VfxCurve& curve, float low, float high, ImU32 color, float thickness);
void CurveRange(const VfxCurve& curve, float& low, float& high); // What to show of it

// Click the bar to add a color, drag the markers, right-click or Delete removes one
bool GradientBar(const char* id, std::vector<VfxColorStop>& stops, int& selected, float width, float playhead = -1.0f);
bool GradientStopFields(std::vector<VfxColorStop>& stops, int& selected); // Color, brightness, alpha and place of the selected one
void DrawGradient(ImDrawList* draw, ImVec2 min, ImVec2 max, const std::vector<VfxColorStop>& stops, bool alphaBelow);

} // namespace velvet

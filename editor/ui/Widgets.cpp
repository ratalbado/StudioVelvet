#include "editor/ui/Widgets.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <vector>

#include <imgui_internal.h>
#include <imgui_stdlib.h>

#include "editor/ui/ThemeManager.hpp"
#include "engine/core/Paths.hpp"

namespace fs = std::filesystem;

namespace velvet {

namespace {

float g_scale = 1.0f;

// The first of these files that exists
fs::path FirstFont(std::initializer_list<const char*> names) {
    std::vector<fs::path> folders;
#ifdef _WIN32
    if (const wchar_t* windows = _wgetenv(L"WINDIR")) folders.push_back(fs::path(windows) / "Fonts");
    if (const wchar_t* local = _wgetenv(L"LOCALAPPDATA")) folders.push_back(fs::path(local) / "Microsoft/Windows/Fonts"); // Installed for one user
#else
    folders = {"/System/Library/Fonts", "/Library/Fonts", "/usr/share/fonts/truetype/inter", "/usr/share/fonts/truetype/dejavu", "/usr/share/fonts/TTF"};
#endif
    std::error_code ec;
    for (const char* name : names) for (const fs::path& folder : folders) if (fs::is_regular_file(folder / name, ec)) return folder / name;
    return {};
}

// Checked first: the font reader trusts what the file says about itself
bool LooksLikeFont(const fs::path& file) {
    std::ifstream in(file, std::ios::binary);
    std::vector<unsigned char> d((std::istreambuf_iterator<char>(in)), {});
    if (d.size() < 12 || d.size() > 64u * 1024u * 1024u) return false;
    auto u16 = [&](size_t at) { return static_cast<uint32_t>(d[at]) << 8 | d[at + 1]; };
    auto u32 = [&](size_t at) { return u16(at) << 16 | u16(at + 2); };
    const uint32_t kind = u32(0);
    if (kind != 0x00010000u && kind != 0x74727565u && kind != 0x4F54544Fu) return false; // TrueType, "true", OpenType
    const size_t tables = u16(4);
    if (tables == 0 || 12 + tables * 16 > d.size()) return false;
    bool map = false, head = false;
    for (size_t i = 0; i < tables; ++i) {
        const size_t at = 12 + i * 16;
        const uint32_t tag = u32(at);
        const uint64_t offset = u32(at + 8), length = u32(at + 12);
        if (offset + length > d.size()) return false;
        map |= tag == 0x636D6170u;  // cmap
        head |= tag == 0x68656164u; // head
    }
    return map && head;
}

} // namespace

float UiScale() { return g_scale; }
void SetUiScale(float scale) { g_scale = scale; }

// -----------------------------------------------------------------------------
// Fonts
// -----------------------------------------------------------------------------

std::string UiFonts::Load(const std::string& customFont) {
    ImFontAtlas* atlas = ImGui::GetIO().Fonts;
    std::string problem;
    const fs::path custom = PathFromUtf8(customFont);
    const bool useCustom = !customFont.empty() && LooksLikeFont(custom);
    if (!customFont.empty() && !useCustom) problem = "That file is not a font Studio can read (.ttf or .otf).";

    const std::vector<ImFont*> old(atlas->Fonts.begin(), atlas->Fonts.end());
    auto add = [&](const fs::path& file, bool fixedWidth) -> ImFont* {
        ImFontConfig config;
        config.OversampleH = fixedWidth ? 2 : 3;
        config.OversampleV = 1;
        config.PixelSnapH = fixedWidth; // Whole pixels, so colored code lines up with the cursor
        ImFont* font = file.empty() ? nullptr : atlas->AddFontFromFileTTF(PathToUtf8(file).c_str(), 16.0f, &config);
        if (!font) return atlas->AddFontDefault();
        // Symbols the font does not have, e.g. in chat messages
        if (const fs::path symbols = FirstFont({"seguisym.ttf"}); !symbols.empty()) {
            ImFontConfig merge;
            merge.MergeMode = true;
            merge.OversampleH = 2;
            atlas->AddFontFromFileTTF(PathToUtf8(symbols).c_str(), 16.0f, &merge);
        }
        return font;
    };
    text = add(useCustom ? custom : FirstFont({"Inter-Regular.ttf", "Inter.ttf", "segoeui.ttf", "Helvetica.ttc", "DejaVuSans.ttf"}), false);
    bold = useCustom ? text : add(FirstFont({"Inter-SemiBold.ttf", "seguisb.ttf", "segoeuib.ttf", "DejaVuSans-Bold.ttf"}), false);
    code = add(FirstFont({"JetBrainsMono-Regular.ttf", "JetBrainsMonoNL-Regular.ttf", "CascadiaMono.ttf", "consola.ttf", "Menlo.ttc", "DejaVuSansMono.ttf"}), true);
    ImGui::GetIO().FontDefault = text;
    for (ImFont* font : old) atlas->RemoveFont(font);
    return problem;
}

// -----------------------------------------------------------------------------
// Icons, drawn on a 16 x 16 grid
// -----------------------------------------------------------------------------

Icon IconFor(ClassType type) {
    switch (type) {
        case ClassType::DataModel:    return Icon::Game;
        case ClassType::Workspace:    return Icon::Workspace;
        case ClassType::Lighting:     return Icon::Lighting;
        case ClassType::SoundService:      return Icon::SoundService;
        case ClassType::StarterGui:        return Icon::StarterGui;
        case ClassType::ReplicatedStorage: return Icon::ReplicatedStorage;
        case ClassType::ServerStorage:     return Icon::ServerStorage;
        case ClassType::Folder:            return Icon::Folder;
        case ClassType::Part:         return Icon::Part;
        case ClassType::MeshPart:     return Icon::MeshPart;
        case ClassType::VfxSystem:    return Icon::Vfx;
        case ClassType::Sound:        return Icon::Sound;
        case ClassType::ScreenGui:    return Icon::ScreenGui;
        case ClassType::Script:       return Icon::Script;
        case ClassType::ModuleScript: return Icon::ModuleScript;
        case ClassType::Terrain:      return Icon::Terrain;
    }
    return Icon::File;
}

ImVec4 IconColor(ClassType type, bool light) {
    ImVec4 c(0.8f, 0.8f, 0.8f, 1.0f);
    switch (type) {
        case ClassType::DataModel:    c = {0.70f, 0.75f, 0.85f, 1.0f}; break;
        case ClassType::Workspace:    c = {0.36f, 0.80f, 0.52f, 1.0f}; break;
        case ClassType::Lighting:     c = {1.00f, 0.80f, 0.30f, 1.0f}; break;
        case ClassType::SoundService:      c = {0.38f, 0.86f, 0.70f, 1.0f}; break;
        case ClassType::StarterGui:        c = {0.94f, 0.52f, 0.82f, 1.0f}; break;
        case ClassType::ReplicatedStorage: c = {0.42f, 0.84f, 0.96f, 1.0f}; break;
        case ClassType::ServerStorage:     c = {0.62f, 0.74f, 0.96f, 1.0f}; break;
        case ClassType::Folder:            c = {0.96f, 0.76f, 0.36f, 1.0f}; break;
        case ClassType::Part:         c = {0.38f, 0.70f, 0.98f, 1.0f}; break;
        case ClassType::MeshPart:     c = {0.32f, 0.86f, 0.80f, 1.0f}; break;
        case ClassType::VfxSystem:    c = {1.00f, 0.55f, 0.26f, 1.0f}; break;
        case ClassType::Sound:        c = {0.52f, 0.90f, 0.56f, 1.0f}; break;
        case ClassType::ScreenGui:    c = {0.96f, 0.62f, 0.86f, 1.0f}; break;
        case ClassType::Script:       c = {0.72f, 0.58f, 0.98f, 1.0f}; break;
        case ClassType::ModuleScript: c = {0.46f, 0.72f, 1.00f, 1.0f}; break;
        case ClassType::Terrain:      c = {0.52f, 0.82f, 0.38f, 1.0f}; break;
    }
    return light ? ImVec4(c.x * 0.68f, c.y * 0.68f, c.z * 0.72f, 1.0f) : c;
}

ImVec4 IconColorOnTheme(ImVec4 c) {
    const ImVec4 text = ImGui::GetStyleColorVec4(ImGuiCol_Text);
    return text.x + text.y + text.z < 1.5f ? ImVec4(c.x * 0.68f, c.y * 0.68f, c.z * 0.72f, c.w) : c;
}

void DrawIcon(ImDrawList* draw, Icon icon, ImVec2 center, float size, ImU32 color) {
    const float u = size / 16.0f, w = std::max(1.35f * u, 1.0f);
    const ImVec2 o(center.x - size * 0.5f, center.y - size * 0.5f);
    const ImU32 soft = (color & 0x00FFFFFF) | ((((color >> 24) * 90) / 255) << 24); // See-through fill
    auto p = [&](float x, float y) { return ImVec2(o.x + x * u, o.y + y * u); };
    auto line = [&](float x0, float y0, float x1, float y1) { draw->AddLine(p(x0, y0), p(x1, y1), color, w); };
    auto path = [&](std::initializer_list<ImVec2> points, bool closed, bool fill = false) {
        ImVec2 v[12];
        int n = 0;
        for (const ImVec2& q : points) if (n < 12) v[n++] = p(q.x, q.y);
        if (fill) draw->AddConvexPolyFilled(v, n, soft);
        for (int i = 0; i + (closed ? 0 : 1) < n; ++i) draw->AddLine(v[i], v[(i + 1) % n], color, w);
    };
    auto rect = [&](float x0, float y0, float x1, float y1, float r = 1.0f, bool fill = false) {
        if (fill) draw->AddRectFilled(p(x0, y0), p(x1, y1), soft, r * u);
        draw->AddRect(p(x0, y0), p(x1, y1), color, r * u, 0, w);
    };
    auto circle = [&](float x, float y, float r, bool fill = false) {
        if (fill) draw->AddCircleFilled(p(x, y), r * u, soft, 24);
        draw->AddCircle(p(x, y), r * u, color, 24, w);
    };
    auto dot = [&](float x, float y, float r) { draw->AddCircleFilled(p(x, y), r * u, color, 16); };
    auto tri = [&](ImVec2 a, ImVec2 b, ImVec2 c) { draw->AddTriangleFilled(p(a.x, a.y), p(b.x, b.y), p(c.x, c.y), color); };
    auto arc = [&](float x, float y, float r, float from, float to) { // Degrees, clockwise from the right
        draw->PathArcTo(p(x, y), r * u, from * IM_PI / 180.0f, to * IM_PI / 180.0f, 24);
        draw->PathStroke(color, 0, w);
    };

    switch (icon) {
        case Icon::None: case Icon::File:
            if (icon == Icon::File) { path({{4, 2}, {9.5f, 2}, {12.5f, 5}, {12.5f, 14}, {4, 14}}, true, true); path({{9.5f, 2}, {9.5f, 5}, {12.5f, 5}}, false); }
            break;
        case Icon::Game: rect(2, 5, 14, 12, 3.0f, true); line(5, 7, 5, 10); line(3.5f, 8.5f, 6.5f, 8.5f); dot(10, 9.6f, 0.9f); dot(12, 7.6f, 0.9f); break;
        case Icon::Workspace: case Icon::World:
            circle(8, 8, 5.8f, icon == Icon::Workspace); line(2.2f, 8, 13.8f, 8);
            draw->AddEllipse(p(8, 8), ImVec2(2.6f * u, 5.8f * u), color, 0.0f, 24, w);
            break;
        case Icon::Lighting:
            circle(8, 8, 2.9f, true);
            for (int i = 0; i < 8; ++i) { const float a = static_cast<float>(i) * IM_PI / 4.0f, c = std::cos(a), s = std::sin(a); line(8 + c * 4.7f, 8 + s * 4.7f, 8 + c * 6.4f, 8 + s * 6.4f); }
            break;
        case Icon::SoundService: line(3, 6.5f, 3, 9.5f); line(5.5f, 4, 5.5f, 12); line(8, 2, 8, 14); line(10.5f, 5, 10.5f, 11); line(13, 6.8f, 13, 9.2f); break;
        case Icon::StarterGui: case Icon::Layout: rect(2, 3, 14, 13, 1.5f, icon == Icon::StarterGui); line(2, 6, 14, 6); line(6.2f, 6, 6.2f, 13); break;
        case Icon::ReplicatedStorage: rect(2.2f, 2.6f, 10.6f, 10.4f, 1.4f, true); rect(5.4f, 5.6f, 13.8f, 13.4f, 1.4f, true); break;
        case Icon::ServerStorage: rect(2.4f, 2.2f, 13.6f, 6.0f, 1.0f, true); rect(2.4f, 6.8f, 13.6f, 10.4f, 1.0f, true); rect(2.4f, 11.2f, 13.6f, 14.4f, 1.0f, true); dot(4.4f, 4.1f, 0.7f); dot(4.4f, 8.6f, 0.7f); dot(4.4f, 12.8f, 0.7f); break;
        case Icon::Folder: case Icon::Open:
            path({{2, 13}, {2, 3.5f}, {6, 3.5f}, {7.5f, 5.3f}, {14, 5.3f}, {14, 13}}, true, true);
            if (icon == Icon::Open) path({{8, 11.6f}, {8, 7.6f}, {6.2f, 9.4f}}, false), line(8, 7.6f, 9.8f, 9.4f);
            break;
        case Icon::Part: path({{8, 1.8f}, {13.8f, 4.8f}, {13.8f, 11.2f}, {8, 14.2f}, {2.2f, 11.2f}, {2.2f, 4.8f}}, true, true); path({{2.2f, 4.8f}, {8, 7.8f}, {13.8f, 4.8f}}, false); line(8, 7.8f, 8, 14.2f); break;
        case Icon::MeshPart: path({{8, 1.6f}, {14.2f, 6}, {11.8f, 13.6f}, {4.2f, 13.6f}, {1.8f, 6}}, true, true); path({{1.8f, 6}, {14.2f, 6}, {4.2f, 13.6f}, {8, 1.6f}, {11.8f, 13.6f}, {1.8f, 6}}, false); break;
        case Icon::Vfx:
            for (const auto& [x, y, r] : {std::array<float, 3>{6.5f, 9, 5}, {12.3f, 4, 2.8f}, {12.8f, 12.6f, 1.9f}}) {
                const ImVec2 star[] = {p(x, y - r), p(x + r * 0.24f, y - r * 0.24f), p(x + r, y), p(x + r * 0.24f, y + r * 0.24f), p(x, y + r), p(x - r * 0.24f, y + r * 0.24f), p(x - r, y), p(x - r * 0.24f, y - r * 0.24f)};
                draw->AddConcavePolyFilled(star, 8, color);
            }
            break;
        case Icon::Sound: line(6, 11.8f, 6, 3.2f); line(6, 3.2f, 12.6f, 2); line(12.6f, 2, 12.6f, 10.4f); line(6, 5.4f, 12.6f, 4.2f); dot(4.4f, 12, 2.0f); dot(11, 10.7f, 2.0f); break;
        case Icon::ScreenGui: rect(1.8f, 2.6f, 14.2f, 11, 1.4f, true); line(5.5f, 13.6f, 10.5f, 13.6f); line(8, 11, 8, 13.6f); rect(4, 5, 8, 7.6f, 0.5f); line(10, 5.4f, 12, 5.4f); break;
        case Icon::Script: path({{3.5f, 1.8f}, {12.5f, 1.8f}, {12.5f, 14.2f}, {3.5f, 14.2f}}, true, true); line(5.6f, 5, 10.4f, 5); line(5.6f, 8, 10.4f, 8); line(5.6f, 11, 8.6f, 11); break;
        case Icon::ModuleScript: path({{3.0f, 2.0f}, {13.0f, 2.0f}, {13.0f, 14.0f}, {3.0f, 14.0f}}, true, true); path({{8, 4.4f}, {11.2f, 6.2f}, {11.2f, 9.8f}, {8, 11.6f}, {4.8f, 9.8f}, {4.8f, 6.2f}}, true, true); line(8, 8.0f, 8, 11.6f); line(4.8f, 6.2f, 8, 8.0f); line(11.2f, 6.2f, 8, 8.0f); break;
        case Icon::Select: path({{3.5f, 1.8f}, {3.5f, 12.8f}, {6.4f, 10.2f}, {8.4f, 14.2f}, {10.4f, 13.2f}, {8.5f, 9.4f}, {12.3f, 9.2f}}, true); break;
        case Icon::Move:
            line(8, 3, 8, 13); line(3, 8, 13, 8);
            tri({8, 0.8f}, {5.9f, 3.7f}, {10.1f, 3.7f}); tri({8, 15.2f}, {5.9f, 12.3f}, {10.1f, 12.3f}); tri({0.8f, 8}, {3.7f, 5.9f}, {3.7f, 10.1f}); tri({15.2f, 8}, {12.3f, 5.9f}, {12.3f, 10.1f});
            break;
        case Icon::Scale: rect(2, 7.4f, 8.6f, 14, 0.8f, true); path({{8.6f, 2}, {14, 2}, {14, 7.4f}}, false); line(14, 2, 9.6f, 6.4f); break;
        case Icon::Rotate: case Icon::Refresh: arc(8, 8, 5.4f, -50, 215); tri({13.9f, 5.9f}, {9.6f, 4.9f}, {13.0f, 1.7f}); break;
        case Icon::Undo: case Icon::Reset: arc(8.4f, 8.8f, 4.6f, -150, 100); tri({1.9f, 6.9f}, {6.9f, 7.8f}, {4.0f, 3.0f}); break;
        case Icon::Redo: arc(7.6f, 8.8f, 4.6f, 80, 330); tri({14.1f, 6.9f}, {9.1f, 7.8f}, {12.0f, 3.0f}); break;
        case Icon::Collisions: rect(1.6f, 4, 7.6f, 12, 1.0f, true); rect(8.6f, 4, 14.4f, 12, 1.0f); break;
        case Icon::Snap: path({{3, 2.4f}, {3, 8}}, false); path({{13, 2.4f}, {13, 8}}, false); arc(8, 8, 5, 0, 180); path({{6, 2.4f}, {6, 8}}, false); path({{10, 2.4f}, {10, 8}}, false); arc(8, 8, 2, 0, 180); line(3, 2.4f, 6, 2.4f); line(10, 2.4f, 13, 2.4f); line(3, 5, 6, 5); line(10, 5, 13, 5); break;
        case Icon::Local: line(6, 10, 6, 2.5f); line(6, 10, 13.5f, 10); line(6, 10, 2.2f, 13.8f); tri({6, 0.9f}, {4.2f, 3.6f}, {7.8f, 3.6f}); tri({15.1f, 10}, {12.4f, 8.2f}, {12.4f, 11.8f}); break;
        case Icon::Cut: circle(4.3f, 12, 2.1f); circle(11.7f, 12, 2.1f); line(5.4f, 10.2f, 11.4f, 1.8f); line(10.6f, 10.2f, 4.6f, 1.8f); break;
        case Icon::Copy: rect(5.2f, 5.2f, 13.6f, 14, 1.2f, true); path({{3.4f, 10.6f}, {2.4f, 10.6f}, {2.4f, 2}, {10.6f, 2}, {10.6f, 3.2f}}, false); break;
        case Icon::Paste: rect(3, 3, 13, 14.2f, 1.2f, true); rect(5.6f, 1.6f, 10.4f, 4.4f, 0.8f); line(5.4f, 8, 10.6f, 8); line(5.4f, 11, 9, 11); break;
        case Icon::Duplicate: rect(2, 2, 9.6f, 9.6f, 1.2f); rect(6.4f, 6.4f, 14, 14, 1.2f, true); line(10.2f, 8.4f, 10.2f, 12); line(8.4f, 10.2f, 12, 10.2f); break;
        case Icon::Delete: line(2.6f, 4, 13.4f, 4); path({{6, 4}, {6, 2.2f}, {10, 2.2f}, {10, 4}}, false); path({{4, 4}, {4.6f, 14}, {11.4f, 14}, {12, 4}}, false); line(6.6f, 6.6f, 6.8f, 11.6f); line(9.4f, 6.6f, 9.2f, 11.6f); break;
        case Icon::Group: rect(4.4f, 4.4f, 11.6f, 11.6f, 0.8f, true); for (const float x : {2.0f, 14.0f}) for (const float y : {2.0f, 14.0f}) { line(x, y, x < 8 ? 4.6f : 11.4f, y); line(x, y, x, y < 8 ? 4.6f : 11.4f); } break;
        case Icon::Ungroup: rect(1.8f, 1.8f, 7.2f, 7.2f, 0.8f, true); rect(8.8f, 8.8f, 14.2f, 14.2f, 0.8f, true); line(10, 6, 13, 3); path({{10.6f, 3}, {13, 3}, {13, 5.4f}}, false); break;
        case Icon::Rename: path({{2.4f, 13.6f}, {3.2f, 10.2f}, {10.8f, 2.6f}, {13.4f, 5.2f}, {5.8f, 12.8f}}, true, true); line(9.2f, 4.2f, 11.8f, 6.8f); break;
        case Icon::Play: tri({4, 2.2f}, {4, 13.8f}, {13.6f, 8}); break;
        case Icon::Stop: draw->AddRectFilled(p(3.4f, 3.4f), p(12.6f, 12.6f), color, 1.4f * u); break;
        case Icon::Pause: draw->AddRectFilled(p(4, 3), p(6.8f, 13), color, 0.8f * u); draw->AddRectFilled(p(9.2f, 3), p(12, 13), color, 0.8f * u); break;
        case Icon::Save: path({{2.2f, 2.2f}, {11.4f, 2.2f}, {13.8f, 4.6f}, {13.8f, 13.8f}, {2.2f, 13.8f}}, true, true); path({{5, 2.2f}, {5, 5.8f}, {10.4f, 5.8f}, {10.4f, 2.2f}}, false); rect(4.8f, 8.8f, 11.2f, 13.8f, 0.4f); break;
        case Icon::Export: path({{10, 8}, {13, 8}, {13, 14}, {3, 14}, {3, 8}, {6, 8}}, false); line(8, 10.6f, 8, 3); tri({8, 0.9f}, {5.6f, 4.2f}, {10.4f, 4.2f}); break;
        case Icon::Plus: line(8, 3, 8, 13); line(3, 8, 13, 8); break;
        case Icon::Close: line(4, 4, 12, 12); line(12, 4, 4, 12); break;
        case Icon::Search: circle(7, 7, 4.4f); line(10.2f, 10.2f, 14, 14); break;
        case Icon::Settings:
            circle(8, 8, 2.2f); circle(8, 8, 4.7f);
            for (int i = 0; i < 8; ++i) { const float a = (static_cast<float>(i) + 0.5f) * IM_PI / 4.0f, c = std::cos(a), s = std::sin(a); draw->AddLine(p(8 + c * 4.7f, 8 + s * 4.7f), p(8 + c * 6.7f, 8 + s * 6.7f), color, w * 1.7f); }
            break;
        case Icon::Palette: circle(8, 8, 6.1f, true); dot(5, 6.4f, 1.1f); dot(8.4f, 4.6f, 1.1f); dot(11.4f, 7, 1.1f); circle(9.6f, 10.8f, 1.6f); break;
        case Icon::Picture: rect(1.8f, 3, 14.2f, 13, 1.4f, true); path({{2.6f, 12}, {6, 7.6f}, {8.6f, 10.4f}, {10.6f, 8.6f}, {13.4f, 12}}, false); dot(11, 5.8f, 1.1f); break;
        case Icon::Keyboard: rect(1.2f, 4, 14.8f, 12, 1.4f, true); for (const float x : {4.0f, 6.7f, 9.3f, 12.0f}) dot(x, 6.7f, 0.8f); line(5, 9.7f, 11, 9.7f); break;
        case Icon::People: circle(5.8f, 5.2f, 2.5f, true); arc(5.8f, 13.6f, 4.5f, 180, 360); circle(11.4f, 6, 1.9f); arc(11.4f, 13.2f, 3.4f, 270, 360); break;
        case Icon::Link: arc(5.4f, 10.6f, 3.1f, 20, 250); arc(10.6f, 5.4f, 3.1f, 200, 430); line(6, 10, 10, 6); break;
        case Icon::Leave: path({{8.6f, 2.4f}, {2.8f, 2.4f}, {2.8f, 13.6f}, {8.6f, 13.6f}}, false); line(6.4f, 8, 12, 8); tri({14.6f, 8}, {11.2f, 5.6f}, {11.2f, 10.4f}); break;
        case Icon::Focus: for (const float x : {2.2f, 13.8f}) for (const float y : {2.2f, 13.8f}) { line(x, y, x < 8 ? 5.4f : 10.6f, y); line(x, y, x, y < 8 ? 5.4f : 10.6f); } circle(8, 8, 2.4f, true); break;
        case Icon::Colliders: path({{8, 1.8f}, {13.8f, 4.8f}, {13.8f, 11.2f}, {8, 14.2f}, {2.2f, 11.2f}, {2.2f, 4.8f}}, true); path({{2.2f, 4.8f}, {8, 7.8f}, {13.8f, 4.8f}}, false); path({{2.2f, 11.2f}, {8, 8.2f}, {13.8f, 11.2f}}, false); line(8, 1.8f, 8, 14.2f); break;
        case Icon::Lock: rect(3.2f, 7.2f, 12.8f, 14, 1.2f, true); arc(8, 7.2f, 3.2f, 180, 360); break;
        case Icon::Turn: draw->AddEllipse(p(8, 10.4f), ImVec2(6.2f * u, 2.8f * u), color, 0.0f, 24, w); line(8, 10.4f, 8, 1.8f); tri({8, 0.6f}, {6.2f, 3.6f}, {9.8f, 3.6f}); break;
        case Icon::Tilt: draw->AddEllipse(p(5.6f, 8), ImVec2(2.8f * u, 6.2f * u), color, 0.0f, 24, w); line(5.6f, 8, 14.2f, 8); tri({15.4f, 8}, {12.4f, 6.2f}, {12.4f, 9.8f}); break;
        case Icon::Code: path({{5, 4}, {1.6f, 8}, {5, 12}}, false); path({{11, 4}, {14.4f, 8}, {11, 12}}, false); line(9.4f, 2.8f, 6.6f, 13.2f); break;
        case Icon::Check: path({{3, 8.4f}, {6.6f, 12}, {13.2f, 4.4f}}, false); break;
        case Icon::More: dot(3.6f, 8, 1.3f); dot(8, 8, 1.3f); dot(12.4f, 8, 1.3f); break;
        case Icon::Terrain: path({{1.4f, 13}, {5.6f, 5}, {8.4f, 9.4f}, {10.6f, 6.6f}, {14.6f, 13}}, true, true); circle(12.4f, 3.4f, 1.3f); break;
        case Icon::TerrainRaise: path({{1.4f, 13.6f}, {4.6f, 12.6f}, {8, 8.6f}, {11.4f, 12.6f}, {14.6f, 13.6f}}, false); line(8, 6.4f, 8, 3.4f); tri({8, 0.9f}, {5.8f, 3.9f}, {10.2f, 3.9f}); break;
        case Icon::TerrainSmooth: path({{1.4f, 5.4f}, {3.6f, 2.6f}, {5.4f, 5.8f}, {7.6f, 2.6f}, {9.6f, 5.8f}, {11.8f, 2.6f}, {14.6f, 5.4f}}, false); path({{1.4f, 12.6f}, {4.6f, 11}, {8, 10.4f}, {11.4f, 11}, {14.6f, 12.6f}}, false); break;
        case Icon::TerrainFlatten: line(1.4f, 12, 14.6f, 12); line(8, 2, 8, 6.6f); tri({8, 9.6f}, {5.8f, 6.4f}, {10.2f, 6.4f}); break;
        case Icon::TerrainErode: path({{1.4f, 5}, {5.4f, 6}, {8, 13}, {10.6f, 6}, {14.6f, 5}}, false); line(4.4f, 1.6f, 3.6f, 3.4f); line(8.4f, 2.2f, 7.6f, 5.4f); line(12.4f, 1.6f, 11.6f, 3.4f); break;
        case Icon::TerrainTerrace: path({{1.4f, 13}, {4.6f, 13}, {4.6f, 9.6f}, {8, 9.6f}, {8, 6.2f}, {11.4f, 6.2f}, {11.4f, 2.8f}, {14.6f, 2.8f}}, false); break;
        case Icon::Paint: dot(8, 8, 5.6f); circle(8, 8, 6.6f); break;
        case Icon::Water: for (const float y : {4.6f, 8.0f, 11.4f}) path({{1.4f, y}, {3.6f, y - 1.6f}, {5.8f, y}, {8, y + 1.2f}, {10.2f, y}, {12.4f, y - 1.6f}, {14.6f, y}}, false); break;
        case Icon::Grass: path({{4.6f, 14}, {4.2f, 9}, {1.8f, 5.6f}}, false); path({{8, 14}, {8, 7.4f}, {9.2f, 1.8f}}, false); path({{11.4f, 14}, {11.9f, 9.6f}, {14.4f, 7}}, false); line(1.6f, 14, 14.6f, 14); break;
    }
}

void IconText(Icon icon, ImU32 color) {
    const float size = ImGui::GetFontSize();
    const ImVec2 at = ImGui::GetCursorScreenPos();
    const float middle = at.y + ImGui::GetCurrentWindow()->DC.CurrLineTextBaseOffset + size * 0.5f;
    DrawIcon(ImGui::GetWindowDrawList(), icon, ImVec2(at.x + size * 0.5f, middle), size, color);
    ImGui::Dummy(ImVec2(size, size));
    ImGui::SameLine(0.0f, 6.0f * UiScale());
}

// -----------------------------------------------------------------------------
// Buttons
// -----------------------------------------------------------------------------

float Animate(ImGuiID id, bool on, float speed) {
    float* value = ImGui::GetStateStorage()->GetFloatRef(id ^ 0x5A17u, 0.0f);
    *value += ((on ? 1.0f : 0.0f) - *value) * (1.0f - std::exp(-speed * ImGui::GetIO().DeltaTime));
    return *value;
}

namespace {

// Shared look: glows on hover, accent when active
bool ButtonBase(ImVec2 size, bool active, bool enabled, ImU32& content) {
    ImGui::BeginDisabled(!enabled);
    const bool pressed = ImGui::Button("##b", size);
    ImGui::EndDisabled();
    const ImGuiID id = ImGui::GetItemID();
    const float hover = Animate(id, enabled && ImGui::IsItemHovered()), on = Animate(id + 1, active);
    const ImVec2 low = ImGui::GetItemRectMin(), high = ImGui::GetItemRectMax();
    const ImGuiStyle& s = ImGui::GetStyle();
    ImDrawList* draw = ImGui::GetWindowDrawList();
    const ImVec4 accent = s.Colors[ImGuiCol_CheckMark];
    if (on > 0.01f) draw->AddRectFilled(low, high, ImGui::GetColorU32(WithAlpha(accent, 0.22f * on)), s.FrameRounding);
    if (hover > 0.01f) draw->AddRectFilled(low, high, ImGui::GetColorU32(WithAlpha(s.Colors[ImGuiCol_Text], (ImGui::IsItemActive() ? 0.16f : 0.09f) * hover)), s.FrameRounding);
    if (on > 0.01f) draw->AddRect(low, high, ImGui::GetColorU32(WithAlpha(accent, 0.75f * on)), s.FrameRounding);
    content = ImGui::GetColorU32(ImGuiCol_Text, enabled ? 1.0f : 0.35f);
    return pressed;
}

struct ClearButton { // The button itself is invisible, ButtonBase draws it
    ClearButton() { for (const int c : {ImGuiCol_Button, ImGuiCol_ButtonHovered, ImGuiCol_ButtonActive}) ImGui::PushStyleColor(c, IM_COL32_BLACK_TRANS); }
    ~ClearButton() { ImGui::PopStyleColor(3); }
};

void Tooltip(const char* text) { if (text && *text && ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip | ImGuiHoveredFlags_AllowWhenDisabled)) ImGui::SetTooltip("%s", text); }

} // namespace

bool IconButton(const char* id, Icon icon, const char* tooltip, bool active, ImU32 color) {
    const ClearButton clear;
    ImGui::PushID(id);
    const float size = ImGui::GetFrameHeight();
    ImU32 content;
    const bool pressed = ButtonBase(ImVec2(size, size), active, true, content);
    const ImVec2 low = ImGui::GetItemRectMin();
    DrawIcon(ImGui::GetWindowDrawList(), icon, ImVec2(low.x + size * 0.5f, low.y + size * 0.5f), ImGui::GetFontSize(), color ? color : content);
    Tooltip(tooltip);
    ImGui::PopID();
    return pressed;
}

bool RibbonButton(const char* label, Icon icon, const char* tooltip, bool active, ImU32 iconColor, bool enabled) {
    const ClearButton clear;
    ImGui::PushID(label);
    const float scale = UiScale(), textWidth = ImGui::CalcTextSize(label, nullptr, true).x;
    const ImVec2 size(std::max(textWidth + 14.0f * scale, 50.0f * scale), 56.0f * scale);
    ImU32 content;
    const bool pressed = ButtonBase(size, active, enabled, content);
    const ImVec2 low = ImGui::GetItemRectMin();
    ImU32 color = iconColor && enabled ? iconColor : content;
    DrawIcon(ImGui::GetWindowDrawList(), icon, ImVec2(low.x + size.x * 0.5f, low.y + 20.0f * scale), 22.0f * scale, color);
    ImGui::GetWindowDrawList()->AddText(ImVec2(low.x + (size.x - textWidth) * 0.5f, low.y + size.y - ImGui::GetFontSize() - 4.0f * scale), content, label, ImGui::FindRenderedTextEnd(label));
    Tooltip(tooltip);
    ImGui::PopID();
    return pressed;
}

bool RibbonRow(const char* label, Icon icon, const char* tooltip, float width, bool active, bool enabled) {
    const ClearButton clear;
    ImGui::PushID(label);
    const float scale = UiScale();
    const ImVec2 size(width > 0.0f ? width : ImGui::CalcTextSize(label, nullptr, true).x + 34.0f * scale, 27.0f * scale);
    ImU32 content;
    const bool pressed = ButtonBase(size, active, enabled, content);
    const ImVec2 low = ImGui::GetItemRectMin();
    DrawIcon(ImGui::GetWindowDrawList(), icon, ImVec2(low.x + 14.0f * scale, low.y + size.y * 0.5f), 15.0f * scale, content);
    ImGui::GetWindowDrawList()->AddText(ImVec2(low.x + 26.0f * scale, low.y + (size.y - ImGui::GetFontSize()) * 0.5f), content, label, ImGui::FindRenderedTextEnd(label));
    Tooltip(tooltip);
    ImGui::PopID();
    return pressed;
}

bool PrimaryButton(const char* label, ImVec2 size) {
    const ImVec4 accent = ImGui::GetStyleColorVec4(ImGuiCol_CheckMark);
    const bool dark = accent.x * 0.30f + accent.y * 0.59f + accent.z * 0.11f > 0.6f; // Text on it
    ImGui::PushStyleColor(ImGuiCol_Button, accent);
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, Mix(accent, ImVec4(1.0f, 1.0f, 1.0f, 1.0f), 0.15f));
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, Mix(accent, ImVec4(0.0f, 0.0f, 0.0f, 1.0f), 0.15f));
    ImGui::PushStyleColor(ImGuiCol_Text, dark ? ImVec4(0.06f, 0.06f, 0.08f, 1.0f) : ImVec4(1.0f, 1.0f, 1.0f, 1.0f));
    const bool pressed = ImGui::Button(label, size);
    ImGui::PopStyleColor(4);
    return pressed;
}

bool SearchField(const char* id, const char* hint, std::string& text, float width) {
    ImGui::PushID(id);
    const float height = ImGui::GetFrameHeight(), iconSpace = ImGui::GetFontSize() + 12.0f * UiScale();
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(iconSpace, ImGui::GetStyle().FramePadding.y));
    ImGui::SetNextItemWidth(width);
    bool changed = ImGui::InputTextWithHint("##Search", hint, &text);
    ImGui::PopStyleVar();
    const ImVec2 low = ImGui::GetItemRectMin(), high = ImGui::GetItemRectMax();
    DrawIcon(ImGui::GetWindowDrawList(), Icon::Search, ImVec2(low.x + iconSpace * 0.55f, low.y + height * 0.5f), ImGui::GetFontSize() * 0.9f, ImGui::GetColorU32(ImGuiCol_TextDisabled));
    if (!text.empty()) { // A small x to clear it
        const ImVec2 center(high.x - height * 0.5f, low.y + height * 0.5f);
        const bool over = ImGui::IsMouseHoveringRect(ImVec2(high.x - height, low.y), high) && ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem);
        DrawIcon(ImGui::GetWindowDrawList(), Icon::Close, center, ImGui::GetFontSize() * 0.75f, ImGui::GetColorU32(over ? ImGuiCol_Text : ImGuiCol_TextDisabled));
        if (over) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
        if (over && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) { text.clear(); ImGui::ClearActiveID(); changed = true; }
    }
    ImGui::PopID();
    return changed;
}

bool ToggleSwitch(const char* label, bool& value) {
    const float height = ImGui::GetFrameHeight() * 0.78f, width = height * 1.8f;
    const ImVec2 at = ImGui::GetCursorScreenPos();
    const bool pressed = ImGui::InvisibleButton(label, ImVec2(width, ImGui::GetFrameHeight()));
    if (pressed) value = !value;
    const float t = Animate(ImGui::GetItemID(), value, 18.0f), y = at.y + (ImGui::GetFrameHeight() - height) * 0.5f;
    const ImGuiStyle& s = ImGui::GetStyle();
    ImDrawList* draw = ImGui::GetWindowDrawList();
    draw->AddRectFilled(ImVec2(at.x, y), ImVec2(at.x + width, y + height), ImGui::GetColorU32(Mix(s.Colors[ImGuiCol_FrameBgHovered], s.Colors[ImGuiCol_CheckMark], t)), height * 0.5f);
    draw->AddRect(ImVec2(at.x, y), ImVec2(at.x + width, y + height), ImGui::GetColorU32(ImGuiCol_Border), height * 0.5f);
    draw->AddCircleFilled(ImVec2(at.x + height * 0.5f + (width - height) * t, y + height * 0.5f), height * 0.36f, IM_COL32_WHITE, 20);
    if (const char* end = ImGui::FindRenderedTextEnd(label); end != label) { ImGui::SameLine(); ImGui::AlignTextToFramePadding(); ImGui::TextUnformatted(label, end); }
    return pressed;
}

bool ContainsText(const std::string& text, const std::string& word) {
    const auto same = [](char a, char b) { return std::tolower(static_cast<unsigned char>(a)) == std::tolower(static_cast<unsigned char>(b)); };
    return std::search(text.begin(), text.end(), word.begin(), word.end(), same) != text.end();
}

} // namespace velvet

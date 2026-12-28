#pragma once

// The "VFX Studio" window: every setting of one VfxSystem, with its own small 3D preview, timeline,
// curve editor and color gradients. It edits the Instance in the scene directly, so undo, saving
// and Team Create work like in the Properties panel.

#include <cstdint>
#include <string>
#include <vector>

#include <entt/entt.hpp>
#include <imgui.h>

#include "editor/building/Keybinds.hpp"
#include "editor/ui/CurveEditor.hpp"
#include "engine/ecs/World.hpp"
#include "engine/render/Framebuffer.hpp"
#include "engine/render/Shader.hpp"
#include "engine/vfx/VfxTypes.hpp"

namespace velvet {

class StudioApp;
class VfxManager;

// A group of settings that can be copied from one layer to another
enum class VfxModule { Spawn, Shape, Start, Renderer, Material, Color, Values, Forces, SubEmitters, Parameters, Count };
void CopyVfxModule(VfxModule module, const VfxEmitterConfig& from, VfxEmitterConfig& to);

class VfxStudioPanel {
public:
    void Open(uint64_t uuid); // Of a VfxSystem, 0 = the selected one
    bool IsOpen() const { return m_open; }
    void Close() { m_open = false; }
    void Draw(StudioApp& app, float dt);
    void BeforeEdit(StudioApp& app); // On a click, before any field sees it: what is edited here is also what is selected
    bool TakeShortcut(Action action); // While this window has the focus, Delete, Copy and so on mean its layers and keys
    void Shutdown(StudioApp& app);

private:
    enum class Move { Still, Circle, Line, Turn };
    enum class CurveKind { Size, Dissolve, Property, Force };
    struct CurvePick { CurveKind kind = CurveKind::Size; int index = 0; bool operator==(const CurvePick&) const = default; };

    // Window parts
    void DrawToolbar();
    void DrawPresetMenu();
    void DrawSaveAs();
    void DrawEmpty();
    void DrawLayers(float height);
    void DrawSystemSettings();
    void DrawPreview(ImVec2 size, float dt);
    void DrawTransport();
    void DrawTimeline(float height);
    void DrawCurvePanel(float height);
    void DrawInspector();
    void RunShortcut();
    void CopyLayer();
    void PasteLayer();

    // Modules of the selected layer
    bool BeginModule(VfxModule module, const char* title, bool open);
    void EndModule();
    void DrawSpawn(VfxEmitterConfig& e);
    void DrawShape(VfxEmitterConfig& e);
    void DrawStart(VfxEmitterConfig& e);
    void DrawRenderer(VfxEmitterConfig& e);
    void DrawMaterial(VfxEmitterConfig& e);
    void DrawColor(VfxEmitterConfig& e);
    void DrawValues(VfxEmitterConfig& e);
    void DrawForces(VfxEmitterConfig& e);
    void DrawForce(VfxEmitterConfig& e, int index);
    void DrawSubEmitters(VfxEmitterConfig& e);
    void DrawParameters(VfxEmitterConfig& e);

    // Rows: a label and a field
    void Label(const char* label, const char* help = nullptr);
    bool Done(bool changed, const char* label); // After the field
    bool Float(const char* label, float& v, float speed, float low, float high, const char* format = "%.2f", const char* help = nullptr);
    bool Range(const char* label, float& a, float& b, float speed, float low, float high, const char* format = "%.2f", const char* help = nullptr);
    bool Int(const char* label, int& v, int low, int high, const char* help = nullptr);
    bool Bool(const char* label, bool& v, const char* help = nullptr);
    bool Vec3(const char* label, glm::vec3& v, float speed, const char* help = nullptr);
    bool Vec2(const char* label, glm::vec2& v, float speed, const char* help = nullptr);
    bool Text(const char* label, std::string& v, const char* hint, const char* help = nullptr);
    template <typename E, size_t N> bool Choice(const char* label, E& v, const char* const (&names)[N], const char* help = nullptr);
    bool Texture(const char* label, std::string& path, const char* help = nullptr);
    bool MeshField(const char* label, std::string& path, bool builtIns);
    bool Value(const char* label, VfxValue& v, float low, float high, CurvePick pick, const char* help = nullptr);
    bool Anchor(const char* label, VfxAnchor& a, const char* help = nullptr);

    // Changes made by buttons and menus
    void Edit(const char* name); // Before the change
    void AddLayer(VfxEmitterConfig layer, const char* name);
    void DeleteLayer(int index);
    void MoveLayer(int from, int to);
    void RenameLayer(int index, const std::string& name);
    std::string FreeLayerName(const std::string& wanted) const;
    void LoadPreset(const std::string& pathOrName);
    void SavePreset(const std::string& path);
    void NewEffect(const VfxSystemComponent* preset, const std::string& name);
    VfxCurve* PickedCurve(CurvePick pick, float& low, float& high, std::string& name);

    // Preview
    void SyncPreview();
    void StepPreview();
    void PlacePreview(float seconds);
    void FramePreview(float aspect);
    void RenderPreview(int width, int height);
    float Length() const;       // Of the timeline, in seconds
    float Cursor() const;       // On the timeline
    float LayerAge() const;     // Of the selected layer's emission, for the playheads. -1 = not running
    void Restart() { m_time = 0.0f; }

    StudioApp* m_app = nullptr; // During Draw
    VfxSystemComponent* m_system = nullptr;
    entt::entity m_entity = entt::null;

    bool m_open = false, m_focus = false, m_hovered = false, m_focused = false;
    Action m_shortcut = Action::Count; // Count = none
    uint64_t m_uuid = 0;
    int m_layer = 0;
    std::vector<char> m_solo;       // Like the layers. Only for the preview
    int m_renaming = -1;
    bool m_renameFocus = false;
    std::string m_renameText;
    std::string m_saveName;
    bool m_openSaveAs = false;
    std::string m_presetFilter;

    VfxModule m_copiedModule = VfxModule::Count;
    VfxEmitterConfig m_copied;

    CurvePick m_curve;
    CurveEditorState m_curveState;
    int m_colorStop = -1;

    World m_world;                  // Holds only a copy of the edited system
    entt::entity m_preview = entt::null;
    VfxSystemComponent m_shown;     // The copy, to notice changes
    float m_time = 0.0f;            // Seconds since the start, exact to one step
    int m_steps = 0;                // Done by the preview
    bool m_playing = true, m_loop = true;
    float m_speed = 1.0f;
    float m_emptyFor = 0.0f;
    Move m_move = Move::Still;
    int m_backdrop = 0;
    bool m_grid = true, m_bloom = true, m_needsFrame = true;
    float m_height = 0.0f;          // Above the floor
    glm::quat m_turn{1.0f, 0.0f, 0.0f, 0.0f};
    glm::vec3 m_center{0.0f, 1.0f, 0.0f};
    float m_yaw = 0.5f, m_pitch = 0.25f, m_distance = 8.0f;
    Framebuffer m_target;
    Shader m_floor;
    GLuint m_vao = 0;
};

} // namespace velvet

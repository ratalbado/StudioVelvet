#pragma once

// The "VFX Studio" window. Simple: pick an effect from a gallery, change its size, color and so on,
// and put it in the scene. Advanced: every setting of every layer, with a timeline, a curve editor
// and color gradients. Both have their own small 3D preview. An effect that is in the scene is edited
// there directly, so undo, saving and Team Create work like in the Properties panel.

#include <cstdint>
#include <string>
#include <vector>

#include <entt/entt.hpp>
#include <imgui.h>

#include "editor/VfxGallery.hpp"
#include "editor/VfxStage.hpp"
#include "editor/building/Keybinds.hpp"
#include "editor/ui/CurveEditor.hpp"
#include "engine/ecs/World.hpp"
#include "engine/render/Framebuffer.hpp"
#include "engine/vfx/VfxTypes.hpp"

namespace velvet {

class StudioApp;
class VfxManager;

// A group of settings that can be copied from one layer to another
enum class VfxModule { Spawn, Shape, Start, Renderer, Material, Color, Values, Forces, SubEmitters, Parameters, Count };
void CopyVfxModule(VfxModule module, const VfxEmitterConfig& from, VfxEmitterConfig& to);
void KeepPlace(const VfxSystemComponent& from, VfxSystemComponent& to); // What belongs to one Instance and not to its effect
bool IsOwnEffect(const std::string& presetPath);                        // Saved in this project, not a built-in one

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
    enum class View { Gallery, Effect }; // Of the simple mode
    enum class Move { Still, Circle, Line, Turn };
    enum class CurveKind { Size, Dissolve, Property, Force };
    struct CurvePick { CurveKind kind = CurveKind::Size; int index = 0; bool operator==(const CurvePick&) const = default; };

    // What is shown
    void FindEffect();
    void ShowEffect(uint64_t uuid);
    void ShowGallery();
    void OpenDraft(const VfxSystemComponent& effect, const std::string& name);
    void DraftHistory(bool undo);
    bool IsDraft() const { return m_system == &m_draft; }
    float ModesWidth() const;
    void DrawModes(); // Simple | Advanced
    void SetAdvanced(bool advanced);
    void Remember() const; // The mode, for the next start
    void PlaceBeside();
    void ShowSceneView(bool always); // Brings it to the front, or only if another tab covers it
    std::string Title() const; // "Healing Aura"
    bool PutInScene(VfxSystemComponent effect, const std::string& name, const ImVec2* mouse = nullptr); // On the ground in front of the camera or on the selected Part. Or under the mouse

    // Simple mode, in VfxStudioSimple.cpp
    void DrawSimple(float dt);
    void DrawGallery();
    void DrawEffect(float dt);
    void DrawSimplePreview(ImVec2 size, float dt);
    void DrawLook();
    void DrawColors();
    void DrawTime();
    void DrawParts();
    void DrawMainButton();
    void DrawMoreButtons();
    void DrawScript();
    void DrawSimpleSaveAs();
    void PickCard(VfxGallery::Card& card);
    void UseCard(const VfxGallery::Result& result);
    bool Slider(const char* label, const char* help, float& v, float low, float high, float middle, const char* format);
    void ColorPart(const std::vector<size_t>& layers, const glm::vec3* color);
    const VfxSystemComponent* Base(); // How the effect was before any change. Null if its file is gone
    bool IsChanged();
    void ResetChanges();

    // Advanced mode
    void DrawAdvanced(float dt);
    void DrawToolbar(float width);
    void DrawPresetMenu();
    void DrawSaveAs();
    void DrawEmpty();
    void DrawLayers(float height);
    void DrawSystemSettings();
    void DrawPreview(ImVec2 size, float dt);
    void PlayPreview(ImVec2 size, float dt);
    void ShowPreview(ImVec2 size); // The picture, moved with the mouse
    void DrawTransport();
    void DrawTimeline(float height);
    void DrawCurvePanel(float height);
    void DrawInspector();
    void RunShortcut();
    void CopyLayer();
    void PasteLayer();

    // Modules of the selected layer
    bool BeginModule(VfxModule module, const char* title, const char* about);
    bool More(bool used); // Hides the rows below it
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
    bool SavePreset(const std::string& path);
    void NewEffect(const VfxSystemComponent* preset, const std::string& name);
    void ResetEffect(); // Starts again, here and in the scene
    VfxCurve* PickedCurve(CurvePick pick, float& low, float& high, std::string& name);

    // Preview
    void SyncPreview();
    void StepPreview();
    void PlacePreview(float seconds);
    void FramePreview(float aspect);
    float Length() const;       // Of the timeline, in seconds
    float Cursor() const;       // On the timeline
    float LayerAge() const;     // Of the selected layer's emission, for the playheads. -1 = not running
    void Restart() { m_time = 0.0f; }

    StudioApp* m_app = nullptr; // During Draw
    VfxSystemComponent* m_system = nullptr;
    entt::entity m_entity = entt::null; // Null for a draft

    bool m_open = false, m_focus = false, m_hovered = false, m_focused = false;
    Action m_shortcut = Action::Count; // Count = none
    uint64_t m_uuid = 0;
    uint64_t m_selected = 0;        // To notice when something else gets selected
    bool m_advanced = false, m_wantAdvanced = false, m_choiceRead = false, m_overModes = false, m_locked = false;
    bool m_placed = false;          // Has been beside the 3D view once. After that it stays where somebody puts it
    View m_view = View::Gallery;
    uint64_t m_swap = 0;            // The gallery chooses another effect for this Instance
    std::string m_project;

    // An effect from the gallery that is not in the scene. It has its own undo steps
    VfxSystemComponent m_draft, m_draftNow;
    std::string m_draftName;        // For the Instance that it becomes
    bool m_hasDraft = false;
    bool m_wasDraft = false;
    uint64_t m_added = 0;           // The Instance that came into the scene last, for the bar below the gallery
    uint64_t m_draftPlaced = 0;     // The Instance made of it. If that goes away, the draft is shown again
    std::vector<VfxSystemComponent> m_draftPast, m_draftFuture;

    VfxGallery m_gallery;
    VfxSystemComponent m_base;
    std::string m_basePath;
    bool m_hasBase = false;
    VfxSystemComponent m_stretched; // As it was when How long was grabbed
    std::vector<char> m_lit;        // The layers of the part under the mouse, others fade in the preview. Empty = all
    int m_partColor = -1;           // The part whose color was changed last, and to what
    glm::vec3 m_partNow{1.0f};
    bool m_low = false;             // There is only room for one button below the controls
    float m_size = 1.0f;            // The camera moves back when the effect grows
    double m_copiedAt = -10.0;
    int m_copiedLine = 0;           // Of the lines for scripts
    int m_layer = 0;
    std::vector<char> m_solo;       // Like the layers. Only for the preview
    int m_renaming = -1;
    bool m_renameFocus = false;
    std::string m_renameText;
    std::string m_saveName;
    bool m_openSaveAs = false, m_openSaveMine = false;
    std::string m_presetFilter;

    bool m_openModules[static_cast<size_t>(VfxModule::Count)] = {true, false, true, false, false, true}; // Spawn, Start and Color
    VfxModule m_copiedModule = VfxModule::Count;
    VfxEmitterConfig m_copied;

    CurvePick m_curve;
    CurveEditorState m_curveState;
    int m_colorStop = -1;

    World m_world;                  // Holds only a copy of the edited system
    entt::entity m_preview = entt::null;
    VfxSystemComponent m_shown, m_simulated; // The copy, to notice changes. The other one without colors, they need no new start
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
    VfxCamera m_camera;
    VfxStage m_stage;
    Framebuffer m_target;
};

} // namespace velvet

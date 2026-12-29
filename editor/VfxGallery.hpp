#pragma once

// All effects as cards with moving pictures: the built-in ones and those saved in the project.

#include <chrono>
#include <deque>
#include <string>
#include <utility>
#include <vector>

#include <entt/entt.hpp>
#include <imgui.h>
#include <imgui_internal.h>

#include "editor/VfxStage.hpp"
#include "editor/ui/Widgets.hpp"
#include "engine/ecs/World.hpp"
#include "engine/project/Project.hpp"
#include "engine/render/Framebuffer.hpp"
#include "engine/vfx/VfxTypes.hpp"

namespace velvet {

std::string VfxDisplayName(const std::string& name); // "HealingAura" -> "Healing Aura"

class VfxGallery {
public:
    static constexpr int kAll = -1, kMine = static_cast<int>(VfxCategory::Count); // Besides the VfxCategory numbers

    enum class Step { Measure, Look, Check, Ready };
    struct Card {
        std::string key;   // For LoadVfxPresetFile: the name of a built-in effect or the path of a file
        std::string title; // "Healing Aura"
        int category = kMine;
        VfxSystemComponent effect;
        VfxCamera camera;

        bool IsFramed() const { return step == Step::Ready; } // The camera is known

    private:
        friend class VfxGallery;
        Step step = Step::Measure;
        bool loaded = false, shown = true;
        World world; // Nothing but this effect
        entt::entity entity = entt::null;
        VfxFraming framing;
        VfxSnaps snaps;
        std::vector<float> snapped; // When
        int looked = 0;
        VfxBackdrop backdrop;
        float time = 0.0f, length = 0.0f, fill = 0.0f;
        float around = 0.0f, best = 0.0f; // See RoomAround. And when there is the most to see
        bool moment = false;              // At other times there is hardly anything
        bool whole = false;               // Plays from start to end
        int most = 0; // Particles at once, so far
        double playedAt = 0.0, addedAt = -10.0;
        GLuint texture = 0;
        int pixelsX = 0, pixelsY = 0;
        float appear = 0.0f; // 0 = placeholder, 1 = picture
    };

    enum class Pick { None, Open, Add, Drop }; // Drop: let go somewhere outside of the window
    struct Result { Pick pick = Pick::None; Card* card = nullptr; };

    void DrawCategories(float width = 0.0f); // As a row of buttons if there is room for it. With a width: as a list to open
    // Fills the rest of the window. Call it only while it is visible, everything stands still otherwise.
    // `adds`: cards can also go straight into the scene, with their + or by dragging them there.
    Result Draw(VfxManager& vfx, const Project& project, const GraphicsSettings& graphics, const UiFonts& fonts, bool adds);
    Result Drag(const ImGuiWindow* over = nullptr); // Goes on with a card that is held. `over`: letting go there does nothing
    bool IsDragging() const { return m_dragged != nullptr; }
    std::string& Search() { return m_search; }
    void Show(int category) { m_category = category; m_search.clear(); }
    void Refresh() { m_listed = false; } // The files of the project changed
    void Shutdown(VfxManager& vfx);

private:
    void List(VfxManager& vfx, const Project& project);
    void Load(Card& card);
    void Forget(VfxManager& vfx, Card& card);
    bool DrawCard(const UiFonts& fonts, Card& card, float width, float picture, bool adds, Result& result); // False = not in view
    void Work(VfxManager& vfx, const GraphicsSettings& graphics, int width, int height);
    bool Prepare(VfxManager& vfx, const GraphicsSettings& graphics, Card& card, float aspect);
    void Frame(Card& card);
    void StartAt(VfxManager& vfx, Card& card, float time);
    void Paint(VfxManager& vfx, const GraphicsSettings& graphics, Card& card, int width, int height);
    bool HasTime() const { return std::chrono::steady_clock::now() < m_until; }

    std::deque<Card> m_cards; // Keeps its cards in place, worlds cannot move
    std::vector<Card*> m_visible;
    Card* m_hovered = nullptr;
    Card* m_dragged = nullptr;
    std::string m_search, m_root;
    int m_category = kAll;
    bool m_listed = false;
    std::filesystem::file_time_type m_folderTime{};
    double m_nextLook = 0.0;
    std::chrono::steady_clock::time_point m_until;
    int m_snapsLeft = 0; // In this frame
    VfxStage m_stage;
    Framebuffer m_target;
};

} // namespace velvet

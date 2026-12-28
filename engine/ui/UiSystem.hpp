#pragma once

#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include <entt/entt.hpp>

#include "engine/ecs/World.hpp"

namespace velvet {

struct UiCallbackEvent {
    entt::entity guiEntity = entt::null;
    std::string  elementId;
    bool         isClick   = true;  // true = OnClick, false = OnHover
    bool         hoverIn   = false; // Valid when !isClick
};

// Writes the default HUD (assets/ui/hud.rml + hud.rcss) into a project, if missing.
void WriteStarterHudFiles(const std::filesystem::path& projectRoot);

class UiSystem {
public:
    UiSystem();
    ~UiSystem();

    UiSystem(const UiSystem&) = delete;
    UiSystem& operator=(const UiSystem&) = delete;

    // Initializes RmlUi 6.x with our custom GLAD OpenGL 3.3 RenderInterface & SystemInterface.
    // Loads assets/fonts/default.ttf if the current project has one.
    bool Init();
    void Shutdown();
    bool IsInitialized() const;

    // Synchronizes StarterGui -> ScreenGui entities with loaded RmlUi ElementDocuments,
    // updates layout/CSS animations, and processes viewport mouse events.
    void Update(World& world, int viewportW, int viewportH);

    // Renders active RmlUi documents onto the currently bound FBO/swapchain,
    // saving and restoring all OpenGL 3.3 state cleanly.
    void Render(int viewportW, int viewportH);

    // Forwards viewport-relative pointer input into RmlUi.
    // Returns true if an interactive RmlUi element consumed/hovered the pointer (`gameProcessed`).
    bool ProcessPointer(
        float localX,
        float localY,
        bool leftDown,
        bool rightDown,
        float wheelDeltaY,
        bool pointerInsideViewport
    );

    bool IsPointerOverUi() const;

    // Live-reloads all .rml & .rcss files from disk (Toolbar Reload UI button)
    void ReloadAll(World& world);

    // Unloads all loaded documents cleanly (called on Play -> Stop transition)
    void UnloadAll();

    // Roblox-style ScreenGui DOM controls (called by Luau API)
    void SetText(World& world, entt::entity guiEntity, const std::string& elementId, const std::string& text);
    void SetProperty(World& world, entt::entity guiEntity, const std::string& elementId,
                     const std::string& cssProp, const std::string& value);
    void SetClass(World& world, entt::entity guiEntity, const std::string& elementId,
                  const std::string& className, bool active);
    void SetVisible(World& world, entt::entity guiEntity, const std::string& elementId, bool visible);
    std::optional<std::string> GetAttribute(World& world, entt::entity guiEntity,
                                            const std::string& elementId, const std::string& attr);
    void SetAttribute(World& world, entt::entity guiEntity, const std::string& elementId,
                      const std::string& attr, const std::string& value);

    // Registers an RmlUi DOM listener for click or hover on `elementId`
    void RegisterDomEvent(World& world, entt::entity guiEntity, const std::string& elementId, bool isClick);

    // Drains queued DOM click/hover events for safe main-thread Luau dispatch
    std::vector<UiCallbackEvent> ConsumeUiEvents();

private:
    struct Impl;
    std::unique_ptr<Impl> m_impl;
};

} // namespace velvet
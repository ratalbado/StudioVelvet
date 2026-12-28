#pragma once

#include <array>
#include <string>
#include <string_view>
#include <vector>

#include <GLFW/glfw3.h>
#include <glm/glm.hpp>

namespace velvet {

enum class MouseBehavior : uint8_t {
    Default    = 0, // Free cursor for HUD & menus
    LockCenter = 1  // Locked hidden cursor for 3rd-person / action camera
};

struct InputEvent {
    bool        began         = true; // true = InputBegan, false = InputEnded
    std::string inputType;            // "Keyboard" | "MouseButton1" | "MouseButton2" | "MouseButton3"
    std::string keyCode;              // e.g. "W", "Space", "One", "LeftShift", "Unknown"
    glm::vec2   position{0.0f};       // Viewport-relative mouse coordinates
    bool        gameProcessed = false;// true if RmlUi consumed the click/event
};

struct MouseDeltaEvent {
    float dx = 0.0f;
    float dy = 0.0f;
};

class InputService {
public:
    InputService() = default;

    void Reset();

    // Polls GLFW keys & mouse buttons relative to the active viewport rect,
    // forwarding pointer events to UiSystem first so `gameProcessed` is exact.
    void PollFrame(
        GLFWwindow* window,
        bool acceptInput,
        float viewportMinX,
        float viewportMinY,
        float viewportW,
        float viewportH,
        bool uiHoveredOrConsumed,
        bool blockMouseButtons = false
    );

    bool IsKeyDown(std::string_view keyName) const;
    bool IsMouseButtonDown(std::string_view buttonName) const;
    glm::vec2 GetMouseLocation() const { return m_mousePos; }

    MouseBehavior GetMouseBehavior() const { return m_mouseBehavior; }
    void SetMouseBehavior(GLFWwindow* window, MouseBehavior behavior);
    void ApplyCursorMode(GLFWwindow* window);

    // Consumes queued per-frame events for Luau dispatch
    std::vector<InputEvent> ConsumeInputEvents();
    std::vector<MouseDeltaEvent> ConsumeMouseDeltas();

    static int KeyNameToGlfw(std::string_view keyName);
    static const char* GlfwToKeyName(int glfwKey);

private:
    std::array<bool, GLFW_KEY_LAST + 1> m_prevKeys{};
    std::array<bool, 3> m_prevMouse{};

    glm::vec2 m_mousePos{0.0f};
    glm::vec2 m_prevRawMouse{0.0f};
    bool      m_hasPrevRawMouse = false;

    MouseBehavior m_mouseBehavior = MouseBehavior::Default;
    std::vector<InputEvent>      m_events;
    std::vector<MouseDeltaEvent> m_mouseDeltas;
};

} // namespace velvet
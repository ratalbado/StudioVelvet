#include "engine/input/InputService.hpp"

#include <algorithm>
#include <cmath>

namespace velvet {

namespace {

struct KeyMapEntry {
    int         glfwKey;
    const char* name;
};

constexpr KeyMapEntry kTrackedKeys[] = {
    {GLFW_KEY_A, "A"}, {GLFW_KEY_B, "B"}, {GLFW_KEY_C, "C"}, {GLFW_KEY_D, "D"},
    {GLFW_KEY_E, "E"}, {GLFW_KEY_F, "F"}, {GLFW_KEY_G, "G"}, {GLFW_KEY_H, "H"},
    {GLFW_KEY_I, "I"}, {GLFW_KEY_J, "J"}, {GLFW_KEY_K, "K"}, {GLFW_KEY_L, "L"},
    {GLFW_KEY_M, "M"}, {GLFW_KEY_N, "N"}, {GLFW_KEY_O, "O"}, {GLFW_KEY_P, "P"},
    {GLFW_KEY_Q, "Q"}, {GLFW_KEY_R, "R"}, {GLFW_KEY_S, "S"}, {GLFW_KEY_T, "T"},
    {GLFW_KEY_U, "U"}, {GLFW_KEY_V, "V"}, {GLFW_KEY_W, "W"}, {GLFW_KEY_X, "X"},
    {GLFW_KEY_Y, "Y"}, {GLFW_KEY_Z, "Z"},
    {GLFW_KEY_0, "Zero"},  {GLFW_KEY_1, "One"},   {GLFW_KEY_2, "Two"},   {GLFW_KEY_3, "Three"},
    {GLFW_KEY_4, "Four"},  {GLFW_KEY_5, "Five"},  {GLFW_KEY_6, "Six"},   {GLFW_KEY_7, "Seven"},
    {GLFW_KEY_8, "Eight"}, {GLFW_KEY_9, "Nine"},
    {GLFW_KEY_SPACE, "Space"},         {GLFW_KEY_LEFT_SHIFT, "LeftShift"},
    {GLFW_KEY_RIGHT_SHIFT, "RightShift"}, {GLFW_KEY_LEFT_CONTROL, "LeftControl"},
    {GLFW_KEY_RIGHT_CONTROL, "RightControl"}, {GLFW_KEY_LEFT_ALT, "LeftAlt"},
    {GLFW_KEY_RIGHT_ALT, "RightAlt"},  {GLFW_KEY_TAB, "Tab"},
    {GLFW_KEY_ESCAPE, "Escape"},       {GLFW_KEY_ENTER, "Return"},
    {GLFW_KEY_BACKSPACE, "Backspace"}, {GLFW_KEY_UP, "Up"},
    {GLFW_KEY_DOWN, "Down"},           {GLFW_KEY_LEFT, "Left"},
    {GLFW_KEY_RIGHT, "Right"},
    {GLFW_KEY_F1, "F1"},   {GLFW_KEY_F2, "F2"},   {GLFW_KEY_F3, "F3"},   {GLFW_KEY_F4, "F4"},
    {GLFW_KEY_F5, "F5"},   {GLFW_KEY_F6, "F6"},   {GLFW_KEY_F7, "F7"},   {GLFW_KEY_F8, "F8"},
    {GLFW_KEY_F9, "F9"},   {GLFW_KEY_F10, "F10"}, {GLFW_KEY_F11, "F11"}, {GLFW_KEY_F12, "F12"}
};

const char* MouseButtonName(int idx) {
    if (idx == 0) return "MouseButton1";
    if (idx == 1) return "MouseButton2";
    return "MouseButton3";
}

} // namespace

void InputService::Reset() {
    m_prevKeys.fill(false);
    m_prevMouse.fill(false);
    m_events.clear();
    m_mouseDeltas.clear();
    m_hasPrevRawMouse = false;
    m_mouseBehavior = MouseBehavior::Default;
}

int InputService::KeyNameToGlfw(std::string_view keyName) {
    for (const auto& k : kTrackedKeys) {
        if (keyName == k.name) return k.glfwKey;
    }
    // Convenience numeric aliases ("1".."4")
    if (keyName.size() == 1 && keyName[0] >= '0' && keyName[0] <= '9') {
        return GLFW_KEY_0 + (keyName[0] - '0');
    }
    return -1;
}

const char* InputService::GlfwToKeyName(int glfwKey) {
    for (const auto& k : kTrackedKeys) {
        if (k.glfwKey == glfwKey) return k.name;
    }
    return "Unknown";
}

void InputService::SetMouseBehavior(GLFWwindow* window, MouseBehavior behavior) {
    m_mouseBehavior = behavior;
    m_hasPrevRawMouse = false;
    ApplyCursorMode(window);
}

void InputService::ApplyCursorMode(GLFWwindow* window) {
    if (!window) return;
    glfwSetInputMode(
        window,
        GLFW_CURSOR,
        (m_mouseBehavior == MouseBehavior::LockCenter) ? GLFW_CURSOR_DISABLED : GLFW_CURSOR_NORMAL
    );
}

void InputService::PollFrame(
    GLFWwindow* window,
    bool acceptInput,
    float viewportMinX,
    float viewportMinY,
    float viewportW,
    float viewportH,
    bool uiHoveredOrConsumed,
    bool blockMouseButtons
) {
    if (!window) return;

    // Raw cursor coordinates (in window logical space)
    double rawX = 0.0, rawY = 0.0;
    glfwGetCursorPos(window, &rawX, &rawY);
    glm::vec2 raw(static_cast<float>(rawX), static_cast<float>(rawY));

    // Compute viewport-relative mouse coordinates (0..vpW, 0..vpH)
    if (m_mouseBehavior == MouseBehavior::LockCenter) {
        m_mousePos = glm::vec2(viewportW * 0.5f, viewportH * 0.5f);
    } else {
        m_mousePos = glm::vec2(raw.x - viewportMinX, raw.y - viewportMinY);
    }

    if (m_hasPrevRawMouse && acceptInput) {
        float dx = raw.x - m_prevRawMouse.x;
        float dy = raw.y - m_prevRawMouse.y;
        if (std::abs(dx) > 0.001f || std::abs(dy) > 0.001f) {
            m_mouseDeltas.push_back(MouseDeltaEvent{dx, dy});
        }
    }
    m_prevRawMouse = raw;
    m_hasPrevRawMouse = true;

    if (!acceptInput) return;

    // Escape safely unlocks LockCenter cursor on press edge so the user is never stuck
    bool escUnlockedCursor = false;
    if (m_mouseBehavior == MouseBehavior::LockCenter &&
        glfwGetKey(window, GLFW_KEY_ESCAPE) == GLFW_PRESS &&
        !m_prevKeys[GLFW_KEY_ESCAPE]) {
        SetMouseBehavior(window, MouseBehavior::Default);
        escUnlockedCursor = true;
    }

    // Track keyboard transitions
    for (const auto& k : kTrackedKeys) {
        bool down = (glfwGetKey(window, k.glfwKey) == GLFW_PRESS);
        if (down != m_prevKeys[k.glfwKey]) {
            m_prevKeys[k.glfwKey] = down;
            m_events.push_back(InputEvent{
                down,
                "Keyboard",
                k.name,
                m_mousePos,
                (down && k.glfwKey == GLFW_KEY_ESCAPE && escUnlockedCursor)
            });
        }
    }

    // Track mouse button transitions (1 = Left, 2 = Right, 3 = Middle)
    const bool insideViewport = (m_mouseBehavior == MouseBehavior::LockCenter) ||
        (m_mousePos.x >= 0.0f && m_mousePos.y >= 0.0f && m_mousePos.x <= viewportW && m_mousePos.y <= viewportH);

    const int glfwButtons[3] = { GLFW_MOUSE_BUTTON_LEFT, GLFW_MOUSE_BUTTON_RIGHT, GLFW_MOUSE_BUTTON_MIDDLE };
    for (int b = 0; b < 3; ++b) {
        bool down = !blockMouseButtons && insideViewport && (glfwGetMouseButton(window, glfwButtons[b]) == GLFW_PRESS);
        if (down != m_prevMouse[b]) {
            m_prevMouse[b] = down;
            m_events.push_back(InputEvent{
                down,
                MouseButtonName(b),
                "Unknown",
                m_mousePos,
                uiHoveredOrConsumed
            });
        }
    }
}

bool InputService::IsKeyDown(std::string_view keyName) const {
    int k = KeyNameToGlfw(keyName);
    return (k >= 0 && k <= GLFW_KEY_LAST) ? m_prevKeys[k] : false;
}

bool InputService::IsMouseButtonDown(std::string_view buttonName) const {
    if (buttonName == "MouseButton1" || buttonName == "Left"  || buttonName == "0") return m_prevMouse[0];
    if (buttonName == "MouseButton2" || buttonName == "Right" || buttonName == "1") return m_prevMouse[1];
    if (buttonName == "MouseButton3" || buttonName == "Middle"|| buttonName == "2") return m_prevMouse[2];
    return false;
}

std::vector<InputEvent> InputService::ConsumeInputEvents() {
    std::vector<InputEvent> out;
    out.swap(m_events);
    return out;
}

std::vector<MouseDeltaEvent> InputService::ConsumeMouseDeltas() {
    std::vector<MouseDeltaEvent> out;
    out.swap(m_mouseDeltas);
    return out;
}

} // namespace velvet
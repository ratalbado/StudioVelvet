#pragma once

#include <optional>

#include <glm/glm.hpp>

namespace velvet {

// The Studio camera. Input adds to a movement that Update() plays out over the next few frames,
// so scrolling, panning and flying glide instead of jumping.
class EditorCamera {
public:
    glm::vec3 position{10.0f, 7.5f, 13.0f};
    float yawDeg   = -126.0f;
    float pitchDeg = -22.0f;
    float fovDeg   = 60.0f;
    float rollDeg  = 0.0f;
    float moveSpeed = 12.0f;
    float mouseSensitivity = 0.16f;

    glm::vec3 GetForward() const;
    glm::vec3 GetRight() const;
    glm::vec3 GetUp() const;

    glm::mat4 GetViewMatrix() const;
    glm::mat4 GetProjectionMatrix(float aspect) const;

    void Look(float deltaX, float deltaY);
    void Fly(float forwardInput, float rightInput, float upInput, bool slow); // Call every frame while flying
    void AdjustSpeed(float scrollDelta);
    void Slide(const glm::vec3& offset) { m_slide += offset; m_goal.reset(); } // Zoom and pan
    void FocusOn(const glm::vec3& target, float distance = 9.0f);              // Glides there
    void Update(float dt);
    void Stop(); // Forget all movement, e.g. when a scene is opened

private:
    glm::vec3 m_velocity{0.0f}, m_wantedVelocity{0.0f}; // Flying
    glm::vec3 m_slide{0.0f};                            // Still to go
    glm::vec2 m_turn{0.0f};                             // Degrees still to go: yaw, pitch
    std::optional<glm::vec3> m_goal;                    // FocusOn
};

} // namespace velvet

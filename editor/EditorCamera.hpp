#pragma once

#include <glm/glm.hpp>

namespace lego {

class EditorCamera {
public:
    glm::vec3 position{10.0f, 7.5f, 13.0f};
    float yawDeg   = -126.0f;
    float pitchDeg = -22.0f;
    float fovDeg   = 60.0f;
    float moveSpeed = 12.0f;
    float mouseSensitivity = 0.16f;

    glm::vec3 GetForward() const;
    glm::vec3 GetRight() const;
    glm::vec3 GetUp() const;

    glm::mat4 GetViewMatrix() const;
    glm::mat4 GetProjectionMatrix(float aspect) const;

    void Look(float deltaX, float deltaY);
    void Move(float forwardInput, float rightInput, float upInput, float dt, bool fast);
    void AdjustSpeed(float scrollDelta);
    void FocusOn(const glm::vec3& target, float distance = 9.0f);
};

} // namespace lego
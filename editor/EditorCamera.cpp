#include "editor/EditorCamera.hpp"

#include <algorithm>
#include <cmath>

#include <glm/gtc/matrix_transform.hpp>

namespace lego {

glm::vec3 EditorCamera::GetForward() const {
    float yaw = glm::radians(yawDeg);
    float pitch = glm::radians(pitchDeg);
    glm::vec3 f;
    f.x = std::cos(yaw) * std::cos(pitch);
    f.y = std::sin(pitch);
    f.z = std::sin(yaw) * std::cos(pitch);
    return glm::normalize(f);
}

glm::vec3 EditorCamera::GetRight() const {
    return glm::normalize(glm::cross(GetForward(), glm::vec3(0.0f, 1.0f, 0.0f)));
}

glm::vec3 EditorCamera::GetUp() const {
    return glm::normalize(glm::cross(GetRight(), GetForward()));
}

glm::mat4 EditorCamera::GetViewMatrix() const {
    return glm::lookAt(position, position + GetForward(), glm::vec3(0.0f, 1.0f, 0.0f));
}

glm::mat4 EditorCamera::GetProjectionMatrix(float aspect) const {
    return glm::perspective(glm::radians(fovDeg), std::max(aspect, 0.01f), 0.1f, 400.0f);
}

void EditorCamera::Look(float deltaX, float deltaY) {
    yawDeg += deltaX * mouseSensitivity;
    pitchDeg = std::clamp(pitchDeg - deltaY * mouseSensitivity, -89.0f, 89.0f);
}

void EditorCamera::Move(float forwardInput, float rightInput, float upInput, float dt, bool fast) {
    float speed = moveSpeed * (fast ? 2.5f : 1.0f);
    glm::vec3 move(0.0f);
    move += GetForward() * forwardInput;
    move += GetRight() * rightInput;
    move += glm::vec3(0.0f, 1.0f, 0.0f) * upInput;
    if (glm::length(move) > 0.001f) {
        position += glm::normalize(move) * speed * dt;
    }
}

void EditorCamera::AdjustSpeed(float scrollDelta) {
    moveSpeed = std::clamp(moveSpeed * (scrollDelta > 0.0f ? 1.15f : 0.87f), 1.5f, 80.0f);
}

void EditorCamera::FocusOn(const glm::vec3& target, float distance) {
    position = target - GetForward() * distance;
}

} // namespace lego
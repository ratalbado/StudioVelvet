#include "editor/EditorCamera.hpp"

#include <algorithm>
#include <cmath>

#include <glm/gtc/matrix_transform.hpp>

#include "engine/scene/SceneSerializer.hpp"

namespace velvet {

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
    const glm::vec3 fwd = GetForward();
    const glm::vec3 worldUp(0.0f, 1.0f, 0.0f);
    glm::vec3 right0 = glm::cross(fwd, worldUp);
    if (glm::length(right0) < 1e-5f) right0 = glm::vec3(1.0f, 0.0f, 0.0f);
    else right0 = glm::normalize(right0);
    const glm::vec3 up0 = glm::normalize(glm::cross(right0, fwd));
    if (std::abs(rollDeg) < 1e-5f) return up0;
    const float r = glm::radians(rollDeg);
    return glm::normalize(-std::sin(r) * right0 + std::cos(r) * up0);
}

glm::mat4 EditorCamera::GetViewMatrix() const {
    return glm::lookAt(position, position + GetForward(), GetUp());
}

glm::mat4 EditorCamera::GetProjectionMatrix(float aspect) const {
    return glm::perspective(glm::radians(fovDeg), std::max(aspect, 0.01f), kNearPlane, kFarPlane);
}

void EditorCamera::Look(float deltaX, float deltaY) {
    rollDeg = 0.0f;
    m_turn += glm::vec2(deltaX, -deltaY) * mouseSensitivity;
    m_goal.reset();
}

void EditorCamera::Fly(float forwardInput, float rightInput, float upInput, bool slow) {
    const glm::vec3 move = GetForward() * forwardInput + GetRight() * rightInput + glm::vec3(0.0f, 1.0f, 0.0f) * upInput;
    if (glm::length(move) <= 0.001f) return;
    m_wantedVelocity = glm::normalize(move) * moveSpeed * (slow ? 0.2f : 1.0f);
    m_goal.reset();
}

void EditorCamera::AdjustSpeed(float scrollDelta) {
    moveSpeed = std::clamp(moveSpeed * std::pow(1.15f, scrollDelta), 1.0f, 150.0f);
}

void EditorCamera::FocusOn(const glm::vec3& target, float distance) {
    Stop();
    m_goal = target - GetForward() * distance;
}

void EditorCamera::Stop() {
    m_velocity = m_wantedVelocity = m_slide = glm::vec3(0.0f);
    m_turn = glm::vec2(0.0f);
    m_goal.reset();
}

void EditorCamera::Update(float dt) {
    // The same feel at any frame rate: each covers a fixed share of what is left per second
    auto share = [dt](float speed) { return 1.0f - std::exp(-speed * dt); };

    const glm::vec2 turn = glm::length(m_turn) < 0.002f ? m_turn : m_turn * share(45.0f);
    m_turn -= turn;
    yawDeg += turn.x;
    pitchDeg = std::clamp(pitchDeg + turn.y, -89.0f, 89.0f);

    m_velocity += (m_wantedVelocity - m_velocity) * share(16.0f);
    if (glm::length(m_velocity) < 0.005f) m_velocity = glm::vec3(0.0f);
    m_wantedVelocity = glm::vec3(0.0f);
    position += m_velocity * dt;

    const glm::vec3 slide = glm::length(m_slide) < 0.0005f ? m_slide : m_slide * share(16.0f);
    m_slide -= slide;
    position += slide;

    if (m_goal) {
        position += (*m_goal - position) * share(11.0f);
        if (glm::distance(position, *m_goal) < 0.002f) { position = *m_goal; m_goal.reset(); }
    }
}

} // namespace velvet

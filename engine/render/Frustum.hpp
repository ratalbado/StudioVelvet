#pragma once

#include <array>
#include <cmath>

#include <glm/glm.hpp>

namespace velvet {

// The six planes of a view volume, taken straight from a view-projection matrix (Gribb-Hartmann).
// Works for perspective cameras and for the orthographic views of the sun's shadows.
struct Frustum {
    std::array<glm::vec4, 6> planes{}; // xyz points inwards

    static Frustum FromMatrix(const glm::mat4& m) {
        const auto row = [&](int i) { return glm::vec4(m[0][i], m[1][i], m[2][i], m[3][i]); };
        const glm::vec4 x = row(0), y = row(1), z = row(2), w = row(3);
        Frustum f;
        f.planes = {w + x, w - x, w + y, w - y, w + z, w - z};
        for (glm::vec4& p : f.planes) {
            const float length = glm::length(glm::vec3(p));
            if (length > 1e-8f) p /= length;
        }
        return f;
    }

    // Both are safe tests: they may keep something just outside, never drop something visible.
    bool SphereVisible(const glm::vec3& center, float radius) const {
        for (const glm::vec4& p : planes) if (glm::dot(glm::vec3(p), center) + p.w < -radius) return false;
        return true;
    }
    bool BoxVisible(const glm::vec3& min, const glm::vec3& max) const {
        const glm::vec3 center = (min + max) * 0.5f, half = (max - min) * 0.5f;
        for (const glm::vec4& p : planes)
            if (glm::dot(glm::vec3(p), center) + glm::dot(glm::abs(glm::vec3(p)), half) + p.w < 0.0f) return false;
        return true;
    }

    // Without the near plane: objects between the sun and the view still cast shadows into it.
    Frustum WithoutNear() const { Frustum f = *this; f.planes[4] = glm::vec4(0, 0, 0, 1); return f; }
};

} // namespace velvet

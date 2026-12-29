#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include <glm/glm.hpp>

namespace velvet {

struct VfxVertex {
    glm::vec3 pos, normal;
    glm::vec2 uv;
};

// Triangles for mesh particles and for the MeshSurface spawn shape
struct VfxMeshData {
    std::vector<VfxVertex> vertices;
    std::vector<uint32_t> indices;
    std::vector<float> areas; // Running sum per triangle, so bigger triangles spawn more

    bool IsEmpty() const { return vertices.empty() || indices.size() < 3; }
    void MeasureAreas();
    // `pick`, `u` and `v` are random numbers from 0 to 1
    void PointOnSurface(float pick, float u, float v, glm::vec3& position, glm::vec3& normal) const;
};

inline constexpr const char* kVfxBuiltinMeshes[] = {"__slash_arc__", "__shard__", "__rune__", "__sphere__", "__cube__", "__cylinder__", "__leaf__"};

// Also "__quad__" and "__ring__". Empty for any other name.
VfxMeshData BuildVfxMesh(const std::string& name);

} // namespace velvet

#pragma once

#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <entt/entt.hpp>
#include <glm/glm.hpp>

namespace velvet {

class World;
struct TerrainComponent;

inline constexpr float kMinTerrainSize = 64.0f, kMaxTerrainSize = 2048.0f;
inline constexpr float kMinTerrainHeight = 5.0f, kMaxTerrainHeight = 500.0f;

enum class TerrainLayer { Grass, Sand, Rock, Snow };
inline constexpr const char* kTerrainLayerNames[] = {"Grass", "Sand", "Rock", "Snow"};

// A rectangle of samples: x0..x0+w-1, z0..z0+h-1
struct TerrainRect {
    int x = 0, z = 0, w = 0, h = 0;
    bool Empty() const { return w <= 0 || h <= 0; }
    TerrainRect Clamped(int resolution) const;
    TerrainRect United(const TerrainRect& other) const;
    bool operator==(const TerrainRect&) const = default;
};

// The heights and painted layers of a Terrain. Worlds, undo steps and Team Create hold shared
// pointers to the same grid, whoever changes it first gets a copy (see EditTerrainGrid).
class TerrainGrid {
public:
    using Splat = std::array<uint8_t, 4>; // One weight per TerrainLayer, they add up to 255

    static constexpr int kChunkCells = 32;
    static constexpr int kDefaultResolution = 257;
    static constexpr bool ValidResolution(int r) { return r == 257 || r == 513; }

    // `height` is 0..65535 for 0..MaxHeight. Everything starts as grass.
    explicit TerrainGrid(int resolution = kDefaultResolution, uint16_t height = 0);

    int Resolution() const { return m_resolution; } // Samples along one side
    int Chunks() const { return (m_resolution - 1) / kChunkCells; }
    uint16_t Height(int x, int z) const { return m_heights[Index(x, z)]; }
    const Splat& Weights(int x, int z) const { return m_splat[Index(x, z)]; }
    const std::vector<uint16_t>& Heights() const { return m_heights; }
    const std::vector<Splat>& Splats() const { return m_splat; }

    // Call Touch with the changed samples afterwards
    std::vector<uint16_t>& EditHeights() { return m_heights; }
    std::vector<Splat>& EditSplats() { return m_splat; }
    void Touch(const TerrainRect& rect, bool heights, bool splat);

    // Two grids with the same version have the same content there. Never reused while the program runs.
    uint64_t ChunkVersion(int cx, int cz) const { return m_chunkVersions[static_cast<size_t>(cz) * Chunks() + cx]; }
    uint64_t Version() const { return m_version; }
    uint64_t HeightVersion() const { return m_heightVersion; }

    uint64_t ContentHash() const; // The same on every PC. Computed when first asked for

    size_t Index(int x, int z) const { return static_cast<size_t>(z) * m_resolution + x; }

private:
    int m_resolution;
    std::vector<uint16_t> m_heights;
    std::vector<Splat> m_splat;
    std::vector<uint64_t> m_chunkVersions;
    uint64_t m_version = 0, m_heightVersion = 0;
    mutable uint64_t m_hash = 0;
};

using TerrainGridPtr = std::shared_ptr<const TerrainGrid>;

TerrainGridPtr FlatTerrainGrid(); // What a new Terrain starts with. Shared by all of them
TerrainGrid& EditTerrainGrid(TerrainComponent& terrain); // Copies the grid first if anybody else holds it

// -----------------------------------------------------------------------------
// The surface in the world
// -----------------------------------------------------------------------------

struct TerrainHit {
    glm::vec3 position{0.0f};
    glm::vec3 normal{0.0f, 1.0f, 0.0f};
    float distance = 0.0f;
};

// A Terrain placed in the world. Cheap to make, valid as long as the grid is.
// Every cell is two triangles split from its (x, z) corner to its (x+1, z+1) corner. The drawn
// mesh, the Jolt collider and all functions here share that surface.
struct TerrainSurface {
    const TerrainGrid* grid = nullptr;
    glm::vec3 corner{0.0f};    // World position of sample (0, 0) at height 0
    float size = 0.0f;         // Along x and z
    float maxHeight = 0.0f;
    float cell = 1.0f;         // Distance between samples
    float heightStep = 0.0f;   // World units per height step

    TerrainSurface() = default;
    TerrainSurface(const TerrainComponent& terrain, const glm::vec3& position);

    explicit operator bool() const { return grid != nullptr; }
    bool Contains(float x, float z) const;
    float SampleY(int x, int z) const { return corner.y + grid->Height(x, z) * heightStep; }
    float HeightAt(float x, float z) const;     // Outside, the height of the nearest edge
    glm::vec3 NormalAt(float x, float z) const; // Of the triangle there
    // `direction` need not have length 1. Only hits the upper side.
    std::optional<TerrainHit> Raycast(const glm::vec3& origin, const glm::vec3& direction, float maxDistance) const;
    TerrainRect SamplesInRadius(float x, float z, float radius) const;
};

entt::entity FindTerrain(const World& world); // The Terrain in the Workspace, or null
TerrainSurface GetTerrainSurface(World& world);

// -----------------------------------------------------------------------------
// Bytes: files, undo steps and Team Create messages
// -----------------------------------------------------------------------------

struct TerrainChange {
    TerrainRect rect;
    bool heights = false, splat = false;
    int resolution = 0; // Of the grid it belongs to
};
// What differs. Everything if the resolutions do.
TerrainChange DiffTerrain(const TerrainGrid& before, const TerrainGrid& after);

std::string EncodeTerrain(const TerrainGrid& grid, const TerrainChange& change);
std::string EncodeTerrain(const TerrainGrid& grid); // All of it
// Checks everything first and leaves `terrain` alone when the bytes are damaged or do not fit its resolution.
bool ApplyTerrainBytes(TerrainComponent& terrain, std::string_view bytes);
std::optional<TerrainChange> PeekTerrainBytes(std::string_view bytes); // Only what they cover

// The same as text, for JSON
std::string EncodeTerrainText(const TerrainGrid& grid, const TerrainChange& change);
std::string EncodeTerrainText(const TerrainGrid& grid);
bool ApplyTerrainText(TerrainComponent& terrain, const std::string& text);
std::optional<TerrainChange> PeekTerrainText(const std::string& text);

// .terrain files. Paths are UTF-8.
bool SaveTerrainFile(const std::string& path, const TerrainGrid& grid, std::string& error); // Skips the write if the file already holds this
TerrainGridPtr LoadTerrainFile(const std::string& path, std::string& error);

} // namespace velvet

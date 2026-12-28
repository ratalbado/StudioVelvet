#include "engine/terrain/TerrainRenderer.hpp"

namespace velvet {

struct TerrainRenderer::Impl {};

TerrainRenderer::TerrainRenderer() : m_impl(std::make_unique<Impl>()) {}
TerrainRenderer::~TerrainRenderer() = default;
bool TerrainRenderer::Init() { return true; }
void TerrainRenderer::Shutdown() {}
void TerrainRenderer::Prepare(World&, const glm::vec3&, int) {}
bool TerrainRenderer::HasTerrain() const { return false; }
TerrainRenderer::Water TerrainRenderer::GetWater() const { return {}; }
void TerrainRenderer::DrawDepth(const glm::mat4&, const Frustum&) {}
void TerrainRenderer::DrawColor(const Frustum&, bool) {}

} // namespace velvet

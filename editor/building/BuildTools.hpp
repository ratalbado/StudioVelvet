#pragma once

// The geometry behind building in the 3D view: sliding parts over surfaces, stopping at obstacles
// and pulling a single face. No UI in here.

#include <functional>
#include <optional>
#include <unordered_set>
#include <vector>

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include "engine/ecs/World.hpp"

namespace velvet {

struct Ray { glm::vec3 origin{0.0f}, direction{0.0f, 0.0f, -1.0f}; }; // Unit length

struct OrientedBox {
    glm::vec3 center{0.0f};
    glm::quat rotation{1.0f, 0.0f, 0.0f, 0.0f};
    glm::vec3 half{0.5f};

    glm::mat3 Axes() const { return glm::mat3_cast(rotation); }
    float Extent(const glm::vec3& direction) const; // Half its length along a direction
    glm::mat4 Matrix() const;                       // Without the size
};

// Box of a mesh at size 1, 1, 1. False if it is not loaded.
using MeshBounds = std::function<bool(const World&, entt::entity, glm::vec3& center, glm::vec3& half)>;

// Its box in the world. False for things without a body, like folders and scripts. Effects and
// sounds count as a small box, so they can be moved too.
bool GetInstanceBox(World& world, entt::entity e, const MeshBounds& meshBounds, OrientedBox& out);

// Box around Instances and everything inside them: turned like the Instance if there is just one
// with a body, along the world axes otherwise.
std::optional<OrientedBox> GetBoundingBox(World& world, const std::vector<entt::entity>& roots, const MeshBounds& meshBounds);

struct BuildObstacle { entt::entity entity = entt::null; OrientedBox box; };
// All parts in the Workspace except those in `ignore`
std::vector<BuildObstacle> CollectObstacles(World& world, const std::unordered_set<entt::entity>& ignore, const MeshBounds& meshBounds);

struct SurfaceHit { entt::entity entity = entt::null; glm::vec3 point{0.0f}, normal{0.0f, 1.0f, 0.0f}; OrientedBox box; float distance = 0.0f; };
bool RaycastBox(const Ray& ray, const OrientedBox& box, float& distance, glm::vec3& normal);
std::optional<SurfaceHit> RaycastObstacles(const Ray& ray, const std::vector<BuildObstacle>& obstacles);

// Puts a box flush on the surface, so that `grabbed` (a point in the box's own space, where the
// mouse holds it) stays under the mouse. Turns it to lie flat if the surface is tilted. `snap` 0 = off.
OrientedBox PlaceOnSurface(const OrientedBox& box, const glm::vec3& grabbed, const SurfaceHit& hit, float snap);

// The same with the Terrain, which has no box. Parts stay upright on it and rest at the height
// of the ground under their center.
std::optional<SurfaceHit> RaycastScene(World& world, const Ray& ray, const std::vector<BuildObstacle>& obstacles);
OrientedBox PlaceInScene(World& world, const OrientedBox& box, const glm::vec3& grabbed, const SurfaceHit& hit, float snap);

// How far to move `a` so it only touches `b`. False if they do not overlap.
bool GetOverlap(const OrientedBox& a, const OrientedBox& b, glm::vec3& push);
bool OverlapsAny(const std::vector<OrientedBox>& boxes, const std::vector<BuildObstacle>& obstacles);
// Finds the short move that frees all boxes from the obstacles. False if there is no room.
bool PushOut(const std::vector<OrientedBox>& boxes, const std::vector<BuildObstacle>& obstacles, glm::vec3& push);
// How far along `move` the boxes get before they touch something, 0..1
float MoveUntilBlocked(const std::vector<OrientedBox>& boxes, const glm::vec3& move, const std::vector<BuildObstacle>& obstacles);

// Where along the line through `origin` the ray passes closest. Nothing if it looks along the line.
std::optional<float> ClosestOnAxis(const Ray& ray, const glm::vec3& origin, const glm::vec3& axis);

// Pulls the face on one side of an axis (0..2, sign +1 or -1) by `pull`. The opposite face stays,
// or with `bothSides` moves the same way so the center stays.
OrientedBox PullFace(const OrientedBox& box, int axis, float sign, float pull, bool bothSides, float snap, float minSize = 0.05f);

float SnapTo(float value, float step); // Step 0 = off

} // namespace velvet

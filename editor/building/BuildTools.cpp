#include "editor/building/BuildTools.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

#include <glm/gtc/matrix_transform.hpp>

#include "engine/terrain/TerrainData.hpp"

namespace velvet {

namespace {

constexpr float kTouch = 5e-4f; // Overlaps smaller than this are just touching

glm::vec3 UnitAxis(int axis) { glm::vec3 v(0.0f); v[axis] = 1.0f; return v; }

template <typename Fn>
void ForSubtree(const World& world, entt::entity e, Fn&& fn) {
    fn(e);
    for (const entt::entity child : world.GetChildren(e)) ForSubtree(world, child, fn);
}

} // namespace

float SnapTo(float value, float step) { return step > 0.0f ? std::round(value / step) * step : value; }

float OrientedBox::Extent(const glm::vec3& direction) const {
    const glm::mat3 axes = Axes();
    return std::abs(glm::dot(axes[0], direction)) * half.x + std::abs(glm::dot(axes[1], direction)) * half.y + std::abs(glm::dot(axes[2], direction)) * half.z;
}

glm::mat4 OrientedBox::Matrix() const { return glm::translate(glm::mat4(1.0f), center) * glm::mat4_cast(rotation); }

// -----------------------------------------------------------------------------
// Boxes of Instances
// -----------------------------------------------------------------------------

bool GetInstanceBox(World& world, entt::entity e, const MeshBounds& meshBounds, OrientedBox& out) {
    const auto& reg = world.Registry();
    if (!world.IsValid(e) || !reg.any_of<PartComponent, MeshPartComponent, VfxSystemComponent, SoundComponent>(e)) return false;
    glm::vec3 center(0.0f), half(0.5f), size(1.0f);
    if (reg.any_of<PartComponent, MeshPartComponent>(e)) size = reg.get<TransformComponent>(e).size;
    if (reg.all_of<MeshPartComponent>(e) && meshBounds) meshBounds(world, e, center, half);
    const glm::mat4 m = world.GetWorldMatrix(e);
    out.center = glm::vec3(m * glm::vec4(center * size, 1.0f));
    out.rotation = glm::normalize(glm::quat_cast(glm::mat3(m)));
    out.half = glm::max(glm::abs(half * size), glm::vec3(0.001f));
    return true;
}

std::optional<OrientedBox> GetBoundingBox(World& world, const std::vector<entt::entity>& roots, const MeshBounds& meshBounds) {
    std::vector<OrientedBox> boxes, extras; // Effects and sounds only count when there is nothing else
    for (const entt::entity root : roots) {
        if (!world.IsValid(root)) continue;
        ForSubtree(world, root, [&](entt::entity e) {
            OrientedBox box;
            if (GetInstanceBox(world, e, meshBounds, box)) (world.Registry().all_of<PartComponent>(e) ? boxes : extras).push_back(box);
        });
    }
    if (boxes.empty()) boxes = std::move(extras);
    if (boxes.empty()) return std::nullopt;
    if (boxes.size() == 1) return boxes.front();
    glm::vec3 low(std::numeric_limits<float>::max()), high(-std::numeric_limits<float>::max());
    for (const OrientedBox& b : boxes) {
        const glm::vec3 extent(b.Extent({1, 0, 0}), b.Extent({0, 1, 0}), b.Extent({0, 0, 1}));
        low = glm::min(low, b.center - extent);
        high = glm::max(high, b.center + extent);
    }
    OrientedBox result;
    result.center = (low + high) * 0.5f;
    result.half = (high - low) * 0.5f;
    return result;
}

std::vector<BuildObstacle> CollectObstacles(World& world, const std::unordered_set<entt::entity>& ignore, const MeshBounds& meshBounds) {
    std::vector<BuildObstacle> result;
    world.UpdateTransforms();
    for (const entt::entity e : world.Registry().view<PartComponent>()) {
        if (ignore.contains(e) || !world.IsDescendantOf(e, world.GetWorkspace())) continue;
        BuildObstacle o{e, {}};
        if (GetInstanceBox(world, e, meshBounds, o.box)) result.push_back(o);
    }
    return result;
}

// -----------------------------------------------------------------------------
// Surfaces
// -----------------------------------------------------------------------------

bool RaycastBox(const Ray& ray, const OrientedBox& box, float& distance, glm::vec3& normal) {
    const glm::mat3 axes = box.Axes();
    const glm::vec3 toCenter = box.center - ray.origin;
    float enter = 0.0f, leave = std::numeric_limits<float>::max();
    int axis = -1;
    for (int i = 0; i < 3; ++i) {
        const float along = glm::dot(axes[i], ray.direction), offset = glm::dot(axes[i], toCenter);
        if (std::abs(along) < 1e-8f) {
            if (std::abs(offset) > box.half[i]) return false;
            continue;
        }
        float a = (offset - box.half[i]) / along, b = (offset + box.half[i]) / along;
        if (a > b) std::swap(a, b);
        if (a > enter) { enter = a; axis = i; }
        leave = std::min(leave, b);
        if (enter > leave) return false;
    }
    if (axis < 0) return false; // Starts inside: the camera is in the part
    distance = enter;
    normal = glm::dot(axes[axis], ray.direction) > 0.0f ? -axes[axis] : axes[axis];
    return true;
}

std::optional<SurfaceHit> RaycastObstacles(const Ray& ray, const std::vector<BuildObstacle>& obstacles) {
    std::optional<SurfaceHit> best;
    for (const BuildObstacle& o : obstacles) {
        float distance = 0.0f;
        glm::vec3 normal(0.0f);
        if (!RaycastBox(ray, o.box, distance, normal) || (best && distance >= best->distance)) continue;
        best = SurfaceHit{o.entity, ray.origin + ray.direction * distance, normal, o.box, distance};
    }
    return best;
}

OrientedBox PlaceOnSurface(const OrientedBox& box, const glm::vec3& grabbed, const SurfaceHit& hit, float snap) {
    OrientedBox result = box;
    const glm::vec3 n = hit.normal;

    // Lie flat on slopes: turn the axis that is closest to the normal onto it
    const glm::mat3 axes = box.Axes();
    glm::vec3 closest = axes[0];
    for (int i = 0; i < 3; ++i) {
        if (std::abs(glm::dot(axes[i], n)) > std::abs(glm::dot(closest, n)) + 1e-4f) closest = axes[i];
    }
    if (glm::dot(closest, n) < 0.0f) closest = -closest;
    if (glm::dot(closest, n) < 0.99999f) result.rotation = glm::normalize(glm::quat(1.0f + glm::dot(closest, n), glm::cross(closest, n))) * box.rotation;

    glm::vec3 toCenter = -(result.rotation * grabbed);
    toCenter -= n * glm::dot(toCenter, n);
    result.center = hit.point + toCenter + n * result.Extent(n);

    if (snap > 0.0f) { // Steps count from a corner of the face, so edges line up with the part below
        const glm::mat3 face = hit.box.Axes();
        for (int i = 0; i < 3; ++i) {
            const glm::vec3 t = face[i];
            if (std::abs(glm::dot(t, n)) > 0.5f) continue;
            const float edge = glm::dot(result.center - hit.box.center, t) + hit.box.half[i] - result.Extent(t);
            result.center += t * (SnapTo(edge, snap) - edge);
        }
    }
    return result;
}

std::optional<SurfaceHit> RaycastScene(World& world, const Ray& ray, const std::vector<BuildObstacle>& obstacles) {
    auto best = RaycastObstacles(ray, obstacles);
    const TerrainSurface ground = GetTerrainSurface(world);
    if (!ground) return best;
    if (const auto hit = ground.Raycast(ray.origin, ray.direction, best ? best->distance : 4000.0f))
        best = SurfaceHit{FindTerrain(world), hit->position, hit->normal, OrientedBox{{0, 0, 0}, {1, 0, 0, 0}, {0, 0, 0}}, hit->distance};
    return best;
}

OrientedBox PlaceInScene(World& world, const OrientedBox& box, const glm::vec3& grabbed, const SurfaceHit& hit, float snap) {
    if (!world.IsValid(hit.entity) || !world.Registry().all_of<TerrainComponent>(hit.entity)) return PlaceOnSurface(box, grabbed, hit, snap);
    SurfaceHit level = hit;
    level.normal = {0.0f, 1.0f, 0.0f};
    OrientedBox result = PlaceOnSurface(box, grabbed, level, snap);
    result.center.y = GetTerrainSurface(world).HeightAt(result.center.x, result.center.z) + result.Extent({0.0f, 1.0f, 0.0f});
    return result;
}

// -----------------------------------------------------------------------------
// Collisions
// -----------------------------------------------------------------------------

bool GetOverlap(const OrientedBox& a, const OrientedBox& b, glm::vec3& push) {
    const glm::vec3 between = a.center - b.center;
    if (glm::dot(between, between) > glm::dot(a.half, a.half) + glm::dot(b.half, b.half) + 2.0f * glm::length(a.half) * glm::length(b.half)) return false;
    const glm::mat3 aa = a.Axes(), ba = b.Axes();
    float smallest = std::numeric_limits<float>::max();
    auto separated = [&](glm::vec3 axis, float handicap) {
        const float length = glm::length(axis);
        if (length < 1e-4f) return false; // Parallel edges
        axis /= length;
        const float offset = glm::dot(between, axis);
        const float depth = a.Extent(axis) + b.Extent(axis) - std::abs(offset);
        if (depth <= kTouch) return true;
        if (depth + handicap < smallest) { smallest = depth + handicap; push = axis * (offset < 0.0f ? -depth : depth); }
        return false;
    };
    for (int i = 0; i < 3; ++i) if (separated(aa[i], 0.0f) || separated(ba[i], 0.0f)) return false;
    for (int i = 0; i < 3; ++i) for (int j = 0; j < 3; ++j) if (separated(glm::cross(aa[i], ba[j]), 1e-3f)) return false; // Prefer faces
    return true;
}

bool OverlapsAny(const std::vector<OrientedBox>& boxes, const std::vector<BuildObstacle>& obstacles) {
    glm::vec3 push;
    for (const OrientedBox& b : boxes) for (const BuildObstacle& o : obstacles) if (GetOverlap(b, o.box, push)) return true;
    return false;
}

bool PushOut(const std::vector<OrientedBox>& boxes, const std::vector<BuildObstacle>& obstacles, glm::vec3& push) {
    push = glm::vec3(0.0f);
    std::vector<OrientedBox> moved = boxes;
    for (int attempt = 0; attempt < 16; ++attempt) {
        glm::vec3 deepest(0.0f), one;
        for (const OrientedBox& b : moved) for (const BuildObstacle& o : obstacles) {
            if (GetOverlap(b, o.box, one) && glm::dot(one, one) > glm::dot(deepest, deepest)) deepest = one;
        }
        if (deepest == glm::vec3(0.0f)) return true;
        push += deepest;
        for (size_t i = 0; i < boxes.size(); ++i) moved[i].center = boxes[i].center + push;
    }
    return false;
}

float MoveUntilBlocked(const std::vector<OrientedBox>& boxes, const glm::vec3& move, const std::vector<BuildObstacle>& obstacles) {
    const float length = glm::length(move);
    if (length < 1e-6f) return 1.0f;
    // For each pair: when the two start and stop overlapping, from all the axes that can separate them
    float allowed = 1.0f;
    for (const OrientedBox& a : boxes) for (const BuildObstacle& o : obstacles) {
        const OrientedBox& b = o.box;
        const glm::vec3 between = a.center - b.center;
        if (glm::length(between) > glm::length(a.half) + glm::length(b.half) + length) continue;
        const glm::mat3 aa = a.Axes(), ba = b.Axes();
        float enter = -std::numeric_limits<float>::max(), leave = std::numeric_limits<float>::max();
        bool never = false;
        auto test = [&](glm::vec3 axis) {
            const float n = glm::length(axis);
            if (n < 1e-4f || never) return;
            axis /= n;
            const float reach = a.Extent(axis) + b.Extent(axis) - kTouch * 0.5f, offset = glm::dot(between, axis), speed = glm::dot(move, axis);
            if (std::abs(speed) < 1e-7f) { never = std::abs(offset) >= reach; return; }
            const float t0 = (-reach - offset) / speed, t1 = (reach - offset) / speed;
            enter = std::max(enter, std::min(t0, t1));
            leave = std::min(leave, std::max(t0, t1));
        };
        for (int i = 0; i < 3; ++i) { test(aa[i]); test(ba[i]); }
        for (int i = 0; i < 3; ++i) for (int j = 0; j < 3; ++j) test(glm::cross(aa[i], ba[j]));
        if (never || enter >= leave || enter >= allowed || leave <= 0.0f) continue;
        if (enter > -kTouch / length) allowed = std::max(enter, 0.0f); // Already overlapping at the start: does not block
    }
    return allowed;
}

// -----------------------------------------------------------------------------
// Handles
// -----------------------------------------------------------------------------

std::optional<float> ClosestOnAxis(const Ray& ray, const glm::vec3& origin, const glm::vec3& axis) {
    const float parallel = glm::dot(axis, ray.direction), rest = 1.0f - parallel * parallel;
    if (rest < 1e-4f) return std::nullopt;
    const glm::vec3 w = origin - ray.origin;
    return (parallel * glm::dot(ray.direction, w) - glm::dot(axis, w)) / rest;
}

OrientedBox PullFace(const OrientedBox& box, int axis, float sign, float pull, bool bothSides, float snap, float minSize) {
    OrientedBox result = box;
    const float size = box.half[axis] * 2.0f;
    const float grown = std::max(size + SnapTo(pull, snap) * (bothSides ? 2.0f : 1.0f), std::min(minSize, size));
    result.half[axis] = grown * 0.5f;
    if (!bothSides) result.center += box.rotation * UnitAxis(axis) * (sign * (grown - size) * 0.5f);
    return result;
}

} // namespace velvet

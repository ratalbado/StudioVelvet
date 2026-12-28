#include "engine/terrain/TerrainData.hpp"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <limits>

#include "engine/core/Paths.hpp"
#include "engine/ecs/World.hpp"

namespace velvet {

namespace {

uint64_t NextVersion() {
    static std::atomic<uint64_t> next{0};
    return ++next;
}

uint64_t HashBytes(const void* data, size_t size, uint64_t hash) {
    const auto* bytes = static_cast<const uint8_t*>(data);
    const auto mix = [&](uint64_t word) {
        hash = (hash ^ word) * 0x9E3779B97F4A7C15ull;
        hash ^= hash >> 32;
    };
    for (; size >= 8; size -= 8, bytes += 8) { uint64_t word; std::memcpy(&word, bytes, 8); mix(word); }
    if (size > 0) { uint64_t word = 0; std::memcpy(&word, bytes, size); mix(word); }
    return hash;
}

} // namespace

TerrainRect TerrainRect::Clamped(int resolution) const {
    const int x0 = std::max(x, 0), z0 = std::max(z, 0);
    return {x0, z0, std::min(x + w, resolution) - x0, std::min(z + h, resolution) - z0};
}

TerrainRect TerrainRect::United(const TerrainRect& o) const {
    if (Empty()) return o;
    if (o.Empty()) return *this;
    const int x0 = std::min(x, o.x), z0 = std::min(z, o.z);
    return {x0, z0, std::max(x + w, o.x + o.w) - x0, std::max(z + h, o.z + o.h) - z0};
}

TerrainGrid::TerrainGrid(int resolution, uint16_t height)
    : m_resolution(ValidResolution(resolution) ? resolution : kDefaultResolution) {
    const size_t count = static_cast<size_t>(m_resolution) * m_resolution;
    m_heights.assign(count, height);
    m_splat.assign(count, Splat{255, 0, 0, 0});
    m_chunkVersions.resize(static_cast<size_t>(Chunks()) * Chunks());
    Touch({0, 0, m_resolution, m_resolution}, true, true);
}

void TerrainGrid::Touch(const TerrainRect& rect, bool heights, bool splat) {
    // One sample more: normals next to the change differ too, and chunks share their edges
    const TerrainRect r = TerrainRect{rect.x - 1, rect.z - 1, rect.w + 2, rect.h + 2}.Clamped(m_resolution);
    if (rect.Empty() || r.Empty() || (!heights && !splat)) return;
    m_version = NextVersion();
    if (heights) m_heightVersion = m_version;
    m_hash = 0;
    const int chunks = Chunks();
    const auto first = [](int s) { return std::max(0, (s - 1) / kChunkCells); }; // A shared edge belongs to both
    const auto last = [&](int s) { return std::min(chunks - 1, s / kChunkCells); };
    for (int cz = first(r.z); cz <= last(r.z + r.h - 1); ++cz)
        for (int cx = first(r.x); cx <= last(r.x + r.w - 1); ++cx) m_chunkVersions[static_cast<size_t>(cz) * chunks + cx] = m_version;
}

uint64_t TerrainGrid::ContentHash() const {
    if (m_hash == 0) {
        uint64_t hash = HashBytes(m_heights.data(), m_heights.size() * sizeof(uint16_t), 0x56454C5645540000ull + m_resolution);
        hash = HashBytes(m_splat.data(), m_splat.size() * sizeof(Splat), hash);
        m_hash = hash ? hash : 1;
    }
    return m_hash;
}

TerrainGridPtr FlatTerrainGrid() {
    // Half a unit below y = 0 at the default position, so it does not flicker with a Baseplate
    static const TerrainGridPtr flat = std::make_shared<TerrainGrid>(TerrainGrid::kDefaultResolution,
        static_cast<uint16_t>(19.5f / TerrainComponent{}.maxHeight * 65535.0f + 0.5f));
    return flat;
}

TerrainGrid& EditTerrainGrid(TerrainComponent& terrain) {
    if (!terrain.grid) terrain.grid = FlatTerrainGrid();
    if (terrain.grid.use_count() > 1) terrain.grid = std::make_shared<TerrainGrid>(*terrain.grid);
    return const_cast<TerrainGrid&>(*terrain.grid); // Made by make_shared<TerrainGrid>, and nobody else has it
}

// -----------------------------------------------------------------------------
// Surface
// -----------------------------------------------------------------------------

TerrainSurface::TerrainSurface(const TerrainComponent& terrain, const glm::vec3& position)
    : grid(terrain.grid.get()), size(terrain.worldSize), maxHeight(terrain.maxHeight) {
    if (!grid) return;
    corner = position - glm::vec3(size * 0.5f, 0.0f, size * 0.5f);
    cell = size / static_cast<float>(grid->Resolution() - 1);
    heightStep = maxHeight / 65535.0f;
}

bool TerrainSurface::Contains(float x, float z) const {
    return grid && x >= corner.x && z >= corner.z && x <= corner.x + size && z <= corner.z + size;
}

namespace {

struct CellPoint { int x, z; float fx, fz; };

CellPoint Locate(const TerrainSurface& s, float x, float z) {
    const int cells = s.grid->Resolution() - 1;
    // Written so that NaN ends up at 0
    const auto split = [&](float world, float corner, int& index, float& fraction) {
        const float at = (world - corner) / s.cell;
        const float g = at > 0.0f ? std::min(at, static_cast<float>(cells)) : 0.0f;
        index = std::min(static_cast<int>(g), cells - 1);
        fraction = g - static_cast<float>(index);
    };
    CellPoint p{};
    split(x, s.corner.x, p.x, p.fx);
    split(z, s.corner.z, p.z, p.fz);
    return p;
}

// Slope along x and z, in height steps per cell, of the triangle of cell (x, z) that holds (fx, fz)
glm::vec2 Slope(const TerrainGrid& g, int x, int z, bool lowerLeft) {
    const float a = g.Height(x, z), b = g.Height(x + 1, z), c = g.Height(x, z + 1), d = g.Height(x + 1, z + 1);
    return lowerLeft ? glm::vec2(d - c, c - a) : glm::vec2(b - a, d - b);
}

} // namespace

float TerrainSurface::HeightAt(float x, float z) const {
    if (!grid) return 0.0f;
    const CellPoint p = Locate(*this, x, z);
    const glm::vec2 slope = Slope(*grid, p.x, p.z, p.fz >= p.fx);
    return corner.y + (grid->Height(p.x, p.z) + slope.x * p.fx + slope.y * p.fz) * heightStep;
}

glm::vec3 TerrainSurface::NormalAt(float x, float z) const {
    if (!grid) return {0.0f, 1.0f, 0.0f};
    const CellPoint p = Locate(*this, x, z);
    const glm::vec2 slope = Slope(*grid, p.x, p.z, p.fz >= p.fx) * (heightStep / cell);
    return glm::normalize(glm::vec3(-slope.x, 1.0f, -slope.y));
}

TerrainRect TerrainSurface::SamplesInRadius(float x, float z, float radius) const {
    if (!grid) return {};
    const float last = static_cast<float>(grid->Resolution() - 1);
    const auto at = [&](float world, float c) { return std::clamp((world - c) / cell, -1.0f, last + 1.0f); };
    const int x0 = static_cast<int>(std::ceil(at(x - radius, corner.x))), x1 = static_cast<int>(std::floor(at(x + radius, corner.x)));
    const int z0 = static_cast<int>(std::ceil(at(z - radius, corner.z))), z1 = static_cast<int>(std::floor(at(z + radius, corner.z)));
    return TerrainRect{x0, z0, x1 - x0 + 1, z1 - z0 + 1}.Clamped(grid->Resolution());
}

std::optional<TerrainHit> TerrainSurface::Raycast(const glm::vec3& origin, const glm::vec3& direction, float maxDistance) const {
    const float length = glm::length(direction);
    if (!grid || !(length > 1e-12f) || !(maxDistance > 0.0f)) return std::nullopt;
    const glm::vec3 dir = direction / length;

    // Clip to the box around the terrain
    float t0 = 0.0f, t1 = maxDistance;
    const glm::vec3 low = corner, high = corner + glm::vec3(size, maxHeight, size);
    for (int axis = 0; axis < 3; ++axis) {
        const float pad = axis == 1 ? 1e-3f + maxHeight * 1e-4f : 0.0f;
        if (std::abs(dir[axis]) < 1e-9f) {
            if (origin[axis] < low[axis] - pad || origin[axis] > high[axis] + pad) return std::nullopt;
            continue;
        }
        float a = (low[axis] - pad - origin[axis]) / dir[axis], b = (high[axis] + pad - origin[axis]) / dir[axis];
        if (a > b) std::swap(a, b);
        t0 = std::max(t0, a);
        t1 = std::min(t1, b);
    }
    if (!(t0 <= t1)) return std::nullopt;

    // Walk the cells below the ray (Amanatides-Woo). In grid units, relative to the entry point for precision.
    const int cells = grid->Resolution() - 1;
    const glm::vec3 start = origin + dir * t0;
    const float gx = (start.x - corner.x) / cell, gz = (start.z - corner.z) / cell, gy = (start.y - corner.y) / heightStep;
    const float dx = dir.x / cell, dz = dir.z / cell, dy = dir.y / heightStep; // Per unit of distance
    int x = std::clamp(static_cast<int>(std::floor(gx)), 0, cells - 1), z = std::clamp(static_cast<int>(std::floor(gz)), 0, cells - 1);
    constexpr float kNever = std::numeric_limits<float>::infinity();
    const int stepX = dx > 0.0f ? 1 : -1, stepZ = dz > 0.0f ? 1 : -1;
    const float deltaX = std::abs(dx) > 1e-12f ? 1.0f / std::abs(dx) : kNever, deltaZ = std::abs(dz) > 1e-12f ? 1.0f / std::abs(dz) : kNever;
    float nextX = deltaX == kNever ? kNever : (static_cast<float>(x + (dx > 0.0f)) - gx) / dx;
    float nextZ = deltaZ == kNever ? kNever : (static_cast<float>(z + (dz > 0.0f)) - gz) / dz;
    const float end = t1 - t0;
    float enter = 0.0f;
    while (true) {
        const float leave = std::min({nextX, nextZ, end});
        const float yA = gy + dy * enter, yB = gy + dy * leave;
        const float a = grid->Height(x, z), b = grid->Height(x + 1, z), c = grid->Height(x, z + 1), d = grid->Height(x + 1, z + 1);
        if (std::min(yA, yB) <= std::max({a, b, c, d}) + 1.0f) {
            const float px = gx - static_cast<float>(x), pz = gz - static_cast<float>(z);
            float best = kNever;
            glm::vec2 slope(0.0f);
            for (const bool lowerLeft : {true, false}) {
                const glm::vec2 s = Slope(*grid, x, z, lowerLeft);
                const float falling = s.x * dx + s.y * dz - dy; // > 0: the ray comes from above
                if (!(falling > 0.0f)) continue;
                const float t = (gy - (a + s.x * px + s.y * pz)) / falling;
                // The tolerance closes the seams between triangles and cells
                const float seam = 1e-4f, fx = px + dx * t, fz = pz + dz * t;
                if (t < 0.0f || t > end || fx < -seam || fz < -seam || fx > 1.0f + seam || fz > 1.0f + seam) continue;
                if (lowerLeft ? fz < fx - seam : fx < fz - seam) continue;
                if (t < best) { best = t; slope = s; }
            }
            if (best < kNever) {
                TerrainHit hit;
                hit.distance = t0 + best;
                hit.position = origin + dir * hit.distance;
                hit.normal = glm::normalize(glm::vec3(-slope.x * heightStep / cell, 1.0f, -slope.y * heightStep / cell));
                return hit;
            }
        }
        if (leave >= end) return std::nullopt;
        enter = leave;
        if (nextX < nextZ) { x += stepX; nextX += deltaX; }
        else { z += stepZ; nextZ += deltaZ; }
        if (x < 0 || z < 0 || x >= cells || z >= cells) return std::nullopt;
    }
}

entt::entity FindTerrain(const World& world) {
    // A second one can only come from a hand-edited or merged scene. Every PC then picks the same.
    entt::entity found = entt::null;
    for (const entt::entity e : world.Registry().view<const TerrainComponent>()) {
        if (!world.IsDescendantOf(e, world.GetWorkspace())) continue;
        if (found == entt::null || world.GetUuid(e) < world.GetUuid(found)) found = e;
    }
    return found;
}

TerrainSurface GetTerrainSurface(World& world) {
    const entt::entity e = FindTerrain(world);
    if (e == entt::null) return {};
    return TerrainSurface(world.Registry().get<TerrainComponent>(e), glm::vec3(world.GetWorldMatrix(e)[3]));
}

// -----------------------------------------------------------------------------
// Bytes
// -----------------------------------------------------------------------------

TerrainChange DiffTerrain(const TerrainGrid& before, const TerrainGrid& after) {
    const int res = after.Resolution();
    if (before.Resolution() != res) return {{0, 0, res, res}, true, true, res};
    TerrainChange change;
    change.resolution = res;
    if (before.Version() == after.Version()) return change;
    int x0 = res, z0 = res, x1 = -1, z1 = -1;
    for (int cz = 0; cz < after.Chunks(); ++cz) {
        for (int cx = 0; cx < after.Chunks(); ++cx) {
            if (before.ChunkVersion(cx, cz) == after.ChunkVersion(cx, cz)) continue;
            constexpr int n = TerrainGrid::kChunkCells;
            for (int z = cz * n; z <= (cz + 1) * n; ++z) {
                for (int x = cx * n; x <= (cx + 1) * n; ++x) {
                    const bool height = before.Height(x, z) != after.Height(x, z), splat = before.Weights(x, z) != after.Weights(x, z);
                    if (!height && !splat) continue;
                    change.heights |= height;
                    change.splat |= splat;
                    x0 = std::min(x0, x); x1 = std::max(x1, x);
                    z0 = std::min(z0, z); z1 = std::max(z1, z);
                }
            }
        }
    }
    if (x1 >= 0) change.rect = {x0, z0, x1 - x0 + 1, z1 - z0 + 1};
    return change;
}

namespace {

constexpr uint8_t kBytesVersion = 1;
constexpr size_t kHeaderSize = 12;

void PutU16(std::string& out, unsigned v) { out += static_cast<char>(v & 0xFF); out += static_cast<char>((v >> 8) & 0xFF); }
void PutVarint(std::string& out, uint32_t v) {
    for (; v >= 0x80; v >>= 7) out += static_cast<char>(v | 0x80);
    out += static_cast<char>(v);
}

struct Reader {
    std::string_view bytes;
    size_t at = 0;
    bool ok = true;
    uint8_t U8() { if (at >= bytes.size()) { ok = false; return 0; } return static_cast<uint8_t>(bytes[at++]); }
    unsigned U16() { const unsigned low = U8(); return low | static_cast<unsigned>(U8()) << 8; }
    uint32_t Varint() {
        uint32_t v = 0;
        for (int shift = 0; shift < 35; shift += 7) {
            const uint8_t b = U8();
            v |= static_cast<uint32_t>(b & 0x7F) << shift;
            if (!(b & 0x80)) return v;
        }
        ok = false;
        return 0;
    }
};

// Small numbers as varints. A 0 is followed by how many more zeros come after it.
class ZeroRunWriter {
public:
    explicit ZeroRunWriter(std::string& out) : m_out(out) {}
    void Put(uint32_t v) {
        if (v == 0) { ++m_zeros; return; }
        Flush();
        PutVarint(m_out, v);
    }
    void Flush() {
        if (m_zeros == 0) return;
        m_out += '\0';
        PutVarint(m_out, m_zeros - 1);
        m_zeros = 0;
    }
private:
    std::string& m_out;
    uint32_t m_zeros = 0;
};
class ZeroRunReader {
public:
    explicit ZeroRunReader(Reader& in) : m_in(in) {}
    uint32_t Get() {
        if (m_zeros > 0) { --m_zeros; return 0; }
        const uint32_t v = m_in.Varint();
        if (v == 0) m_zeros = m_in.Varint();
        return v;
    }
    bool Finished() const { return m_zeros == 0; }
private:
    Reader& m_in;
    uint32_t m_zeros = 0;
};

// Each value minus what its left, upper and upper-left neighbours predict (a plane through them)
template <typename T, typename Get>
void WritePlane(std::string& out, int w, int h, Get get) {
    ZeroRunWriter writer(out);
    for (int z = 0; z < h; ++z) {
        for (int x = 0; x < w; ++x) {
            const int left = x ? get(x - 1, z) : 0, up = z ? get(x, z - 1) : 0, corner = x && z ? get(x - 1, z - 1) : 0;
            const auto diff = static_cast<std::make_signed_t<T>>(static_cast<T>(get(x, z) - (x && z ? left + up - corner : left + up)));
            writer.Put(diff < 0 ? static_cast<uint32_t>(-static_cast<int>(diff)) * 2 - 1 : static_cast<uint32_t>(diff) * 2);
        }
    }
    writer.Flush();
}
template <typename T>
bool ReadPlane(Reader& in, int w, int h, std::vector<T>& out) {
    out.resize(static_cast<size_t>(w) * h);
    ZeroRunReader reader(in);
    for (int z = 0; z < h; ++z) {
        T* row = out.data() + static_cast<size_t>(z) * w;
        const T* above = row - w;
        for (int x = 0; x < w; ++x) {
            const uint32_t v = reader.Get();
            if (!in.ok || v > std::numeric_limits<T>::max()) return false;
            const int diff = v & 1 ? -static_cast<int>((v + 1) / 2) : static_cast<int>(v / 2);
            const int left = x ? row[x - 1] : 0, up = z ? above[x] : 0, corner = x && z ? above[x - 1] : 0;
            row[x] = static_cast<T>((x && z ? left + up - corner : left + up) + diff);
        }
    }
    return reader.Finished();
}

std::optional<TerrainChange> ReadHeader(Reader& in) {
    const uint8_t version = in.U8(), flags = in.U8();
    TerrainChange change;
    change.resolution = static_cast<int>(in.U16());
    TerrainRect& r = change.rect;
    r.x = static_cast<int>(in.U16()); r.z = static_cast<int>(in.U16());
    r.w = static_cast<int>(in.U16()); r.h = static_cast<int>(in.U16());
    change.heights = flags & 1;
    change.splat = flags & 2;
    if (!in.ok || version != kBytesVersion || flags == 0 || flags > 3 || !TerrainGrid::ValidResolution(change.resolution)) return std::nullopt;
    if (r.Empty() || r.x + r.w > change.resolution || r.z + r.h > change.resolution) return std::nullopt;
    return change;
}

} // namespace

std::string EncodeTerrain(const TerrainGrid& grid, const TerrainChange& change) {
    std::string out;
    const TerrainRect r = change.rect.Clamped(grid.Resolution());
    if (r.Empty() || (!change.heights && !change.splat)) return out;
    out.reserve(kHeaderSize + static_cast<size_t>(r.w) * r.h);
    out += static_cast<char>(kBytesVersion);
    out += static_cast<char>((change.heights ? 1 : 0) | (change.splat ? 2 : 0));
    PutU16(out, static_cast<unsigned>(grid.Resolution()));
    for (const int v : {r.x, r.z, r.w, r.h}) PutU16(out, static_cast<unsigned>(v));
    if (change.heights) WritePlane<uint16_t>(out, r.w, r.h, [&](int x, int z) { return static_cast<int>(grid.Height(r.x + x, r.z + z)); });
    if (change.splat) { // Grass is what remains of 255
        for (int layer = 1; layer < 4; ++layer)
            WritePlane<uint8_t>(out, r.w, r.h, [&](int x, int z) { return static_cast<int>(grid.Weights(r.x + x, r.z + z)[layer]); });
    }
    return out;
}

std::string EncodeTerrain(const TerrainGrid& grid) {
    return EncodeTerrain(grid, {{0, 0, grid.Resolution(), grid.Resolution()}, true, true, grid.Resolution()});
}

std::optional<TerrainChange> PeekTerrainBytes(std::string_view bytes) {
    Reader in{bytes};
    return ReadHeader(in);
}

bool ApplyTerrainBytes(TerrainComponent& terrain, std::string_view bytes) {
    Reader in{bytes};
    const auto header = ReadHeader(in);
    if (!header) return false;
    const TerrainRect r = header->rect;
    const bool heights = header->heights, splat = header->splat;
    const bool everything = heights && splat && r == TerrainRect{0, 0, header->resolution, header->resolution};
    if (!everything && (!terrain.grid || terrain.grid->Resolution() != header->resolution)) return false;

    std::vector<uint16_t> newHeights;
    std::array<std::vector<uint8_t>, 3> layers;
    if (heights && !ReadPlane(in, r.w, r.h, newHeights)) return false;
    if (splat) {
        for (auto& layer : layers) if (!ReadPlane(in, r.w, r.h, layer)) return false;
        for (size_t i = 0; i < layers[0].size(); ++i) if (layers[0][i] + layers[1][i] + layers[2][i] > 255) return false;
    }
    if (in.at != bytes.size()) return false;

    if (everything && (!terrain.grid || terrain.grid->Resolution() != header->resolution || terrain.grid.use_count() > 1))
        terrain.grid = std::make_shared<TerrainGrid>(header->resolution);
    TerrainGrid& grid = EditTerrainGrid(terrain);
    size_t i = 0;
    for (int z = r.z; z < r.z + r.h; ++z) {
        for (int x = r.x; x < r.x + r.w; ++x, ++i) {
            if (heights) grid.EditHeights()[grid.Index(x, z)] = newHeights[i];
            if (splat) {
                const uint8_t sand = layers[0][i], rock = layers[1][i], snow = layers[2][i];
                grid.EditSplats()[grid.Index(x, z)] = {static_cast<uint8_t>(255 - sand - rock - snow), sand, rock, snow};
            }
        }
    }
    grid.Touch(r, heights, splat);
    return true;
}

namespace {

constexpr char kBase64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

std::string ToText(const std::string& bytes) {
    std::string out;
    out.reserve((bytes.size() + 2) / 3 * 4);
    for (size_t i = 0; i < bytes.size(); i += 3) {
        const size_t n = std::min<size_t>(3, bytes.size() - i);
        uint32_t v = 0;
        for (size_t k = 0; k < 3; ++k) v = v << 8 | (k < n ? static_cast<uint8_t>(bytes[i + k]) : 0u);
        for (size_t k = 0; k < 4; ++k) out += k <= n ? kBase64[(v >> (18 - 6 * k)) & 63] : '=';
    }
    return out;
}

// Stops after `limit` characters
std::optional<std::string> FromText(const std::string& text, size_t limit = std::string::npos) {
    static const std::array<int8_t, 256> values = [] {
        std::array<int8_t, 256> t;
        t.fill(-1);
        for (int i = 0; i < 64; ++i) t[static_cast<uint8_t>(kBase64[i])] = static_cast<int8_t>(i);
        return t;
    }();
    size_t size = text.size();
    if (size % 4 != 0) return std::nullopt;
    while (size > 0 && text.size() - size < 2 && text[size - 1] == '=') --size;
    size = std::min(size, limit);
    std::string out;
    out.reserve(size / 4 * 3 + 2);
    uint32_t v = 0;
    int bits = 0;
    for (size_t i = 0; i < size; ++i) {
        const int8_t digit = values[static_cast<uint8_t>(text[i])];
        if (digit < 0) return std::nullopt;
        v = v << 6 | static_cast<uint32_t>(digit);
        bits += 6;
        if (bits >= 8) { bits -= 8; out += static_cast<char>(v >> bits & 0xFF); }
    }
    return out;
}

} // namespace

std::string EncodeTerrainText(const TerrainGrid& grid, const TerrainChange& change) { return ToText(EncodeTerrain(grid, change)); }
std::string EncodeTerrainText(const TerrainGrid& grid) { return ToText(EncodeTerrain(grid)); }

bool ApplyTerrainText(TerrainComponent& terrain, const std::string& text) {
    const auto bytes = FromText(text);
    return bytes && ApplyTerrainBytes(terrain, *bytes);
}

std::optional<TerrainChange> PeekTerrainText(const std::string& text) {
    const auto bytes = FromText(text, kHeaderSize / 3 * 4);
    return bytes ? PeekTerrainBytes(*bytes) : std::nullopt;
}

// -----------------------------------------------------------------------------
// Files
// -----------------------------------------------------------------------------

namespace {

struct FileHeader {
    char magic[4] = {'V', 'T', 'R', 'N'};
    uint32_t version = 1;
    uint64_t hash = 0;     // TerrainGrid::ContentHash
    uint32_t size = 0;     // Bytes after this header
    uint32_t reserved = 0;
};
static_assert(sizeof(FileHeader) == 24);

TerrainGridPtr ParseFile(const std::string& data, std::string& error) {
    FileHeader header;
    if (data.size() < sizeof(header) || std::memcmp(data.data(), header.magic, 4) != 0) { error = "not a terrain file"; return nullptr; }
    std::memcpy(&header, data.data(), sizeof(header));
    if (header.version != 1) { error = "made by a newer version of the engine"; return nullptr; }
    TerrainComponent loaded;
    if (header.size != data.size() - sizeof(header) ||
        !ApplyTerrainBytes(loaded, std::string_view(data).substr(sizeof(header))) || loaded.grid->ContentHash() != header.hash) {
        error = "the file is damaged";
        return nullptr;
    }
    return loaded.grid;
}

} // namespace

bool SaveTerrainFile(const std::string& path, const TerrainGrid& grid, std::string& error) {
    const std::filesystem::path file = PathFromUtf8(path);
    std::string old;
    if (ReadFile(file, old)) {
        std::string problem;
        const TerrainGridPtr stored = ParseFile(old, problem);
        if (stored && stored->ContentHash() == grid.ContentHash()) return true;
        // Never destroy something that might still be rescued
        if (!stored && !old.empty() && !RenameFile(file, PathFromUtf8(path + ".bak"))) { error = "could not keep the damaged file as .bak"; return false; }
    }
    const std::string payload = EncodeTerrain(grid);
    FileHeader header;
    header.hash = grid.ContentHash();
    header.size = static_cast<uint32_t>(payload.size());
    std::string data(reinterpret_cast<const char*>(&header), sizeof(header));
    data += payload;
    std::error_code ec;
    if (file.has_parent_path()) std::filesystem::create_directories(file.parent_path(), ec);
    if (WriteFileAtomic(file, data)) return true;
    error = "could not write the file";
    return false;
}

TerrainGridPtr LoadTerrainFile(const std::string& path, std::string& error) {
    std::string data;
    if (!ReadFile(PathFromUtf8(path), data)) { error = "the file is missing"; return nullptr; }
    return ParseFile(data, error);
}

} // namespace velvet

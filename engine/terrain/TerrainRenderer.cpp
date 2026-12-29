#include "engine/terrain/TerrainRenderer.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

#include <glad/gl.h>

#include "engine/render/NoiseTextures.hpp"
#include "engine/render/RenderStats.hpp"
#include "engine/render/Shader.hpp"
#include "engine/render/ShaderLib.hpp"
#include "engine/terrain/TerrainData.hpp"
#include "engine/terrain/TerrainTextures.hpp"

namespace velvet {

namespace {

constexpr int kCells = TerrainGrid::kChunkCells;
constexpr int kSide = kCells + 1;
constexpr int kTopVertices = kSide * kSide;
constexpr int kVertices = kTopVertices + 4 * kSide; // And a skirt along each side, which hides cracks to coarser neighbours
constexpr int kLods = 5;                            // Every 1st, 2nd, 4th, 8th, 16th sample

// Same text and same expression for every pass, so that depths are equal to the last bit
constexpr const char* kVertexGlsl = R"GLSL(
layout(location = 0) in uvec4 aData;   // Grid x (top bit: outer wall), grid z, height, how far the skirt hangs down
invariant gl_Position;
uniform vec3 uCorner;
uniform vec2 uScale;                   // Size of a cell, of a height step
uniform mat4 uOwnMatrix;
uniform bool uUseOwnMatrix;
out vec3 vWorld;
out vec2 vGrid;
out float vWall;
void main() {
    vec2 grid = vec2(float(aData.x & 32767u), float(aData.y));
    vWorld = uCorner + vec3(grid.x * uScale.x, (float(aData.z) - float(aData.w)) * uScale.y, grid.y * uScale.x);
    vGrid = grid;
    vWall = (aData.x & 32768u) != 0u && aData.w > 0u ? 1.0 : 0.0;
    mat4 m = uUseOwnMatrix ? uOwnMatrix : uViewProj;
    gl_Position = m * vec4(vWorld, 1.0);
}
)GLSL";

constexpr const char* kDepthGlsl = "in vec3 vWorld;\nvoid main() { if (InsideCraterCutout(vWorld, 1.0)) discard; }\n";

constexpr const char* kColorGlsl = R"GLSL(
layout(location = 0) out vec4 oColor;
layout(location = 1) out uint oEntity;
in vec3 vWorld;
in vec2 vGrid;
in float vWall;
uniform sampler2D uNormals;       // x and z of the normal
uniform sampler2D uSplat;         // Grass, sand, rock, snow
uniform sampler2DArray uGround;   // rg slope, b height, a tone
uniform sampler2D uMacro;
uniform sampler2D uBlades;        // See BuildGrassBlades
uniform uint uEntity;
uniform float uSide;              // Samples along one side
uniform float uSelected;

struct Ground { vec2 slope; float height; float tone; };

Ground FromTexel(vec4 t) { return Ground((t.rg - 0.50196) * 2.0, t.b, t.a * 1.992); }

// Shifts the texture from place to place, so the eye never finds the repeating tile (Quilez)
Ground Sample(vec2 uv, float layer, float where) {
    vec2 dx = dFdx(uv), dy = dFdy(uv);
    if (uModes.x < 0.5) return FromTexel(textureGrad(uGround, vec3(uv, layer), dx, dy));
    float l = where * 9.0, i = floor(l), f = l - i;
    vec2 a = sin(vec2(3.0, 7.0) * i), b = sin(vec2(3.0, 7.0) * (i + 1.0));
    vec4 ta = textureGrad(uGround, vec3(uv + a, layer), dx, dy), tb = textureGrad(uGround, vec3(uv + b, layer), dx, dy);
    return FromTexel(mix(ta, tb, smoothstep(0.2, 0.8, f - 0.25 * (ta.b - tb.b))));
}

vec3 Bump(vec3 n, vec3 slope) { return normalize(n - (slope - n * dot(slope, n))); }

// The lawn of Parts made of grass (pattern 1 in SceneShaders.inl), so both look alike side by side
struct Lawn { vec3 color; vec2 slope; float open; float rough; };
Lawn Grass(vec2 p, vec2 dx, vec2 dy, float eye) {
    vec4 wide = texture(uDetail, p * 0.013), mid = texture(uDetail, p * 0.11), tuft = texture(uDetail, p * 0.62);
    float real = 1.0 - smoothstep(20.0, 75.0, eye), near = 1.0 - smoothstep(18.0, 60.0, eye);
    float tone = (wide.r - 0.5) * 0.7 + (mid.g - 0.5) * 0.6 + (tuft.b - 0.5) * 0.45;
    const mat2 turn = mat2(0.82, 0.57, -0.57, 0.82);
    dx *= 0.7; dy *= 0.7; // A bit crisper than the texture unit would choose
    vec4 a = textureGrad(uBlades, p * 0.62, dx * 0.62, dy * 0.62);
    vec4 b = textureGrad(uBlades, turn * p * 0.47 + 0.3, turn * dx * 0.47, turn * dy * 0.47);
    float pick = smoothstep(-0.12, 0.12, b.r - a.r + (mid.a - 0.5) * 0.5 + (tuft.r - 0.5) * 0.6);
    vec2 lean = mix(a.zw - 0.5, (b.zw - 0.5) * turn, pick) * 2.0;
    vec4 g = mix(a, b, pick);
    Lawn l;
    l.open = mix(0.75, smoothstep(0.05, 0.85, g.r), real);
    float blade = mix(0.45, g.g, 0.35 + 0.65 * real);
    // 0x5d7d38 like the lawn of the templates, a little darker because hills face the sun
    l.color = GrassColor(vec3(0.097, 0.158, 0.038), 0.85, tone, l.open, blade, wide, mid.r);
    l.slope = ((tuft.rb - 0.5) * 0.27 + lean * 0.75) * near;
    l.rough = clamp(0.90 + (tuft.g - 0.5) * 0.10, 0.75, 1.0);
    return l;
}

void main() {
    vec2 uv = (vGrid + 0.5) / uSide;
    vec2 packedN = texture(uNormals, uv).rg;
    vec3 N = normalize(vec3(packedN.x, sqrt(max(0.0001, 1.0 - dot(packedN, packedN))), packedN.y));
    float distanceToEye = distance(vWorld, uCamPos);
    if (vWall > 0.5) { // The cut side of the world
        N = normalize(cross(dFdx(vWorld), dFdy(vWorld)));
        if (dot(N, uCamPos - vWorld) < 0.0) N = -N;
    }
    if (vWall < 0.5 && InsideCraterCutout(vWorld, N.y)) discard;

    vec4 wide = texture(uMacro, vWorld.xz * 0.0021), middle = texture(uMacro, mat2(0.8, 0.6, -0.6, 0.8) * vWorld.xz * 0.0137);
    vec4 fine = texture(uMacro, mat2(0.6, -0.8, 0.8, 0.6) * vWorld.xz * 0.071);

    // Paint, with a frayed border instead of the blocky one of the grid
    vec4 w = texture(uSplat, uv + (fine.xy + middle.xy - 1.0) * 1.5 / uSide);
    float level = N.y + (middle.z - 0.5) * 0.16 + (fine.z - 0.5) * 0.14;
    float steep = 1.0 - smoothstep(0.62, 0.74, level), snowy = w.w * smoothstep(0.44, 0.60, level); // Snow holds on longer
    w = mix(w, vec4(0.0, 0.0, 1.0 - snowy, snowy), steep);

    vec2 flatUv = vWorld.xz, flatDx = dFdx(flatUv), flatDy = dFdy(flatUv);
    Lawn grass = Lawn(vec3(0.0), vec2(0.0), 0.0, 0.9);
    Ground sand = Ground(vec2(0.0), 0.0, 1.0), snow = sand;
    vec3 rockSlope = vec3(0.0);
    float rockHeight = 0.0, rockTone = 1.0;
    if (w.x > 0.004) grass = Grass(flatUv, flatDx, flatDy, distanceToEye);
    if (w.y > 0.004) sand = Sample(flatUv * 0.42, 0.0, middle.w);
    if (w.w > 0.004) snow = Sample(flatUv * 0.21, 2.0, middle.w);
    if (w.z > 0.004) { // From three sides, or it would be stretched on cliffs
        vec3 side = pow(abs(N), vec3(6.0));
        side /= side.x + side.y + side.z;
        vec3 p = vWorld * 0.029;
        vec3 dx = dFdx(p), dy = dFdy(p);
        rockTone = 0.0;
        float sum = 0.0;
        for (int pass = 0; pass < 3; ++pass) { // Crags, slabs, the grain of the stone
            float tone = 0.0, height = 0.0, part = pass == 0 ? 0.40 : pass == 1 ? 0.36 : 0.24;
            vec3 slope = vec3(0.0);
            if (side.x > 0.02) { Ground g = FromTexel(textureGrad(uGround, vec3(p.zy, 1.0), dx.zy, dy.zy)); slope += vec3(0.0, g.slope.y, g.slope.x) * side.x; tone += g.tone * side.x; height += g.height * side.x; }
            if (side.y > 0.02) { Ground g = FromTexel(textureGrad(uGround, vec3(p.xz, 1.0), dx.xz, dy.xz)); slope += vec3(g.slope.x, 0.0, g.slope.y) * side.y; tone += g.tone * side.y; height += g.height * side.y; }
            if (side.z > 0.02) { Ground g = FromTexel(textureGrad(uGround, vec3(p.xy, 1.0), dx.xy, dy.xy)); slope += vec3(g.slope.x, g.slope.y, 0.0) * side.z; tone += g.tone * side.z; height += g.height * side.z; }
            rockSlope += slope * (pass == 0 ? 0.9 : pass == 1 ? 0.8 : 0.55);
            rockTone += tone * part;
            rockHeight += height * part;
            sum += part;
            if (uModes.x < 0.5 || (pass == 1 && (uModes.x < 1.5 || distanceToEye > 70.0))) break;
            p = p * 4.9 + 0.37; dx *= 4.9; dy *= 4.9;
        }
        rockTone /= sum;
        rockHeight /= sum;
    }

    // Where two layers meet the higher one wins: blades poke through sand, rock through snow
    vec4 lift = w * (0.35 + vec4(grass.open, sand.height, rockHeight, snow.height));
    float top = max(max(lift.x, lift.y), max(lift.z, lift.w)) - 0.16;
    w = max(lift - top, 0.0) * step(0.004, w);
    w /= w.x + w.y + w.z + w.w;

    // Over a whole landscape grass also changes from meadow to meadow
    grass.color *= mix(vec3(0.72, 0.80, 0.78), vec3(1.12, 1.05, 1.0), smoothstep(0.36, 0.68, wide.x * 0.55 + middle.x * 0.45));

    vec3 sandColor = mix(vec3(0.52, 0.405, 0.245), vec3(0.655, 0.545, 0.365), clamp(middle.x * 0.7 + wide.y * 0.5 - 0.1, 0.0, 1.0)) * (0.35 + 0.65 * sand.tone);

    float bands = vWorld.y * 0.21 + (middle.y - 0.5) * 0.9 + (wide.x - 0.5) * 3.0; // Layers of stone
    float band = 0.5 + 0.22 * sin(bands * 3.1) + 0.16 * sin(bands * 8.3 + 1.0) + 0.12 * sin(bands * 21.0);
    vec3 rockColor = mix(vec3(0.150, 0.140, 0.129), vec3(0.268, 0.243, 0.210), clamp(band + (wide.w - 0.5) * 0.8, 0.0, 1.0));
    rockColor *= clamp(1.0 + (rockTone - 1.0) * 1.7, 0.25, 1.7);
    rockColor = mix(rockColor, vec3(0.085, 0.112, 0.040), 0.45 * smoothstep(0.55, 0.75, middle.x * 0.6 + fine.y * 0.4) * smoothstep(0.35, 0.75, N.y)); // Moss on ledges

    vec3 snowColor = vec3(0.80, 0.845, 0.90) * (0.72 + 0.28 * snow.tone);

    vec3 albedo = grass.color * w.x + sandColor * w.y + rockColor * w.z + snowColor * w.w;
    float cavity = w.x * grass.open + w.y * smoothstep(0.0, 0.45, sand.height) + w.z * smoothstep(0.0, 0.42, rockHeight) + w.w;

    vec3 slope = vec3(sand.slope.x, 0.0, sand.slope.y) * w.y * 0.75 - vec3(grass.slope.x, 0.0, grass.slope.y) * w.x
               + rockSlope * w.z * 1.15 + vec3(snow.slope.x, 0.0, snow.slope.y) * w.w * 0.45;
    if (uModes.x < 0.5) slope *= 0.5;

    SurfaceData s = NewSurface(albedo, Bump(N, slope));
    s.roughness = dot(w, vec4(grass.rough, 0.82, 0.78, 0.55));
    s.specular = dot(w, vec4(0.35, 0.55, 0.75, 0.8));
    s.ao = 0.45 + 0.55 * cavity;
    // Less and less where the hill turns away from the sun, or its shadow would begin with a hard edge
    s.through = w.x * 0.55 * grass.open * pow(clamp(dot(normalize(vWorld - uCamPos), uSunDir) * 0.5 + 0.5, 0.0, 1.0), 3.0) * smoothstep(0.0, 0.35, dot(N, uSunDir));
    ApplyShoreline(s, vWorld);

    // Single ice crystals that flash as the eye moves past
    if (w.w > 0.35 && uModes.x > 1.5 && distanceToEye < 45.0 && uSunIntensity > 0.0) {
        vec3 cell = floor(vWorld * 46.0);
        vec3 r = fract(sin(vec3(dot(cell, vec3(12.99, 78.23, 37.72)), dot(cell, vec3(39.35, 11.14, 83.16)), dot(cell, vec3(73.16, 52.24, 9.15)))) * 43758.5453);
        vec3 crystal = normalize(N + (r - 0.5) * 1.7);
        float flash = pow(max(dot(crystal, normalize(uSunDir + normalize(uCamPos - vWorld))), 0.0), 620.0) * step(0.55, r.x);
        flash *= (w.w - 0.35) * (1.0 - smoothstep(18.0, 45.0, distanceToEye)) * smoothstep(0.0, 0.2, dot(N, uSunDir));
        if (flash > 0.002) s.emissive += uSunColor * uSunIntensity * flash * 5.0 * SunShadow(vWorld, N);
    }

    s.albedo *= CraterRimShade(vWorld, N.y);
    vec3 color = ShadeSurface(s, vWorld);
    if (uSelected > 0.5) { // Only a line around it: tinting the ground would hide what one paints
        vec2 border = min(vGrid, uSide - 1.0 - vGrid) / max(fwidth(vGrid), vec2(0.00001));
        color = mix(color, vec3(0.10, 0.55, 1.6), 0.85 * (1.0 - smoothstep(1.5, 3.5, min(border.x, border.y))));
    }
    oColor = vec4(ApplyAtmosphere(color, vWorld), 1.0);
    oEntity = uEntity;
}
)GLSL";

struct Vertex { uint16_t x, z, height, skirt; };

struct Chunk {
    uint64_t version = 0;              // Of the uploaded samples, 0 = none
    int low = 0, high = 0;             // Height steps
    float error[kLods]{};              // Largest distance to the full surface, in height steps
    glm::vec3 min{0.0f}, max{0.0f};    // In the world
    int lod = 0;
};

struct IndexRange { GLsizei count = 0; size_t offset = 0; };

void SetTexture(GLenum target, GLint minFilter, GLint wrap, bool sharp) {
    glTexParameteri(target, GL_TEXTURE_MIN_FILTER, minFilter);
    glTexParameteri(target, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(target, GL_TEXTURE_WRAP_S, wrap);
    glTexParameteri(target, GL_TEXTURE_WRAP_T, wrap);
    if (!sharp) return;
    GLfloat most = 1.0f; // Everywhere available, core only since 4.6
    glGetFloatv(0x84FF, &most);
    if (glGetError() == GL_NO_ERROR) glTexParameterf(target, 0x84FE, std::min(most, 4.0f));
}

} // namespace

struct TerrainRenderer::Impl {
    std::vector<uint8_t> macroPixels; // For LawnColor
    Shader depth, color;
    GLuint vao = 0, vertexBuffer = 0, indexBuffer = 0, normals = 0, splat = 0, ground = 0, macro = 0, blades = 0;
    IndexRange lods[kLods];

    // What is on the graphics card
    int resolution = 0;
    float normalScale = 0.0f; // Height step / cell size the normals were made for
    int staleFrames = 0;      // Since the small versions of the textures were last made, 0 = up to date

    // The terrain of this frame
    entt::entity entity = entt::null;
    TerrainSurface surface;       // Only valid until the end of Prepare, except the numbers in it
    Water water;
    std::vector<Chunk> chunks;

    std::vector<Vertex> vertices;
    std::vector<int16_t> normalTexels;
    std::vector<uint8_t> splatTexels;
    std::vector<GLsizei> counts;
    std::vector<const void*> offsets;
    std::vector<GLint> bases;

    void MakeIndices();
    void Allocate(int newResolution);
    void UploadChunk(const TerrainGrid& grid, int cx, int cz, bool samples);
    void Draw(const Shader& shader, const Frustum& frustum, bool count);
};

void TerrainRenderer::Impl::MakeIndices() {
    std::vector<uint16_t> indices;
    const auto top = [](int x, int z) { return static_cast<uint16_t>(z * kSide + x); };
    for (int lod = 0; lod < kLods; ++lod) {
        const int step = 1 << lod;
        const size_t first = indices.size();
        const auto triangle = [&](int a, int b, int c) { for (const int i : {a, b, c}) indices.push_back(static_cast<uint16_t>(i)); };
        for (int z = 0; z < kCells; z += step) {
            for (int x = 0; x < kCells; x += step) { // Split like TerrainSurface and Jolt do
                triangle(top(x, z), top(x, z + step), top(x + step, z + step));
                triangle(top(x, z), top(x + step, z + step), top(x + step, z));
            }
        }
        // Skirts face away from the chunk. Sides: z = 0, z = end, x = 0, x = end
        for (int side = 0; side < 4; ++side) {
            for (int i = 0; i < kCells; i += step) {
                const int a = side < 2 ? top(i, side == 0 ? 0 : kCells) : top(side == 2 ? 0 : kCells, i);
                const int b = side < 2 ? top(i + step, side == 0 ? 0 : kCells) : top(side == 2 ? 0 : kCells, i + step);
                const int hang = kTopVertices + side * kSide, c = hang + i, d = hang + i + step;
                if (side == 0 || side == 3) { triangle(a, b, d); triangle(a, d, c); }
                else { triangle(a, d, b); triangle(a, c, d); }
            }
        }
        lods[lod] = {static_cast<GLsizei>(indices.size() - first), first * sizeof(uint16_t)};
    }
    glBufferData(GL_ELEMENT_ARRAY_BUFFER, static_cast<GLsizeiptr>(indices.size() * sizeof(uint16_t)), indices.data(), GL_STATIC_DRAW);
}

void TerrainRenderer::Impl::Allocate(int newResolution) {
    resolution = newResolution;
    const int side = (resolution - 1) / kCells;
    chunks.assign(static_cast<size_t>(side) * side, Chunk{});
    glBindBuffer(GL_ARRAY_BUFFER, vertexBuffer);
    glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(chunks.size() * kVertices * sizeof(Vertex)), nullptr, GL_DYNAMIC_DRAW);
    glBindTexture(GL_TEXTURE_2D, normals);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RG16_SNORM, resolution, resolution, 0, GL_RG, GL_SHORT, nullptr);
    glBindTexture(GL_TEXTURE_2D, splat);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, resolution, resolution, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
    counts.reserve(chunks.size());
    offsets.reserve(chunks.size());
    bases.reserve(chunks.size());
}

void TerrainRenderer::Impl::UploadChunk(const TerrainGrid& grid, int cx, int cz, bool samples) {
    const int side = grid.Chunks(), last = grid.Resolution() - 1, x0 = cx * kCells, z0 = cz * kCells;
    const size_t index = static_cast<size_t>(cz) * side + cx;
    Chunk& chunk = chunks[index];

    // Normals of the full surface: the light does not change with the level of detail
    normalTexels.resize(static_cast<size_t>(kSide) * kSide * 2);
    size_t at = 0;
    for (int z = z0; z <= z0 + kCells; ++z) {
        for (int x = x0; x <= x0 + kCells; ++x) {
            const int xa = std::max(x - 1, 0), xb = std::min(x + 1, last), za = std::max(z - 1, 0), zb = std::min(z + 1, last);
            const float sx = static_cast<float>(grid.Height(xb, z) - grid.Height(xa, z)) * normalScale / static_cast<float>(xb - xa);
            const float sz = static_cast<float>(grid.Height(x, zb) - grid.Height(x, za)) * normalScale / static_cast<float>(zb - za);
            const float inverse = 32767.0f / std::sqrt(sx * sx + sz * sz + 1.0f);
            normalTexels[at++] = static_cast<int16_t>(-sx * inverse);
            normalTexels[at++] = static_cast<int16_t>(-sz * inverse);
        }
    }
    glBindTexture(GL_TEXTURE_2D, normals);
    glTexSubImage2D(GL_TEXTURE_2D, 0, x0, z0, kSide, kSide, GL_RG, GL_SHORT, normalTexels.data());
    if (!samples) return;

    splatTexels.resize(static_cast<size_t>(kSide) * kSide * 4);
    at = 0;
    for (int z = z0; z <= z0 + kCells; ++z)
        for (int x = x0; x <= x0 + kCells; ++x) for (const uint8_t v : grid.Weights(x, z)) splatTexels[at++] = v;
    glBindTexture(GL_TEXTURE_2D, splat);
    glTexSubImage2D(GL_TEXTURE_2D, 0, x0, z0, kSide, kSide, GL_RGBA, GL_UNSIGNED_BYTE, splatTexels.data());

    const auto height = [&](int x, int z) { return static_cast<int>(grid.Height(x0 + x, z0 + z)); };
    chunk.low = 65535;
    chunk.high = 0;
    for (int z = 0; z <= kCells; ++z) for (int x = 0; x <= kCells; ++x) {
        chunk.low = std::min(chunk.low, height(x, z));
        chunk.high = std::max(chunk.high, height(x, z));
    }
    for (int lod = 1; lod < kLods; ++lod) {
        const int step = 1 << lod;
        float worst = 0.0f;
        for (int z = 0; z <= kCells; ++z) {
            const int cellZ = std::min(z / step, kCells / step - 1) * step;
            const float fz = static_cast<float>(z - cellZ) / static_cast<float>(step);
            for (int x = 0; x <= kCells; ++x) {
                const int cellX = std::min(x / step, kCells / step - 1) * step;
                const float fx = static_cast<float>(x - cellX) / static_cast<float>(step);
                const float a = static_cast<float>(height(cellX, cellZ)), d = static_cast<float>(height(cellX + step, cellZ + step));
                const float coarse = fz >= fx ? a + (static_cast<float>(height(cellX, cellZ + step)) - a) * fz + (d - static_cast<float>(height(cellX, cellZ + step))) * fx
                                              : a + (static_cast<float>(height(cellX + step, cellZ)) - a) * fx + (d - static_cast<float>(height(cellX + step, cellZ))) * fz;
                worst = std::max(worst, std::abs(coarse - static_cast<float>(height(x, z))));
            }
        }
        chunk.error[lod] = std::max(worst, chunk.error[lod - 1]);
    }

    vertices.clear();
    for (int z = 0; z <= kCells; ++z)
        for (int x = 0; x <= kCells; ++x) vertices.push_back({static_cast<uint16_t>(x0 + x), static_cast<uint16_t>(z0 + z), static_cast<uint16_t>(height(x, z)), 0});
    for (int s = 0; s < 4; ++s) {
        const auto on = [&](int i) { return s < 2 ? glm::ivec2(i, s == 0 ? 0 : kCells) : glm::ivec2(s == 2 ? 0 : kCells, i); };
        const bool outer = s == 0 ? cz == 0 : s == 1 ? cz == side - 1 : s == 2 ? cx == 0 : cx == side - 1;
        // Both neighbours stray from the true edge by at most what the coarsest level does
        float stray = 0.0f;
        for (int i = 0; i <= kCells; ++i) {
            const glm::ivec2 p = on(i);
            for (int step = 2; step <= 1 << (kLods - 1); step *= 2) {
                const int from = std::min(i / step, kCells / step - 1) * step;
                const glm::ivec2 a = on(from), b = on(from + step);
                const float line = glm::mix(static_cast<float>(height(a.x, a.y)), static_cast<float>(height(b.x, b.y)), static_cast<float>(i - from) / static_cast<float>(step));
                stray = std::max(stray, std::abs(line - static_cast<float>(height(p.x, p.y))));
            }
        }
        const int hang = static_cast<int>(stray * 2.0f) + 40;
        for (int i = 0; i <= kCells; ++i) {
            const glm::ivec2 p = on(i);
            const int h = height(p.x, p.y);
            // The edge of the world is a wall down to the bottom
            vertices.push_back({static_cast<uint16_t>((x0 + p.x) | (outer ? 0x8000 : 0)), static_cast<uint16_t>(z0 + p.y), static_cast<uint16_t>(h), static_cast<uint16_t>(outer ? std::max(h, 1) : std::min(hang, 65535))});
        }
    }
    glBindBuffer(GL_ARRAY_BUFFER, vertexBuffer);
    glBufferSubData(GL_ARRAY_BUFFER, static_cast<GLintptr>(index * kVertices * sizeof(Vertex)), static_cast<GLsizeiptr>(vertices.size() * sizeof(Vertex)), vertices.data());
    chunk.version = grid.ChunkVersion(cx, cz);
}

void TerrainRenderer::Impl::Draw(const Shader& shader, const Frustum& frustum, bool count) {
    counts.clear();
    offsets.clear();
    bases.clear();
    long long triangles = 0;
    for (size_t i = 0; i < chunks.size(); ++i) {
        const Chunk& chunk = chunks[i];
        if (!frustum.BoxVisible(chunk.min, chunk.max)) continue;
        const IndexRange& range = lods[chunk.lod];
        counts.push_back(range.count);
        offsets.push_back(reinterpret_cast<const void*>(range.offset));
        bases.push_back(static_cast<GLint>(i * kVertices));
        triangles += range.count / 3;
    }
    if (count) {
        FrameStats().visibleObjects += static_cast<int>(counts.size());
        FrameStats().culledObjects += static_cast<int>(chunks.size() - counts.size());
    }
    if (counts.empty()) return;
    shader.Set("uCorner", surface.corner);
    shader.Set("uScale", glm::vec2(surface.cell, surface.heightStep));
    glBindVertexArray(vao);
    glMultiDrawElementsBaseVertex(GL_TRIANGLES, counts.data(), GL_UNSIGNED_SHORT, offsets.data(), static_cast<GLsizei>(counts.size()), bases.data());
    glBindVertexArray(0);
    FrameStats().Draw(triangles);
}

TerrainRenderer::TerrainRenderer() : m_impl(std::make_unique<Impl>()) {}
TerrainRenderer::~TerrainRenderer() = default;

bool TerrainRenderer::Init() {
    Impl& i = *m_impl;
    if (i.vao) return true;
    const std::string vertex = "#version 330 core\n" + shaderlib::Blocks() + kVertexGlsl;
    i.depth.Start(vertex, "#version 330 core\n" + shaderlib::Blocks() + kDepthGlsl, "terrain depth", [](const Shader& s) {
        shaderlib::Attach(s);
        s.Set("uUseOwnMatrix", true);
    });
    i.color.Start(vertex, "#version 330 core\n" + shaderlib::Blocks() + shaderlib::Surface() + kColorGlsl, "terrain", [](const Shader& s) {
        shaderlib::Attach(s);
        s.Set("uUseOwnMatrix", false);
        s.Set("uNormals", 0);
        s.Set("uBlades", 1); // Where SceneRenderer keeps the same picture for grass Parts
        s.Set("uSplat", 2);
        s.Set("uGround", 3);
        s.Set("uMacro", 4);
    });

    glGenVertexArrays(1, &i.vao);
    glGenBuffers(1, &i.vertexBuffer);
    glGenBuffers(1, &i.indexBuffer);
    glBindVertexArray(i.vao);
    glBindBuffer(GL_ARRAY_BUFFER, i.vertexBuffer);
    glEnableVertexAttribArray(0);
    glVertexAttribIPointer(0, 4, GL_UNSIGNED_SHORT, sizeof(Vertex), nullptr);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, i.indexBuffer);
    i.MakeIndices();
    glBindVertexArray(0);

    for (GLuint* t : {&i.normals, &i.splat, &i.ground, &i.macro}) glGenTextures(1, t);
    while (glGetError() != GL_NO_ERROR) {} // SetTexture tells from the error if a filter is available
    const TerrainTextures textures = MakeTerrainTextures();
    glActiveTexture(GL_TEXTURE0);
    i.blades = BuildGrassBlades();
    glBindTexture(GL_TEXTURE_2D, i.normals);
    SetTexture(GL_TEXTURE_2D, GL_LINEAR_MIPMAP_LINEAR, GL_CLAMP_TO_EDGE, false);
    glBindTexture(GL_TEXTURE_2D, i.splat);
    SetTexture(GL_TEXTURE_2D, GL_LINEAR_MIPMAP_LINEAR, GL_CLAMP_TO_EDGE, false);
    i.macroPixels = textures.macro;
    glBindTexture(GL_TEXTURE_2D, i.macro);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, TerrainTextures::kMacroSize, TerrainTextures::kMacroSize, 0, GL_RGBA, GL_UNSIGNED_BYTE, textures.macro.data());
    SetTexture(GL_TEXTURE_2D, GL_LINEAR_MIPMAP_LINEAR, GL_REPEAT, false);
    glGenerateMipmap(GL_TEXTURE_2D);
    glBindTexture(GL_TEXTURE_2D, 0);
    glBindTexture(GL_TEXTURE_2D_ARRAY, i.ground);
    glTexImage3D(GL_TEXTURE_2D_ARRAY, 0, GL_RGBA8, TerrainTextures::kDetailSize, TerrainTextures::kDetailSize, TerrainTextures::kDetailLayers, 0, GL_RGBA, GL_UNSIGNED_BYTE, textures.detail.data());
    SetTexture(GL_TEXTURE_2D_ARRAY, GL_LINEAR_MIPMAP_LINEAR, GL_REPEAT, true);
    glGenerateMipmap(GL_TEXTURE_2D_ARRAY);
    glBindTexture(GL_TEXTURE_2D_ARRAY, 0);
    return true;
}

void TerrainRenderer::Shutdown() {
    Impl& i = *m_impl;
    if (i.vao) {
        glDeleteVertexArrays(1, &i.vao);
        for (GLuint* b : {&i.vertexBuffer, &i.indexBuffer}) glDeleteBuffers(1, b);
        for (GLuint* t : {&i.normals, &i.splat, &i.ground, &i.macro, &i.blades}) glDeleteTextures(1, t);
    }
    m_impl = std::make_unique<Impl>();
}

void TerrainRenderer::Prepare(World& world, const glm::vec3& cameraPos, int quality) {
    Impl& i = *m_impl;
    i.entity = i.vao ? FindTerrain(world) : entt::null;
    i.water = {};
    if (i.entity == entt::null) return;
    const auto& terrain = world.Registry().get<TerrainComponent>(i.entity);
    const TerrainSurface s(terrain, glm::vec3(world.GetWorldMatrix(i.entity)[3]));
    if (!s) { i.entity = entt::null; return; }
    i.surface = s;
    const TerrainGrid& grid = *s.grid;
    i.water = {terrain.waterEnabled, terrain.waterLevel,
               {s.corner.x, terrain.waterLevel, s.corner.z}, {s.corner.x + s.size, terrain.waterLevel, s.corner.z + s.size}};

    // Upload what changed
    glActiveTexture(GL_TEXTURE0);
    const bool allNew = i.resolution != grid.Resolution();
    if (allNew) i.Allocate(grid.Resolution());
    const bool newScale = i.normalScale != s.heightStep / s.cell;
    i.normalScale = s.heightStep / s.cell;
    const int side = grid.Chunks();
    bool any = false;
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    for (int cz = 0; cz < side; ++cz) {
        for (int cx = 0; cx < side; ++cx) {
            const bool samples = i.chunks[static_cast<size_t>(cz) * side + cx].version != grid.ChunkVersion(cx, cz);
            if (!samples && !newScale) continue;
            i.UploadChunk(grid, cx, cz, samples);
            any = true;
        }
    }
    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    if (any) glBindBuffer(GL_ARRAY_BUFFER, 0);
    // Only seen far away, so during a brush stroke now and then is enough
    if (any || i.staleFrames) ++i.staleFrames;
    if (i.staleFrames && (!any || i.staleFrames > 8 || allNew)) {
        for (const GLuint t : {i.normals, i.splat}) { glBindTexture(GL_TEXTURE_2D, t); glGenerateMipmap(GL_TEXTURE_2D); }
        i.staleFrames = 0;
    }
    glBindTexture(GL_TEXTURE_2D, 0);

    // The coarsest level whose error stays around a pixel
    static constexpr float kAllowed[] = {0.0060f, 0.0034f, 0.0020f, 0.0012f}; // Height error / distance
    const float allowed = kAllowed[std::clamp(quality, 0, 3)];
    for (int cz = 0; cz < side; ++cz) {
        for (int cx = 0; cx < side; ++cx) {
            Chunk& c = i.chunks[static_cast<size_t>(cz) * side + cx];
            const float width = static_cast<float>(kCells) * s.cell;
            const bool outer = cx == 0 || cz == 0 || cx == side - 1 || cz == side - 1;
            c.min = s.corner + glm::vec3(static_cast<float>(cx) * width, static_cast<float>(outer ? 0 : c.low) * s.heightStep, static_cast<float>(cz) * width);
            c.max = s.corner + glm::vec3(static_cast<float>(cx + 1) * width, static_cast<float>(c.high) * s.heightStep, static_cast<float>(cz + 1) * width);
            const float distance = glm::length(glm::max(glm::max(c.min - cameraPos, cameraPos - c.max), glm::vec3(0.0f)));
            c.lod = 0;
            while (c.lod + 1 < kLods && c.error[c.lod + 1] * s.heightStep <= distance * allowed) ++c.lod;
        }
    }
    i.surface.grid = nullptr; // The world may change it any time
}

// The same numbers as in kColorGlsl, for one spot
glm::vec3 TerrainRenderer::LawnColor(float x, float z) const {
    const auto red = [&](glm::vec2 uv) { // The macro texture repeats
        constexpr int kSize = TerrainTextures::kMacroSize;
        const glm::vec2 p = uv * static_cast<float>(kSize) - 0.5f, f = glm::fract(p);
        const int px = static_cast<int>(std::floor(p.x)), pz = static_cast<int>(std::floor(p.y));
        const auto at = [&](int a, int b) { return static_cast<float>(m_impl->macroPixels[static_cast<size_t>((b & (kSize - 1)) * kSize + (a & (kSize - 1))) * 4]) / 255.0f; };
        return glm::mix(glm::mix(at(px, pz), at(px + 1, pz), f.x), glm::mix(at(px, pz + 1), at(px + 1, pz + 1), f.x), f.y);
    };
    if (m_impl->macroPixels.empty()) return glm::vec3(0.097f, 0.158f, 0.038f);
    const glm::vec2 p(x, z);
    const float meadow = red(p * 0.0021f) * 0.55f + red(glm::mat2(0.8f, 0.6f, -0.6f, 0.8f) * p * 0.0137f) * 0.45f;
    return glm::vec3(0.097f, 0.158f, 0.038f) * glm::mix(glm::vec3(0.72f, 0.80f, 0.78f), glm::vec3(1.12f, 1.05f, 1.0f), glm::smoothstep(0.36f, 0.68f, meadow));
}

bool TerrainRenderer::HasTerrain() const { return m_impl->entity != entt::null; }
TerrainRenderer::Water TerrainRenderer::GetWater() const { return m_impl->water; }

void TerrainRenderer::DrawDepth(const glm::mat4& viewProj, const Frustum& frustum) {
    Impl& i = *m_impl;
    if (i.entity == entt::null) return;
    i.depth.Use();
    i.depth.Set("uOwnMatrix", viewProj);
    i.Draw(i.depth, frustum, false);
}

void TerrainRenderer::DrawColor(const Frustum& frustum, bool selected) {
    Impl& i = *m_impl;
    if (i.entity == entt::null) return;
    i.color.Use();
    i.color.Set("uEntity", static_cast<unsigned>(i.entity) + 1u);
    i.color.Set("uSide", static_cast<float>(i.resolution));
    i.color.Set("uSelected", selected ? 1.0f : 0.0f);
    const GLuint textures[] = {i.normals, i.blades, i.splat, i.ground, i.macro};
    for (int t = 4; t >= 0; --t) {
        glActiveTexture(static_cast<GLenum>(GL_TEXTURE0 + t));
        glBindTexture(t == 3 ? GL_TEXTURE_2D_ARRAY : GL_TEXTURE_2D, textures[t]);
    }
    i.Draw(i.color, frustum, true);
}

} // namespace velvet

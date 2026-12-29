// GLSL of SceneRenderer. Blocks() and Surface() of ShaderLib go in front of it.

// One Instance per object, see SceneRenderer.hpp. SKINNED adds bones.
const char* const kInstanceInputs = R"GLSL(
layout (location = 0) in vec3 aPos;
layout (location = 1) in vec3 aNormal;
layout (location = 2) in vec2 aUV;
layout (location = 5) in vec4 iRow0;
layout (location = 6) in vec4 iRow1;
layout (location = 7) in vec4 iRow2;
#ifdef SKINNED
layout (location = 3) in vec4 aJoints;
layout (location = 4) in vec4 aWeights;
layout (std140) uniform BonesBlock { mat4 uBones[128]; };
mat4 Skin() {
    ivec4 j = clamp(ivec4(aJoints + 0.5), 0, 127);
    return aWeights.x * uBones[j.x] + aWeights.y * uBones[j.y] + aWeights.z * uBones[j.z] + aWeights.w * uBones[j.w];
}
#endif
vec3 WorldPosition(vec3 p) {
    vec4 v = vec4(p, 1.0);
    return vec3(dot(iRow0, v), dot(iRow1, v), dot(iRow2, v));
}
)GLSL";

const char* const kSurfaceVert = R"GLSL(
layout (location = 8)  in vec4 iColor;
layout (location = 9)  in vec4 iPbr;
layout (location = 10) in vec4 iExtra;
layout (location = 11) in vec4 iEmissive;
layout (location = 12) in vec4 iPattern;
layout (location = 13) in uvec2 iIds;

invariant gl_Position;
out vec3 vWorldPos;
out vec3 vNormal;
out vec2 vUV;
out vec3 vPatternPos;
out vec3 vBox;           // Position in the Part, in meters
flat out vec3 vSize;
flat out vec3 vAxisX;
flat out vec3 vAxisY;
flat out vec3 vAxisZ;
flat out vec4 vColor;
flat out vec4 vPbr;
flat out vec4 vExtra;
flat out vec4 vEmissive;
flat out vec4 vPattern;
flat out uvec2 vIds;

void main() {
    vec3 p = aPos, n = aNormal;
#ifdef SEE_THROUGH
    if (int(iPattern.y + 0.5) == 21 && iPattern.w > 7.5) p *= 1.08; // Room for SoapBubble() to draw a perfectly round one
#endif
#ifdef SKINNED
    mat4 skin = Skin();
    p = (skin * vec4(p, 1.0)).xyz;
    n = mat3(skin) * n;
#endif
    vec3 x = vec3(iRow0.x, iRow1.x, iRow2.x), y = vec3(iRow0.y, iRow1.y, iRow2.y), z = vec3(iRow0.z, iRow1.z, iRow2.z);
    vec3 size = max(vec3(length(x), length(y), length(z)), vec3(0.00001));
    vAxisX = x / size.x; vAxisY = y / size.y; vAxisZ = z / size.z;
    n /= size;
    vNormal = vAxisX * n.x + vAxisY * n.y + vAxisZ * n.z;
    vWorldPos = WorldPosition(p);
    vUV = aUV;
    vBox = p * size;
    vSize = size;
    vPatternPos = fract(iPattern.w * 0.5) > 0.25 ? vWorldPos : vBox;
    vColor = iColor; vPbr = iPbr; vExtra = iExtra; vEmissive = iEmissive; vPattern = iPattern; vIds = iIds;
    gl_Position = uViewProj * vec4(vWorldPos, 1.0);
}
)GLSL";

const char* const kDepthVert = R"GLSL(
invariant gl_Position;
uniform mat4 uTarget;
out vec3 vDepthWorld;
out float vDepthNY;
void main() {
    vec3 p = aPos, n = aNormal;
#ifdef SKINNED
    mat4 skin = Skin();
    p = (skin * vec4(p, 1.0)).xyz;
    n = mat3(skin) * n;
#endif
    vec3 x = vec3(iRow0.x, iRow1.x, iRow2.x), y = vec3(iRow0.y, iRow1.y, iRow2.y), z = vec3(iRow0.z, iRow1.z, iRow2.z);
    vec3 size = max(vec3(length(x), length(y), length(z)), vec3(0.00001));
    n /= size;
    vec3 wn = (x / size.x) * n.x + (y / size.y) * n.y + (z / size.z) * n.z;
    vDepthWorld = WorldPosition(p);
    vDepthNY = normalize(wn).y;
    gl_Position = uTarget * vec4(vDepthWorld, 1.0);
}
)GLSL";

const char* const kEmptyFrag = R"GLSL(
in vec3 vDepthWorld;
in float vDepthNY;
void main() {
    if (InsideCraterCutout(vDepthWorld, vDepthNY)) discard;
}
)GLSL";

// Which kind is drawn: OPAQUE, SEE_THROUGH (glass and bubbles) or WATER
const char* const kSurfaceFrag = R"GLSL(
layout (location = 0) out vec4 FragColor;
layout (location = 1) out uint FragEntityID;
in vec3 vWorldPos;
in vec3 vNormal;
in vec2 vUV;
in vec3 vPatternPos;
in vec3 vBox;
flat in vec3 vSize;
flat in vec3 vAxisX;
flat in vec3 vAxisY;
flat in vec3 vAxisZ;
flat in vec4 vColor;    // Linear color, opacity
flat in vec4 vPbr;      // Roughness, metallic, clearcoat, clearcoat roughness
flat in vec4 vExtra;    // IOR, iridescence, specular strength, normal strength
flat in vec4 vEmissive; // Linear light, macro variation
flat in vec4 vPattern;  // UV scale (negative: world UV), pattern, receives caustics, 1 if in world space + 2 for boxes + 4 for cylinders
flat in uvec2 vIds;     // Entity + 1, selected
uniform sampler2D uAlbedoMap;
uniform sampler2D uSceneColor;
uniform sampler2D uSceneDepth;
uniform sampler2D uGrassBlades;
uniform int uHasLast;

vec3 gW;            // Triplanar weights
vec3 gDx, gDy;      // Derivatives of the pattern position, taken before any branch

vec4 Noise(vec3 p, vec3 scale) {
    p *= scale;
    vec3 dx = gDx * scale, dy = gDy * scale;
    vec4 c = vec4(0.0);
    if (gW.x > 0.01) c += gW.x * textureGrad(uDetail, p.zy, dx.zy, dy.zy);
    if (gW.y > 0.01) c += gW.y * textureGrad(uDetail, p.xz, dx.xz, dy.xz);
    if (gW.z > 0.01) c += gW.z * textureGrad(uDetail, p.xy, dx.xy, dy.xy);
    return c;
}
// Tilts the normal by a slope lying on the surface
vec3 Bump(vec3 n, vec3 slope) { return normalize(n + slope - n * dot(slope, n)); }

)GLSL" R"GLSL(

// The baked look of the material, see MaterialTextures.hpp
uniform sampler2D uRelief, uFine;
uniform vec2 uPerMeter;
uniform float uReliefDepth;

vec2 Side(int axis, vec3 v) { return axis == 0 ? v.zy : axis == 1 ? v.xz : v.xy; }
vec3 OnSide(int axis, vec2 v) { return axis == 0 ? vec3(0.0, v.y, v.x) : axis == 1 ? vec3(v.x, 0.0, v.y) : vec3(v, 0.0); }

// Looks into the surface: moves `p` to where the eye meets the relief, and finds out whether
// something higher keeps the sun off that spot. V and L point to the camera and to the sun.
void LookInto(inout vec3 p, vec3 n, vec3 V, vec3 L) {
    int axis = gW.x > 0.97 ? 0 : gW.y > 0.97 ? 1 : gW.z > 0.97 ? 2 : -1;
    float away = EyeDepth(gl_FragCoord.z);
    if (axis < 0 || uReliefDepth < 0.004 || away > 18.0) return;
    vec2 uv = Side(axis, p) * uPerMeter, size = vec2(textureSize(uRelief, 0));
    vec2 dx = Side(axis, gDx) * uPerMeter * size, dy = Side(axis, gDy) * uPerMeter * size;
    float lod = max(0.5 * log2(max(min(dot(dx, dx), dot(dy, dy)), 0.0001)), 0.0);
    float depth = uReliefDepth * (1.0 - smoothstep(10.0, 18.0, away)) * min(vExtra.w, 1.5);
    float facing = max(abs(V[axis]), 0.26);
    vec2 reach = -Side(axis, V) / facing * depth * uPerMeter;
    float count = floor(mix(20.0, 7.0, facing)), noise = ScreenNoise(), was = 1.0, wasGap = 0.0, level = 1.0;
    for (float i = 0.0; i < count; ++i) {
        level = 1.0 - (i + noise) / count;
        float gap = textureLod(uRelief, uv + reach * (1.0 - level), lod).a - level;
        if (gap >= 0.0) { level = mix(level, was, clamp(gap / max(gap - wasGap, 0.0001), 0.0, 1.0)); break; }
        was = level;
        wasGap = gap;
    }
    uv += reach * (1.0 - level);
    p += OnSide(axis, reach * (1.0 - level) / uPerMeter);

    float up = L[axis] * sign(n[axis]);
    if (up <= 0.02) return;
    vec2 toSun = Side(axis, L) / max(up, 0.15) * depth * uPerMeter;
    float blocked = 0.0;
    for (int i = 1; i <= 5; ++i) {
        float t = (float(i) - 0.6 * noise) / 5.0 * (1.0 - level);
        blocked = max(blocked, (textureLod(uRelief, uv + toSun * t, lod).a - level - t) * (1.2 - 0.12 * float(i)));
    }
    gReliefShade = 1.0 - clamp(blocked * 9.0, 0.0, 1.0);
}

// Everything here is in pattern space: the world for ground, the Part itself for the rest.
void PatternDetail(inout SurfaceData s, vec3 p, int pattern, float macro, float bump, vec3 V, vec3 L) {
    if (pattern == 23) return; // See Gel
    if (pattern == 2) s.albedo = GrassTinted(s.albedo);
    vec3 n = s.normal;
    float near = 1.0 - smoothstep(18.0, 60.0, EyeDepth(gl_FragCoord.z));
    if (pattern == 1) { // Grass
        vec4 wide = Noise(p, vec3(0.013)), mid = Noise(p, vec3(0.11)), tuft = Noise(p, vec3(0.62));
        float real = 1.0 - smoothstep(20.0, 75.0, EyeDepth(gl_FragCoord.z));
        float tone = (wide.r - 0.5) * 0.7 + (mid.g - 0.5) * 0.6 + (tuft.b - 0.5) * 0.45, open = 0.75;
        vec3 slope = (tuft.rgb - 0.5) * 0.45;
        float blade = 0.45;
        if (gW.y > 0.3) { // Single blades. Two turned layers hide that the picture repeats.
            const mat2 turn = mat2(0.82, 0.57, -0.57, 0.82);
            vec4 a = textureGrad(uGrassBlades, p.xz * 0.62, gDx.xz * 0.62, gDy.xz * 0.62);
            vec4 b = textureGrad(uGrassBlades, turn * p.xz * 0.47 + 0.3, turn * gDx.xz * 0.47, turn * gDy.xz * 0.47);
            float pick = smoothstep(-0.12, 0.12, b.r - a.r + (mid.a - 0.5) * 0.5 + (tuft.r - 0.5) * 0.6);
            vec4 g = mix(a, b, pick);
            vec2 lean = mix(a.zw - 0.5, (b.zw - 0.5) * turn, pick) * 2.0;
            open = mix(0.75, smoothstep(0.05, 0.85, g.r), real);
            blade = mix(0.45, g.g, 0.35 + 0.65 * real);
            slope = slope * 0.6 + vec3(lean.x, 0.0, lean.y) * 0.75;
        }
        s.albedo = GrassColor(s.albedo, macro, tone, open, blade, wide, mid.r);
        if (fract(vPattern.w * 0.25) > 0.4 || vPattern.w > 7.5) s.albedo *= LawnShade(vWorldPos, vNormal.y); // Blades grow on boxes and balls
        s.ao *= mix(1.0, 0.45 + 0.55 * open, macro);
        s.normal = Bump(n, slope * bump * near);
        s.roughness = clamp(s.roughness + (tuft.g - 0.5) * 0.10, 0.75, 1.0);
        s.specular *= 0.35;
        // Thin blades let the sun through when it stands behind them
        s.through = 0.55 * open * pow(clamp(dot(-V, L) * 0.5 + 0.5, 0.0, 1.0), 3.0) * GrassGlow(dot(n, L));
        return;
    }
    if (pattern == 8) { // Brushed metal: long scratches in one direction
        vec4 lines = Noise(p, vec3(0.12, 5.5, 5.5)), lines2 = Noise(p, vec3(0.05, 11.0, 11.0));
        float line = lines.a * 0.5 + lines2.g * 0.5 - 0.5;
        s.albedo *= 1.0 + macro * line * 0.35 * near;
        s.normal = Bump(n, vec3(0.0, line, (lines.b - 0.5)) * 0.16 * bump * near);
        s.roughness = clamp(s.roughness * (1.0 + line * 0.9 * near), 0.05, 1.0);
        return;
    }
    if (pattern == 9) { // Ice: cloudy inside, with cracks
        vec4 wide = Noise(p, vec3(0.09)), mid = Noise(p, vec3(0.5));
        float cracks = smoothstep(0.035, 0.0, abs(wide.r - 0.5)) + 0.6 * smoothstep(0.03, 0.0, abs(mid.g - 0.5)) * wide.b;
        s.albedo = mix(s.albedo, vec3(0.92, 0.98, 1.0), clamp(macro * (cracks * 0.7 + smoothstep(0.5, 0.8, wide.g) * 0.5), 0.0, 1.0));
        s.normal = Bump(n, (mid.rgb - 0.5) * 0.12 * bump * near);
        return;
    }

    if (uModes.x > 2.5 && pattern != 2) LookInto(p, n, V, L);
    vec4 relief = vec4(0.0), fine = vec4(0.0);
    vec3 slope = vec3(0.0);
    for (int axis = 0; axis < 3; ++axis) {
        if (gW[axis] < 0.02) continue;
        vec2 uv = Side(axis, p) * uPerMeter, dx = Side(axis, gDx) * uPerMeter, dy = Side(axis, gDy) * uPerMeter;
        relief += gW[axis] * textureGrad(uRelief, uv, dx, dy);
        if (uModes.x < 0.5) continue;
        vec4 f = textureGrad(uFine, uv, dx, dy);
        vec2 tilt = f.xy * 2.0 - 1.0;
        slope += gW[axis] * OnSide(axis, tilt / sqrt(max(1.0 - dot(tilt, tilt), 0.05)));
        fine += gW[axis] * f;
    }
    relief /= dot(max(gW - 0.02, 0.0) / max(gW - 0.02, vec3(0.00001)) * gW, vec3(1.0));
    float k = min(macro * 1.5, 1.2);
    vec3 base = s.albedo;
    s.albedo *= mix(1.0, relief.r * 2.0, k);
    s.albedo *= mix(vec3(1.0), mix(vec3(0.88, 0.98, 1.12), vec3(1.12, 1.01, 0.84), relief.b), k * 0.8);
    if (k > 0.0 && uModes.x > 0.5) { // Large, soft changes hide that the texture repeats
        vec4 wide = Noise(p, vec3(0.031)), mid = Noise(p, vec3(0.137));
        s.albedo *= 1.0 + k * ((wide.r - 0.5) * 0.45 + (mid.g - 0.5) * 0.30);
    }
    float second = relief.g * min(k, 1.0), gray = Luma(base);
    if (pattern == 11) s.albedo = mix(mix(vec3(Luma(s.albedo)), s.albedo, 1.0 - 0.25 * k), (vec3(gray) * 0.9 + vec3(0.13, 0.12, 0.105)) * relief.r * 2.0, second * 0.9);         // Mortar
    else if (pattern == 14) s.albedo = mix(s.albedo, base * vec3(0.72, 0.70, 0.42) * relief.r * 1.7, second);                       // Moss and stains
    else if (pattern == 5) s.albedo = mix(s.albedo, base * vec3(1.35, 0.90, 0.58) * relief.r * 2.0, second);
    else if (pattern == 6 || pattern == 15) s.albedo = mix(s.albedo, s.albedo * vec3(0.72, 0.56, 0.42), second);                      // Late wood, knots
    else if (pattern == 16) s.albedo = mix(s.albedo, vec3(0.115, 0.088, 0.058) * relief.r * 3.0, second);                            // Earth between the stones
    else if (pattern == 4) s.albedo = mix(s.albedo, (vec3(gray) * 1.3 + 0.05) * relief.r * 1.7, second);                              // Pebbles
    else if (pattern == 2) s.albedo = mix(s.albedo, base * vec3(2.3, 1.4, 0.5) * relief.r * 2.0, second);                             // Dry leaves
    else if (pattern == 10) s.albedo = mix(s.albedo, s.albedo * vec3(0.62, 0.64, 0.70), second);
    else if (pattern == 17) { s.albedo = mix(s.albedo, s.albedo * 0.45, second); s.metallic *= 1.0 - 0.4 * second; }
    else if (pattern == 18) { // Rust
        s.albedo = mix(s.albedo, mix(vec3(0.17, 0.055, 0.022), vec3(0.42, 0.165, 0.05), relief.b) * relief.r * 2.0, relief.g);
        s.metallic *= 1.0 - relief.g;
        s.roughness = mix(s.roughness, 0.82, relief.g);
    }
    if (uModes.x < 0.5) return;
    s.normal = Bump(n, slope * bump);
    s.roughness = clamp(s.roughness * mix(1.0, fine.b * 2.0, 0.8), 0.02, 1.0);
    s.ao *= mix(1.0, fine.a, max(min(k, 1.0), 0.4));
    if (pattern == 2) { // Leaves shine through
        s.through = 0.5 * fine.a * pow(clamp(dot(-V, L) * 0.5 + 0.5, 0.0, 1.0), 3.0);
        s.specular *= 0.9;
    } else if (pattern == 12) { // Snow: single crystals catch the sun, and light goes deep
        float crystal = smoothstep(0.86, 0.94, Noise(p + uCamPos * 0.02, vec3(5.0)).a);
        s.emissive += crystal * near * uSunColor * uSunIntensity * 0.35 * max(dot(s.normal, L), 0.0);
    } else if (pattern == 7) { // Fibers standing up catch light at the edges
        s.specular *= 0.4;
        s.emissive += s.albedo * 0.10 * Pow5(1.0 - clamp(dot(V, n), 0.0, 1.0)) * (uSkyAmbientColor + uSunColor * uSunIntensity * 0.3);
    }
}

// Real things never end in a perfectly sharp edge. Turns the normal over the last centimeters.
vec3 RoundEdges(vec3 n, inout SurfaceData s) {
    int shape = int(vPattern.w * 0.5 + 0.01) & 3;
    if (shape == 0 || uLook.z <= 0.0 || uModes.x < 0.5) return vec3(0.0);
    float r = uLook.z * min(0.06, 0.16 * min(vSize.x, min(vSize.y, vSize.z)));
    float show = smoothstep(0.5, 1.6, r / (EyeDepth(gl_FragCoord.z) / (uProjection[1][1] * uResolution.y * 0.5)));
    if (show <= 0.0) return vec3(0.0);
    vec3 tilt = vec3(0.0), a = abs(n);
    if (shape == 1) {
        vec3 t = clamp(1.0 - (vSize * 0.5 - abs(vBox)) / r, 0.0, 1.0) * step(a, vec3(0.5));
        tilt = t * t * sign(vBox);
    } else { // Cylinder: around the rim
        vec2 out_ = vBox.xz / (vSize.xz * 0.5);
        float rim = a.y > 0.7 ? (1.0 - length(out_)) * 0.5 * min(vSize.x, vSize.z) : vSize.y * 0.5 - abs(vBox.y), t = clamp(1.0 - rim / r, 0.0, 1.0);
        tilt = t * t * (a.y > 0.7 ? vec3(normalize(out_ + 0.00001), 0.0).xzy : vec3(0.0, sign(vBox.y), 0.0));
    }
    tilt *= show;
    s.albedo *= 1.0 + 0.10 * dot(tilt, tilt) * (1.0 - s.metallic) * vEmissive.a; // Worn there
    return tilt;
}

)GLSL" R"GLSL(
// Follows a mirrored ray through a picture of the scene and its depth, taken with `camera`.
// Finds what stands nearby; the sky cube fills in the rest.
vec4 FindNearby(vec3 pos, vec3 N, vec3 R, mat4 camera) {
    if (uModes.x < 1.5) return vec4(0.0);
    int steps = uModes.x > 2.5 ? 20 : 11;
    const float reach = 45.0;
    float jitter = ScreenNoise(), last = 0.0;
    vec3 from = pos + N * (0.01 + 0.0015 * EyeDepth(gl_FragCoord.z));
    for (int i = 0; i < steps; ++i) {
        float x = (float(i) + 0.4 + 0.6 * jitter) / float(steps), t = reach * x * x;
        vec4 c = camera * vec4(from + R * t, 1.0);
        vec2 uv = c.xy / c.w * 0.5 + 0.5;
        if (c.w <= uNear || any(lessThan(uv, vec2(0.0))) || any(greaterThan(uv, vec2(1.0)))) break;
        float z = textureLod(uSceneDepth, uv, 0.0).r, gap = c.w - EyeDepth(z);
        if (gap > 0.0 && z < 0.999999 && gap < max(0.5, (t - last) * 4.0)) {
            float a = last, b = t;
            for (int k = 0; k < 5; ++k) {
                float m = 0.5 * (a + b);
                c = camera * vec4(from + R * m, 1.0);
                uv = c.xy / c.w * 0.5 + 0.5;
                if (c.w > EyeDepth(textureLod(uSceneDepth, uv, 0.0).r)) b = m; else a = m;
            }
            c = camera * vec4(from + R * b, 1.0);
            uv = c.xy / c.w * 0.5 + 0.5;
            // Slipped past the edge of something in front instead of hitting it
            if (c.w - EyeDepth(textureLod(uSceneDepth, uv, 0.0).r) > 0.12 + 0.03 * c.w) { last = t; continue; }
            vec2 edge = smoothstep(vec2(0.0), vec2(0.12), uv) * smoothstep(vec2(0.0), vec2(0.12), 1.0 - uv);
            return vec4(min(textureLod(uSceneColor, uv, 0.0).rgb, vec3(20.0)), edge.x * edge.y * (1.0 - smoothstep(0.7, 1.0, b / reach)));
        }
        last = t;
    }
    return vec4(0.0);
}

// Wet, thick candy glass: light gathers at the bottom, the middle is deepest, and a bright window
// with a clear lower edge lies on the upper half. `N` without small bumps.
vec4 Gel(vec3 albedo, vec3 N, vec3 V, inout vec3 body) {
    vec3 tall = vec3(vAxisX.y, vAxisY.y, vAxisZ.y);
    float h = clamp(dot(tall, vBox) / max(dot(abs(tall), vSize), 0.0001) + 0.5, 0.0, 1.0);
    vec3 light = uSkyAmbientColor * (0.35 + 0.65 * uBounceIntensity) * 0.6 + uSunColor * uSunIntensity * clamp(uSunDir.y * 1.4, 0.0, 1.0) * 0.55;
    body *= mix(1.12, 0.74, smoothstep(1.0, 0.58, h)) * mix(1.0, 1.25, smoothstep(0.45, 0.0, h));
    body += sqrt(albedo) * albedo * light * 1.5 * pow(1.0 - h, 2.4);

    vec3 side = normalize(cross(vec3(0.0, 1.0, 0.0), V) + vec3(0.00001, 0.0, 0.0)), up = cross(V, side);
    int shape = int(vPattern.w * 0.5 + 0.01) & 3;
    float window = 0.0, blur = max(fwidth(h) * 1.5, 0.012);
    if (shape == 0 && vColor.a < 0.99) { // A glass globe: a small bright oval, a milky rim that is wide below, clear in between
        vec2 at = vec2((dot(N, side) + 0.20) / 0.36, (dot(N, up) - 0.70) / 0.15);
        float r = length(at), soft = max(fwidth(r) * 1.5, 0.12), rim = 1.0 - clamp(dot(N, V), 0.0, 1.0), low = 0.5 + 0.5 * dot(normalize(vec2(dot(N, side), dot(N, up)) + 0.0001), vec2(0.6, -0.8));
        window = (1.0 - smoothstep(1.0 - soft, 1.0 + soft, r)) * mix(0.35, 0.80, smoothstep(-1.0, 1.0, at.y));
        window = max(window, smoothstep(mix(0.56, 0.32, low * low), 0.96, rim) * mix(0.52, 0.80, low));
    } else if (shape == 0) { // Round: an oval that follows the eye
        vec2 at = vec2(dot(N, side) / 0.74, (dot(N, up) - 0.52) / 0.40);
        float r = length(at), soft = max(fwidth(r) * 1.5, 0.03);
        window = (1.0 - smoothstep(1.0 - soft, 1.0 + soft, r)) * mix(0.16, 0.86, smoothstep(-1.0, 1.0, at.y));
    } else if (abs(N.y) < 0.5) {
        float along, wide;
        if (shape == 1) { // Block: the upper half of each side, with a gentle curve below
            vec3 n = abs(vec3(dot(N, vAxisX), dot(N, vAxisY), dot(N, vAxisZ)));
            vec3 across = step(vec3(0.5), n) + step(vec3(0.5), abs(tall));
            vec3 left_ = vec3(1.0) - min(across, 1.0);
            along = dot(left_, vBox); wide = max(dot(left_, vSize), 0.001);
            float x = along / wide * 2.0, inset = min(0.05 * wide, 0.05);
            window = smoothstep(0.50 - blur, 0.50 + blur, h + 0.05 * x * x) * smoothstep(wide * 0.5 - inset * 0.6, wide * 0.5 - inset, abs(along)) * (1.0 - smoothstep(0.95 - blur, 0.95 + blur, h));
            window *= mix(0.14, 0.46, smoothstep(0.5, 1.0, h));
            // Something tall is a tower: two slanted reflections run over it from the top to the bottom
            float tower = smoothstep(1.8, 2.6, dot(abs(tall), vSize) / wide), slant = along / wide + (h - 0.5) * 0.55, thin = max(fwidth(slant) * 1.5, 0.01);
            float bands = smoothstep(-0.34 - thin, -0.34 + thin, slant) * (1.0 - smoothstep(-0.02 - thin, -0.02 + thin, slant)) + 0.6 * smoothstep(0.07 - thin, 0.07 + thin, slant) * (1.0 - smoothstep(0.15 - thin, 0.15 + thin, slant));
            window = mix(window, bands * mix(0.10, 0.42, h) + 0.16 * h * h, tower);
        } else { // Tube: a long streak
            float x = dot(N, side);
            window = smoothstep(-0.78, -0.72, x) * (1.0 - smoothstep(-0.42, -0.34, x)) * 0.55 * smoothstep(0.02, 0.06, h) * (1.0 - smoothstep(0.94, 0.98, h));
        }
    }
    return vec4(mix(vec3(Luma(light)), light, 0.20) * vec3(0.88, 0.98, 1.0) * (uUnderwaterDensity > 0.0 ? 0.45 : 0.95) + 0.02, window);
}

vec2 RefractedUv(vec2 uv, vec2 offset) { // Never picks up something in front of the surface
    vec2 at = clamp(uv + offset, vec2(0.001), vec2(0.999));
    return texture(uSceneDepth, at).r > gl_FragCoord.z ? at : uv;
}

)GLSL" R"GLSL(#ifdef SEE_THROUGH
// Light from both sides of a film adds up or cancels out, differently for every color. `path` in
// nanometers. Fitted to what the eye sees of the whole spectrum (Belcour and Barla, 2017).
vec3 Interference(float path) {
    const vec3 wide = vec3(4.3278e9, 9.3046e9, 6.6121e9);
    float p = 6.2831853e-9 * path;
    vec3 xyz = vec3(0.84662, 1.00022, 1.00114) * cos(vec3(1.6810e6, 1.7953e6, 2.2084e6) * p) * exp(-wide * p * p);
    xyz.x += 0.15388 * cos(2.2399e6 * p) * exp(-4.5282e9 * p * p);
    vec3 rgb = mat3(3.2406, -0.9689, 0.0557, -1.5372, 1.8758, -0.2040, -0.4986, 0.0415, 1.0570) * xyz;
    return clamp(0.5 - 0.5 * rgb / vec3(1.2055, 0.9484, 0.9098), 0.0, 1.0);
}
// How thick the soap is at this spot, in nanometers: it runs down, and the air stirs it into swirls
float FilmThickness(vec3 n, vec3 seed, float size) {
    float a = uTime * 0.05, c = cos(a), s = sin(a), t = uTime * 0.012;
    vec3 q = vec3(c * n.x - s * n.z, n.y, s * n.x + c * n.z) * (0.20 + 0.05 * min(size, 3.0)) + seed;
    for (int i = 0; i < (uModes.x > 1.5 ? 3 : 1); ++i)
        q += (vec3(textureLod(uCloudNoise, q + t, 0.0).a, textureLod(uCloudNoise, q.zxy * 1.4 - t, 0.0).a, textureLod(uCloudNoise, q.yzx * 1.4 + t + 0.4, 0.0).a) - 0.5) * vec3(0.20, 0.10, 0.20);
    float swirl = textureLod(uCloudNoise, q * vec3(1.3, 2.6, 1.3), 0.0).a, down = 0.5 - 0.5 * n.y;
    return mix(130.0, 720.0, pow(down, 0.85)) * (0.60 + 0.80 * swirl) + 90.0 * (swirl - 0.5);
}
// The share of light that turns back where the film is met at this angle
vec3 FilmMirror(float c, float thickness, float strength) {
    float ior = max(vExtra.x, 1.01), inner = sqrt(1.0 - (1.0 - c * c) / (ior * ior));
    float a = (c - ior * inner) / (c + ior * inner), b = (ior * c - inner) / (ior * c + inner), one = 0.5 * (a * a + b * b);
    vec3 f = 4.0 * one * mix(vec3(0.5), Interference(2.0 * ior * thickness * inner), strength);
    f /= (1.0 - one) * (1.0 - one) + f;
    return 1.0 - pow(1.0 - min(f, vec3(0.98)), vec3(0.45 + 1.15 * uBubbleShape.x)); // BubbleRim: as if there were more layers
}
// A soap bubble is two mirrors, almost clear: the front wall shows the world small and upright, the back wall
// shows it upside down, each in the colors of its film. Multiplied by its opacity, as blending wants it.
vec4 SoapBubble(vec2 screen, vec3 N, vec3 V, vec3 emissive) {
    vec3 d = -V, front = vWorldPos, back = vWorldPos, M;
    float cover = 1.0, size = max(vSize.x, max(vSize.y, vSize.z));
    vec3 seed = fract(float(vIds.x) * vec3(0.7549, 0.5698, 0.3247));
    if (vPattern.w > 7.5) { // A ball: worked out exactly, so that its outline is round at any size
        mat3 own = mat3(vAxisX, vAxisY, vAxisZ);
        vec3 r = vSize * 0.5, center = vWorldPos - own * vBox, o = ((uCamPos - center) * own) / r, e = (d * own) / r;
        float ee = dot(e, e), b = -dot(o, e) / ee;
        vec3 side = o + e * b;
        float off = length(side), t = uTime * 2.2 / sqrt(max(size, 0.2)) + seed.x * 40.0;
        // Air makes it shiver a little
        vec3 k1 = vec3(1.9, 1.3, -1.6), k2 = vec3(-2.2, 2.6, 1.4), w = side / max(off, 0.0001);
        off /= 1.0 + 0.006 * (sin(dot(w, k1) + t) + 0.7 * sin(dot(w, k2) - t * 1.3));
        cover = clamp((1.0 - off) / max(fwidth(off), 0.00001), 0.0, 1.0);
        float deep = sqrt(max(1.0 - off * off, 0.0) / ee);
        front = uCamPos + d * (b - deep);
        back = uCamPos + d * (b + deep);
        N = normalize(own * ((o + e * (b - deep)) / r));
        M = normalize(own * ((o + e * (b + deep)) / r));
        N = normalize(N - 0.010 * (k1 * cos(dot(N, k1) + t) + 0.7 * k2 * cos(dot(N, k2) - t * 1.3)));
        M = normalize(M - 0.010 * (k1 * cos(dot(M, k1) + t) + 0.7 * k2 * cos(dot(M, k2) - t * 1.3)));
    } else M = N - 2.0 * dot(N, d) * d; // Any other shape: as if it were round here
    if (cover <= 0.0) discard;

    float cn = clamp(dot(N, V), 0.02, 1.0), cm = clamp(dot(M, d), 0.02, 1.0), strength = clamp(uBubbleShape.y * vExtra.y * 1.85, 0.0, 1.0);
    vec3 a = FilmMirror(cn, FilmThickness(N, seed, size), strength), b = FilmMirror(cm, FilmThickness(M, seed, size), strength);
    vec3 R = reflect(d, N), Q = reflect(d, -M);
    vec4 nearR = FindNearby(front, N, R, uViewProj), nearQ = FindNearby(back, -M, Q, uViewProj);
    vec3 first = mix(Reflection(R, 0.0), nearR.rgb, nearR.a), second = mix(Reflection(Q, 0.0), nearQ.rgb, nearQ.a);
    if (uUnderwaterDensity > 0.0) { // Air in water: past a certain angle nothing gets through, which makes the edge silver
        float silver = smoothstep(0.62, 0.42, cn);
        a = mix(a, vec3(0.92), silver);
        b *= 1.0 - silver;
    }
    // The sun shows in both walls
    vec3 sun = uSunColor * uSunIntensity * uBubbleGlint * (mix(1.0, SunShadow(front, uSunDir), uShadowStrength) * CloudShade(front) * (uUnderwaterDensity > 0.0 ? 0.3 : 1.0));
    float one = dot(a, vec3(0.3333)), two = dot(b, vec3(0.3333));
    vec3 shine = (a * first + (1.0 - a) * (1.0 - a) * b * second) * mix(vec3(1.0), uBubbleTint, 0.5); // Not on what lies behind: that would show the opposite color
    shine += sun * (pow(max(dot(R, uSunDir), 0.0), 1400.0) * mix(vec3(1.0), a / max(one, 0.001), 0.35) + 0.5 * pow(max(dot(Q, uSunDir), 0.0), 900.0) * mix(vec3(1.0), b / max(two, 0.001), 0.6));
    for (int i = 0; i < uLightCounts.x; ++i) { // So do lamps
        vec3 to = uLamps[i].position.xyz - front;
        float far = length(to), reach = pow(max(0.0, 1.0 - far / uLamps[i].position.w), max(0.1, uLamps[i].params.y));
        if (uLamps[i].color.a == 1.0) reach *= smoothstep(uLamps[i].cone.w, max(uLamps[i].cone.w + 0.00001, uLamps[i].params.x), dot(-to / far, uLamps[i].cone.xyz));
        if (reach > 0.0005) shine += uLamps[i].color.rgb * reach * (pow(max(dot(R, to / far), 0.0), 500.0) + 0.4 * pow(max(dot(Q, to / far), 0.0), 300.0));
    }

    vec3 clear = (1.0 - a) * (1.0 - b) * vColor.rgb / max(max(vColor.r, max(vColor.g, vColor.b)), 0.001);
    float open = dot(clear, vec3(0.3333)), f = 1.0 - cn;
    vec2 at = RefractedUv(screen, -(mat3(uView) * N).xy * uBubbleShape.z * (uUnderwaterDensity > 0.0 ? 2.0 * f * f : 0.25 * f * f * f));
    vec3 haze = ApplyAtmosphere(vec3(0.0), front), through = ApplyAtmosphere(vec3(1.0), front) - haze;
    // Colors what is behind it without hiding other bubbles there
    vec3 c = (shine + emissive) * through + haze * (1.0 - clear) + texture(uSceneColor, at).rgb * clear - texture(uSceneColor, screen).rgb * open;
    return vec4(c, 1.0 - open) * cover * clamp(vColor.a * 5.0, 0.0, 1.0);
}
#endif

)GLSL" R"GLSL(void main() {
    vec3 N = normalize(vNormal), V = normalize(uCamPos - vWorldPos);
    vec3 a = abs(N);
    vec2 planar = a.y >= max(a.x, a.z) ? vWorldPos.xz : a.x > a.z ? vWorldPos.zy : vWorldPos.xy;
    vec2 uv = (vPattern.x < 0.0 ? planar : vUV) * abs(vPattern.x);
    vec4 picture = texture(uAlbedoMap, uv);
    vec2 screen = gl_FragCoord.xy / uResolution;
    gDx = dFdx(vPatternPos); gDy = dFdy(vPatternPos);

    SurfaceData s = NewSurface(vColor.rgb * picture.rgb, N);
    s.roughness = vPbr.x; s.metallic = vPbr.y; s.clearcoat = vPbr.z; s.clearcoatRoughness = vPbr.w;
    s.ior = vExtra.x; s.iridescence = vExtra.y; s.specular = vExtra.z;
    s.emissive = vEmissive.rgb * picture.rgb;
    s.caustics = vPattern.z;

#if defined(WATER)
    vec2 patch_ = vWorldPos.xz * 0.085, patchX = dFdx(patch_), patchY = dFdy(patch_);
    if (uUnderwaterDensity > 0.0 && !gl_FrontFacing) { // From below
        vec3 above = ApplyAtmosphere(WaterCeiling(vWorldPos, -V, patchX, patchY), vWorldPos);
        vec2 at = clamp(screen + (WaterCurrent(patch_ * 3.0, uTime * 0.3, patchX * 3.0, patchY * 3.0)) * 0.05, vec2(0.001), vec2(0.999));
        float there = texture(uSceneDepth, at).r;
        if (there < 1.0 && there > gl_FragCoord.z) above = mix(above, texture(uSceneColor, at).rgb, 0.65 * smoothstep(0.3, 0.75, -V.y)); // Trees on the shore
        FragColor = vec4(above, 1.0);
        FragEntityID = vIds.x;
        return;
    }
    // Two waves crossing each other tilt the surface; fine ripples only bend the reflection
    float t = uTime * max(abs(uCausticsShape.y), 0.15);
    vec2 wuv = vWorldPos.xz * 0.115;
    vec2 flow = WaterCurrent(wuv, t, dFdx(wuv), dFdy(wuv));
    vec2 fine = texture(uWaterNoise, wuv * 3.4 + vec2(0.081, 0.037) * t).rg - 0.5;
    if (uModes.x > 0.5) fine += 0.6 * (texture(uWaterNoise, wuv.yx * 7.3 - vec2(0.12, 0.05) * t).gr - 0.5);
    float far = 1.0 / (1.0 + EyeDepth(gl_FragCoord.z) * 0.02);
    vec2 ripple = (flow + uWaterShape.y * fine) * far;
    vec2 impactSlope;
    float impactFoam, cavityDip;
    EvaluateWaterImpacts(vWorldPos, impactSlope, impactFoam, cavityDip);
    ripple += impactSlope;
    float top = smoothstep(0.5, 0.9, N.y);
    s.normal = normalize(N + vec3(ripple.x, 0.0, ripple.y) * uWaterShape.x * 1.3 * top);
    s.caustics = 0.0;

    float front = EyeDepth(gl_FragCoord.z);
    float path = max(0.0, EyeDepth(texture(uSceneDepth, screen).r) - front);
    float edge = smoothstep(0.0, max(0.02, uFoamWidth * 2.0), path);
    vec2 bend = (mat3(uView) * vec3(ripple.x, 0.0, ripple.y)).xy * uWaterShape.z * min(path * 2.0, 1.0) * 2.0;
    vec2 at = RefractedUv(screen, bend);
    float depth = max(0.0, EyeDepth(texture(uSceneDepth, at).r) - front);
    vec3 through = texture(uSceneColor, at).rgb;
    // Red goes first, so shallow water is turquoise and deep water a dark azure
    vec3 left = exp(-uAbsorption * depth * uWaterDepthScale * 0.55);
    float shadow = mix(1.0, SunShadow(vWorldPos, N), uShadowStrength);
    vec3 lightIn = uSkyAmbientColor * 0.35 + uSunColor * uSunIntensity * max(uSunDir.y, 0.0) * 0.65 * shadow + uAmbientColor;
    vec3 deep = uWaterColor * vColor.rgb * mix(vec3(1.0), vec3(0.18, 0.42, 0.75), 1.0 - exp(-depth * 0.16 * uWaterDepthScale)) * lightIn * 0.75;
    vec3 body = mix(deep, through, left);
    body *= mix(1.0, 0.62, clamp(cavityDip * 0.75, 0.0, 0.85));

    s.albedo = vec3(0.0);
    s.roughness = max(vPbr.x, 0.02);
    vec3 none, shine;
    vec3 mirror = reflect(-V, s.normal);
    mirror.y = abs(mirror.y);
    gNearby = FindNearby(vWorldPos, N, normalize(mirror), uViewProj);
    ShadeParts(s, vWorldPos, none, shine);
    float F = 0.02 + 0.98 * Pow5(1.0 - clamp(dot(s.normal, V), 0.0, 1.0));
    float glint = pow(max(dot(reflect(-V, s.normal), uSunDir), 0.0), 900.0);
    vec3 c = body * (1.0 - F) + shine + uWaterGlint * glint * uSunColor * uSunIntensity * shadow;

    // Foam where the water meets something, broken up by the ripples
    float foamLine = 1.0 - smoothstep(0.0, max(0.02, uFoamWidth * 9.0), path);
    float lace = texture(uWaterNoise, vWorldPos.xz * 0.42 + flow * 0.15 + t * 0.02).b * 2.2 + texture(uDetail, vWorldPos.xz * 0.55 - t * 0.03).r;
    float impactLace = clamp(impactFoam * smoothstep(0.28, 1.12, lace * 0.68 + 0.48) * top, 0.0, 1.0);
    float foam = uFoamWidth > 0.0 ? foamLine * smoothstep(0.55, 1.05, lace * 0.62 + foamLine * 0.55 + 0.10 * sin(path * 14.0 - t * 5.0)) * top : 0.0;
    foam = max(foam, impactLace);
    c = mix(c, (uSunColor * uSunIntensity * shadow * 0.75 + uSkyAmbientColor * 0.45) * 0.98, clamp(foam, 0.0, 1.0) * 0.85);
    edge = max(edge, clamp(impactLace * 0.9, 0.0, 1.0));
    c = mix(texture(uSceneColor, screen).rgb, c, edge * vColor.a);
    if (vIds.y != 0u) c = mix(c, vec3(0.05, 0.45, 1.0), 0.24);
    FragColor = vec4(ApplyAtmosphere(c, vWorldPos), 1.0);
    FragEntityID = vIds.x;
#else
    int pattern = int(vPattern.y + 0.5);
  #if !defined(SEE_THROUGH)
    if (InsideCraterCutout(vWorldPos, N.y)) discard;
    bool ground = fract(vPattern.w * 0.5) > 0.25;
    mat3 own = mat3(vAxisX, vAxisY, vAxisZ), turn = ground ? mat3(1.0) : own;
    vec3 p = vPatternPos, local = N * turn, eye = V * turn, sun = uSunDir * turn;
    // Wood grows along the longest side
    int swap = pattern == 6 || pattern == 15 ? (vSize.x > max(vSize.y, vSize.z) ? 1 : vSize.z > vSize.y ? 2 : 0) : 0;
    if (pattern == 6) { // A thick beam comes from a thick tree
        float thick = clamp(0.8 * min(max(vSize.x, vSize.y), min(max(vSize.y, vSize.z), max(vSize.x, vSize.z))), 1.0, 3.5);
        p /= thick; gDx /= thick; gDy /= thick;
    }
    if (swap == 1) { p = p.yxz; local = local.yxz; eye = eye.yxz; sun = sun.yxz; gDx = gDx.yxz; gDy = gDy.yxz; }
    if (swap == 2) { p = p.xzy; local = local.xzy; eye = eye.xzy; sun = sun.xzy; gDx = gDx.xzy; gDy = gDy.xzy; }
    s.normal = local;
    gW = pow(abs(local), vec3(6.0));
    gW /= gW.x + gW.y + gW.z;
    PatternDetail(s, p, pattern, vEmissive.a, vExtra.w, eye, sun);
    if (swap == 1) s.normal = s.normal.yxz;
    if (swap == 2) s.normal = s.normal.xzy;
    s.normal = normalize(turn * s.normal + own * RoundEdges(N * own, s));
    if (ground) ApplyShoreline(s, vWorldPos);
    s.albedo *= CraterRimShade(vWorldPos, N.y);
    float smoothest = s.clearcoat > 0.05 ? min(s.roughness, s.clearcoatRoughness) : s.roughness;
    if (uHasLast > 0 && smoothest < 0.34) gNearby = FindNearby(vWorldPos, N, reflect(-V, s.normal), uLastViewProj);
    vec3 c, shine;
    ShadeParts(s, vWorldPos, c, shine);
    if (pattern == 23) {
        vec4 window = Gel(vColor.rgb * picture.rgb, N, V, c);
        c = mix(c + shine, max(c + shine, window.rgb), window.a);
    } else c += shine;
    if (vIds.y != 0u) c = mix(c, vec3(0.05, 0.45, 1.0), 0.24);
    FragColor = vec4(ApplyAtmosphere(c, vWorldPos), 1.0);
  #else
    s.caustics = 0.0;
    if (pattern != 21) {
        mat3 own = mat3(vAxisX, vAxisY, vAxisZ);
        s.normal = N = normalize(N + own * RoundEdges(N * own, s));
    }
    float ndv = clamp(dot(N, V), 0.0, 1.0), f = 1.0 - ndv;
    vec3 body, shine, c;
    float alpha = vColor.a;
    vec3 haze = ApplyAtmosphere(vec3(0.0), vWorldPos), clear = ApplyAtmosphere(vec3(1.0), vWorldPos) - haze; // What the air or water in front lets through
    if (pattern == 21) {
        vec4 bubble = SoapBubble(screen, N, V, s.emissive);
        c = bubble.rgb;
        alpha = bubble.a;
    } else {
        ShadeParts(s, vWorldPos, body, shine);
        if (pattern == 23) {
            vec4 window = Gel(vColor.rgb * picture.rgb, N, V, body);
            shine = mix(shine, max(shine, window.rgb), window.a);
            alpha = mix(alpha, 1.0, window.a * 0.8);
        }
        shine *= clear;
        // Reflections stay at full strength, however clear the glass is
        float cover = clamp(max(shine.r, max(shine.g, shine.b)), 0.0, 1.0);
        c = (body * clear + haze) * alpha + shine * step(0.001, alpha);
        alpha = alpha + (1.0 - alpha) * min(0.9, 0.04 + 0.96 * Pow5(f)) * cover;
    }
    if (vIds.y != 0u) { c = mix(c, vec3(0.05, 0.45, 1.0), 0.24); alpha = max(alpha, 0.24); }
    FragColor = vec4(c, alpha); // Color is already multiplied by the opacity
  #endif
    FragEntityID = vIds.x;
#endif
}
)GLSL";

const char* const kOutlineVert = R"GLSL(
uniform float uThickness;
uniform int uIsBox;
out vec3 vWorldPos;
void main() {
    vec3 p = aPos, n = aNormal;
#ifdef SKINNED
    mat4 skin = Skin();
    p = (skin * vec4(p, 1.0)).xyz;
    n = mat3(skin) * n;
#endif
    vec3 x = vec3(iRow0.x, iRow1.x, iRow2.x), y = vec3(iRow0.y, iRow1.y, iRow2.y), z = vec3(iRow0.z, iRow1.z, iRow2.z);
    vec3 size = max(vec3(length(x), length(y), length(z)), vec3(0.00001));
    vec3 world = WorldPosition(p);
    float thickness = uThickness * clamp(length(uCamPos - world) * 0.075, 0.70, 2.60);
    // Corners of boxes move outwards, so their outline has no gaps
    vec3 dir = uIsBox != 0 ? sign(p) : normalize(n / size);
    world += (x / size.x * dir.x + y / size.y * dir.y + z / size.z * dir.z) * thickness;
    vWorldPos = world;
    gl_Position = uViewProj * vec4(world, 1.0);
}
)GLSL";

const char* const kOutlineFrag = R"GLSL(
layout (location = 0) out vec4 FragColor;
in vec3 vWorldPos;
uniform vec3 uOutlineColor;
void main() { FragColor = vec4(ApplyAtmosphere(uOutlineColor, vWorldPos), 1.0); }
)GLSL";

const char* const kGridVert = R"GLSL(
layout (location = 0) in vec3 aPos;
out vec3 vWorldPos;
void main() {
    vWorldPos = vec3(aPos.x + floor(uCamPos.x / 4.0) * 4.0, -1.02, aPos.z + floor(uCamPos.z / 4.0) * 4.0);
    gl_Position = uViewProj * vec4(vWorldPos, 1.0);
}
)GLSL";

const char* const kGridFrag = R"GLSL(
layout (location = 0) out vec4 FragColor;
in vec3 vWorldPos;
float Lines(vec2 coord, float spacing) {
    vec2 p = coord / spacing, w = max(fwidth(p), vec2(0.0001));
    vec2 g = abs(fract(p - 0.5) - 0.5) / w;
    return (1.0 - min(min(g.x, g.y), 1.0)) * (1.0 - smoothstep(0.25, 0.7, max(w.x, w.y)));
}
void main() {
    float dist = length(vWorldPos.xz - uCamPos.xz);
    float fade = 1.0 - smoothstep(35.0, 145.0, dist);
    float line = max(Lines(vWorldPos.xz, 1.0) * 0.20, Lines(vWorldPos.xz, 4.0) * 0.45);
    vec3 c = vec3(0.17, 0.21, 0.29);
    vec2 axis = 1.0 - smoothstep(vec2(0.03), vec2(0.03) + fwidth(vWorldPos.zx) * 1.2, abs(vWorldPos.zx));
    c = mix(c, vec3(0.70, 0.05, 0.05), axis.x);
    c = mix(c, vec3(0.05, 0.19, 0.78), axis.y);
    FragColor = vec4(c, max(line, max(axis.x, axis.y) * 0.8) * fade);
}
)GLSL";

const char* const kLineVert = R"GLSL(#version 330 core
layout (location = 0) in vec3 aPos;
uniform mat4 uMVP;
void main() { gl_Position = uMVP * vec4(aPos, 1.0); }
)GLSL";

const char* const kLineFrag = R"GLSL(#version 330 core
layout (location = 0) out vec4 FragColor;
uniform vec3 uColor;
void main() { FragColor = vec4(uColor, 1.0); }
)GLSL";

// For a Part with its own shaders: one Part per draw, with plain uniforms. A shader file that
// contains the line `#include "velvet"` can also use everything in ShaderLib.hpp.
const char* const kCustomVert = R"GLSL(#version 330 core
layout (location = 0) in vec3 aPos;
layout (location = 1) in vec3 aNormal;
layout (location = 2) in vec2 aUV;
layout (location = 3) in vec4 aJoints;
layout (location = 4) in vec4 aWeights;
uniform mat4 uModel;
uniform mat4 uViewProj;
uniform mat4 uLightSpace;
uniform int  uIsSkinned;
uniform mat4 uBones[128];
out vec3 vWorldPos;
out vec3 vNormal;
out vec2 vUV;
out vec4 vLightSpacePos;
void main() {
    mat4 skin = mat4(1.0);
    if (uIsSkinned != 0) {
        ivec4 j = clamp(ivec4(aJoints + 0.5), 0, 127);
        skin = aWeights.x * uBones[j.x] + aWeights.y * uBones[j.y] + aWeights.z * uBones[j.z] + aWeights.w * uBones[j.w];
    }
    vec4 world = uModel * (skin * vec4(aPos, 1.0));
    vWorldPos = world.xyz;
    vNormal = normalize(mat3(transpose(inverse(uModel))) * (mat3(skin) * aNormal));
    vUV = aUV;
    vLightSpacePos = uLightSpace * world;
    gl_Position = uViewProj * world;
}
)GLSL";

const char* const kCustomFrag = R"GLSL(
layout (location = 0) out vec4 FragColor;
layout (location = 1) out uint FragEntityID;
in vec3 vWorldPos;
in vec3 vNormal;
in vec2 vUV;
uniform vec3 uColor;
uniform float uAlpha;
uniform uint uEntityID;
uniform sampler2D uAlbedoMap;
void main() {
    SurfaceData s = NewSurface(ToLinear(uColor) * texture(uAlbedoMap, vUV).rgb, normalize(vNormal));
    FragColor = vec4(ApplyAtmosphere(ShadeSurface(s, vWorldPos), vWorldPos), 1.0) * uAlpha;
    FragEntityID = uEntityID;
}
)GLSL";

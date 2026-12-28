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
    vPatternPos = iPattern.w > 0.5 ? vWorldPos : p * size;
    vColor = iColor; vPbr = iPbr; vExtra = iExtra; vEmissive = iEmissive; vPattern = iPattern; vIds = iIds;
    gl_Position = uViewProj * vec4(vWorldPos, 1.0);
}
)GLSL";

const char* const kDepthVert = R"GLSL(
invariant gl_Position;
uniform mat4 uTarget;
void main() {
    vec3 p = aPos;
#ifdef SKINNED
    p = (Skin() * vec4(p, 1.0)).xyz;
#endif
    gl_Position = uTarget * vec4(WorldPosition(p), 1.0);
}
)GLSL";

const char* const kEmptyFrag = "#version 330 core\nvoid main() {}\n";

// Which kind is drawn: OPAQUE, SEE_THROUGH (glass and bubbles) or WATER
const char* const kSurfaceFrag = R"GLSL(
layout (location = 0) out vec4 FragColor;
layout (location = 1) out uint FragEntityID;
in vec3 vWorldPos;
in vec3 vNormal;
in vec2 vUV;
in vec3 vPatternPos;
flat in vec3 vAxisX;
flat in vec3 vAxisY;
flat in vec3 vAxisZ;
flat in vec4 vColor;    // Linear color, opacity
flat in vec4 vPbr;      // Roughness, metallic, clearcoat, clearcoat roughness
flat in vec4 vExtra;    // IOR, iridescence, specular strength, normal strength
flat in vec4 vEmissive; // Linear light, macro variation
flat in vec4 vPattern;  // UV scale (negative: world UV), pattern, receives caustics, world space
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

// Everything here is in pattern space: the world for ground, the Part itself for the rest.
// Bumps fade with distance before they can shimmer.
void PatternDetail(inout SurfaceData s, vec3 p, int pattern, float macro, float bump) {
    vec3 n = s.normal;
    float near = 1.0 - smoothstep(18.0, 60.0, EyeDepth(gl_FragCoord.z));
    bump *= near;
    if (pattern == 0) { // Plastic, glass, polished metal: only a trace of unevenness in the roughness
        vec4 a = Noise(p, vec3(0.35));
        s.roughness = clamp(s.roughness * (1.0 + (a.r - 0.5) * 0.16 * near), 0.02, 1.0);
        s.albedo *= 1.0 + macro * (Noise(p, vec3(0.05)).g - 0.5) * 0.6;
    } else if (pattern == 1 || pattern == 2) { // Grass, foliage
        vec4 wide = Noise(p, vec3(0.013)), mid = Noise(p, vec3(0.11)), tuft = Noise(p, vec3(0.62));
        float real = 1.0 - smoothstep(20.0, 75.0, EyeDepth(gl_FragCoord.z));
        float tone = (wide.r - 0.5) * 0.7 + (mid.g - 0.5) * 0.6 + (tuft.b - 0.5) * 0.45, open = 0.75;
        vec3 slope = (tuft.rgb - 0.5) * 0.45;
        float blade = 0.45;
        if (pattern == 1 && gW.y > 0.3) { // Single blades. Two turned layers hide that the picture repeats.
            const mat2 turn = mat2(0.82, 0.57, -0.57, 0.82);
            vec4 a = textureGrad(uGrassBlades, p.xz * 0.62, gDx.xz * 0.62, gDy.xz * 0.62);
            vec4 b = textureGrad(uGrassBlades, turn * p.xz * 0.47 + 0.3, turn * gDx.xz * 0.47, turn * gDy.xz * 0.47);
            float pick = smoothstep(-0.12, 0.12, b.r - a.r + (mid.a - 0.5) * 0.5 + (tuft.r - 0.5) * 0.6);
            vec4 g = mix(a, b, pick);
            vec2 lean = mix(a.zw - 0.5, (b.zw - 0.5) * turn, pick) * 2.0;
            open = mix(0.75, smoothstep(0.05, 0.85, g.r), real);
            blade = mix(0.45, g.g, 0.35 + 0.65 * real);
            slope = slope * 0.6 + vec3(lean.x, 0.0, lean.y) * 0.75;
        } else {
            vec4 leaf = Noise(p, vec3(1.9, 0.6, 0.8)), leaf2 = Noise(p.zyx, vec3(1.7, 0.7, 0.9));
            float blades = mix(0.5, leaf.a * 0.6 + leaf2.b * 0.5, near);
            tone += (blades - 0.52) * 1.5;
            open = mix(0.75, smoothstep(0.25, 0.62, blades), near);
            slope += (vec3(leaf.r, leaf2.g, leaf.b) - 0.5) * 0.70;
        }
        s.albedo *= clamp(1.0 + macro * tone, 0.30, 1.75) * mix(1.0, 0.42 + 0.86 * open, macro);
        // Dry and lush patches, dry and lush blades, never one flat green
        float dry = smoothstep(0.46, 0.78, wide.g * 0.6 + mid.r * 0.4) * 0.6 + smoothstep(0.50, 0.95, blade) * 0.9;
        s.albedo = mix(s.albedo, s.albedo * vec3(1.55, 1.10, 0.75), macro * min(dry, 1.2) * 0.75);
        s.albedo = mix(s.albedo, s.albedo * vec3(0.68, 0.92, 0.78), macro * smoothstep(0.55, 0.85, wide.b) * 0.6);
        s.ao *= mix(1.0, 0.45 + 0.55 * open, macro);
        s.normal = Bump(n, slope * bump);
        s.roughness = clamp(s.roughness + (tuft.g - 0.5) * 0.10, 0.75, 1.0);
        s.specular *= pattern == 1 ? 0.35 : 0.8;
        // Thin blades let the sun through when it stands behind them
        vec3 V = normalize(uCamPos - vWorldPos);
        s.through = 0.55 * open * pow(clamp(dot(-V, uSunDir) * 0.5 + 0.5, 0.0, 1.0), 3.0);
    } else if (pattern == 3 || pattern == 12) { // Sand, snow
        bool snow = pattern == 12;
        vec4 wide = Noise(p, vec3(0.03)), mid = Noise(p, vec3(0.28)), grain = Noise(p, vec3(3.2));
        s.albedo *= 1.0 + macro * ((wide.r - 0.5) * 0.35 + (mid.g - 0.5) * 0.35 + (grain.a - 0.5) * (snow ? 0.10 : 0.55) * near);
        float ripple = snow ? 0.0 : cos((p.x * 0.75 + p.z * 0.65 + (mid.r - 0.5) * 3.0 + wide.g * 6.0) * 5.0) * 0.10 * n.y;
        s.normal = Bump(n, ((mid.rgb - 0.5) * 0.45 + (grain.rgb - 0.5) * (snow ? 0.18 : 0.30)) * bump + vec3(0.75, 0.0, 0.65) * ripple * bump);
        if (snow) { // Single crystals catch the sun
            float crystal = smoothstep(0.86, 0.94, Noise(p + uCamPos * 0.02, vec3(5.0)).a);
            s.emissive += crystal * near * uSunColor * uSunIntensity * 0.35 * max(dot(s.normal, uSunDir), 0.0);
        }
    } else if (pattern == 4 || pattern == 5) { // Dirt, stone and concrete
        vec4 wide = Noise(p, vec3(0.045)), mid = Noise(p, vec3(0.33)), fine = Noise(p, vec3(1.7));
        float tone = (wide.r - 0.5) * 0.8 + (mid.g - 0.5) * 0.7 + (fine.b - 0.5) * 0.45 + (fine.a - 0.5) * 0.25 * near;
        s.albedo *= clamp(1.0 + macro * tone, 0.35, 1.6);
        float crack = pattern == 5 ? smoothstep(0.045, 0.0, abs(mid.r - 0.5 + (wide.b - 0.5) * 0.4)) * smoothstep(0.45, 0.65, wide.g) * smoothstep(0.45, 0.9, macro) : 0.0;
        s.albedo *= 1.0 - 0.45 * crack * macro;
        s.ao *= 1.0 - 0.4 * crack * macro;
        s.normal = Bump(n, ((mid.rgb - 0.5) * (pattern == 4 ? 0.9 : 0.6) + (fine.rgb - 0.5) * 0.5) * bump * (0.4 + 0.6 * macro));
        s.roughness = clamp(s.roughness + (fine.g - 0.5) * 0.18, 0.05, 1.0);
    } else if (pattern == 6) { // Wood: growth rings stretched along the longest side
        vec4 bend = Noise(p, vec3(0.10, 0.018, 0.10)), fiber = Noise(p, vec3(1.9, 0.07, 1.9)), pore = Noise(p, vec3(4.5, 0.22, 4.5));
        vec2 heart = p.xz + vec2(0.31, 0.17) + (bend.rg - 0.5) * 0.45;
        float ring = fract(length(heart) * 5.5 + bend.b * 1.2);
        float clear = 1.0 - smoothstep(0.15, 0.6, fwidth(length(heart) * 5.5));
        ring = mix(0.55, smoothstep(0.0, 0.8, ring) * (1.0 - smoothstep(0.88, 1.0, ring)), clear);
        float tone = mix(-0.22, 0.14, ring) + (fiber.g - 0.5) * 0.55 + (pore.a - 0.5) * 0.20 * near + (bend.r - 0.5) * 0.35;
        s.albedo *= clamp(1.0 + macro * tone, 0.35, 1.5);
        s.albedo *= mix(vec3(1.0), vec3(0.90, 0.80, 0.68), macro * (1.0 - ring) * 0.6);
        s.normal = Bump(n, vec3(fiber.r - 0.5, 0.0, fiber.b - 0.5) * 0.55 * bump);
        s.roughness = clamp(s.roughness + (fiber.g - 0.5) * 0.22 - ring * 0.06, 0.05, 1.0);
    } else if (pattern == 7) { // Fabric: over and under
        vec2 q = (gW.y > gW.x && gW.y > gW.z ? p.xz : gW.x > gW.z ? p.zy : p.xy) * 60.0;
        vec2 w = vec2(sin(q.x), sin(q.y));
        float over = step(0.0, w.x * w.y);
        float weave = 1.0 - smoothstep(0.35, 1.2, max(fwidth(q.x), fwidth(q.y)));
        vec4 wide = Noise(p, vec3(0.3));
        s.albedo *= 1.0 + macro * (wide.g - 0.5) * 0.7 + (mix(abs(w.x), abs(w.y), over) - 0.64) * 0.45 * weave;
        s.normal = Bump(n, (wide.rgb - 0.5) * 0.35 * bump);
        s.specular *= 0.5;
        // Fibers standing up catch light at the edges
        s.emissive += s.albedo * 0.10 * Pow5(1.0 - clamp(dot(normalize(uCamPos - vWorldPos), vNormal), 0.0, 1.0)) * (uSkyAmbientColor + uSunColor * uSunIntensity * 0.3);
    } else if (pattern == 8) { // Brushed metal: long scratches in one direction
        vec4 lines = Noise(p, vec3(0.12, 5.5, 5.5)), lines2 = Noise(p, vec3(0.05, 11.0, 11.0));
        float line = lines.a * 0.5 + lines2.g * 0.5 - 0.5;
        s.albedo *= 1.0 + macro * line * 0.35 * near;
        s.normal = Bump(n, vec3(0.0, line, (lines.b - 0.5)) * 0.16 * bump);
        s.roughness = clamp(s.roughness * (1.0 + line * 0.9 * near), 0.05, 1.0);
    } else if (pattern == 9) { // Ice: cloudy inside, with cracks
        vec4 wide = Noise(p, vec3(0.09)), mid = Noise(p, vec3(0.5));
        float cracks = smoothstep(0.035, 0.0, abs(wide.r - 0.5)) + 0.6 * smoothstep(0.03, 0.0, abs(mid.g - 0.5)) * wide.b;
        s.albedo = mix(s.albedo, vec3(0.92, 0.98, 1.0), clamp(macro * (cracks * 0.7 + smoothstep(0.5, 0.8, wide.g) * 0.5), 0.0, 1.0));
        s.normal = Bump(n, (mid.rgb - 0.5) * 0.12 * bump);
    } else if (pattern == 10) { // Marble
        vec4 wide = Noise(p, vec3(0.10)), mid = Noise(p, vec3(0.45));
        float v = abs(sin((p.x + p.y * 0.7 + p.z * 0.4) * 1.3 + (wide.r - 0.5) * 9.0 + (mid.g - 0.5) * 3.0));
        s.albedo *= mix(1.0, 0.45 + 0.55 * smoothstep(0.0, 0.22, v), macro);
        s.albedo *= 1.0 + macro * (mid.b - 0.5) * 0.25;
    } else if (pattern == 11) { // Brick
        vec2 q = gW.y > gW.x && gW.y > gW.z ? p.xz : gW.x > gW.z ? p.zy : p.xy;
        vec2 cell = q / vec2(0.62, 0.24);
        cell.x += 0.5 * mod(floor(cell.y), 2.0);
        vec2 id = floor(cell), f = fract(cell);
        vec2 edge = min(f, 1.0 - f) * vec2(0.62, 0.24);
        float w = max(fwidth(q.x), fwidth(q.y));
        float mortar = 1.0 - smoothstep(0.010, 0.016 + w, min(edge.x, edge.y));
        mortar *= 1.0 - smoothstep(0.05, 0.16, w);
        float shade = fract(sin(dot(id, vec2(12.9898, 78.233))) * 43758.5453);
        vec4 fine = Noise(p, vec3(1.3));
        s.albedo *= 1.0 + macro * ((shade - 0.5) * 0.55 + (fine.g - 0.5) * 0.6);
        s.albedo = mix(s.albedo, vec3(Luma(s.albedo)) * 1.5 + 0.06, mortar * 0.8);
        s.ao *= 1.0 - 0.35 * mortar;
        vec2 round = (1.0 - smoothstep(0.012, 0.034, edge)) * sign(f - 0.5) * (1.0 - smoothstep(0.03, 0.10, w));
        vec3 tilt = gW.y > gW.x && gW.y > gW.z ? vec3(round.x, 0.0, round.y) : gW.x > gW.z ? vec3(0.0, round.y, round.x) : vec3(round, 0.0);
        s.normal = Bump(n, (fine.rgb - 0.5) * 0.6 * bump + tilt * 0.55 * bump * (1.0 - mortar));
    }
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

vec2 RefractedUv(vec2 uv, vec2 offset) { // Never picks up something in front of the surface
    vec2 at = clamp(uv + offset, vec2(0.001), vec2(0.999));
    return texture(uSceneDepth, at).r > gl_FragCoord.z ? at : uv;
}

void main() {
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
    // Two waves crossing each other tilt the surface; fine ripples only bend the reflection
    float t = uTime * max(abs(uCausticsShape.y), 0.15);
    vec2 wuv = vWorldPos.xz * 0.115;
    vec2 flow = WaterCurrent(wuv, t, dFdx(wuv), dFdy(wuv));
    vec2 fine = texture(uWaterNoise, wuv * 3.4 + vec2(0.081, 0.037) * t).rg - 0.5;
    if (uModes.x > 0.5) fine += 0.6 * (texture(uWaterNoise, wuv.yx * 7.3 - vec2(0.12, 0.05) * t).gr - 0.5);
    float far = 1.0 / (1.0 + EyeDepth(gl_FragCoord.z) * 0.02);
    vec2 ripple = (flow + uWaterShape.y * fine) * far;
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
    float foam = uFoamWidth > 0.0 ? foamLine * smoothstep(0.55, 1.05, lace * 0.62 + foamLine * 0.55 + 0.10 * sin(path * 14.0 - t * 5.0)) * top : 0.0;
    c = mix(c, (uSunColor * uSunIntensity * shadow * 0.75 + uSkyAmbientColor * 0.45) * 0.9, clamp(foam, 0.0, 1.0) * 0.8);
    c = mix(texture(uSceneColor, screen).rgb, c, edge * vColor.a);
    if (vIds.y != 0u) c = mix(c, vec3(0.05, 0.45, 1.0), 0.24);
    FragColor = vec4(ApplyAtmosphere(c, vWorldPos), 1.0);
    FragEntityID = vIds.x;
#else
    int pattern = int(vPattern.y + 0.5);
  #if !defined(SEE_THROUGH)
    if (uModes.x > 0.5 || pattern == 1) {
        mat3 turn = vPattern.w > 0.5 ? mat3(1.0) : mat3(vAxisX, vAxisY, vAxisZ);
        s.normal = N * turn;
        gW = pow(abs(s.normal), vec3(6.0));
        gW /= gW.x + gW.y + gW.z;
        PatternDetail(s, vPatternPos, pattern, vEmissive.a, vExtra.w);
        s.normal = normalize(turn * s.normal);
    }
    if (vPattern.w > 0.5) ApplyShoreline(s, vWorldPos);
    float smoothest = s.clearcoat > 0.05 ? min(s.roughness, s.clearcoatRoughness) : s.roughness;
    if (uHasLast > 0 && smoothest < 0.34) gNearby = FindNearby(vWorldPos, N, reflect(-V, s.normal), uLastViewProj);
    vec3 c = ShadeSurface(s, vWorldPos);
    if (vIds.y != 0u) c = mix(c, vec3(0.05, 0.45, 1.0), 0.24);
    FragColor = vec4(ApplyAtmosphere(c, vWorldPos), 1.0);
  #else
    s.caustics = 0.0;
    float ndv = clamp(dot(N, V), 0.0, 1.0), f = 1.0 - ndv;
    vec3 body, shine, c;
    float alpha = vColor.a;
    if (pattern == 21) { // Soap bubble: a clear shell, colorful at grazing angles
        vec3 viewN = mat3(uView) * N;
        vec2 at = RefractedUv(screen, -viewN.xy * uBubbleShape.z * (0.08 + f * f));
        vec3 behind = texture(uSceneColor, at).rgb;
        float swirl = 0.28 * sin(3.0 * N.x + uTime * 0.64) + 0.22 * sin(5.0 * N.y - uTime * 0.41 + 2.0 * N.z);
        vec3 film = mix(uBubbleTint, ThinFilm(ndv, 1.15 + 0.38 * N.y + 0.25 * swirl), min(1.0, uBubbleShape.y * s.iridescence * 1.35));
        float ring = pow(f, 3.2), sheen = smoothstep(0.02, 0.5, f) * (1.0 - smoothstep(0.56, 0.98, f));
        float F = clamp((0.035 + 0.965 * Pow5(f)) * uFresnelBoost + 0.13 * sheen, 0.0, 0.92);
        vec3 image = Reflection(reflect(-V, N), 0.0), inside = Reflection(reflect(-V, -N) * vec3(1.0, -1.0, 1.0), 0.05);
        c = behind * mix(vec3(1.0), film, clamp(sheen * s.iridescence * 0.45, 0.0, 1.0)) * vColor.rgb;
        c = mix(c, image * mix(vec3(1.0), film * 1.35, s.iridescence * 0.8), F) + inside * film * F * 0.35;
        c += film * uBubbleShape.x * (0.10 * ring + 0.045 * sheen) * (0.25 + 0.75 * clamp(Luma(uSkyAmbientColor) + uSunIntensity * 0.4, 0.0, 1.5));
        float glint = pow(max(dot(reflect(-V, N), uSunDir), 0.0), 900.0) + 0.35 * pow(max(dot(reflect(-V, -N), uSunDir), 0.0), 500.0);
        c += uBubbleGlint * glint * uSunColor * uSunIntensity + s.emissive;
        c = mix(behind, c, clamp((1.0 - vColor.a) > 0.999 ? 0.0 : vColor.a * 5.0, 0.0, 1.0));
        alpha = 1.0;
    } else {
        ShadeParts(s, vWorldPos, body, shine);
        // Reflections stay at full strength, however clear the glass is
        float cover = clamp(max(shine.r, max(shine.g, shine.b)), 0.0, 1.0);
        c = ApplyAtmosphere(body, vWorldPos) * alpha + shine * step(0.001, alpha);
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

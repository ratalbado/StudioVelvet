// GLSL text only. See ShaderLib.hpp for what it offers. Cut in pieces because MSVC limits one literal to 16 KB.
const char* const kSurfaceGlsl = R"GLSL(
const float PI = 3.14159265;

vec3 ToLinear(vec3 c) {
    return mix(c / 12.92, pow(max((c + 0.055) / 1.055, vec3(0.0)), vec3(2.4)), step(vec3(0.04045), c));
}
float Luma(vec3 c) { return dot(c, vec3(0.2126, 0.7152, 0.0722)); }
float EyeDepth(float z) { return uProjection[3][2] / min(-0.000001, z * 2.0 - 1.0 + uProjection[2][2]); }
float ScreenNoise() { return fract(52.9829189 * fract(dot(gl_FragCoord.xy, vec2(0.06711056, 0.00583715)))); }

// ---------------------------------------------------------------- sky ---

float HenyeyGreenstein(float mu, float g) {
    float g2 = g * g;
    return (1.0 - g2) / (4.0 * PI * pow(max(1.0 + g2 - 2.0 * g * mu, 0.0001), 1.5));
}

// How much more air a ray crosses near the horizon than straight up
float AirMass(float up) { return 1.0 / (max(up, 0.0) + 0.15 * pow(max(93.885 - degrees(acos(clamp(up, 0.0, 1.0))), 0.1), -1.253)); }

// Rayleigh and Mie scattering, blended over the three artist colors
vec3 SkyColor(vec3 dir) {
    if (uHasPanorama > 0.5) {
        vec2 uv = vec2((atan(dir.z, dir.x + 0.000001) + uEnvAngle) / (2.0 * PI) + 0.5, 0.5 - asin(clamp(dir.y, -1.0, 1.0)) / PI);
        return texture(uPanorama, uv).rgb;
    }
    float up = pow(clamp(dir.y, 0.0, 1.0), max(0.05, uSkyCurve));
    vec3 sky = mix(uSkyHorizonColor, uSkyMidColor, smoothstep(0.0, 0.26, up));
    sky = mix(sky, uSkyZenithColor, smoothstep(0.12, 0.95, up));

    const vec3 betaR = vec3(0.0464, 0.108, 0.265);
    float mu = dot(dir, uSunDir);
    float air = AirMass(dir.y), sunAir = AirMass(max(uSunDir.y, 0.0));
    vec3 sunLeft = exp(-betaR * min(sunAir, 12.0) * 0.55);          // Sunsets turn red
    float daylight = smoothstep(-0.12, 0.10, uSunDir.y);
    vec3 rayleigh = (1.0 - exp(-betaR * min(air, 14.0))) * sunLeft * (0.75 * (1.0 + mu * mu));
    sky = mix(sky, rayleigh * uSunColor * max(uSunIntensity, 0.02) * daylight, clamp(uRayleigh * 0.55, 0.0, 1.0));
    float haze = 1.0 - exp(-0.09 * min(air, 14.0));
    sky += uMie * uSunColor * uSunIntensity * sunLeft * HenyeyGreenstein(mu, 0.76) * haze * daylight * 2.4;

    float away = length(dir - uSunDir) / max(0.001, uSunShape.y);
    sky += uSunIntensity * uHaloIntensity * uHaloColor * exp(-6.5 * away) * smoothstep(-0.10, 0.02, dir.y);

    float daylightOnGround = 0.35 + 0.65 * clamp(uSunIntensity * max(uSunDir.y, 0.0) + 0.25, 0.0, 1.0);
    return mix(sky, uGroundColor * daylightOnGround, 1.0 - exp(-9.0 * max(-dir.y, 0.0)));
}

vec3 SunDisk(vec3 dir) {
    if (uHasPanorama > 0.5) return vec3(0.0);
    float d = length(dir - uSunDir), size = uSunShape.x * 0.5;
    float disk = 1.0 - smoothstep(size * 0.92, size * 1.06, d);
    float limb = sqrt(max(0.0, 1.0 - (d * d) / max(size * size, 0.000001)));
    return uSunColor * uSunIntensity * uSunShape.z * disk * (0.55 + 0.45 * limb) * smoothstep(-0.03, 0.01, dir.y);
}

// A flat, gently curved sheet high overhead. `height` is 0 at its base and 1 at its top. Above 0
// there is cloud, and more of it the higher the value: round Worley lumps grow the puffs, finer
// ones eat into their edges.
float CloudAt(vec2 uv, float height, bool fine) {
    vec4 big = texture(uCloudNoise, uv * 0.083);
    vec4 mid = texture(uCloudNoise, mat2(0.80, 0.60, -0.60, 0.80) * uv * 0.27 + 0.37);
    float shape = big.r * 0.55 + big.g * 0.27 + mid.r * 0.14 + mid.g * 0.24;
    float limit = mix(1.04, 0.24, clamp(uCloudCoverage, 0.0, 1.0));
    float d = shape - limit - height * height * 0.26 - (1.0 - smoothstep(0.0, 0.2, height)) * 0.04;
    if (d < -0.08) return d; // Clear sky, whatever the finer lumps add
    if (fine) {
        vec4 small = texture(uCloudNoise, mat2(0.36, 0.93, -0.93, 0.36) * uv * 0.90);
        d -= (1.0 - small.g) * 0.17 + (small.r - 0.5) * 0.16;
        if (uModes.x > 1.5) d -= (1.0 - texture(uCloudNoise, uv * 2.3 + 0.21).g) * 0.065;
    }
    return d;
}

// Light of the clouds in rgb, how much sky they hide in a
vec4 Clouds(vec3 dir) {
    int steps = int(uScreenInfo.y + 0.5);
    if (uCloudCoverage <= 0.0 || uCloudDensity <= 0.0 || dir.y <= 0.01 || steps < 1 || uHasPanorama > 0.5) return vec4(0.0);
    float h = max(dir.y + uCloudShape.y, 0.05);
    float altitude = max(uCloudShape.z, 50.0);
    // Straight up is the same spot for every wind: the sheet slides, it never turns around the zenith.
    vec2 base = (dir.xz / h + uCamPos.xz / altitude) * uCloudShape.x * (altitude / 1000.0) * 2.4 + uCloudWind.xz * 2.4;
    // The layers shift against each other for depth, but never so far that they show as single sheets
    float lean = length(dir.xz) / h;
    vec2 slope = dir.xz / max(length(dir.xz), 0.001) * min(lean * 0.30, 0.17) * uCloudShape.x;
    vec2 toSun = uSunDir.xz / max(length(uSunDir.xz), 0.001) * clamp(length(uSunDir.xz) / max(uSunDir.y, 0.2), 0.35, 1.6) * uCloudShape.x * 0.17;
    // Fine shapes far away would only flicker
    bool fine = dir.y > 0.05 || uModes.x > 2.5;

    float hidden = 0.0;
    vec3 light = vec3(0.0);
    float mu = dot(dir, uSunDir);
    float silver = HenyeyGreenstein(mu, 0.82) * 0.55 + HenyeyGreenstein(mu, 0.45) * 0.45;
    vec3 sun = uSunColor * uSunIntensity;
    float day = 0.06 + 0.94 * clamp(Luma(sun), 0.0, 1.6);
    float soft = max(0.03, uCloudSoftness * 1.9);
    for (int i = 0; i < steps; ++i) {
        float height = (float(i) + 0.35 + 0.3 * ScreenNoise()) / float(steps);
        vec2 uv = base + slope * height;
        float d = CloudAt(uv, height, fine);
        if (d <= 0.0) continue;
        // Second look towards the sun: is there more cloud in the way of its light than here?
        float ahead = CloudAt(uv + toSun, min(height + 0.12, 1.0), uModes.x > 1.5 && fine);
        float relief = clamp(0.60 + (d - ahead) * 4.6 * min(uCloudShadowStrength, 2.0), 0.0, 1.0);
        float through = exp(-max(d + 0.5 * ahead, 0.0) * 2.6 * uCloudShadowStrength); // Thick parts are dark below
        float lit = relief * (0.22 + 0.78 * through) + 0.10 * height;
        vec3 c = mix(uCloudShadowColor * (0.24 + 0.30 * day), uCloudColor * (0.28 + 0.86 * day), clamp(lit * 1.12, 0.0, 1.0));
        float a = smoothstep(0.0, soft, d);
        c += sun * silver * uCloudSilverLining * (1.0 - smoothstep(0.0, 0.22, d)) * 1.7;
        a = 1.0 - exp(-a * uCloudDensity * 11.0 / float(steps));
        light += (1.0 - hidden) * a * c;
        hidden += (1.0 - hidden) * a;
        if (hidden > 0.97) break;
    }
    if (hidden <= 0.0) return vec4(0.0);
    // Far clouds sink into the haze instead of ending in a hard line
    float near = 1.0 - exp(-max(dir.y - 0.01, 0.0) * 9.0);
    vec3 hazy = mix(SkyColor(dir) * hidden, light, 0.25 + 0.75 * near);
    return vec4(hazy, hidden) * near;
}

vec3 SkyWithClouds(vec3 dir) {
    vec4 c = Clouds(dir);
    return SkyColor(dir) * (1.0 - c.a) + c.rgb;
}

// Reflections of the live sky, clouds, sun glow and ground, blurred by roughness
vec3 Reflection(vec3 dir, float roughness) {
    float r = clamp(roughness, 0.0, 1.0);
    vec3 blurred = textureLod(uEnvCube, dir, sqrt(r) * 5.0 * smoothstep(0.0, 0.10, r)).rgb;
    if (uModes.x > 2.5 && r < 0.12) blurred = mix(SkyWithClouds(dir), blurred, smoothstep(0.05, 0.12, r));
    return blurred * uEnvironmentIntensity;
}

)GLSL" R"GLSL(// ------------------------------------------------------------ shadows ---

const vec2 kPoisson[9] = vec2[9](vec2(0.0), vec2(-0.71, -0.31), vec2(0.17, -0.82), vec2(0.78, -0.30), vec2(0.54, 0.55),
                                vec2(-0.18, 0.77), vec2(-0.80, 0.42), vec2(-0.33, -0.42), vec2(0.36, 0.05));

// How far the sun's edge blurs here: sharp where things touch, soft far below them. In texture units.
// 0: nothing in the way at all. Negative: all of it is in the way.
float Penumbra(int cascade, vec3 at, mat2 turn, float texel, float size) {
    float sum = 0.0, count = 0.0;
    for (int i = 0; i < 6; ++i) {
        float z = textureLod(uShadowDepth, vec3(at.xy + turn * kPoisson[i] * size * 6.0, float(cascade)), 0.0).r;
        if (z < at.z) { sum += z; count += 1.0; }
    }
    if (count < 0.5) return 0.0;
    if (count > 5.5) return -1.0;
    mat4 m = uCascadeMatrix[cascade];
    float gap = (at.z - sum / count) * 2.0 / max(length(vec3(m[0][2], m[1][2], m[2][2])), 0.00001);
    return clamp(gap * 0.030 * uSurfaceBoost.z / texel, 0.8, 7.0) * size;
}

float CascadeShadow(int cascade, vec3 worldPos, vec3 normal, mat2 turn) {
    float texel = cascade == 0 ? uCascadeInfo.z : uCascadeTexelFar;
    float slope = 1.0 - clamp(dot(normal, uSunDir), 0.0, 1.0);
    vec3 moved = worldPos + normal * texel * (0.6 + 2.2 * slope) + uSunDir * texel * 0.5;
    vec4 p = uCascadeMatrix[cascade] * vec4(moved, 1.0);
    vec3 at = p.xyz * 0.5 + 0.5;
    if (any(lessThan(at, vec3(0.0))) || any(greaterThan(at, vec3(1.0)))) return 1.0;
    at.z -= uShadowBias;
    float size = 1.0 / float(textureSize(uShadowMap, 0).x);
    float radius = size * (0.6 + 1.3 * uSurfaceBoost.z);
    if (uModes.x < 1.5) { // Low: four soft taps
        float sum = 0.0;
        for (int i = 1; i < 5; ++i) sum += texture(uShadowMap, vec4(at.xy + turn * kPoisson[i] * radius, float(cascade), at.z));
        return sum * 0.25;
    }
    if (uModes.x > 2.5 && cascade == 0) {
        radius = Penumbra(cascade, at, turn, texel, size);
        if (radius <= 0.0) return radius < 0.0 ? 0.0 : 1.0;
    }
    // Most pixels are either in the sun or in shadow. Four taps far out tell, the rest is for edges.
    float sum = 0.0;
    for (int i = 1; i < 5; ++i) sum += texture(uShadowMap, vec4(at.xy + turn * kPoisson[i] * radius, float(cascade), at.z));
    if (sum < 0.001 || sum > 3.999) return sum * 0.25;
    sum += texture(uShadowMap, vec4(at.xy, float(cascade), at.z));
    for (int i = 5; i < 9; ++i) sum += texture(uShadowMap, vec4(at.xy + turn * kPoisson[i] * radius, float(cascade), at.z));
    return sum / 9.0;
}

float SunShadow(vec3 worldPos, vec3 normal) {
    int count = int(uModes.y + 0.5);
    if (count == 0 || uSunIntensity <= 0.0) return 1.0;
    if (uShadingBlend < 0.01 && dot(normal, uSunDir) < -0.02) return 0.0; // Turned away: dark anyway
    float depth = -(uView * vec4(worldPos, 1.0)).z;
    if (depth >= uCascadeInfo.y) return 1.0;
    float a = ScreenNoise() * 2.0 * PI, s = sin(a), c = cos(a);
    mat2 turn = mat2(c, s, -s, c);
    float split = uCascadeInfo.x, seam = split * 0.14;
    float shadow;
    if (count == 1 || depth < split - seam) shadow = CascadeShadow(0, worldPos, normal, turn);
    else if (depth > split) shadow = CascadeShadow(1, worldPos, normal, turn);
    else shadow = mix(CascadeShadow(0, worldPos, normal, turn), CascadeShadow(1, worldPos, normal, turn), smoothstep(split - seam, split, depth));
    float end = count == 1 ? split : uCascadeInfo.y;
    return mix(shadow, 1.0, smoothstep(end * 0.85, end, depth));
}

// ----------------------------------------------------------- surfaces ---

// What the screen shows in this surface's mirror direction, found by its pass. Alpha 0: only the sky.
vec4 gNearby = vec4(0.0);
float MirrorSharp(float roughness) { return 1.0 - smoothstep(0.10, 0.34, roughness); }

struct SurfaceData {
    vec3  albedo;
    float roughness;
    vec3  normal;
    float metallic;
    float clearcoat;
    float clearcoatRoughness;
    float ior;
    float iridescence;
    vec3  emissive;
    float specular;   // Multiplies every reflection of this surface
    float ao;
    float caustics;   // 0 or 1: does moving water light fall on it
    float through;    // Sunlight shining through thin leaves
};

SurfaceData NewSurface(vec3 albedo, vec3 normal) {
    return SurfaceData(albedo, 0.5, normal, 0.0, 0.0, 0.1, 1.5, 0.0, vec3(0.0), 1.0, 1.0, 1.0, 0.0);
}

float D_GGX(float ndh, float a) {
    float a2 = a * a, d = ndh * ndh * (a2 - 1.0) + 1.0;
    return a2 / (PI * d * d);
}
// Smith height-correlated visibility, already divided by 4 * ndl * ndv
float G_Smith(float ndl, float ndv, float a) {
    float a2 = a * a;
    float v = ndl * sqrt(ndv * ndv * (1.0 - a2) + a2);
    float l = ndv * sqrt(ndl * ndl * (1.0 - a2) + a2);
    return 0.5 / max(v + l, 0.00001);
}
float Pow5(float x) { float x2 = x * x; return x2 * x2 * x; }
vec3 F_Schlick(vec3 f0, float u) { return f0 + (1.0 - f0) * Pow5(1.0 - u); }
vec3 F_SchlickRoughness(vec3 f0, float u, float roughness) {
    return f0 + (max(vec3(1.0 - roughness), f0) - f0) * Pow5(1.0 - u);
}
// Split-sum environment BRDF without a lookup texture (Karis)
vec2 EnvironmentBrdf(float roughness, float ndv) {
    const vec4 c0 = vec4(-1.0, -0.0275, -0.572, 0.022), c1 = vec4(1.0, 0.0425, 1.04, -0.04);
    vec4 r = roughness * c0 + c1;
    float a004 = min(r.x * r.x, exp2(-9.28 * ndv)) * r.x + r.y;
    return vec2(-1.04, 1.04) * a004 + r.zw;
}
// Colors of a soap film: the path through it grows with the viewing angle
vec3 ThinFilm(float ndv, float thickness) {
    float path = thickness * sqrt(max(0.0, 1.0 - (1.0 - ndv * ndv) / 1.77));
    return 0.5 + 0.5 * cos(path * vec3(6.2, 7.4, 8.8) + vec3(0.0, 2.09, 4.19));
}

float Triplanar(float channelX, float channelY, float channelZ, vec3 w) { return channelX * w.x + channelY * w.y + channelZ * w.z; }

// Small bumps and uneven roughness from world-space noise on all three sides
void MicroDetail(inout SurfaceData s, vec3 worldPos, float scale, float bump, float roughness) {
    if (uModes.x < 0.5 || (bump <= 0.0 && roughness <= 0.0)) return;
    float fade = 1.0 - smoothstep(25.0, 70.0, EyeDepth(gl_FragCoord.z));
    if (fade <= 0.0) return;
    vec3 n = s.normal, w = pow(abs(n), vec3(4.0));
    w /= w.x + w.y + w.z;
    vec3 p = worldPos * scale;
    vec4 x = texture(uDetail, p.zy), y = texture(uDetail, p.xz), z = texture(uDetail, p.xy);
    vec3 slope = vec3(0.0, x.y - 0.5, x.x - 0.5) * w.x + vec3(y.x - 0.5, 0.0, y.y - 0.5) * w.y + vec3(z.x - 0.5, z.y - 0.5, 0.0) * w.z;
    s.normal = normalize(n + (slope - n * dot(slope, n)) * bump * 2.0 * fade);
    float grain = Triplanar(x.b, y.b, z.b, w) - 0.5;
    s.roughness = clamp(s.roughness * (1.0 + grain * 2.0 * roughness * fade), 0.02, 1.0);
}

// Damp ground around Terrain water: darker, smooth and coated
void ApplyShoreline(inout SurfaceData s, vec3 worldPos) {
    if (uWetEnabled < 0.5) return;
    float edge = (texture(uDetail, worldPos.xz * 0.06).b - 0.5) * 0.7;
    float y = worldPos.y - uScreenInfo.z + edge;
    float wet = smoothstep(-0.5, -0.2, y) * (1.0 - smoothstep(0.35, 1.2, y));
    s.albedo *= mix(1.0, 0.62, wet);
    s.roughness = mix(s.roughness, 0.12, wet);
    s.clearcoat = mix(s.clearcoat, 0.85, wet);
    s.clearcoatRoughness = mix(s.clearcoatRoughness, 0.06, wet);
    s.normal = normalize(mix(s.normal, vec3(0.0, 1.0, 0.0), wet * 0.35));
}

)GLSL" R"GLSL(// ------------------------------------------------------- water light ---

vec2 WaterCurrent(vec2 p, float t, vec2 dx, vec2 dy) {
    vec2 a = textureGrad(uWaterNoise, p * 0.61 + t * vec2(0.048, -0.032), dx * 0.61, dy * 0.61).rg - 0.5;
    if (uModes.x < 0.5) return a;
    vec2 b = textureGrad(uWaterNoise, p.yx * 1.07 + t * vec2(-0.035, 0.041), dx.yx * 1.07, dy.yx * 1.07).gr - 0.5;
    return a + 0.58 * b;
}
vec2 CausticsUv(vec3 worldPos) {
    vec3 ray = refract(-uSunDir, vec3(0.0, 1.0, 0.0), 1.0 / max(1.01, uWaterIOR));
    return (worldPos.xz + worldPos.y * ray.xz / max(0.1, -ray.y)) * uCausticsShape.x * 0.094;
}
vec3 Caustics(vec3 worldPos, vec3 normal, float sunVisible) {
    vec2 uv = CausticsUv(worldPos), dx = dFdx(uv), dy = dFdy(uv);
    if (uCausticsIntensity <= 0.0 || uSunIntensity <= 0.0 || uSunDir.y <= 0.0 || worldPos.y > uCausticsShape.z) return vec3(0.0);
    float t = uTime * uCausticsShape.y;
    vec2 flow = WaterCurrent(uv, t, dx, dy);
    vec2 q = uv + 0.061 * flow + t * vec2(-0.011, 0.008);
    vec4 ray = textureGrad(uWaterNoise, q, dx, dy);
    vec3 core = vec3(ray.b);
    if (uModes.x > 2.5) { // Slight rainbow along the refracting slope
        vec2 split = flow * 0.0038;
        core.r = textureGrad(uWaterNoise, q - split, dx, dy).b;
        core.b = textureGrad(uWaterNoise, q + split, dx, dy).b;
    }
    vec3 light = 3.05 * core + 0.16 * ray.a;
    if (uModes.x > 1.5) {
        mat2 crossing = mat2(1.04, 0.77, -0.77, 1.04);
        vec4 other = textureGrad(uWaterNoise, crossing * uv - 0.05 * flow.yx + t * vec2(0.017, 0.012), crossing * dx, crossing * dy);
        float focus = smoothstep(-0.28, 0.28, flow.x - flow.y);
        light *= 0.57 + 0.58 * focus;
        light += other.b * (1.45 - 1.22 * focus + 1.18 * ray.a) + 0.06 * other.a;
    }
    light *= clamp(1.0 + 0.87 * flow.x - 0.54 * flow.y, 0.5, 1.6);
    vec3 down = refract(-uSunDir, vec3(0.0, 1.0, 0.0), 1.0 / max(1.01, uWaterIOR));
    float edge = smoothstep(0.0, 0.35, uCausticsShape.z - worldPos.y);
    return uCausticsColor * uCausticsIntensity * light * sunVisible * (0.12 + 0.88 * max(dot(normal, -down), 0.0))
         * min(uSunIntensity, 2.0) * smoothstep(0.0, 0.09, uSunDir.y) * edge;
}

)GLSL" R"GLSL(// ------------------------------------------------------------ shading ---

float LampVisible(vec3 origin, vec3 segment) {
    for (int i = 0; i < uLightCounts.y; ++i) {
        vec3 p = (uBlockers[i] * vec4(origin, 1.0)).xyz, d = mat3(uBlockers[i]) * segment;
        vec3 inv = mix(vec3(-1.0), vec3(1.0), step(vec3(0.0), d)) / max(abs(d), vec3(0.000001));
        vec3 a = (-0.5 - p) * inv, b = (0.5 - p) * inv, lo = min(a, b), hi = max(a, b);
        float from = max(lo.x, max(lo.y, lo.z)), to = min(hi.x, min(hi.y, hi.z));
        if (from > 0.0 && from < 0.999 && from < to) return 0.0;
    }
    return 1.0;
}

struct Shading { vec3 V; float ndv; float a; float coatA; vec3 f0; vec3 diffuse; float tightness; };

// One light. `radiance` already includes distance; `wrap` widens the diffuse part.
void OneLight(SurfaceData s, Shading k, vec3 L, vec3 radiance, float shadow, float wrap, inout vec3 body, inout vec3 shine) {
    vec3 H = normalize(L + k.V);
    float raw = dot(s.normal, L);
    float ndl = clamp(raw, 0.0, 1.0), ndh = clamp(dot(s.normal, H), 0.0, 1.0), ldh = clamp(dot(L, H), 0.0, 1.0);

    // From smooth falloff to hard cel bands
    float shade = clamp((raw + wrap) / (1.0 + wrap), 0.0, 1.0) * shadow;
    if (uShadingBlend > 0.0) {
        // A little cel shading only firms up the falloff, all of it cuts clean bands
        float steps = max(uCelSteps - 1.0, 1.0), soft = mix(0.5, max(0.001, uCelSmoothness), uShadingBlend * uShadingBlend);
        float x = clamp(raw * 0.5 + 0.5, 0.0, 0.9999) * steps;
        x = min(x, mix(0.12, 1.0, shadow) * steps * 0.9999);
        float band = (floor(x) + smoothstep(0.5 - soft, 0.5 + soft, fract(x))) / steps;
        shade = mix(shade, band, uShadingBlend);
    }

    vec3 F = F_Schlick(k.f0, ldh);
    vec3 spec = F * D_GGX(ndh, k.a) * G_Smith(ndl, k.ndv, k.a) * ndl * shadow * k.tightness;
    if (uShadingBlend > 0.0) {
        float hard = Luma(spec);
        spec = mix(spec, F * min(hard, 6.0) * smoothstep(0.35, 0.40, hard), uShadingBlend * 0.9);
    }
    vec3 b = (1.0 - F) * k.diffuse / PI * shade;
    vec3 r = min(spec, vec3(40.0)) * s.specular * uSurfaceBoost.x;
    if (s.clearcoat > 0.0) {
        float fc = (0.04 + 0.96 * Pow5(1.0 - ldh)) * s.clearcoat;
        b *= 1.0 - fc;
        r = r * (1.0 - fc) + min(fc * D_GGX(ndh, k.coatA) * G_Smith(ndl, k.ndv, k.coatA) * ndl * shadow, 40.0) * uSurfaceBoost.x;
    }
    body += b * radiance;
    shine += r * radiance;
}

// Finished light of a surface in two parts: what comes out of it and what bounces off it.
// See-through surfaces fade only the first.
void ShadeParts(SurfaceData s, vec3 worldPos, out vec3 body, out vec3 shine) {
    body = shine = vec3(0.0);
    Shading k;
    vec3 N = s.normal;
    k.V = normalize(uCamPos - worldPos);
    k.ndv = clamp(abs(dot(N, k.V)), 0.001, 1.0);
    float roughness = clamp(s.roughness - uSurfaceBoost.y, 0.02, 1.0);
    // Bumps smaller than a pixel turn into roughness instead of sparkling
    vec3 nx = dFdx(N), ny = dFdy(N);
    float spread = min((dot(nx, nx) + dot(ny, ny)) * 0.5, 0.18);
    k.a = max(sqrt(roughness * roughness * roughness * roughness + spread * spread), 0.0016);
    float coatRoughness = clamp(s.clearcoatRoughness, 0.02, 1.0);
    k.coatA = max(coatRoughness * coatRoughness, 0.0016);

    float r0 = (1.0 - s.ior) / (1.0 + s.ior);
    vec3 film = vec3(1.0);
    k.f0 = mix(vec3(r0 * r0), s.albedo, s.metallic);
    if (s.iridescence > 0.0) {
        film = ThinFilm(k.ndv, 1.6 + 0.35 * sin(worldPos.y * 1.7 + worldPos.x * 1.1));
        k.f0 = mix(k.f0, clamp(film * mix(0.55, 1.0, s.metallic), 0.0, 1.0), s.iridescence * 0.75);
    }
    k.diffuse = s.albedo * (1.0 - s.metallic);
    // Grass, dirt, cloth: nothing left that could look like a coat of plastic
    k.tightness = mix(1.0 - smoothstep(0.62, 0.86, roughness), 1.0, s.metallic);

    float ao = s.ao;
    if (uScreenInfo.x > 0.5) ao *= texture(uAmbientOcclusion, gl_FragCoord.xy / uResolution).r;
    vec3 aoTint = mix(uAOColor * 0.6, vec3(1.0), ao);

    float shadow = mix(1.0, SunShadow(worldPos, N), uShadowStrength);
    // The sun is a disk, not a point: on a mirror it shows as one
    float sharp = k.a, sharpCoat = k.coatA;
    k.a = max(k.a, uSunShape.x * 0.12);
    k.coatA = max(k.coatA, uSunShape.x * 0.12);
    OneLight(s, k, uSunDir, uSunColor * uSunIntensity * PI, shadow, 0.0, body, shine);
    body += s.albedo * vec3(1.15, 1.25, 0.55) * uSunColor * uSunIntensity * (s.through * shadow);
    k.a = sharp;
    k.coatA = sharpCoat;

    // Soft light from sky and ground, tinted in the shade
    vec3 sky = mix(uGroundBounceColor, uSkyAmbientColor, 0.5 + 0.5 * N.y);
    sky = mix(vec3(Luma(sky)), sky, 0.62); // Light from everywhere is never as colorful as the sky itself
    // Without cel shading the light is the real sky around this normal, clouds and sunset included
    float real = 1.0 - smoothstep(0.0, 0.10, uShadingBlend);
    if (real > 0.0) sky = mix(sky, (textureLod(uEnvCube, N, 5.0).rgb * 0.8 + Luma(textureLod(uEnvCube, vec3(0.0, 1.0, 0.0), 5.0).rgb) * 0.2) * uEnvironmentIntensity, real);
    float shade = 1.0 - clamp(dot(N, uSunDir), 0.0, 1.0) * shadow;
    vec3 ambient = uAmbientColor + uBounceIntensity * sky + uWaterBounceColor * uWaterBounce * 0.5 + uShadowColor * 0.12 * shade;
    vec3 Fr = F_SchlickRoughness(k.f0, k.ndv, roughness);
    body += k.diffuse * (1.0 - Fr * k.tightness) * ambient * aoTint;

    // Reflections of the sky, and only as much as this material allows
    vec3 R = reflect(-k.V, N);
    float horizon = clamp(1.0 + dot(R, N), 0.0, 1.0);
    vec2 brdf = EnvironmentBrdf(roughness, k.ndv);
    vec3 strength = (k.f0 * brdf.x + brdf.y * mix(1.0, uFresnelBoost, 0.5)) * k.tightness * s.specular * uSurfaceBoost.x;
    strength *= 1.0 + k.f0 * (1.0 / max(brdf.x + brdf.y, 0.05) - 1.0) * s.metallic; // Rough metal keeps its brightness
    float specularAo = clamp(pow(k.ndv + ao, exp2(-16.0 * roughness - 1.0)) - 1.0 + ao, 0.0, 1.0);
    vec3 image = max(max(strength.r, strength.g), strength.b) > 0.0015 ? mix(Reflection(R, roughness), gNearby.rgb, gNearby.a * MirrorSharp(roughness)) : vec3(0.0);
    vec3 mirrored = image * strength * specularAo * horizon;
    if (s.clearcoat > 0.0) {
        float fc = (0.04 + 0.96 * Pow5(1.0 - k.ndv)) * s.clearcoat * uSurfaceBoost.x;
        body *= 1.0 - fc;
        shine *= 1.0 - fc * 0.5;
        mirrored = mirrored * (1.0 - fc) + mix(Reflection(R, coatRoughness), gNearby.rgb, gNearby.a * MirrorSharp(coatRoughness)) * fc * specularAo;
    }
    shine += mirrored;

    for (int i = 0; i < uLightCounts.x; ++i) {
        Lamp l = uLamps[i];
        vec3 delta = l.position.xyz - worldPos;
        if (l.color.a == 2.0) { // Area light: aim at its nearest point
            vec2 off = clamp(vec2(dot(-delta, l.axisX.xyz), dot(-delta, l.axisY.xyz)), -vec2(l.axisX.w, l.axisY.w), vec2(l.axisX.w, l.axisY.w));
            delta += off.x * l.axisX.xyz + off.y * l.axisY.xyz;
        }
        float dist = length(delta);
        if (dist >= l.position.w) continue;
        vec3 D = delta / max(dist, 0.0001);
        float reach = pow(max(0.0, 1.0 - dist / l.position.w), max(0.1, l.params.y));
        if (l.color.a == 1.0) reach *= smoothstep(l.cone.w, max(l.cone.w + 0.00001, l.params.x), dot(-D, l.cone.xyz));
        if (l.color.a == 2.0) reach *= max(0.0, dot(-D, l.cone.xyz));
        if (reach <= 0.0005) continue;
        if (l.params.z > 0.5) reach *= LampVisible(worldPos + N * 0.006, delta);
        float wrap = l.color.a == 3.0 ? clamp(l.axisX.w / max(0.01, dist), 0.0, 1.0) : 0.0;
        OneLight(s, k, D, l.color.rgb * reach * PI, 1.0, wrap, body, shine);
    }

    float rim = pow(1.0 - k.ndv, max(1.0, uRimPower));
    shine += uRimColor * uRimStrength * rim * mix(0.12, 1.0, k.tightness) * (0.35 + 0.65 * shadow);
    if (s.caustics > 0.5) body += s.albedo * Caustics(worldPos, N, shadow);
    body += s.emissive;
}

vec3 ShadeSurface(SurfaceData s, vec3 worldPos) {
    vec3 body, shine;
    ShadeParts(s, worldPos, body, shine);
    return body + shine;
}

vec3 ApplyAtmosphere(vec3 c, vec3 worldPos) {
    vec3 toCamera = uCamPos - worldPos;
    float dist = length(toCamera);
    if (uFogShape.z > 0.0) {
        float h = max(0.0, uHeightFogY - worldPos.y);
        c = mix(c, uHeightFogColor, 1.0 - exp(-h * uFogShape.z * min(dist * 0.12, 1.0)));
    }
    if (uModes.z > 0.5) {
        float z = uFogShape.x * max(0.0, dist - uFogStart) / max(0.001, uFogEnd - uFogStart);
        float fog = uModes.z < 1.5 ? min(z, 1.0) : 1.0 - exp(-2.6 * (uModes.z < 2.5 ? z : z * z));
        vec3 glow = uSunScatterColor * uSunIntensity * pow(max(dot(-toCamera / max(dist, 0.001), uSunDir), 0.0), uFogShape.y);
        c = mix(c, uFogColor + glow, fog);
    }
    if (uUnderwaterDensity > 0.0) c = mix(uUnderwaterColor, c, exp(-uAbsorption * uUnderwaterDensity * dist));
    return c;
}
)GLSL";

// GLSL text only, used by VfxRender.cpp. Cut in pieces because MSVC limits one literal to 16 KB.

// The outputs vUV, vColor, vAge01, vDissolve, vSeed and vWorldPos are what custom .frag files read.
// The uniforms avoid the names in shaderlib::Blocks(), because a program must not declare those twice.
const char* const kVfxVertexOutputs = R"GLSL(
out vec2 vUV;
out vec4 vColor;     // Linear light, brightness already in it
out float vAge01;
out float vDissolve;
out float vSeed;
out vec3 vWorldPos;
out vec3 vNormal;
out vec3 vAxisX;     // Directions of U and V in the world
out vec3 vAxisY;
out vec3 vNextUV;    // Next flipbook picture and how much of it
uniform mat4 uVfxViewProj;
uniform vec3 uVfxEye;
)GLSL";

const char* const kVfxInstancedVert = R"GLSL(
layout (location = 0) in vec3 aPos;
layout (location = 1) in vec3 aNormal;
layout (location = 2) in vec2 aUV;
layout (location = 3) in vec4 iPosAge;
layout (location = 4) in vec4 iVelSeed;
layout (location = 5) in vec4 iRotFrame;
layout (location = 6) in vec4 iColor;
layout (location = 7) in vec4 iScaleDissolve;

uniform vec3  uVfxRight;
uniform vec3  uVfxUp;
uniform int   uVfxKind;      // 0 camera-facing sprite, 1 velocity-stretched sprite, 2 lying sprite, 3 mesh, 4 mesh along its velocity, 5 ring
uniform int   uVfxAligned;   // The rotation came from a surface normal
uniform float uVfxStretch;
uniform vec2  uVfxRing;      // Inner ratio, height
uniform ivec2 uVfxFlipbook;  // Columns, rows
uniform int   uVfxFlipBlend;

mat3 RotX(float a) { float c = cos(a), s = sin(a); return mat3(1, 0, 0, 0, c, s, 0, -s, c); }
mat3 RotY(float a) { float c = cos(a), s = sin(a); return mat3(c, 0, -s, 0, 1, 0, s, 0, c); }
mat3 RotZ(float a) { float c = cos(a), s = sin(a); return mat3(c, s, 0, -s, c, 0, 0, 0, 1); }
mat3 Rotation(vec3 r) { return uVfxAligned != 0 ? RotX(r.x) * RotZ(r.z) * RotY(r.y) : RotX(r.x) * RotY(r.y) * RotZ(r.z); }

vec2 Tile(vec2 uv, float frame) { // First picture at the top left
    int total = uVfxFlipbook.x * uVfxFlipbook.y, f = int(mod(floor(frame), float(total)));
    return (vec2(f % uVfxFlipbook.x, uVfxFlipbook.y - 1 - f / uVfxFlipbook.x) + uv) / vec2(uVfxFlipbook);
}

void main() {
    vec3 at = iPosAge.xyz, scale = iScaleDissolve.xyz;
    vUV = aUV;
    vNextUV = vec3(aUV, 0.0);
    if (uVfxKind <= 2) {
        vec3 right = uVfxRight, up = uVfxUp;
        vec2 size = scale.xy;
        float speed = length(iVelSeed.xyz);
        vec3 side = cross(normalize(uVfxEye - at), iVelSeed.xyz);
        if (uVfxKind == 2) {
            mat3 turn = Rotation(iRotFrame.xyz);
            right = turn[0];
            up = -turn[2];
        } else if (uVfxKind == 1 && speed > 0.05 && dot(side, side) > 0.000001) {
            right = normalize(side);
            up = iVelSeed.xyz / speed;
            size *= vec2(0.48, 1.0 + speed * uVfxStretch);
        } else {
            float c = cos(iRotFrame.z), s = sin(iRotFrame.z);
            right = uVfxRight * c + uVfxUp * s;
            up = uVfxUp * c - uVfxRight * s;
        }
        vWorldPos = at + right * (aPos.x * size.x) + up * (aPos.y * size.y);
        vNormal = normalize(cross(right, up));
        vAxisX = right;
        vAxisY = up;
        if (uVfxFlipbook.x * uVfxFlipbook.y > 1) {
            vUV = Tile(aUV, iRotFrame.w);
            vNextUV = vec3(Tile(aUV, iRotFrame.w + 1.0), uVfxFlipBlend != 0 ? fract(iRotFrame.w) : 0.0);
        }
    } else {
        mat3 turn = Rotation(iRotFrame.xyz);
        vec3 local = aPos, normal = aNormal;
        if (uVfxKind == 5) { // aPos.xz is on the unit circle, V is 0 at the inner and 1 at the outer edge
            float wide = mix(uVfxRing.x, 1.0, aUV.y);
            local = vec3(aPos.x * wide, (1.0 - aUV.y) * uVfxRing.y, aPos.z * wide);
            normal = normalize(vec3(aPos.x * uVfxRing.y, 1.0 - uVfxRing.x + 0.0001, aPos.z * uVfxRing.y));
            vAxisX = turn * vec3(-aPos.z, 0.0, aPos.x);
        } else {
            float speed = length(iVelSeed.xyz);
            if (uVfxKind == 4 && speed > 0.02) {
                vec3 along = iVelSeed.xyz / speed, x = normalize(cross(abs(along.y) < 0.99 ? vec3(0, 1, 0) : vec3(1, 0, 0), along));
                turn = mat3(x, along, cross(x, along)) * RotY(iRotFrame.y);
                scale.y *= 1.0 + speed * uVfxStretch;
            }
            vAxisX = turn[0];
        }
        vWorldPos = at + turn * (local * scale);
        vNormal = normalize(turn * (normal / max(abs(scale), vec3(0.0001))));
        vAxisY = cross(vNormal, vAxisX);
    }
    vColor = iColor;
    vAge01 = iPosAge.w;
    vDissolve = iScaleDissolve.w;
    vSeed = iVelSeed.w;
    gl_Position = uVfxViewProj * vec4(vWorldPos, 1.0);
}
)GLSL";

// Ribbons and beams, built on the CPU
const char* const kVfxStripVert = R"GLSL(
layout (location = 0) in vec3 aPos;
layout (location = 1) in vec2 aUV;
layout (location = 2) in vec4 aColor;
layout (location = 3) in vec3 aAgeDissolveSeed;
layout (location = 4) in vec3 aSide;

void main() {
    vUV = aUV;
    vNextUV = vec3(aUV, 0.0);
    vColor = aColor;
    vAge01 = aAgeDissolveSeed.x;
    vDissolve = aAgeDissolveSeed.y;
    vSeed = aAgeDissolveSeed.z;
    vWorldPos = aPos;
    vAxisY = aSide;
    vNormal = normalize(uVfxEye - aPos);
    vAxisX = cross(vAxisY, vNormal);
    gl_Position = uVfxViewProj * vec4(aPos, 1.0);
}
)GLSL";

// Follows shaderlib::Blocks() + Surface(). VFX_LIT is 0 or 1.
const char* const kVfxFrag = R"GLSL(
layout (location = 0) out vec4 FragColor;

in vec2 vUV;
in vec4 vColor;
in float vAge01;
in float vDissolve;
in float vSeed;
in vec3 vWorldPos;
in vec3 vNormal;
in vec3 vAxisX;
in vec3 vAxisY;
in vec3 vNextUV;

uniform sampler2D uMainTex;
uniform sampler2D uDepthTex;
uniform sampler2D uNoiseTex;
uniform sampler2D uDistortionTex;
uniform sampler2D uRampTex;
uniform sampler2D uSceneTex;
uniform ivec4 uHasTex;       // Main, noise, distortion, ramp
uniform vec2  uInvViewport;
uniform vec2  uDepthShape;   // projection[2][2] and [3][2]
uniform float uSoftFade;
uniform vec2  uUvScroll;
uniform vec2  uUvTile;
uniform int   uPolar;
uniform vec3  uNoiseShape;   // Scroll, scale
uniform float uVfxTime;
uniform int   uRendererMode;
uniform int   uProceduralShape;
uniform int   uDissolveEnabled;
uniform float uDissolveEdgeWidth;
uniform vec3  uDissolveEdgeColor;
uniform float uDistortion;
uniform int   uBlend;
uniform vec4  uMaterial;     // Roughness, metallic, iridescence, glow
uniform float uCullBack;
uniform vec4  uTint;         // The new color and how much of it, see vfx::Tint
uniform float uTintLeast;

float VfxHash(vec2 p) {
    p = fract(p * vec2(123.34, 456.21));
    p += dot(p, p + 45.32);
    return fract(p.x * p.y);
}
float VfxNoise(vec2 p) {
    vec2 i = floor(p), f = fract(p), u = f * f * (3.0 - 2.0 * f);
    return mix(mix(VfxHash(i), VfxHash(i + vec2(1, 0)), u.x), mix(VfxHash(i + vec2(0, 1)), VfxHash(i + vec2(1, 1)), u.x), u.y);
}
float VfxFbm(vec2 p) {
    float v = 0.0, a = 0.55;
    for (int i = 0; i < 3; ++i) {
        v += a * VfxNoise(p);
        p = mat2(1.66, 1.24, -1.24, 1.66) * p + vec2(13.7, 7.1);
        a *= 0.5;
    }
    return v;
}
// Changes the hue and leaves white-hot and gray parts alone, like vfx::Retint
vec3 Retint(vec3 c) {
    float high = max(c.r, max(c.g, c.b));
    if (uTint.a <= 0.0 || high < 0.00001) return c;
    float hot = clamp((min(c.r, c.g) - c.b) / high, 0.0, 1.0);
    float gray = 1.0 - (high - min(c.r, min(c.g, c.b))) / high * (1.0 - 0.35 * hot);
    float color = max(1.0 - gray * mix(1.0, gray, min(high, 1.0)), uTintLeast);
    return mix(c, high * mix(vec3(1.0), uTint.rgb, color), uTint.a);
}
float VfxEyeDepth(float z) { return uDepthShape.y / min(-0.000001, z * 2.0 - 1.0 + uDepthShape.x); }
float Line(float d, float width) { return 1.0 - smoothstep(width * 0.4, width, abs(d)); }

// Distance to the edges of a regular shape with `n` corners
float Polygon(vec2 c, float n, float size) {
    float a = atan(c.x, c.y), step = 2.0 * PI / n;
    return cos(floor(0.5 + a / step) * step - a) * length(c) - size;
}

// Without a MainTex. rgb is a tint (hot cores are brighter), a is coverage.
vec4 ProceduralSprite(vec2 uv, vec2 moved) {
    vec2 c = uv * 2.0 - 1.0;
    float r = length(c);
    if (uProceduralShape == 1) { // Spark
        float m = smoothstep(1.0, 0.0, length(vec2(c.x * 2.1, c.y)));
        return vec4(vec3(1.0 + 1.5 * m * m * m), m * m);
    }
    if (uProceduralShape == 2) return vec4(vec3(1.0), 1.0 - smoothstep(0.02, 0.17, abs(r - 0.78)));
    if (uProceduralShape == 3) { // Smoke puff, thinner towards its edge
        float n = VfxFbm(moved * 2.6 + vSeed * 17.0), fine = VfxFbm(moved * 6.0 - vSeed * 9.0);
        float m = smoothstep(1.0, 0.15, r + (n - 0.45) * 0.9 + (fine - 0.45) * 0.30);
        return vec4(vec3(0.72 + 0.56 * n), m);
    }
    if (uProceduralShape == 4) { // Star with four rays and a bright heart
        vec2 a = abs(c);
        float fade = max(0.0, 1.0 - r);
        float rays = exp(-26.0 * min(a.x, a.y)) * fade * fade;
        vec2 d = abs(mat2(0.7071, 0.7071, -0.7071, 0.7071) * c);
        rays += 0.35 * exp(-30.0 * min(d.x, d.y)) * pow(max(0.0, 1.0 - r * 1.9), 2.0);
        float heart = exp(-22.0 * r * r);
        return vec4(vec3(1.0 + heart), clamp(rays + 0.9 * heart + 0.12 * fade * fade * fade, 0.0, 1.0));
    }
    if (uProceduralShape == 5) return vec4(vec3(1.0), 1.0 - smoothstep(0.96, 1.0, r)); // Its rim is added later
    if (uProceduralShape == 6) { // Fire: tongues that rise and tear apart
        vec2 p = vec2(c.x, c.y * 0.8) * 1.5 + vSeed * 23.0;
        float n = VfxFbm(p + vec2(0.0, -uVfxTime * 1.7) + 0.7 * VfxNoise(p * 1.7 - uVfxTime));
        float m = 1.0 - r - (1.0 - n) * (0.35 + 0.55 * vAge01);
        float body = smoothstep(0.0, 0.34, m), hot = smoothstep(0.04, 0.55, m);
        return vec4(mix(vec3(0.85, 0.50, 0.30), vec3(1.6, 1.45, 1.2), hot), body * (0.55 + 0.45 * body));
    }
    if (uProceduralShape == 11) { // One flame: wide below, its tip sways and frays
        float y = uv.y, t = uVfxTime, sway = VfxNoise(vec2(vSeed * 31.0, y * 1.3 - t * 1.6)) - 0.5;
        float x = c.x + sway * 1.1 * y * y;
        float wide = 0.92 * sqrt(clamp(y * 4.5, 0.0, 1.0)) * pow(max(1.0 - y, 0.0), 0.72);
        float n = VfxFbm(vec2(x * 1.9, y * 1.5 - t * 1.5) + vSeed * 23.0);
        float m = 1.0 - abs(x) / max(wide, 0.03) - (1.0 - n) * (0.20 + 0.95 * y + 0.5 * vAge01);
        float body = smoothstep(0.0, 0.60, m), hot = smoothstep(0.10, 0.95, m) * (1.0 - 0.65 * y);
        return vec4(mix(vec3(0.95, 0.55, 0.32), vec3(1.7, 1.5, 1.2), hot), body);
    }
    if (uProceduralShape == 7) { // Magic circle
        c *= 1.14;
        r *= 1.14;
        float a = atan(c.y, c.x), t = uVfxTime * 0.35, w = 0.018 + fwidth(r) * 1.2;
        mat2 turn = mat2(cos(t), sin(t), -sin(t), cos(t));
        float m = Line(r - 0.95, w) + Line(r - 0.88, w * 0.6) + Line(r - 0.62, w * 0.8);
        m += Line(Polygon(turn * c, 3.0, 0.31), w * 0.8) + Line(Polygon(-(turn * c), 3.0, 0.31), w * 0.8);
        float cell = (a / (2.0 * PI) + t * 0.2) * 24.0, id = floor(cell);
        vec2 g = vec2(fract(cell) - 0.5, (r - 0.75) / 0.09);
        float glyph = max(Line(g.x + 0.22 * (VfxHash(vec2(id, 3.0)) - 0.5), 0.11), Line(g.y - (VfxHash(vec2(id, 5.0)) - 0.5) * 1.2, 0.28));
        m += glyph * step(abs(g.x), 0.34) * step(abs(g.y), 1.0);
        float glow = (0.16 * exp(-9.0 * abs(r - 0.9)) + 0.05 * smoothstep(1.0, 0.0, r)) * (1.0 - smoothstep(0.95, 1.14, r));
        return vec4(vec3(1.0), clamp(m, 0.0, 1.0) * (1.0 - smoothstep(0.98, 1.02, r)) + glow);
    }
    if (uProceduralShape == 8) { // Swirl
        float a = atan(c.y, c.x), n = VfxNoise(vec2(a * 2.0, r * 3.0) + vSeed * 9.0);
        float arms = 0.5 + 0.5 * sin(a * 3.0 - log(max(r, 0.02)) * 5.5 + n * 1.6);
        return vec4(vec3(1.0 + arms * arms * 0.6), pow(arms, 2.2) * smoothstep(1.0, 0.55, r) * smoothstep(0.02, 0.22, r));
    }
    if (uProceduralShape == 10) { // A light far out of focus: even inside, a little brighter at its rim
        float soft = 0.05 + fwidth(r);
        return vec4(vec3(1.0), (1.0 - smoothstep(1.0 - soft, 1.0, r)) * (0.70 + 0.30 * smoothstep(0.72, 0.93, r)));
    }
    if (uProceduralShape == 9) return vec4(vec3(1.0), 1.0 - smoothstep(1.0 - fwidth(r) * 1.5, 1.0, r));
    float m = max(0.0, 1.0 - r);
    return vec4(vec3(1.0 + 0.8 * m * m), min(m * m * m * 1.6, 1.0)); // Cubic, or bright ones would show their edge
}

// Noise coordinates around a ring, without a seam where it closes
vec2 AroundRing(vec2 uv, float detail) { return vec2(cos(uv.x * 2.0 * PI), sin(uv.x * 2.0 * PI)) * (detail + uv.y); }

vec4 ProceduralSurface(vec2 uv, vec2 moved) {
    if (uRendererMode == 2) { // Trail: hot spine, streaks along it
        float across = abs(uv.y * 2.0 - 1.0), core = smoothstep(1.0, 0.10, across);
        float streak = 0.62 + 0.38 * VfxNoise(vec2(moved.x * 3.0, moved.y * 9.0)) + 0.25 * VfxNoise(vec2(moved.x * 7.0, moved.y * 22.0));
        return vec4(vec3(1.0 + 1.2 * pow(core, 6.0)), core * min(streak, 1.0));
    }
    if (uRendererMode == 3) { // Shockwave: sharp outer edge, streaky inside
        float inner = smoothstep(0.0, 0.55, uv.y), outer = smoothstep(1.0, 0.86, uv.y);
        float n = VfxNoise(AroundRing(moved, 6.0) + vSeed * 7.0) * 0.6 + VfxNoise(AroundRing(moved, 15.0) * 1.4) * 0.4;
        float edge = smoothstep(0.62, 0.90, uv.y);
        return vec4(vec3(1.0 + 0.8 * edge), inner * inner * outer * mix(0.25 + 0.9 * n, 1.0, edge * 0.8));
    }
    if (uRendererMode == 4) { // Beam: thin white core in a wide glow
        float d = uv.y * 2.0 - 1.0, core = exp(-d * d * 90.0), glow = exp(-d * d * 9.0) * (1.0 - smoothstep(0.75, 1.0, abs(d)));
        return vec4(vec3(1.0) + 3.0 * core, clamp(core + glow * 0.42, 0.0, 1.0));
    }
    float energy = 0.74 + 0.26 * VfxNoise(moved * vec2(5.0, 9.0) + vSeed * 5.0);
    if (VFX_LIT == 1) return vec4(1.0);
    return uBlend == 1 ? vec4(vec3(energy), 1.0) : vec4(vec3(1.0), energy);
}
)GLSL";

const char* const kVfxFragMain = R"GLSL(
#if VFX_LIT
uniform vec2 uLit; // 1 = soft puff; cel shading, below 0 as the scene has it
uniform float uLitBrightness;

// Thick smoke: light wraps around it and shines through its thin parts
vec3 ShadePuff(vec3 albedo, vec3 N, float cover) {
    vec3 V = normalize(uCamPos - vWorldPos);
    float ndl = dot(N, uSunDir), wrap = clamp(ndl * 0.5 + 0.5, 0.0, 1.0);
    wrap = mix(wrap, smoothstep(0.42, 0.58, wrap) * 0.75 + 0.15, gCel);
    float shadow = uModes.x > 0.5 ? mix(1.0, SunShadow(vWorldPos, uSunDir), uShadowStrength) : 1.0;
    float through = pow(max(dot(-V, uSunDir), 0.0), 6.0) * (1.0 - cover) * 0.8;
    vec3 c = uSunColor * uSunIntensity * (wrap * wrap + through) * shadow;
    c += uAmbientColor + uBounceIntensity * mix(uGroundBounceColor, uSkyAmbientColor, 0.5 + 0.5 * N.y);
    for (int i = 0; i < uLightCounts.x; ++i) {
        vec3 to = uLamps[i].position.xyz - vWorldPos;
        float d = length(to);
        float reach = pow(max(0.0, 1.0 - d / max(uLamps[i].position.w, 0.001)), max(0.1, uLamps[i].params.y));
        if (uLamps[i].color.a == 1.0) reach *= smoothstep(uLamps[i].cone.w, max(uLamps[i].cone.w + 0.00001, uLamps[i].params.x), dot(-to / max(d, 0.001), uLamps[i].cone.xyz));
        c += uLamps[i].color.rgb * reach * (0.5 + 0.5 * dot(N, to / max(d, 0.001)));
    }
    return albedo * c;
}
#endif

void main() {
    if (uCullBack > 0.5 && !gl_FrontFacing) discard;
    vec2 uv = vUV;
    vec2 centered = vUV * 2.0 - 1.0;
    if (uPolar != 0) uv = vec2(atan(centered.y, centered.x) / (2.0 * PI) + 0.5, length(centered));
    vec2 noiseUv = uv * uNoiseShape.z + uNoiseShape.xy * uVfxTime;

    // What the distortion texture (or plain noise) does to the coordinates
    vec2 bend = vec2(0.0);
    if (uDistortion != 0.0) {
        if (uHasTex.z != 0) bend = texture(uDistortionTex, noiseUv).rg * 2.0 - 1.0;
        else {
            vec2 p = noiseUv * 5.0 + vSeed * 13.0 + vec2(0.0, -uVfxTime * 0.9);
            bend = vec2(VfxNoise(p), VfxNoise(p + 31.7)) * 2.0 - 1.0;
        }
    }
    vec2 warp = uBlend == 5 ? vec2(0.0) : bend * uDistortion;
    vec2 moved = uv * uUvTile + uUvScroll * uVfxTime + warp;

    vec4 tex;
    if (uHasTex.x != 0) {
        tex = texture(uMainTex, moved);
        if (vNextUV.z > 0.0) tex = mix(tex, texture(uMainTex, vNextUV.xy * uUvTile + uUvScroll * uVfxTime + warp), vNextUV.z);
    } else if (uRendererMode == 0) tex = ProceduralSprite(vUV + warp, moved);
    else tex = ProceduralSurface(vUV + vec2(0.0, warp.y), moved);

    vec4 color = vColor;
    if (uHasTex.w != 0) {
        float bright = dot(tex.rgb, vec3(0.2126, 0.7152, 0.0722)) * tex.a;
        tex.rgb = texture(uRampTex, vec2(clamp(bright, 0.01, 0.99), clamp(vAge01, 0.01, 0.99))).rgb;
    }
    vec3 rgb = Retint(color.rgb * tex.rgb);
    float alpha = color.a * tex.a;
    vec3 burn = vec3(0.0);

    if (uDissolveEnabled != 0 && vDissolve > 0.001) {
        float n;
        if (uHasTex.y != 0) n = texture(uNoiseTex, noiseUv).r;
        else {
            vec2 at = uv + uUvScroll * uVfxTime * 0.5;
            if (uRendererMode == 3) at = AroundRing(at * vec2(1.0, 0.5), 1.4);
            n = clamp(VfxFbm(at * 3.8 * uNoiseShape.z + uNoiseShape.xy * uVfxTime + vec2(vSeed * 17.3, vSeed * 9.1)), 0.0, 1.0);
        }
        float cut = clamp(vDissolve, 0.0, 1.0) * 1.03;
        float keep = smoothstep(cut - 0.03, cut + 0.03, n);
        float edge = keep * (1.0 - smoothstep(cut + uDissolveEdgeWidth * 0.4, cut + uDissolveEdgeWidth + 0.01, n));
        alpha *= keep;
        burn = uDissolveEdgeColor * uMaterial.w * 1.45 * edge;
        rgb *= 1.0 - edge;
    }

    bool ball = uRendererMode == 0 && uProceduralShape == 5 && uHasTex.x == 0;
    float r2 = min(dot(centered, centered), 1.0), bulge = sqrt(1.0 - r2);
    vec3 N = normalize(vNormal);
    if (uRendererMode == 0) N = normalize(vAxisX * centered.x + vAxisY * centered.y + vNormal * (bulge * (ball ? 1.0 : 1.4) + 0.05));
    else if (!gl_FrontFacing) N = -N;

    // Close to other surfaces and to the camera
    float eye = VfxEyeDepth(gl_FragCoord.z);
    vec2 screen = gl_FragCoord.xy * uInvViewport;
    if (uSoftFade > 0.001) alpha *= clamp((VfxEyeDepth(texture(uDepthTex, screen).r) - eye) / uSoftFade, 0.0, 1.0);
    if (uRendererMode == 0) alpha *= clamp((eye - 0.12) * 2.5, 0.0, 1.0);
    if (alpha < 0.003) discard;

    if (uBlend == 5) { // Heat haze
        vec2 push = ball ? -centered * r2 : bend;
        push *= uDistortion * alpha * vec2(uInvViewport.x / uInvViewport.y, 1.0) * clamp(6.0 / max(eye, 1.0), 0.15, 1.0);
        vec2 from = clamp(screen + push, uInvViewport, 1.0 - uInvViewport);
        if (VfxEyeDepth(texture(uDepthTex, from).r) < eye) from = screen; // Nothing in front may smear into it
        FragColor = vec4(texture(uSceneTex, from).rgb * mix(vec3(1.0), rgb, 0.35) + burn, clamp(alpha * 3.0, 0.0, 1.0));
        return;
    }

    vec3 light;
#if VFX_LIT
    // Colors above 1 are light of their own
    float over = max(max(rgb.r, rgb.g), max(rgb.b, 1.0));
    gCel = uLit.y < 0.0 ? SceneShadingBlend() : uLit.y;
    if (uLit.x > 0.5) {
        light = ShadePuff(rgb / over, N, alpha);
    } else {
        SurfaceData s = NewSurface(rgb / over, N);
        s.roughness = max(uMaterial.x, 0.121); // Smoother ones would march through the clouds for every pixel
        s.metallic = uMaterial.y;
        s.iridescence = uMaterial.z;
        s.caustics = 0.0;
        if (ball) { // A film: clear in the middle, mirror at the rim
            vec3 V = normalize(uCamPos - vWorldPos);
            float ndv = clamp(dot(N, V), 0.0, 1.0), rim = pow(1.0 - ndv, 2.6);
            vec3 film = mix(vec3(1.0), ThinFilm(ndv, 2.2 + 1.3 * VfxNoise(centered * 1.6 + vSeed * 11.0 + vec2(uVfxTime * 0.12, uVfxTime * 0.07)) + centered.y * 0.5), uMaterial.z);
            film = mix(film, dot(film, vec3(0.45)) * uTint.rgb, 0.6 * uTint.a); // Its highlights stay white
            vec3 sky = Reflection(reflect(-V, N), max(uMaterial.x, 0.121));
            vec3 back = Reflection(reflect(-V, normalize(N * vec3(-1.0, -1.0, -1.0) + 2.0 * V * ndv)), 0.2); // The far wall mirrors upside down
            float sheen = 0.05 + 0.95 * rim;
            vec3 H = normalize(V + uSunDir);
            float tight = mix(900.0, 40.0, sqrt(clamp(uMaterial.x, 0.0, 1.0)));
            float glint = pow(max(dot(N, H), 0.0), tight) + 0.35 * pow(max(dot(reflect(-N, vNormal), H), 0.0), tight * 0.4);
            // Little windows of light near the upper and the lower edge
            float window = smoothstep(0.10, 0.0, abs(length(centered - vec2(0.10, -0.12)) - 0.72)) * smoothstep(0.25, 0.95, dot(normalize(centered + 0.0001), vec2(-0.6, 0.8)));
            window += 0.5 * smoothstep(0.07, 0.0, abs(length(centered - vec2(-0.08, 0.10)) - 0.78)) * smoothstep(0.6, 1.0, dot(normalize(centered + 0.0001), vec2(0.6, -0.8)));
            light = (sky * sheen * 1.25 + back * rim * 0.45) * film * (rgb / over);
            light += film * rgb * rim * 0.30 * (uAmbientColor + uSkyAmbientColor * uBounceIntensity + uSunColor * uSunIntensity * 0.25);
            light += (min(glint * 5.0, 9.0) * uSunColor + window * 0.55 * max(sky, vec3(0.35))) * uSunIntensity;
            light = ApplyAtmosphere(light * uLitBrightness, vWorldPos) - ApplyAtmosphere(vec3(0.0), vWorldPos);
            float cover = clamp(0.03 + 0.42 * rim + 0.3 * window, 0.0, 1.0) * alpha;
            FragColor = uBlend == 2 ? vec4(light * alpha + burn * alpha, cover) : vec4(light / max(cover / max(alpha, 0.001), 0.08) + burn, cover);
            return;
        }
        light = ShadeSurface(s, vWorldPos);
    }
    light = light * uLitBrightness + rgb * uMaterial.w + burn;
#else
    if (ball) { // Glowing rim of a bubble or a force field
        float rim = pow(1.0 - bulge, 1.8);
        vec3 film = mix(vec3(1.0), 0.35 + 1.1 * ThinFilm(bulge, 2.2 + VfxNoise(centered * 1.5 + vSeed * 9.0)), uMaterial.z);
        rgb *= film;
        float glint = exp(-55.0 * dot(centered - vec2(-0.36, 0.42), centered - vec2(-0.36, 0.42))) + 0.5 * exp(-130.0 * dot(centered - vec2(0.42, -0.40), centered - vec2(0.42, -0.40)));
        rgb += glint * 1.6;
        alpha *= clamp(0.10 + rim + glint, 0.0, 1.0);
    }
    light = rgb * uMaterial.w + burn;
#endif

    // Fog takes light away and adds its own. Glow only gets weaker, or it would add fog twice.
    vec3 fog = ApplyAtmosphere(vec3(0.0), vWorldPos), clear = ApplyAtmosphere(vec3(1.0), vWorldPos) - fog;
    if (uBlend == 1) FragColor = vec4(light * clear + fog, alpha);
    else if (uBlend == 2) FragColor = vec4((light * clear + fog) * alpha, alpha);
    else if (uBlend == 3) {
        vec3 c = light * clear * alpha;
        FragColor = vec4(c, clamp(max(c.r, max(c.g, c.b)), 0.0, 1.0));
    } else if (uBlend == 4) FragColor = vec4(mix(vec3(1.0), clamp(light, 0.0, 1.0), alpha * clamp(Luma(clear), 0.0, 1.0)), 1.0);
    else FragColor = vec4(light * clear, alpha);
}
)GLSL";

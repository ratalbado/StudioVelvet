// GLSL of Vegetation.cpp
const char* const kPlantRandom = R"GLSL(
vec4 Rand(uint a, uint b, uint c) {
    uvec4 v = uvec4(a, b, c, a ^ (b << 7)) * 1664525u + 1013904223u;
    v += v.yzxy * v.wxyz; v ^= v >> 16u; v += v.yzxy * v.wxyz;
    return vec4(v) / 4294967295.0;
}
uniform vec2 uWind; // Direction times strength
// Gusts rolling over the land: -1 to 1
vec2 Wind(vec3 p) {
    vec2 dir = uWind;
    vec4 a = textureLod(uDetail, p.xz * 0.011 - dir * uTime * 0.035, 2.0), b = textureLod(uDetail, p.xz * 0.07 - dir * uTime * 0.11, 1.0);
    return dir * (a.r * 1.3 - 0.35) + (b.rg - 0.5) * 0.5 * length(dir);
}
)GLSL";

const char* const kGrassVert = R"GLSL(
layout (location = 0) in vec4 iPlace;
layout (location = 1) in vec4 iGround;
layout (location = 2) in vec4 iRoom;
layout (location = 3) in vec4 iColor;
layout (location = 4) in uvec2 iCovered;
layout (location = 5) in uvec2 iIds;
uniform int uCorners;  // Points per blade: pairs from the root up, then the tip
uniform int uKept;     // Blades that also exist in the next ring
uniform vec3 uRing;    // Where the others are gone, how thick they are, where all grass ends
out vec3 vWorldPos;
out vec3 vStill;       // Its color without the sun
out vec3 vSunny;       // What the sun adds
out vec4 vAlbedo;      // And how open the spot is
flat out uvec2 vIds;
void main() {
    int blade = gl_VertexID / uCorners, strip = gl_VertexID % uCorners;
    gl_Position = vec4(0.0, 0.0, 2.0, 1.0); // Outside the picture: not drawn
    vWorldPos = vStill = vSunny = vec3(0.0); vAlbedo = vec4(0.0);
    vIds = iIds;

    // Blades grow in tufts: those of one tuft share its height, its color and the way it falls
    const int kTufts = 40; // Per square meter
    uint seed = floatBitsToUint(iPlace.w);
    int tuft = blade % kTufts;
    vec4 r = Rand(seed, uint(blade), 2u), q = Rand(seed, uint(blade), 3u), k = Rand(seed, uint(tuft), 4u);
    float turn = r.y * 6.2831853, off = sqrt(r.z);
    vec2 out_ = vec2(cos(turn), sin(turn));
    vec2 at = fract(Rand(seed, 7u, 1u).xy + float(tuft + 1) * vec2(0.7548776662, 0.5698402909) + out_ * off * 0.13);
    ivec2 spot = ivec2(at * 8.0);
    int bit = spot.y * 8 + spot.x;
    if (((bit < 32 ? iCovered.x >> uint(bit) : iCovered.y >> uint(bit - 32)) & 1u) != 0u) return;
    if (any(lessThan(at, iRoom.xy)) || any(greaterThan(at, iRoom.zw))) return;

    vec3 root = vec3(iPlace.x + at.x, iPlace.z + dot(iGround.xy, at), iPlace.y + at.y), toEye = uCamPos - root;
    float away = length(toEye), stands = 1.0 - smoothstep(uRing.z * 0.62, uRing.z, away);
    vec4 patch_ = textureLod(uDetail, root.xz * 0.21, 0.0);
    float tall = iGround.z * (0.55 + 0.75 * r.x) * (0.55 + 0.75 * patch_.g) * (0.8 + 0.4 * k.x) * stands;
    if (blade >= uKept) tall *= 1.0 - smoothstep(uRing.x * 0.72, uRing.x, away);
    if (tall < 0.012) return;

    // An arch: straight out of the ground, then over to one side
    bool tip = strip == uCorners - 1;
    float t = tip ? 1.0 : float(strip / 2) * 2.0 / float(uCorners - 1);
    float side = tip ? 0.0 : float(strip & 1) * 2.0 - 1.0, fall = k.y * 6.2831853;
    vec2 lean = out_ * (0.15 + 0.55 * off) + vec2(cos(fall), sin(fall)) * 0.38 * k.z + (q.xw - 0.5) * 0.5 + Wind(root) * (0.35 + 0.35 * r.w);
    float reach = length(lean);
    vec3 up = vec3(0.0, 1.0, 0.0), knee = vec3(lean.x * 0.18, 0.62, lean.y * 0.18) * tall, end = vec3(lean.x, 1.0 - 0.38 * min(reach, 1.3), lean.y) * tall;
    vec3 p = root + knee * 2.0 * t * (1.0 - t) + end * t * t, along = normalize(knee * (1.0 - t) + (end - knee) * t + up * 0.0001);
    // Seen from its thin side a blade would vanish, and thinner than a pixel it would flicker
    vec3 across = vec3(-lean.y, 0.0, lean.x) / max(reach, 0.0001), wideSide = normalize(vec3(toEye.z + 0.0001, 0.0, -toEye.x));
    across = normalize(across + wideSide * (dot(across, wideSide) < 0.0 ? -0.6 : 0.6));
    float width = max(uRing.y * (0.7 + 0.6 * q.x), away * 2.3 / (uProjection[1][1] * uResolution.y));
    p += across * side * width * 0.5 * (0.70 + 0.90 * t - 1.25 * t * t);
    vec3 face = normalize(cross(across, along));
    if (dot(face, toEye) < 0.0) face = -face;
    vec3 ground = normalize(vec3(-iGround.x, 1.0, -iGround.y)), normal = normalize(mix(ground, face, 0.16 * t) + across * side * 0.16 * t); // Soft like the lawn as a whole

    // At its root a blade is the lawn it grows out of, see LawnShade. Up in the light it gets its own color.
    vec4 wide = textureLod(uDetail, root.xz * 0.013, 0.0), mid = textureLod(uDetail, root.xz * 0.11, 0.0);
    float far = smoothstep(uRing.z * 0.15, uRing.z * 0.6, away), own = smoothstep(0.0, 0.7, t), tone = (wide.r - 0.5) * 0.7 + (mid.g - 0.5) * 0.6 + ((q.y - 0.5) * 0.45 + (k.w - 0.5) * 0.35) * own;
    SurfaceData s = NewSurface(iColor.rgb, normal);
    s.albedo = GrassColor(s.albedo, iGround.w, tone, 0.75 + (0.42 - 0.24 * far) * own, 0.45 + (q.z * 0.62 - 0.45 + 0.25 * t) * own, wide, mid.r);
    s.albedo *= mix(mix(1.0, kGrassShade, GrassStands(away)), 1.0, own);
    s.ao = 0.86 + 0.14 * own;
    s.roughness = 0.88 - 0.16 * own;
    s.specular = 0.30;
    vec3 V = normalize(uCamPos - p);
    s.through = 0.41 * pow(clamp(dot(-V, uSunDir) * 0.5 + 0.5, 0.0, 1.0), 3.0) * (1.0 + (0.8 - 0.4 * far) * own) + 0.32 * own * max(dot(-face, uSunDir), 0.0);
    s.through *= GrassGlow(dot(ground, uSunDir));
    PlantLight(s, p, 0.10, vStill, vSunny); // The bumps of the lawn catch a low sun, and so do blades
    vAlbedo = vec4(s.albedo, s.ao);
    vWorldPos = p;
    gl_Position = uViewProj * vec4(p, 1.0);
}
)GLSL";

const char* const kGrassFrag = R"GLSL(
layout (location = 0) out vec4 FragColor;
layout (location = 1) out uint FragEntityID;
in vec3 vWorldPos;
in vec3 vStill;
in vec3 vSunny;
in vec4 vAlbedo;
flat in uvec2 vIds;
void main() {
    vec4 around = uScreenInfo.x > 0.5 ? texture(uAmbientOcclusion, gl_FragCoord.xy / uResolution) : vec4(0.0, 0.0, 0.0, 1.0);
    vec3 c = vStill * around.a + vAlbedo.rgb * around.rgb * uLook.y * vAlbedo.a + vSunny * PlantShadow(vWorldPos);
    if (vIds.y != 0u) c = mix(c, vec3(0.05, 0.45, 1.0), 0.24);
    FragColor = vec4(ApplyAtmosphere(c, vWorldPos), 1.0);
    FragEntityID = vIds.x;
}
)GLSL";

const char* const kLeafVert = R"GLSL(
uniform mat4 uModel;
uniform vec3 uPartSize;
uniform vec2 uLeaves;    // How many, how long
uniform vec2 uThin;      // Use every n-th leaf, bigger by this factor
uniform int uKind;
uniform uint uSeed;
#ifdef SHADOW
uniform mat4 uTarget;
#else
out vec3 vWorldPos;
out vec3 vStill;
out vec3 vSunny;
out vec2 vLeaf;          // Across, along
uniform vec4 uColor;     // Linear, macro variation
#endif

// Outline of half a leaf, from its stem to its tip
uniform int uCorners;    // Points per leaf: 10 for a round outline, 8 for leaves that look small
const vec2 kLeaf[4] = vec2[4](vec2(0.0, 0.0), vec2(0.90, 0.28), vec2(0.76, 0.64), vec2(0.0, 1.0));
const vec2 kRound[5] = vec2[5](vec2(0.0, 0.0), vec2(0.70, 0.13), vec2(1.0, 0.38), vec2(0.66, 0.71), vec2(0.0, 1.0));

void Spot(vec4 r, out vec3 p, out vec3 n) { // Somewhere on the unit shape
    if (uKind == 0) {
        float z = 1.0 - 2.0 * r.x, a = 6.2831853 * r.y, w = sqrt(max(0.0, 1.0 - z * z));
        n = vec3(w * cos(a), z, w * sin(a));
        p = n * 0.5;
    } else if (uKind == 2) {
        float a = 6.2831853 * r.y, caps = 0.5 * uPartSize.x / (0.5 * uPartSize.x + uPartSize.y);
        vec2 d = vec2(cos(a), sin(a));
        if (r.z < caps) { float s = r.w < 0.5 ? -1.0 : 1.0; p = vec3(d * 0.5 * sqrt(r.x), 0.5 * s).xzy; n = vec3(0.0, s, 0.0); }
        else { p = vec3(d.x * 0.5, r.x - 0.5, d.y * 0.5); n = vec3(d.x, 0.0, d.y); }
    } else {
        vec3 area = uPartSize.yzx * uPartSize.zxy;
        float pick = r.z * (area.x + area.y + area.z), s = r.w < 0.5 ? -0.5 : 0.5;
        vec2 f = r.xy - 0.5;
        if (pick < area.x) { p = vec3(s, f); n = vec3(s * 2.0, 0.0, 0.0); }
        else if (pick < area.x + area.y) { p = vec3(f.x, s, f.y); n = vec3(0.0, s * 2.0, 0.0); }
        else { p = vec3(f, s); n = vec3(0.0, 0.0, s * 2.0); }
        if (uKind == 3 && p.y > p.z) { p.y = p.z; n = vec3(0.0, 1.0, -1.0); }
    }
}
void main() {
    uint id = uint(float(gl_VertexID / uCorners) * uThin.x);
    vec4 r = Rand(id, uSeed, 1u), q = Rand(id, uSeed, 2u), w = Rand(id, uSeed, 3u);
    vec3 at, n;
    Spot(r, at, n);
    vec3 N = normalize(mat3(uModel) * (n / (uPartSize * uPartSize)));
    vec3 P = (uModel * vec4(at, 1.0)).xyz;
    // Twigs push the crown out in lumps, so its outline is never smooth
    vec3 m = at * uPartSize;
    float least = min(uPartSize.x, min(uPartSize.y, uPartSize.z)), size = uLeaves.y * uThin.y;
    float lump = textureLod(uDetail, vec2(m.x + m.z * 0.73, m.y - m.z * 0.61) * 0.20 + 0.13, 0.0).r + 0.5 * textureLod(uDetail, vec2(m.z - m.y * 0.4, m.x + m.y * 0.7) * 0.47, 0.0).g;
    float deep = q.x * q.x;
    float push = clamp((lump - 0.62) * 0.40, -0.05, 0.16) * min(least, 3.0) + (1.0 - deep) * size * 0.9 - size * 0.25;
    P += N * push;

    float a = r.w * 41.0 + q.y * 6.2831853;
    vec3 X = normalize(abs(N.y) < 0.95 ? cross(vec3(0.0, 1.0, 0.0), N) : vec3(1.0, 0.0, 0.0)), Y = cross(N, X);
    vec3 d = normalize((X * cos(a) + Y * sin(a)) * (0.55 + 0.6 * q.z) + N * (0.15 + 0.65 * q.w) + vec3(0.0, -0.30, 0.0));
    vec3 u = normalize(cross(N + (w.xyz - 0.5) * 0.9, d)), f = cross(d, u);
    if (dot(f, N) < 0.0) { f = -f; u = -u; }

    int corner = gl_VertexID % uCorners, half_ = corner * 2 / uCorners, point = corner % (uCorners / 2);
    vec2 c = uCorners > 8 ? kRound[point] : kLeaf[point];
    float s = half_ == 0 ? -1.0 : 1.0, scale = size * (0.62 + 0.75 * w.w) * clamp((uLeaves.x - float(id)) / (uLeaves.x * 0.15), 0.0, 1.0);
    vec2 wind = Wind(P) * 0.10;
    vec3 sway = vec3(wind.x, 0.3 * sin(uTime * 2.6 + r.x * 40.0) * length(wind), wind.y);
    vec3 p = P + (d * c.y + u * s * c.x * (0.27 + 0.10 * q.y) + f * (abs(c.x) * 0.13 - c.y * c.y * 0.22) + sway * c.y) * scale + sway * 0.12 * min(least, 2.0);
#ifdef SHADOW
    gl_Position = uTarget * vec4(p, 1.0);
#else
    vec3 face = normalize(f - u * s * 0.38 + d * c.y * 0.40);
    vLeaf = vec2(s * c.x, c.y);
    float outside = clamp((1.0 - deep) * 0.75 + (lump - 0.62) * 1.6 + 0.12, 0.0, 1.0), macro = uColor.a;
    vec4 wide = textureLod(uDetail, p.xz * 0.05 + p.y * 0.03, 0.0);
    vec3 color = GrassTinted(uColor.rgb) * 0.86;
    color *= 1.0 + macro * ((w.x - 0.5) * 0.75 + (wide.r - 0.5) * 0.5);
    color = mix(color, color * vec3(1.55, 1.18, 0.55), macro * smoothstep(0.62, 1.0, w.y) * 0.75); // Young, yellowish
    color = mix(color, color * vec3(0.72, 0.92, 0.95), macro * smoothstep(0.45, 0.0, w.y) * 0.6);  // Old, bluish
    if (q.z > 0.985) color = mix(color, vec3(0.20, 0.10, 0.03), macro);                            // A dead one here and there
    SurfaceData leaf = NewSurface(color, normalize(mix(face, N, 0.42)));
    leaf.ao = 0.16 + 0.84 * outside;
    leaf.roughness = 0.46 + 0.18 * w.x;
    leaf.specular = 0.45 * outside;
    vec3 V = normalize(uCamPos - p);
    leaf.through = (0.12 + 0.42 * outside) * (0.2 + 0.8 * pow(clamp(dot(-V, uSunDir) * 0.5 + 0.5, 0.0, 1.0), 2.0));
    PlantLight(leaf, p, 0.0, vStill, vSunny);
    vWorldPos = p;
    gl_Position = uViewProj * vec4(p, 1.0);
#endif
}
)GLSL";

const char* const kLeafFrag = R"GLSL(
layout (location = 0) out vec4 FragColor;
layout (location = 1) out uint FragEntityID;
in vec3 vWorldPos;
in vec3 vStill;
in vec3 vSunny;
in vec2 vLeaf;
uniform uvec2 uIds;
void main() {
    vec3 c = vStill + vSunny * PlantShadow(vWorldPos);
    float near = 1.0 - smoothstep(4.0, 14.0, distance(uCamPos, vWorldPos));
    if (near > 0.0) c *= 1.0 + near * 0.26 * (exp(-abs(vLeaf.x) * 26.0) + 0.45 * smoothstep(0.75, 1.0, abs(sin((vLeaf.y - abs(vLeaf.x) * 0.35) * 30.0)))); // Ribs
    if (uIds.y != 0u) c = mix(c, vec3(0.05, 0.45, 1.0), 0.24);
    FragColor = vec4(ApplyAtmosphere(c, vWorldPos), 1.0);
    FragEntityID = uIds.x;
}
)GLSL";

// GLSL that makes the material textures. Everything tiles: noise wraps at whole periods.
const char* const kBakeNoise = R"GLSL(#version 330 core
in vec2 vUV;
layout (location = 0) out vec4 Shape;  // Brightness, second color, warmth, height
layout (location = 1) out vec4 Gloss;  // Roughness
uniform int uKind;

vec2 Rand(ivec2 c, ivec2 period, int seed) {
    c = (c % period + period) % period;
    uvec3 v = uvec3(uint(c.x), uint(c.y), uint(seed)) * uvec3(1664525u, 22695477u, 1103515245u) + 1013904223u;
    v += v.yzx * v.zxy; v ^= v >> 16u; v += v.yzx * v.zxy; v ^= v >> 15u;
    return vec2(v.xy) / 4294967295.0;
}
float Wave(vec2 p, ivec2 period, int seed) { // Gradient noise, about -1 to 1
    ivec2 c = ivec2(floor(p));
    vec2 f = fract(p), u = f * f * f * (f * (f * 6.0 - 15.0) + 10.0);
    float v[4];
    for (int i = 0; i < 4; ++i) {
        ivec2 o = ivec2(i & 1, i >> 1);
        float a = Rand(c + o, period, seed).x * 6.2831853;
        v[i] = dot(vec2(cos(a), sin(a)), f - vec2(o));
    }
    return mix(mix(v[0], v[1], u.x), mix(v[2], v[3], u.x), u.y) * 1.5;
}
float Fbm(vec2 uv, ivec2 period, int octaves, float keep, int seed) { // 0 to 1, 0.5 in the middle
    float sum = 0.0, w = 1.0, total = 0.0;
    for (int i = 0; i < octaves; ++i) {
        sum += w * Wave(uv * vec2(period), period, seed + i * 17);
        total += w;
        w *= keep;
        period *= 2;
    }
    return clamp(0.5 + 0.75 * sum / total, 0.0, 1.0);
}
float Ridge(vec2 uv, ivec2 period, int octaves, float keep, int seed) { // Sharp crests at 1
    float sum = 0.0, w = 1.0, total = 0.0;
    for (int i = 0; i < octaves; ++i) {
        sum += w * (1.0 - min(abs(Wave(uv * vec2(period), period, seed + i * 17)) * 1.8, 1.0));
        total += w;
        w *= keep;
        period *= 2;
    }
    return sum / total;
}
// Distance to the nearest point, to the border between cells, and two random numbers of the cell
vec4 Cells(vec2 uv, ivec2 period, float jitter, int seed) {
    vec2 p = uv * vec2(period);
    ivec2 c = ivec2(floor(p));
    float best = 9.0, second = 9.0;
    vec2 id = vec2(0.0);
    for (int y = -1; y <= 1; ++y) for (int x = -1; x <= 1; ++x) {
        ivec2 n = c + ivec2(x, y);
        vec2 at = vec2(n) + 0.5 + (Rand(n, period, seed) - 0.5) * jitter;
        float d = length(at - p);
        if (d < best) { second = best; best = d; id = Rand(n, period, seed + 5); }
        else second = min(second, d);
    }
    return vec4(best, second - best, id);
}
float Box(vec2 p, vec2 half_, float round_) { vec2 d = abs(p) - half_ + round_; return length(max(d, 0.0)) + min(max(d.x, d.y), 0.0) - round_; }
)GLSL";

const char* const kBakeShapes = R"GLSL(
float tone = 0.5, mask = 0.0, warm = 0.5, height = 0.5, rough = 0.5;

void Brick(vec2 uv) { // 4 x 8 bricks of 62 x 24 cm
    vec2 bend = vec2(Fbm(uv, ivec2(24), 3, 0.5, 1), Fbm(uv, ivec2(24), 3, 0.5, 2)) - 0.5;
    vec2 cell = uv * vec2(4.0, 8.0);
    float row = floor(cell.y);
    cell.x += 0.5 * mod(row, 2.0);
    ivec2 id = ivec2(floor(cell));
    vec2 r = Rand(id, ivec2(4, 8), 3), r2 = Rand(id, ivec2(4, 8), 4);
    vec2 p = (fract(cell) - 0.5) * vec2(0.62, 0.24) + bend * 0.012;
    float chip = Fbm(uv, ivec2(40), 3, 0.6, 5);
    float d = Box(p, vec2(0.300, 0.111) - r2 * 0.003, 0.012) + max(chip - 0.62, 0.0) * 0.06;
    float brick = smoothstep(0.002, -0.004, d);
    float pits = Cells(uv, ivec2(90), 0.9, 6).x, fine = Fbm(uv, ivec2(64), 4, 0.6, 7), broad = Fbm(uv, ivec2(9, 14), 4, 0.55, 8);
    float hole = smoothstep(0.30, 0.12, pits) * step(0.72, Fbm(uv, ivec2(30), 2, 0.5, 9));
    height = mix(0.18 + 0.20 * fine, 0.74 + 0.12 * (r.x - 0.5) + 0.20 * (fine - 0.5) - 0.28 * hole + 0.10 * (p.y * (r2.y - 0.5) * 8.0), brick);
    tone = mix(0.52 + 0.25 * (fine - 0.5), 0.50 + 0.26 * (r.y - 0.5) + 0.34 * (broad - 0.5) + 0.20 * (fine - 0.5) - 0.18 * hole, brick);
    if (r2.x > 0.88) tone = mix(tone, tone * 0.55, brick); // Burnt ones
    mask = (1.0 - brick) + brick * smoothstep(0.70, 0.95, broad) * 0.35;
    warm = mix(0.5, 0.2 + 0.6 * r2.y, brick);
    rough = mix(0.62, 0.48 + 0.10 * (fine - 0.5), brick);
}
void Rock(vec2 uv) { // Weathered layers, broken along ledges
    vec2 bend = vec2(Fbm(uv, ivec2(3), 5, 0.55, 11), Fbm(uv, ivec2(3), 5, 0.55, 12)) - 0.5, q = uv + bend * 0.30;
    float bulk = Fbm(q, ivec2(3), 7, 0.54, 13), crest = Ridge(q, ivec2(4, 5), 6, 0.55, 14);
    float beds = q.y * 9.0 + (bulk - 0.5) * 5.0, f = fract(beds), own = Rand(ivec2(0, int(floor(beds))), ivec2(64, 9), 15).x;
    float ledge = smoothstep(0.0, 0.10, f) * (1.0 - 0.55 * f);
    float gash = smoothstep(0.90, 0.985, Ridge(q + bend.yx * 0.2, ivec2(3, 2), 3, 0.35, 16)) * smoothstep(0.40, 0.60, Fbm(uv, ivec2(4), 3, 0.5, 20));
    float fine = Fbm(uv, ivec2(56), 4, 0.62, 17), pock = smoothstep(0.35, 0.10, Cells(uv, ivec2(40), 1.0, 21).x) * smoothstep(0.5, 0.7, fine);
    height = clamp(0.10 + 0.46 * bulk + 0.20 * crest + 0.22 * ledge * (0.4 + own) - 0.30 * gash + 0.12 * (fine - 0.5) - 0.05 * pock, 0.0, 1.0);
    tone = 0.47 + 0.30 * (bulk - 0.5) + 0.14 * (own - 0.5) + 0.36 * (fine - 0.5) + 0.20 * (crest - 0.5) - 0.16 * gash - 0.08 * pock;
    mask = smoothstep(0.56, 0.74, Fbm(q, ivec2(7), 5, 0.6, 18)) * smoothstep(0.35, 0.6, height) * 0.7;
    warm = 0.5 + 0.7 * (Fbm(uv, ivec2(3), 3, 0.5, 19) - 0.5) + 0.3 * (own - 0.5);
    rough = 0.52 + 0.22 * (fine - 0.5);
}
void Slate(vec2 uv) { // Thin sheets broken off at different depths
    vec2 q = uv + (vec2(Fbm(uv, ivec2(6), 4, 0.55, 21), Fbm(uv, ivec2(6), 4, 0.55, 22)) - 0.5) * 0.14;
    float land = Fbm(q, ivec2(3, 4), 5, 0.5, 23) * 7.0, step_ = floor(land), f = fract(land);
    float sheet = (step_ + smoothstep(0.0, 0.16, f)) / 7.0, lip = smoothstep(0.0, 0.05, f) * smoothstep(0.22, 0.05, f);
    float fine = Fbm(uv, ivec2(70, 40), 4, 0.6, 24), grain = Fbm(uv, ivec2(12, 60), 3, 0.6, 25);
    vec4 split = Cells(q, ivec2(3, 4), 0.9, 26);
    float crack = smoothstep(0.022, 0.0, split.y) * smoothstep(0.45, 0.62, grain + 0.3 * (split.z - 0.5));
    height = clamp(0.10 + 0.80 * sheet + 0.05 * (fine - 0.5) + 0.05 * (grain - 0.5) - 0.3 * crack, 0.0, 1.0);
    float own = Rand(ivec2(int(step_), 3), ivec2(64), 27).x;
    tone = 0.46 + 0.18 * (own - 0.5) + 0.22 * (fine - 0.5) + 0.22 * (grain - 0.5) + 0.10 * lip - 0.20 * crack;
    mask = smoothstep(0.60, 0.80, Fbm(q, ivec2(6), 4, 0.6, 28)) * 0.5;
    warm = 0.5 + 0.8 * (own - 0.5);
    rough = 0.46 + 0.28 * (fine - 0.5) - 0.06 * lip;
}
void Concrete(vec2 uv) {
    float cloud = Fbm(uv, ivec2(3), 6, 0.58, 31), fine = Fbm(uv, ivec2(110), 3, 0.7, 32), mid = Fbm(uv, ivec2(20), 4, 0.6, 33);
    vec4 air = Cells(uv, ivec2(46), 1.0, 34), big = Cells(uv, ivec2(15), 1.0, 35);
    float hole = smoothstep(0.20, 0.10, air.x / max(air.z * 1.3, 0.05)) * step(0.55, air.w) + smoothstep(0.16, 0.10, big.x / max(big.z, 0.1)) * step(0.75, big.w);
    vec2 q = uv + (vec2(mid, Fbm(uv, ivec2(20), 4, 0.6, 36)) - 0.5) * 0.05;
    float crack = smoothstep(0.012, 0.0, Cells(q, ivec2(2), 0.9, 37).y) * smoothstep(0.52, 0.66, Fbm(uv, ivec2(3), 3, 0.5, 38));
    float drip = Fbm(uv, ivec2(30, 2), 4, 0.6, 39);
    height = clamp(0.72 + 0.16 * (mid - 0.5) + 0.10 * (fine - 0.5) - 0.55 * min(hole, 1.0) - 0.6 * crack, 0.0, 1.0);
    tone = 0.50 + 0.26 * (cloud - 0.5) + 0.12 * (mid - 0.5) + 0.12 * (fine - 0.5) - 0.10 * smoothstep(0.55, 0.8, drip) - 0.20 * min(hole, 1.0) - 0.24 * crack;
    warm = 0.5 + 0.5 * (Fbm(uv, ivec2(2), 3, 0.5, 40) - 0.5);
    rough = 0.50 + 0.20 * (cloud - 0.5) + 0.10 * (fine - 0.5);
}
void Granite(vec2 uv) {
    vec2 q = uv + (vec2(Fbm(uv, ivec2(60), 2, 0.5, 44), Fbm(uv, ivec2(60), 2, 0.5, 45)) - 0.5) * 0.012;
    vec4 a = Cells(q, ivec2(64), 1.0, 41), b = Cells(q + 0.31, ivec2(130), 1.0, 42);
    float dark = max(step(0.86, a.z), step(0.88, b.w)), light = step(0.70, b.z), pink = step(0.70, a.w);
    tone = 0.50 + 0.16 * (Fbm(uv, ivec2(6), 5, 0.6, 43) - 0.5) + 0.14 * light - 0.30 * dark * (1.0 - light * 0.5);
    warm = 0.5 + 0.35 * pink;
    height = 0.6 + 0.10 * (a.z - 0.5);
    rough = 0.5 - 0.10 * dark + 0.08 * light;
}
)GLSL" R"GLSL(
void Timber(vec2 uv, vec2 heart, int seed) { // Grain along v
    vec2 q = uv;
    float knot = 0.0;
    for (int i = 0; i < 3; ++i) { // Rings flow around the knots
        vec2 at = Rand(ivec2(i, seed), ivec2(64), 51), d = fract(uv - at + 0.5) - 0.5;
        float r = length(d * vec2(3.2, 1.0) * 1.6), own = exp(-r * r * 90.0);
        q.x += sign(d.x) * own * 0.035;
        knot = max(knot, exp(-r * r * 1500.0));
    }
    float bend = Fbm(q, ivec2(3, 1), 4, 0.45, 52 + seed), bend2 = Fbm(q, ivec2(9, 2), 3, 0.5, 53 + seed);
    float rings = q.x * 11.0 + (bend - 0.5) * 9.0 + (bend2 - 0.5) * 1.2, r = fract(rings);
    float late = smoothstep(0.15, 0.92, r) * (1.0 - smoothstep(0.94, 1.0, r)); // Slowly darker, then a sharp edge
    float fiber = Fbm(uv, ivec2(150, 5), 3, 0.6, 54 + seed), streak = Fbm(uv, ivec2(24, 1), 4, 0.6, 55 + seed);
    float pore = smoothstep(0.66, 0.80, Fbm(uv, ivec2(230, 14), 2, 0.6, 56 + seed)) * (1.0 - late * 0.6);
    tone = 0.56 - 0.20 * late + 0.20 * (fiber - 0.5) + 0.26 * (streak - 0.5) - 0.13 * pore - 0.30 * knot;
    mask = clamp(late * 0.55 + knot + pore * 0.3, 0.0, 1.0);
    warm = 0.5 + 0.5 * (streak - 0.5);
    height = clamp(0.62 + 0.16 * late + 0.22 * (fiber - 0.5) - 0.32 * pore - 0.1 * knot, 0.0, 1.0);
    rough = 0.52 - 0.10 * late + 0.16 * (fiber - 0.5) + 0.10 * pore;
}
void Planks(vec2 uv) { // 8 boards side by side, each cut at another place
    float x = uv.x * 8.0, board = floor(x);
    vec2 r = Rand(ivec2(int(board), 0), ivec2(8, 1), 61);
    float cut = fract(uv.y + r.x);
    float half_ = step(0.5, cut);
    vec2 r2 = Rand(ivec2(int(board), int(half_)), ivec2(8, 2), 62);
    Timber(vec2(fract(x) * 0.36 + r2.x, uv.y + r2.y), vec2(0.0), 7);
    float side = min(fract(x), 1.0 - fract(x)) * 0.19, end = min(abs(cut - 0.5), min(cut, 1.0 - cut)) * 3.0;
    float d = min(side, end) + (Fbm(uv, ivec2(90, 40), 3, 0.6, 63) - 0.5) * 0.003;
    float wood = smoothstep(0.001, 0.005, d);
    vec2 nail = vec2((abs(fract(x) - 0.5) - 0.3) * 0.19, end - 0.045);
    float head = smoothstep(0.0055, 0.0045, length(nail));
    height = mix(0.0, height * 0.35 + 0.52 + 0.12 * (r2.y - 0.5) - 0.16 * smoothstep(0.014, 0.004, d), wood) - 0.1 * head;
    tone = mix(0.10, tone + 0.24 * (r2.x - 0.5), wood) * (1.0 - 0.55 * head);
    warm = clamp(warm + 0.5 * (r2.y - 0.5), 0.0, 1.0);
    rough = mix(0.65, rough, wood) - 0.15 * head;
}
void Cobble(vec2 uv) {
    vec2 q = uv + (vec2(Fbm(uv, ivec2(12), 3, 0.5, 71), Fbm(uv, ivec2(12), 3, 0.5, 72)) - 0.5) * 0.03;
    vec4 c = Cells(q, ivec2(9), 0.62, 73);
    float fine = Fbm(uv, ivec2(48), 4, 0.6, 74), dirt = Fbm(uv, ivec2(30), 4, 0.65, 75);
    float dome = smoothstep(0.03, 0.42, c.y), stone = smoothstep(0.04, 0.10, c.y);
    height = mix(0.10 + 0.14 * dirt, 0.34 + 0.52 * sqrt(dome) + 0.12 * (c.z - 0.5) + 0.12 * (fine - 0.5), stone);
    tone = mix(0.30 + 0.22 * (dirt - 0.5), 0.48 + 0.30 * (c.w - 0.5) + 0.26 * (fine - 0.5) + 0.08 * dome, stone);
    mask = 1.0 - stone;
    warm = mix(0.75, 0.5 + 0.6 * (c.z - 0.5), stone);
    rough = mix(0.62, 0.42 + 0.20 * (fine - 0.5), stone);
}
void Asphalt(vec2 uv) {
    vec4 a = Cells(uv, ivec2(64), 1.0, 81), b = Cells(uv + 0.17, ivec2(120), 1.0, 82);
    float big = smoothstep(0.52, 0.30, a.x) * step(0.35, a.z), small = smoothstep(0.5, 0.3, b.x) * step(0.3, b.z);
    vec2 q = uv + (vec2(Fbm(uv, ivec2(20), 4, 0.6, 83), Fbm(uv, ivec2(20), 4, 0.6, 84)) - 0.5) * 0.06;
    float crack = smoothstep(0.016, 0.0, Cells(q, ivec2(2), 0.9, 85).y) * smoothstep(0.5, 0.62, Fbm(uv, ivec2(3), 3, 0.5, 86));
    float worn = Fbm(uv, ivec2(3), 5, 0.55, 87);
    height = clamp(0.35 + 0.42 * big + 0.20 * small * (1.0 - big) - 0.6 * crack, 0.0, 1.0);
    tone = 0.40 + 0.22 * big * (a.w - 0.2) + 0.10 * small * b.w + 0.22 * (worn - 0.5) - 0.2 * crack;
    warm = 0.5 + 0.25 * (a.w - 0.5);
    rough = 0.52 - 0.12 * big;
}
void Dirt(vec2 uv) {
    float land = Fbm(uv, ivec2(3), 6, 0.56, 91), fine = Fbm(uv, ivec2(50), 4, 0.65, 92), clod = Cells(uv, ivec2(26), 1.0, 93).x;
    vec4 s = Cells(uv, ivec2(18), 1.0, 94), t = Cells(uv + 0.4, ivec2(44), 1.0, 95);
    float big = smoothstep(0.34, 0.24, s.x / (0.4 + s.z)) * step(0.66, s.w), small = smoothstep(0.36, 0.22, t.x / (0.5 + t.z * 0.6)) * step(0.60, t.w);
    float stone = max(big, small);
    float round_ = big > 0.0 ? 1.0 - s.x * s.x * 5.0 : 1.0 - t.x * t.x * 5.0;
    height = clamp(0.16 + 0.46 * land + 0.22 * (fine - 0.5) + 0.16 * (0.5 - clod) + (big * 0.30 + small * 0.12) * max(round_, 0.0), 0.0, 1.0);
    tone = mix(0.44 + 0.44 * (land - 0.5) + 0.34 * (fine - 0.5) - 0.10 * clod, 0.60 + 0.3 * (s.z - 0.5), stone);
    mask = stone;
    warm = 0.5 + 0.6 * (Fbm(uv, ivec2(4), 3, 0.5, 96) - 0.5);
    rough = mix(0.54, 0.42, stone);
}
void Sand(vec2 uv) {
    float bend = Fbm(uv, ivec2(2), 5, 0.5, 101), fine = Fbm(uv, ivec2(150), 2, 0.8, 102), lumps = Fbm(uv, ivec2(10), 4, 0.6, 103);
    float w = fract(uv.y * 14.0 + (bend - 0.5) * 7.0 + 0.6 * (Fbm(uv, ivec2(9, 3), 3, 0.5, 104) - 0.5));
    float ripple = smoothstep(0.0, 0.68, w) * smoothstep(1.0, 0.72, w); // One flank gentle, one steep
    float strength = smoothstep(0.30, 0.65, Fbm(uv, ivec2(3), 3, 0.5, 105));
    float grain = Rand(ivec2(uv * 1024.0), ivec2(1024), 106).x;
    height = clamp(0.28 + 0.42 * ripple * strength + 0.30 * (lumps - 0.5) + 0.05 * (grain - 0.5) + 0.06 * (fine - 0.5), 0.0, 1.0);
    tone = 0.49 + 0.16 * (lumps - 0.5) + 0.06 * ripple * strength + 0.20 * (grain - 0.5) * step(0.25, grain) + 0.10 * (fine - 0.5) - 0.30 * step(0.985, grain);
    warm = 0.5 + 0.4 * (bend - 0.5);
    rough = 0.5 + 0.1 * (grain - 0.5);
}
)GLSL" R"GLSL(
void Snow(vec2 uv) {
    float land = Fbm(uv, ivec2(3), 5, 0.5, 111), fine = Fbm(uv, ivec2(60), 4, 0.65, 112);
    height = clamp(0.2 + 0.65 * land + 0.14 * (fine - 0.5), 0.0, 1.0);
    tone = 0.50 + 0.06 * (land - 0.5) + 0.06 * (fine - 0.5);
    warm = 0.44;
    rough = 0.5 + 0.2 * (fine - 0.5);
}
void Fabric(vec2 uv) { // Threads going over and under each other
    vec2 q = uv * 48.0 + (vec2(Fbm(uv, ivec2(8), 3, 0.5, 121), Fbm(uv, ivec2(8), 3, 0.5, 122)) - 0.5) * 0.5;
    ivec2 id = ivec2(floor(q));
    vec2 f = fract(q) - 0.5;
    bool over = ((id.x + id.y) & 1) == 0;
    float across = over ? f.x : f.y, along = over ? f.y : f.x;
    float yarn = sqrt(max(0.0, 1.0 - across * across * 4.4)) * (0.55 + 0.45 * cos(along * 3.1));
    float own = Rand(over ? ivec2(id.x, 0) : ivec2(0, id.y), ivec2(48), over ? 123 : 124).x;
    float twist = 0.5 + 0.5 * sin((along + across * 1.4) * 34.0);
    height = clamp(yarn * 0.86 + 0.10 * twist * yarn, 0.0, 1.0);
    tone = 0.28 + 0.24 * yarn + 0.12 * (own - 0.5) + 0.05 * twist + 0.20 * (Fbm(uv, ivec2(4), 4, 0.6, 125) - 0.5);
    rough = 0.5;
}
void Leaves(vec2 uv) { // Leaves lying over each other, layer by layer
    height = 0.05; tone = 0.16; rough = 0.6;
    for (int layer = 0; layer < 5; ++layer) {
        ivec2 period = ivec2(17 + 2 * layer);
        vec2 p = uv * vec2(period) + float(layer) * 0.37;
        ivec2 c = ivec2(floor(p));
        for (int y = -1; y <= 1; ++y) for (int x = -1; x <= 1; ++x) {
            ivec2 n = c + ivec2(x, y);
            vec2 r = Rand(n, period, 131 + layer), r2 = Rand(n, period, 141 + layer);
            float a = r2.x * 6.2831853;
            vec2 d = mat2(cos(a), sin(a), -sin(a), cos(a)) * (p - vec2(n) - 0.5 - (r - 0.5) * 0.9);
            float t = clamp(d.y / 1.10 + 0.5, 0.0, 1.0), half_ = 0.30 * sin(3.14159 * pow(t, 0.75)) * (0.8 + 0.4 * r2.y);
            float in_ = half_ - abs(d.x);
            if (in_ <= 0.0 || abs(d.y) >= 0.55) continue;
            float vein = exp(-abs(d.x) * 60.0) + 0.35 * exp(-abs(fract((d.y - abs(d.x) * 0.8) * 9.0) - 0.5) * 14.0);
            float h = 0.12 + 0.16 * float(layer) + 0.10 * r2.y + 0.10 * sin(3.14159 * t) - 0.35 * d.x * d.x * 4.0 * 0.3;
            if (h < height) continue;
            height = h;
            tone = 0.36 + 0.05 * float(layer) + 0.16 * (r.x - 0.5) + 0.07 * vein;
            warm = 0.3 + 0.55 * r2.y;
            mask = step(0.93, r.y) * 0.7;
            rough = 0.40 + 0.08 * r.x;
        }
    }
}
void Marble(vec2 uv) {
    vec2 q = uv + (vec2(Fbm(uv, ivec2(3), 5, 0.55, 151), Fbm(uv, ivec2(3), 5, 0.55, 152)) - 0.5) * 0.35;
    float cloud = Fbm(q, ivec2(3), 5, 0.55, 153);
    float a = 1.0 - min(abs(Wave(q * 4.0, ivec2(4), 154)) * 9.0, 1.0), b = 1.0 - min(abs(Wave(q * 9.0, ivec2(9), 155)) * 7.0, 1.0);
    float vein = max(a * a * smoothstep(0.35, 0.65, cloud), b * b * 0.45 * smoothstep(0.45, 0.7, Fbm(uv, ivec2(4), 3, 0.5, 156)));
    tone = 0.52 + 0.14 * (cloud - 0.5) - 0.24 * vein;
    mask = vein * 0.5;
    warm = 0.5 + 0.5 * (cloud - 0.5);
    height = 0.5;
    rough = 0.5 + 0.12 * vein;
}
void Worn(vec2 uv) { // Hardly visible: smudges and hairline scratches that only show in reflections
    float smudge = Fbm(uv, ivec2(4), 6, 0.6, 161), scratch = 0.0;
    for (int i = 0; i < 3; ++i) {
        ivec2 turn = i == 0 ? ivec2(1, 2) : i == 1 ? ivec2(-2, 1) : ivec2(1, -1);
        vec2 q = vec2(dot(uv, vec2(turn)), dot(uv, vec2(-turn.y, turn.x)));
        scratch = max(scratch, smoothstep(0.88, 0.95, Fbm(q, ivec2(300, 2), 1, 0.5, 162 + i)));
    }
    tone = 0.5 + 0.03 * (smudge - 0.5);
    height = 0.5 + 0.02 * (Fbm(uv, ivec2(40), 3, 0.6, 166) - 0.5) - 0.03 * scratch;
    rough = 0.5 + 0.5 * (smudge - 0.5) + 0.10 * scratch;
}
void Plate(vec2 uv) { // Tread plate: raised lozenges, every other one turned
    vec2 q = uv * 8.0;
    ivec2 id = ivec2(floor(q));
    vec2 f = fract(q) - 0.5;
    float a = ((id.x + id.y) & 1) == 0 ? 0.7854 : -0.7854;
    f = mat2(cos(a), sin(a), -sin(a), cos(a)) * f;
    float d = length(vec2(f.x / 0.46, f.y / 0.13)), bump = smoothstep(1.0, 0.55, d);
    float smudge = Fbm(uv, ivec2(4), 6, 0.62, 171), scratch = smoothstep(0.75, 0.9, Fbm(uv + uv.yx, ivec2(160, 3), 2, 0.5, 172));
    height = 0.25 + 0.65 * bump + 0.05 * (smudge - 0.5);
    tone = 0.46 + 0.08 * bump + 0.16 * (smudge - 0.5) - 0.05 * scratch;
    mask = smoothstep(0.68, 0.86, smudge) * (1.0 - bump) * 0.5;
    rough = 0.52 + 0.4 * (smudge - 0.5) - 0.14 * bump + 0.08 * scratch;
}
void Rust(vec2 uv) {
    float land = Fbm(uv, ivec2(3), 6, 0.6, 181), fine = Fbm(uv, ivec2(44), 4, 0.65, 182), drip = Fbm(uv, ivec2(18, 2), 4, 0.6, 183);
    float eaten = smoothstep(0.44, 0.56, land + 0.35 * (drip - 0.5) + 0.12 * (fine - 0.5));
    float flake = smoothstep(0.12, 0.0, Cells(uv, ivec2(22), 1.0, 184).y) * eaten;
    height = clamp(0.62 - 0.22 * eaten + 0.30 * eaten * (fine - 0.5) + 0.10 * flake, 0.0, 1.0);
    tone = mix(0.5 + 0.10 * (fine - 0.5), 0.46 + 0.5 * (fine - 0.5) + 0.2 * (drip - 0.5), eaten);
    mask = eaten;
    warm = 0.4 + 0.5 * fine;
    rough = mix(0.42, 0.62, eaten);
}
void main() {
    vec2 uv = vUV;
    if (uKind == 11) Brick(uv); else if (uKind == 14) Rock(uv); else if (uKind == 5) Slate(uv); else if (uKind == 13) Concrete(uv);
    else if (uKind == 22) Granite(uv); else if (uKind == 6) Timber(uv, vec2(0.0), 0); else if (uKind == 15) Planks(uv); else if (uKind == 16) Cobble(uv);
    else if (uKind == 19) Asphalt(uv); else if (uKind == 4) Dirt(uv); else if (uKind == 3) Sand(uv); else if (uKind == 12) Snow(uv);
    else if (uKind == 7) Fabric(uv); else if (uKind == 2) Leaves(uv); else if (uKind == 10) Marble(uv); else if (uKind == 17) Plate(uv);
    else if (uKind == 18) Rust(uv); else Worn(uv);
    Shape = clamp(vec4(tone, mask, warm, height), 0.0, 1.0);
    Gloss = vec4(clamp(rough, 0.0, 1.0));
}
)GLSL";

// Normals and the shade in hollows, both from the heights
const char* const kBakeFinish = R"GLSL(#version 330 core
in vec2 vUV;
layout (location = 0) out vec4 Relief;
layout (location = 1) out vec4 Detail;
uniform sampler2D uShape, uGloss;
uniform vec2 uSteep; // Depth / tile: turns heights into slopes
void main() {
    vec2 px = 1.0 / vec2(textureSize(uShape, 0));
    vec4 c = textureLod(uShape, vUV, 0.0);
    float h[8];
    for (int i = 0, k = 0; i < 9; ++i) if (i != 4) h[k++] = textureLod(uShape, vUV + (vec2(i % 3, i / 3) - 1.0) * px, 0.0).a;
    vec2 slope = vec2(h[0] + 2.0 * h[3] + h[5] - h[2] - 2.0 * h[4] - h[7], h[0] + 2.0 * h[1] + h[2] - h[5] - 2.0 * h[6] - h[7]) / 8.0 / px * uSteep;
    vec3 n = normalize(vec3(slope, 1.0));
    float hidden = 0.0;
    for (int i = 1; i <= 6; ++i) hidden += max(textureLod(uShape, vUV, float(i)).a - c.a, 0.0) * 1.6 / (1.0 + 0.25 * float(i));
    float deep = clamp(max(uSteep.x, uSteep.y) * 90.0, 0.25, 1.0);
    Relief = c;
    Detail = vec4(n.xy * 0.5 + 0.5, textureLod(uGloss, vUV, 0.0).r, clamp(1.0 - hidden * deep, 0.0, 1.0));
}
)GLSL";

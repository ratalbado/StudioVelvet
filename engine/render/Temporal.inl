// GLSL of the passes that carry something over from the frame before. Included by Framebuffer.cpp.

// Every frame looks through slightly different spots of each pixel. This adds them up over time,
// which gives clean edges and turns the noise of cheap effects into smooth results. The old
// picture is moved along with the camera and limited to colors that are around the pixel now.
// Alpha says how much of a pixel is steady. Particles lower it: they move on their own, and adding
// them up would make them fade and smear.
const char* const kTemporalFrag = R"GLSL(#version 330 core
in vec2 vUV;
out vec4 FragColor;
uniform sampler2D uNow, uBefore, uDepth;
uniform mat4 uReproject;  // Clip space of this frame -> clip space of the last
uniform vec2 uJitter;     // Of this frame, in texture coordinates
uniform float uKeep;      // 0: there is no old picture

vec3 Pack(vec3 c) { // To YCoCg, with bright pixels held back so that they cannot flicker
    c = max(c, vec3(0.0));
    c /= 1.0 + dot(c, vec3(0.2126, 0.7152, 0.0722));
    return vec3(0.25 * c.r + 0.5 * c.g + 0.25 * c.b, 0.5 * c.r - 0.5 * c.b, -0.25 * c.r + 0.5 * c.g - 0.25 * c.b);
}
vec3 Unpack(vec3 c) {
    vec3 rgb = max(vec3(c.x + c.y - c.z, c.x + c.z, c.x - c.y - c.z), vec3(0.0));
    return rgb / max(1.0 - dot(rgb, vec3(0.2126, 0.7152, 0.0722)), 0.004);
}
// Catmull-Rom in five reads, so moving pictures stay sharp
vec3 Before(vec2 uv, vec2 size) {
    vec2 at = uv * size, center = floor(at - 0.5) + 0.5, f = at - center;
    vec2 w0 = f * (-0.5 + f * (1.0 - 0.5 * f)), w1 = 1.0 + f * f * (-2.5 + 1.5 * f);
    vec2 w2 = f * (0.5 + f * (2.0 - 1.5 * f)), w3 = f * f * (-0.5 + 0.5 * f);
    vec2 w12 = w1 + w2, p12 = (center + w2 / w12) / size, p0 = (center - 1.0) / size, p3 = (center + 2.0) / size;
    vec4 c = vec4(textureLod(uBefore, p12, 0.0).rgb, 1.0) * (w12.x * w12.y);
    c += vec4(textureLod(uBefore, vec2(p12.x, p0.y), 0.0).rgb, 1.0) * (w12.x * w0.y);
    c += vec4(textureLod(uBefore, vec2(p0.x, p12.y), 0.0).rgb, 1.0) * (w0.x * w12.y);
    c += vec4(textureLod(uBefore, vec2(p3.x, p12.y), 0.0).rgb, 1.0) * (w3.x * w12.y);
    c += vec4(textureLod(uBefore, vec2(p12.x, p3.y), 0.0).rgb, 1.0) * (w12.x * w3.y);
    return c.rgb / c.a;
}
void main() {
    vec2 size = vec2(textureSize(uNow, 0)), px = 1.0 / size;
    vec4 raw = textureLod(uNow, vUV, 0.0);
    if (uKeep <= 0.0) { FragColor = raw; return; }

    // Edges move with whatever is in front
    float z = textureLod(uDepth, vUV, 0.0).r;
    for (int i = 0; i < 4; ++i) z = min(z, textureLod(uDepth, vUV + (vec2(i & 1, i >> 1) * 2.0 - 1.0) * px, 0.0).r);
    vec4 was = uReproject * vec4(vUV * 2.0 - 1.0, z * 2.0 - 1.0, 1.0);
    vec2 at = was.xy / was.w * 0.5 + 0.5 + uJitter;
    if (was.w <= 0.0 || any(lessThan(at, vec2(0.0))) || any(greaterThan(at, vec2(1.0)))) { FragColor = raw; return; }

    vec3 sum = vec3(0.0), sum2 = vec3(0.0), now = vec3(0.0);
    float weights = 0.0, steady = min(raw.a, textureLod(uBefore, at, 0.0).a);
    for (int y = -1; y <= 1; ++y) for (int x = -1; x <= 1; ++x) {
        vec4 tap = textureLod(uNow, vUV + vec2(x, y) * px, 0.0);
        steady = min(steady, tap.a);
        vec3 c = Pack(tap.rgb);
        sum += c;
        sum2 += c * c;
        vec2 d = vec2(x, y) - uJitter * size; // Samples close to the middle of the pixel count most
        float w = exp(-2.3 * dot(d, d));
        now += c * w;
        weights += w;
    }
    now /= weights;
    vec3 mean = sum / 9.0, spread = sqrt(max(sum2 / 9.0 - mean * mean, vec3(0.0)));
    float moved = length((at - vUV) * size);
    vec3 box = spread * mix(1.5, 1.0, clamp(moved * 0.25, 0.0, 1.0)) + 0.0015;
    vec3 old = Pack(Before(at, size)), off = old - mean;
    vec3 over = abs(off) / box;
    float far = max(over.x, max(over.y, over.z));
    if (far > 1.0) old = mean + off / far;
    float fresh = mix(0.06, 0.12, clamp(moved * 0.5, 0.0, 1.0));
    fresh = mix(0.75, fresh, clamp(steady * 4.0 - 3.0, 0.0, 1.0));
    FragColor = vec4(Unpack(mix(old, now, fresh)), raw.a);
}
)GLSL";

// How bright the picture is, in stops. The middle counts most, as in a camera.
const char* const kMeterFrag = R"GLSL(#version 330 core
in vec2 vUV;
out vec2 Result;
uniform sampler2D uImage;
void main() {
    vec2 cell = 0.25 / vec2(32.0);
    float sum = 0.0;
    for (int i = 0; i < 4; ++i)
        sum += log2(clamp(dot(textureLod(uImage, vUV + cell * (vec2(i & 1, i >> 1) * 2.0 - 1.0), 0.0).rgb, vec3(0.2126, 0.7152, 0.0722)), 0.0005, 24.0));
    vec2 p = vUV - vec2(0.5, 0.42);
    float w = 0.25 + exp(-5.0 * dot(p, p));
    Result = vec2(sum * 0.25 * w, w);
}
)GLSL";

// The eye follows slowly, faster into bright light than into the dark
const char* const kAdaptFrag = R"GLSL(#version 330 core
out vec2 Result;
uniform sampler2D uMeter, uBefore;
uniform float uSeconds; // Below 0: jump there
void main() {
    vec2 m = textureLod(uMeter, vec2(0.5), 10.0).rg;
    float now = m.r / max(m.g, 0.0001), old = texelFetch(uBefore, ivec2(0), 0).r;
    if (uSeconds >= 0.0 && !isnan(old)) now = old + (now - old) * (1.0 - exp(-uSeconds * (now > old ? 2.6 : 1.3)));
    Result = vec2(now, 1.0);
}
)GLSL";

#include "engine/render/UnderwaterLight.hpp"

#include <algorithm>
#include <string>

#include "engine/render/RenderStats.hpp"
#include "engine/render/ShaderLib.hpp"

namespace velvet {

namespace {

const char* const kVert = R"GLSL(#version 330 core
out vec2 vUV;
void main() {
    vUV = vec2((gl_VertexID << 1) & 2, gl_VertexID & 2);
    gl_Position = vec4(vUV * 2.0 - 1.0, 0.0, 1.0);
}
)GLSL";

// Light in rgb, distance of what is there in alpha
const char* const kTraceFrag = R"GLSL(
in vec2 vUV;
out vec4 Result;
uniform sampler2D uDepth;
uniform int uSteps;

// How much light the waves above send through this point, 1 on average. Bundles spread on their way down.
float Bundle(vec3 p, float below) {
    vec2 uv = CausticsUv(p);
    float t = uTime * uCausticsShape.y, soft = clamp(0.8 + log2(1.0 + below * 0.35), 0.0, 4.0);
    vec2 flow = textureLod(uWaterNoise, uv * 0.61 + t * vec2(0.048, -0.032), 3.0).rg - 0.5;
    vec2 q = uv + 0.061 * flow + t * vec2(-0.011, 0.008);
    float fine = textureLod(uWaterNoise, q * 0.55, soft + 1.6).a;
    float wide = textureLod(uWaterNoise, uv.yx * 0.16 + 0.3 + t * vec2(0.006, -0.005), 2.6).a;
    float beam = smoothstep(0.34, 0.74, fine) * smoothstep(0.30, 0.62, wide);
    return beam * (0.35 + 0.65 * beam) * smoothstep(0.0, 1.5, below); // The waves need some depth to gather it
}
float SunAt(vec3 p) {
    int count = int(uModes.y + 0.5);
    float depth = -(uView * vec4(p, 1.0)).z;
    if (count == 0 || depth >= uCascadeInfo.y) return 1.0;
    int cascade = count == 1 || depth < uCascadeInfo.x * 0.9 ? 0 : 1;
    vec3 at = (uCascadeMatrix[cascade] * vec4(p, 1.0)).xyz * 0.5 + 0.5;
    if (any(lessThan(at, vec3(0.0))) || any(greaterThan(at, vec3(1.0)))) return 1.0;
    return texture(uShadowMap, vec4(at.xy, float(cascade), at.z - uShadowBias));
}
void main() {
    float z = textureLod(uDepth, vUV, 0.0).r;
    vec4 far = uInvViewProj * vec4(vUV * 2.0 - 1.0, 1.0, 1.0);
    vec3 dir = normalize(far.xyz / far.w - uCamPos);
    float ahead = dot(dir, -vec3(uView[0][2], uView[1][2], uView[2][2]));
    float solid = z < 1.0 ? EyeDepth(z) : 1e4, reach = min(solid / max(ahead, 0.05), 55.0);
    if (dir.y > 0.0) reach = min(reach, max(uWaterLine.x - uCamPos.y, 0.0) / max(dir.y, 0.0001));

    vec3 sun = SunInWater(), loss = WaterLoss(), sum = vec3(0.0);
    float noise = ScreenNoise(), last = 0.0;
    for (int i = 0; i < uSteps; ++i) { // Short steps near the camera, long ones far away
        float x = (float(i) + 1.0) / float(uSteps), next = reach * x * (0.35 + 0.65 * x), t = mix(last, next, noise);
        vec3 p = uCamPos + dir * t;
        float below = max(uWaterLine.x - p.y, 0.0), light = Bundle(p, below);
        if (light > 0.003) sum += light * SunAt(p) * exp(-loss * (t + 0.62 * below)) * (next - last);
        last = next;
    }
    // Water throws light mostly onwards: beams are brightest around the sun, but never quite gone
    float mu = dot(dir, sun), toSun = 0.16 + 2.6 * HenyeyGreenstein(mu, 0.55) + 0.7 * HenyeyGreenstein(mu, 0.85);
    vec3 color = mix(uUnderwaterColor / max(Luma(uUnderwaterColor), 0.05) * 0.5, uSunColor, 0.45) * uSunIntensity * smoothstep(0.0, 0.25, uSunDir.y);
    Result = vec4(sum * color * loss.g * toSun * uSunbeams * 6.5, solid);
}
)GLSL";

// A wide, soft copy that does not cross edges
const char* const kBlendFrag = R"GLSL(
in vec2 vUV;
out vec4 FragColor;
uniform sampler2D uBeams, uDepth;
void main() {
    float z = textureLod(uDepth, vUV, 0.0).r, here = z < 1.0 ? EyeDepth(z) : 1e4;
    vec2 size = vec2(textureSize(uBeams, 0)), at = vUV * size - 0.5, base = floor(at), f = at - base;
    vec3 sum = vec3(0.0);
    float weights = 0.0;
    for (int y = -1; y <= 2; ++y) for (int x = -1; x <= 2; ++x) {
        vec4 c = textureLod(uBeams, (base + vec2(x, y) + 0.5) / size, 0.0);
        vec2 d = vec2(x, y) - f;
        float w = exp(-0.55 * dot(d, d)) / (0.02 + abs(c.a - here) / (0.1 * here + 0.2));
        sum += c.rgb * w;
        weights += w;
    }
    FragColor = vec4(sum / max(weights, 0.00001), 0.0);
}
)GLSL";

} // namespace

bool UnderwaterLight::Init() {
    const std::string head = "#version 330 core\n" + shaderlib::Blocks() + shaderlib::Surface();
    m_trace.Start(kVert, head + kTraceFrag, "Sunbeams", [](const Shader& s) {
        shaderlib::Attach(s);
        s.Set("uDepth", 0);
    });
    m_blend.Start(kVert, head + kBlendFrag, "SunbeamsBlend", [](const Shader& s) {
        shaderlib::Attach(s);
        s.Set("uDepth", 0);
        s.Set("uBeams", 1);
    });
    glGenVertexArrays(1, &m_vao);
    return true;
}

void UnderwaterLight::Shutdown() {
    m_trace.Destroy();
    m_blend.Destroy();
    m_beams.Destroy();
    if (m_vao) glDeleteVertexArrays(1, &m_vao);
    m_vao = 0;
}

void UnderwaterLight::Render(GLuint depth, int width, int height, int quality, bool hasEntityIds) {
    if (quality < 1 || !depth) return;
    GLint fbo = 0, viewport[4];
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &fbo);
    glGetIntegerv(GL_VIEWPORT, viewport);
    const int part = quality >= 3 ? 2 : quality == 2 ? 3 : 4;
    glActiveTexture(GL_TEXTURE0);
    m_beams.Resize(std::max(1, width / part), std::max(1, height / part), GL_RGBA16F, GL_NEAREST);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_BLEND);
    glDisable(GL_CULL_FACE);
    glBindVertexArray(m_vao);

    m_beams.Bind();
    m_trace.Use();
    m_trace.Set("uSteps", quality >= 3 ? 40 : quality == 2 ? 26 : 16);
    glBindTexture(GL_TEXTURE_2D, depth);
    glDrawArrays(GL_TRIANGLES, 0, 3);

    glBindFramebuffer(GL_FRAMEBUFFER, static_cast<GLuint>(fbo));
    glViewport(viewport[0], viewport[1], viewport[2], viewport[3]);
    if (hasEntityIds) glColorMaski(1, GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
    glEnablei(GL_BLEND, 0);
    glBlendFuncSeparate(GL_ONE, GL_ONE, GL_ZERO, GL_ONE);
    m_blend.Use();
    glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, m_beams.texture);
    glActiveTexture(GL_TEXTURE0);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    glDisablei(GL_BLEND, 0);
    if (hasEntityIds) glColorMaski(1, GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    FrameStats().Draw(2);
    glEnable(GL_DEPTH_TEST);
    glEnable(GL_CULL_FACE);
    glBindVertexArray(0);
}

} // namespace velvet

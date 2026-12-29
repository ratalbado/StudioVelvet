#pragma once

#include <string>

#include <glm/glm.hpp>

#include "engine/ecs/Components.hpp"
#include "engine/render/Shader.hpp"

// GLSL shared by everything drawn in the 3D scene: Parts, meshes, terrain, water and lit
// particles, so all of them get the same sun, sky, shadows, reflections, lamps and fog.
//
// A pass builds its fragment shader as
//     "#version 330 core\n" + shaderlib::Blocks() + shaderlib::Surface() + own code
// and calls shaderlib::Attach(shader) once after compiling. SceneRenderer::Render fills the
// buffers and binds the textures once per frame, before anything is drawn, and they stay
// bound for the passes after it (terrain, particles).
//
// What the GLSL offers:
//   uViewProj, uView, uProjection, uInvViewProj, uCamPos, uTime, uResolution, uNear, uFar
//   every name in LightingBlock.inc
//   vec3  ToLinear(vec3 srgb)                          colors typed by people -> light
//   float EyeDepth(float depthBufferValue)             -> meters in front of the camera
//   float SunShadow(vec3 worldPos, vec3 normal)        0 in shadow .. 1 in the sun
//   vec3  SkyColor(vec3 dir)                           sky without clouds and without the disk
//   vec3  Reflection(vec3 dir, float roughness)        blurred sky + clouds + ground
//   struct SurfaceData { vec3 albedo; float roughness; vec3 normal; float metallic; float clearcoat;
//                        float clearcoatRoughness; float ior; float iridescence; vec3 emissive;
//                        float specular; float ao; float caustics; float through; }
//   SurfaceData NewSurface(vec3 linearAlbedo, vec3 normal)   matte plastic, nothing special
//   void  MicroDetail(inout SurfaceData s, vec3 worldPos, float scale, float bump, float roughness)
//   vec3  ShadeSurface(SurfaceData s, vec3 worldPos)   finished linear HDR color without fog
//   void  ShadeParts(SurfaceData s, vec3 worldPos, out vec3 body, out vec3 shine)  the same in two halves
//   vec3  ApplyAtmosphere(vec3 color, vec3 worldPos)   fog, height fog and underwater haze
//   void  ApplyShoreline(inout SurfaceData s, vec3 worldPos)  wet, dark, shiny near Terrain water
// All colors are linear light. The scene target is RGBA16F; do not tone map or gamma-encode.
namespace velvet::shaderlib {

// Texture units 0-7 belong to the pass being drawn. 8 and up are shared.
enum TextureUnit : int {
    kShadowMap = 8, kEnvironment = 9, kCloudNoise = 10, kDetailNoise = 11,
    kWaterNoise = 12, kPanorama = 13, kAmbientOcclusion = 14, kShadowDepth = 15
};
enum BlockBinding : unsigned { kCameraBlock = 0, kLightingBlock = 1, kLightsBlock = 2, kDestructionBlock = 4 };

const std::string& Blocks();
const std::string& Surface();
std::string SurfaceInVertexShader(); // The same for vertex shaders. PlantLight is meant for them.
void Attach(const Shader& shader); // Leaves the shader in use

inline constexpr int kMaxLights = 16;
inline constexpr int kMaxBlockers = 12;
inline constexpr int kMaxCraters = 16;
inline constexpr int kMaxWaterImpacts = 16;

struct DestructionData {
    glm::vec4 craters[kMaxCraters]{};           // xyz = center, w = radius
    glm::vec4 craterMeta[kMaxCraters]{};        // x = seed, y = jag, z = fade, w = depth
    glm::vec4 waterImpacts[kMaxWaterImpacts]{}; // xyz = center, w = radius
    glm::vec4 waterMeta[kMaxWaterImpacts]{};    // x = age, y = strength, z = speed, w = seed
    glm::ivec4 counts{0, 0, 0, 0};              // x = craterCount, y = waterCount
};

struct CameraData {
    glm::mat4 viewProj, view, projection, invViewProj;
    glm::vec3 position; float time;
    glm::vec2 resolution; float nearPlane, farPlane;
    glm::mat4 lastViewProj; // Of the last copied picture, for reflections of what was in it
    glm::vec4 temporal{0.0f}; // x: changes every frame while frames are added up, else 0. y: 1 while they are
};

// What LightingBlock.inc needs besides the LightingComponent
struct FrameData {
    float quality = 3, cascades = 2, cloudSteps = 32;
    float cascadeSplit = 35, shadowEnd = 160, cascadeTexel[2]{0.02f, 0.1f};
    float causticsTop = 0;             // Highest point the water light reaches
    float waterLine = 0;               // Where the surface is, seen from under water
    float wetLevel = 0; bool wetEnabled = false; // Terrain water
    bool panorama = false, aoReady = false;
    glm::mat4 cascadeMatrix[2]{glm::mat4(1), glm::mat4(1)};
};

struct LightData { glm::vec4 position, color, cone, axisX, axisY, params; };

// Creates the three buffers on first use, fills them and binds them. Lights are uploaded separately.
void UploadCamera(const CameraData& camera);
void AdvanceClouds(const LightingComponent& lighting, double seconds); // Once per frame: moves them with the wind
void UploadLighting(const LightingComponent& lighting, const FrameData& frame);
void UploadLights(const LightData* lights, int count, const glm::mat4* blockers, int blockerCount);
void UploadDestruction(const DestructionData& data);
void DestroyBuffers();

glm::vec3 Lin(const glm::vec3& srgb);        // sRGB color -> linear light
glm::vec3 KeyColor(const LightingComponent& l); // Sun color with its temperature, still sRGB

} // namespace velvet::shaderlib

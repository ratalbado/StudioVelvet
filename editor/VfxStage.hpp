#pragma once

// Draws an effect alone above a small floor: for the preview of the VFX Studio and the moving
// pictures in its gallery.

#include <string>
#include <vector>

#include <glm/glm.hpp>

#include "engine/ecs/World.hpp"
#include "engine/render/Framebuffer.hpp"
#include "engine/render/Shader.hpp"
#include "engine/vfx/VfxTypes.hpp"

namespace velvet {

class VfxManager;

struct VfxCamera {
    glm::vec3 center{0.0f, 1.0f, 0.0f};
    float yaw = 0.45f, pitch = 0.22f, distance = 8.0f;
    glm::vec3 Eye() const;
};

// Finds the camera from which an effect fills the picture
class VfxFraming {
public:
    void Add(const glm::vec3& low, const glm::vec3& high); // What is alive at one moment
    // An effect wider than `most` studs is seen from inside
    VfxCamera Camera(float aspect, float height, float most = 1e9f) const;

private:
    glm::vec3 m_low{1e9f}, m_high{-1e9f}, m_usualLow{0.0f}, m_usualHigh{0.0f};
    int m_seen = 0;
};

VfxCamera AboveFloor(VfxCamera camera);

// What can be seen of an effect in a small picture. Of several moments: everywhere it ever was
struct VfxSight {
    int width = 0, height = 0;
    std::vector<float> covered; // 0 = like without the effect, 1 = as different as can be. From the bottom row up
    float light = 0.0f;         // How much there is to see
    void Add(const VfxSight& other);
    // `camera` made the picture. The effect gets into the middle and fills that much of it. The part `cut`
    // of its light at each edge, like thin smoke, may stay outside
    VfxCamera Closer(VfxCamera camera, float fill, float cut) const;
};

// Small pictures of an effect, all from the same place. They come back from the graphics card a little later
class VfxSnaps {
public:
    int Count() const { return m_count; }
    bool HaveArrived();              // Or one has to wait for them
    std::vector<VfxSight> Compare(); // With the empty stage. Empties it as well
    void Clear();

private:
    friend class VfxStage;
    static constexpr int kMost = 24;
    int m_width = 0, m_height = 0, m_count = 0;
    GLuint m_buffer = 0; // The first picture is the empty stage
    GLsync m_sent = nullptr;
};

enum class VfxFloor { None, Grid, Soft };
struct VfxBackdrop { glm::vec3 top{0.0f}, bottom{0.0f}; VfxFloor floor = VfxFloor::Soft; bool night = true; };
VfxBackdrop BackdropFor(const VfxSystemComponent& effect); // Dark behind glowing effects, blue behind smoke, snow and bubbles
LightingComponent StageLight(const VfxBackdrop& backdrop);
float RoomAround(const VfxSystemComponent& effect); // Rain and fireflies are around you and have no middle to look at: how many studs to show. 0 = not like that
std::string EffectName(const std::string& presetPath);       // For an Instance or a file: "HealingAura", "My Fire"
float StandingHeight(const VfxSystemComponent& effect);     // Above the ground, so that nothing of it is in the floor

// Seconds until nothing is left of an effect that plays once
float VisibleSeconds(const VfxSystemComponent& effect);
float FillSeconds(const VfxSystemComponent& effect); // Until a repeating effect looks like it always does. 0 if it starts that way
float LongestLife(const VfxEmitterConfig& layer);
bool KeepsSpawning(const VfxEmitterConfig& layer); // For as long as the effect lasts, not just in bursts

class VfxStage {
public:
    // Weather, fog and light beams of `light` are left out. Without `vfx` only the empty stage
    void Render(VfxManager* vfx, World& world, Framebuffer& target, int width, int height, const VfxCamera& camera, const VfxBackdrop& backdrop,
                LightingComponent light, const GraphicsSettings& graphics, float time, float mostPixels = 1e9f); // A bigger picture is drawn with fewer pixels and stretched
    void Snap(VfxSnaps& snaps, VfxManager& vfx, World& world, const VfxCamera& camera, float aspect, const VfxBackdrop& backdrop, const GraphicsSettings& graphics, float time);
    void Destroy();

private:
    Shader m_floor;
    GLuint m_vao = 0;
    Framebuffer m_small;
};

} // namespace velvet

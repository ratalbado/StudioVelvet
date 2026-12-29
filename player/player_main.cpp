// VelvetPlayer: the standalone runtime behind every exported game. No editor, no ImGui.
// Reads game.manifest.json next to the .exe and starts its scene straight in Play Mode.

#include <algorithm>
#include <string>

#include <glad/gl.h>
#include <GLFW/glfw3.h>
#include <glm/gtc/matrix_transform.hpp>

#include "engine/animation/AnimationSystem.hpp"
#include "engine/audio/AudioEngine.hpp"
#include "engine/core/Log.hpp"
#include "engine/core/Paths.hpp"
#include "engine/game/GameManifest.hpp"
#include "engine/render/Framebuffer.hpp"
#include "engine/render/SceneRenderer.hpp"
#include "engine/scene/SceneSerializer.hpp"
#include "engine/script/LuaEngine.hpp"
#include "engine/vfx/DestructionSystem.hpp"

#ifdef _WIN32
    #define WIN32_LEAN_AND_MEAN
    #undef APIENTRY
    #include <windows.h>
#endif

namespace {

float g_scrollDeltaY = 0.0f;

// There is no console window, so startup problems need a visible message.
int Fail(const std::string& message) {
    velvet::Logger::Error(message);
#ifdef _WIN32
    MessageBoxW(nullptr, velvet::PathFromUtf8(message).c_str(), L"Could not start the game", MB_OK | MB_ICONERROR);
#endif
    glfwTerminate();
    return 1;
}

// Switches between a window and borderless fullscreen, remembering where the window was.
void ApplyDisplaySettings(GLFWwindow* window, const velvet::GraphicsSettings& settings) {
    static int x = 0, y = 0, w = 0, h = 0;
    const bool isFullscreen = glfwGetWindowMonitor(window) != nullptr;
    if (settings.fullscreen != isFullscreen) {
        GLFWmonitor* monitor = glfwGetPrimaryMonitor();
        const GLFWvidmode* mode = monitor ? glfwGetVideoMode(monitor) : nullptr;
        if (settings.fullscreen && mode) {
            glfwGetWindowPos(window, &x, &y);
            glfwGetWindowSize(window, &w, &h);
            glfwSetWindowMonitor(window, monitor, 0, 0, mode->width, mode->height, mode->refreshRate);
        } else if (isFullscreen) {
            glfwSetWindowMonitor(window, nullptr, x, y, w, h, 0);
        }
    }
    glfwSwapInterval(settings.vsync ? 1 : 0); // Some drivers reset this after a mode change
}

} // namespace

int main() {
    // Asset paths are relative to the game folder, wherever the .exe was started from
    std::error_code ec;
    std::filesystem::current_path(velvet::GetExecutableDir(), ec);

    velvet::GameManifest manifest;
    velvet::World world;
    velvet::SceneCamera camera;
    if (!velvet::LoadGameManifest(velvet::GameManifest::kFileName, manifest)) {
        return Fail("game.manifest.json is missing or damaged. Keep it in the same folder as the game.");
    }
    if (!velvet::LoadSceneFile(manifest.startupScene, world, camera)) {
        return Fail("The game's first scene could not be loaded: " + manifest.startupScene);
    }

    if (!glfwInit()) return Fail("Could not start the window system.");
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 3);
    glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
#ifdef __APPLE__
    glfwWindowHint(GLFW_OPENGL_FORWARD_COMPAT, GL_TRUE);
#endif
    glfwWindowHint(GLFW_DEPTH_BITS, 0);   // The scene has its own depth buffer
    glfwWindowHint(GLFW_STENCIL_BITS, 0);

    GLFWwindow* window = glfwCreateWindow(manifest.windowWidth, manifest.windowHeight, manifest.gameName.c_str(), nullptr, nullptr);
    if (!window) return Fail("This PC's graphics driver does not support OpenGL 3.3.");
    glfwMakeContextCurrent(window);
    glfwSetScrollCallback(window, [](GLFWwindow*, double, double y) { g_scrollDeltaY += static_cast<float>(y); });
    if (!gladLoadGL(glfwGetProcAddress)) return Fail("Could not load OpenGL 3.3.");
    glClearColor(0.05f, 0.06f, 0.08f, 1.0f); // Dark until the first picture, not white
    glClear(GL_COLOR_BUFFER_BIT);
    glfwSwapBuffers(window);

    velvet::GraphicsSettings settings = manifest.graphics;
    velvet::GraphicsSettings applied  = settings;
    ApplyDisplaySettings(window, settings);

    velvet::SceneRenderer renderer;
    velvet::VfxManager vfx;
    velvet::DestructionManager destruction;
    velvet::AudioEngine audio;
    velvet::UiSystem ui;
    velvet::InputService input;
    velvet::AnimationManager anim;
    velvet::PhysicsWorld physics;
    velvet::LuaEngine lua;
    velvet::Framebuffer sceneFbo;
    sceneFbo.SetGameOnly(true);
    // Effects first: the renderer waits until the shaders of both are ready
    if (!vfx.Init() || !destruction.Init() || !renderer.Init()) return Fail("Could not set up the graphics shaders.");
    renderer.SetDestructionManager(&destruction);
    audio.Init();
    ui.Init();

    renderer.SetMeshDrawProvider([&](const velvet::World& w, entt::entity e, velvet::CustomMeshDraw& out) {
        return anim.FillMeshDraw(w, e, out);
    });
    physics.SetMeshColliderProvider([&](const velvet::World& w, entt::entity e, velvet::MeshColliderData& out) {
        return anim.FillMeshCollider(w, e, out);
    });

    // Same startup order as Play Mode in Studio: the HUD must exist before scripts bind to it
    int winW = manifest.windowWidth, winH = manifest.windowHeight;
    glfwGetWindowSize(window, &winW, &winH);
    anim.Update(world, 0.0f);
    ui.Update(world, std::max(1, winW), std::max(1, winH));
    physics.Start(world);
    audio.StartPlayOnStartSounds(world);
    lua.Start(world, &physics, &anim, &vfx, &audio, &ui, &input, window, &settings, &camera, &destruction);

    const glm::vec3 up(0.0f, 1.0f, 0.0f);

    double prevTime = glfwGetTime();
    while (!glfwWindowShouldClose(window)) {
        g_scrollDeltaY = 0.0f;
        glfwPollEvents();
        const double now = glfwGetTime();
        const float dt = static_cast<float>(std::clamp(now - prevTime, 0.0001, 0.1));
        prevTime = now;

        int fbW = 0, fbH = 0;
        glfwGetWindowSize(window, &winW, &winH);
        glfwGetFramebufferSize(window, &fbW, &fbH);
        const bool visible = fbW > 0 && fbH > 0; // 0 x 0 while minimized
        winW = std::max(1, winW);
        winH = std::max(1, winH);

        // Input -> scripts
        bool uiConsumed = false;
        if (input.GetMouseBehavior() == velvet::MouseBehavior::Default) {
            double mx = 0.0, my = 0.0;
            glfwGetCursorPos(window, &mx, &my);
            uiConsumed = ui.ProcessPointer(
                static_cast<float>(mx), static_cast<float>(my),
                glfwGetMouseButton(window, GLFW_MOUSE_BUTTON_LEFT) == GLFW_PRESS,
                glfwGetMouseButton(window, GLFW_MOUSE_BUTTON_RIGHT) == GLFW_PRESS,
                g_scrollDeltaY, true);
        }
        input.PollFrame(window, true, 0.0f, 0.0f, static_cast<float>(winW), static_cast<float>(winH), uiConsumed, false);
        lua.DispatchUiEvents(ui.ConsumeUiEvents());
        lua.DispatchInputEvents(input.ConsumeInputEvents(), input.ConsumeMouseDeltas());

        // Simulation
        physics.Update(world, dt);
        lua.DispatchTouchEvents(physics.ConsumeTouchEvents());
        lua.Step(dt);
        const glm::vec3 forward = camera.GetForward(); // Scripts can move workspace.CurrentCamera
        const glm::vec3 camUp = camera.GetUp();
        const glm::mat4 view = glm::lookAt(camera.position, camera.position + forward, camUp);
        anim.Update(world, dt, &physics);
        vfx.SetMaxParticles(settings.maxParticles);
        vfx.Update(world, dt, &physics, &anim);
        destruction.Update(world, dt, &physics);
        audio.SetListener(camera.position, forward, camUp);
        audio.Update(world);

        // Scripts can change Settings at any time
        if (settings.vsync != applied.vsync || settings.fullscreen != applied.fullscreen) {
            ApplyDisplaySettings(window, settings);
            applied = settings;
            continue; // The window size may have changed
        }
        if (!visible) {
            glfwWaitEventsTimeout(0.02);
            continue;
        }

        // 3D scene at renderScale -> bloom & tone mapping -> window -> full-resolution HUD
        const float time = static_cast<float>(now);
        const glm::mat4 proj = glm::perspective(glm::radians(camera.fovDeg), static_cast<float>(fbW) / static_cast<float>(fbH), velvet::kNearPlane, velvet::kFarPlane);
        renderer.SetGraphicsSettings(settings);
        sceneFbo.Resize(fbW, fbH, settings.renderScale);
        sceneFbo.Bind();
        sceneFbo.Clear(renderer.GetSkyColor(world));
        const glm::mat4 drawn = sceneFbo.NextProjection(proj, settings);
        renderer.Render(world, view, drawn, camera.position, {}, false, time);
        sceneFbo.CopyDepthForSoftParticles();
        vfx.Render(world, view, drawn, camera.position, sceneFbo.GetDepthCopyTexture(), sceneFbo.Width(), sceneFbo.Height(), time, &anim);
        sceneFbo.UseSky(renderer.SkyCube());
        sceneFbo.ResolvePostProcess(renderer.UsedLighting(), settings, drawn*view, time, true, fbW, fbH);

        ui.Update(world, winW, winH);
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        glViewport(0, 0, fbW, fbH);
        ui.Render(winW, winH);
        glfwSwapBuffers(window);
    }

    lua.Stop();
    ui.Shutdown();
    audio.StopWorld(&world);
    audio.Shutdown();
    physics.Stop();
    vfx.Shutdown();
    destruction.Shutdown();
    anim.Shutdown();
    sceneFbo.Destroy();
    renderer.Shutdown();
    glfwDestroyWindow(window);
    velvet::PhysicsWorld::ShutdownGlobal();
    glfwTerminate();
    return 0;
}

#include <algorithm>

#include <glad/gl.h>
#include <GLFW/glfw3.h>
#include <glm/gtc/matrix_transform.hpp>

#include "engine/animation/AnimationSystem.hpp"
#include "engine/audio/AudioEngine.hpp"
#include "engine/core/Log.hpp"
#include "engine/ecs/World.hpp"
#include "engine/input/InputService.hpp"
#include "engine/physics/PhysicsWorld.hpp"
#include "engine/render/Framebuffer.hpp"
#include "engine/render/SceneRenderer.hpp"
#include "engine/script/LuaEngine.hpp"
#include "engine/ui/UiSystem.hpp"
#include "engine/vfx/VfxSystem.hpp"

namespace {
float g_scrollDeltaY = 0.0f;
void ScrollCallback(GLFWwindow*, double, double yoffset) {
    g_scrollDeltaY += static_cast<float>(yoffset);
}
} // namespace

int main() {
    if (!glfwInit()) return 1;

    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 3);
    glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
#ifdef __APPLE__
    glfwWindowHint(GLFW_OPENGL_FORWARD_COMPAT, GL_TRUE);
#endif

    GLFWwindow* window = glfwCreateWindow(1280, 720, "Lego Player (Full Runtime + RmlUi HUD)", nullptr, nullptr);
    if (!window) { glfwTerminate(); return 1; }
    glfwMakeContextCurrent(window);
    glfwSwapInterval(1);
    glfwSetScrollCallback(window, ScrollCallback);

    if (!gladLoadGL(glfwGetProcAddress)) { glfwDestroyWindow(window); glfwTerminate(); return 1; }

    lego::SceneRenderer renderer;
    lego::VfxManager vfx;
    lego::AudioEngine audio;
    lego::UiSystem ui;
    lego::InputService input;
    if (!renderer.Init() || !vfx.Init()) return 1;
    audio.Init();
    ui.Init();

    lego::Framebuffer hdrFbo;
    hdrFbo.Create(1280, 720);

    lego::AnimationManager anim;
    lego::PhysicsWorld physics;

    renderer.SetMeshDrawProvider([&](const lego::World& w, entt::entity e, lego::CustomMeshDraw& out) {
        return anim.FillMeshDraw(w, e, out);
    });
    physics.SetMeshColliderProvider([&](const lego::World& w, entt::entity e, lego::MeshColliderData& out) {
        return anim.FillMeshCollider(w, e, out);
    });

    lego::World world;
    world.PopulateDefaultScene();
    anim.Update(world, 0.0f);
    ui.Update(world, 1280, 720);

    physics.Start(world);
    audio.StartPlayOnStartSounds(world);

    lego::LuaEngine lua;
    lua.Start(world, &physics, &anim, &vfx, &audio, &ui, &input, window);

    const glm::vec3 camPos(6.0f, 4.5f, 8.5f);
    const glm::vec3 camTarget(0.0f, 1.5f, 1.0f);
    const glm::vec3 camUp(0.0f, 1.0f, 0.0f);
    const glm::vec3 camFwd = glm::normalize(camTarget - camPos);

    double prevTime = glfwGetTime();
    while (!glfwWindowShouldClose(window)) {
        g_scrollDeltaY = 0.0f;
        glfwPollEvents();
        double now = glfwGetTime();
        float dt = static_cast<float>(std::clamp(now - prevTime, 0.0001, 0.1));
        prevTime = now;

        int winW = 1, winH = 1, fbW = 1, fbH = 1;
        glfwGetWindowSize(window, &winW, &winH);
        glfwGetFramebufferSize(window, &fbW, &fbH);
        winW = std::max(1, winW); winH = std::max(1, winH);
        fbW  = std::max(1, fbW);  fbH  = std::max(1, fbH);

        double mx = 0.0, my = 0.0;
        glfwGetCursorPos(window, &mx, &my);
        bool uiConsumed = false;
        if (input.GetMouseBehavior() == lego::MouseBehavior::Default) {
            uiConsumed = ui.ProcessPointer(
                static_cast<float>(mx), static_cast<float>(my),
                glfwGetMouseButton(window, GLFW_MOUSE_BUTTON_LEFT) == GLFW_PRESS,
                glfwGetMouseButton(window, GLFW_MOUSE_BUTTON_RIGHT) == GLFW_PRESS,
                g_scrollDeltaY, true
            );
        }

        input.PollFrame(window, true, 0.0f, 0.0f, static_cast<float>(winW), static_cast<float>(winH), uiConsumed, false);
        lua.DispatchUiEvents(ui.ConsumeUiEvents());
        lua.DispatchInputEvents(input.ConsumeInputEvents(), input.ConsumeMouseDeltas());

        physics.Update(world, dt);
        lua.DispatchTouchEvents(physics.ConsumeTouchEvents());
        lua.Step(dt);
        anim.Update(world, dt);
        vfx.Update(world, dt, &physics, &anim);

        audio.SetListener(camPos, camFwd, camUp);
        audio.Update(world);

        hdrFbo.Resize(fbW, fbH);
        glm::mat4 view = glm::lookAt(camPos, camTarget, camUp);
        glm::mat4 proj = glm::perspective(glm::radians(60.0f), static_cast<float>(fbW) / static_cast<float>(fbH), 0.1f, 300.0f);

        hdrFbo.Bind();
        hdrFbo.Clear(renderer.GetSkyColor(world));
        renderer.Render(world, view, proj, camPos, entt::null, true, static_cast<float>(now));
        hdrFbo.CopyDepthForSoftParticles();
        vfx.Render(world, view, proj, camPos, hdrFbo.GetDepthCopyTexture(), fbW, fbH, static_cast<float>(now), &anim);
        hdrFbo.Unbind();

        const auto& lc = world.GetLightingSettings();
        hdrFbo.ResolvePostProcess(lc.bloomEnabled, lc.bloomThreshold, lc.bloomIntensity, true, fbW, fbH);

        // Render RmlUi HUD directly onto the swapchain after Bloom & Tone-Mapping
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
    anim.Shutdown();
    hdrFbo.Destroy();
    renderer.Shutdown();
    glfwDestroyWindow(window);
    lego::PhysicsWorld::ShutdownGlobal();
    glfwTerminate();
    return 0;
}
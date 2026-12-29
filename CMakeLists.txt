cmake_minimum_required(VERSION 3.24)
project(StudioVelvet VERSION 1.0.1 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_POLICY_VERSION_MINIMUM 3.5 CACHE STRING "" FORCE)
set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)

# Link the C++ runtime statically in every library, so an exported game is one .exe that
# runs on PCs without the Visual C++ Redistributable.
set(CMAKE_POLICY_DEFAULT_CMP0091 NEW)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
set(USE_MSVC_RUNTIME_LIBRARY_DLL OFF CACHE BOOL "" FORCE) # GLFW
set(LUAU_STATIC_CRT ON CACHE BOOL "" FORCE)

include(FetchContent)
find_package(OpenGL REQUIRED)
find_package(Threads REQUIRED)

# ------------------------------------------------------------------------------
# Dependencies (FetchContent)
# ------------------------------------------------------------------------------

set(GLFW_BUILD_DOCS OFF CACHE BOOL "" FORCE)
set(GLFW_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(GLFW_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(GLFW_INSTALL OFF CACHE BOOL "" FORCE)
FetchContent_Declare(
    glfw
    GIT_REPOSITORY https://github.com/glfw/glfw.git
    GIT_TAG 3.4
    GIT_SHALLOW TRUE
)

FetchContent_Declare(
    glad
    GIT_REPOSITORY https://github.com/Dav1dde/glad.git
    GIT_TAG v2.0.8
    GIT_SHALLOW TRUE
    SOURCE_SUBDIR cmake
)

set(GLM_BUILD_TESTS OFF CACHE BOOL "" FORCE)
FetchContent_Declare(
    glm
    GIT_REPOSITORY https://github.com/g-truc/glm.git
    GIT_TAG 1.0.1
    GIT_SHALLOW TRUE
)

FetchContent_Declare(
    entt
    GIT_REPOSITORY https://github.com/skypjack/entt.git
    GIT_TAG v3.14.0
    GIT_SHALLOW TRUE
)

set(LUAU_BUILD_CLI OFF CACHE BOOL "" FORCE)
set(LUAU_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(LUAU_BUILD_WEB OFF CACHE BOOL "" FORCE)
FetchContent_Declare(
    luau
    GIT_REPOSITORY https://github.com/luau-lang/luau.git
    GIT_TAG 0.750
    GIT_SHALLOW TRUE
)

set(TARGET_UNIT_TESTS OFF CACHE BOOL "" FORCE)
set(TARGET_HELLO_WORLD OFF CACHE BOOL "" FORCE)
set(TARGET_PERFORMANCE_TEST OFF CACHE BOOL "" FORCE)
set(TARGET_SAMPLES OFF CACHE BOOL "" FORCE)
set(TARGET_VIEWER OFF CACHE BOOL "" FORCE)
set(USE_STATIC_MSVC_RUNTIME_LIBRARY ON CACHE BOOL "" FORCE)
set(OVERRIDE_CXX_FLAGS OFF CACHE BOOL "" FORCE)
set(ENABLE_ALL_WARNINGS OFF CACHE BOOL "" FORCE)
set(INTERPROCEDURAL_OPTIMIZATION OFF CACHE BOOL "" FORCE)
set(DEBUG_RENDERER_IN_DEBUG_AND_RELEASE OFF CACHE BOOL "" FORCE)
set(PROFILER_IN_DEBUG_AND_RELEASE OFF CACHE BOOL "" FORCE)
set(USE_SSE4_1 ON  CACHE BOOL "" FORCE)
set(USE_SSE4_2 OFF CACHE BOOL "" FORCE)
set(USE_AVX    OFF CACHE BOOL "" FORCE)
set(USE_AVX2   OFF CACHE BOOL "" FORCE)
set(USE_LZCNT  OFF CACHE BOOL "" FORCE)
set(USE_TZCNT  OFF CACHE BOOL "" FORCE)
set(USE_F16C   OFF CACHE BOOL "" FORCE)
set(USE_FMADD  OFF CACHE BOOL "" FORCE)
FetchContent_Declare(
    JoltPhysics
    GIT_REPOSITORY https://github.com/jrouwe/JoltPhysics.git
    GIT_TAG v5.3.0
    GIT_SHALLOW TRUE
    SOURCE_SUBDIR Build
)

set(ozz_build_tests OFF CACHE BOOL "" FORCE)
set(ozz_build_samples OFF CACHE BOOL "" FORCE)
set(ozz_build_howtos OFF CACHE BOOL "" FORCE)
set(ozz_build_tools OFF CACHE BOOL "" FORCE)
set(ozz_build_fbx OFF CACHE BOOL "" FORCE)
set(ozz_build_gltf OFF CACHE BOOL "" FORCE)
set(ozz_build_data OFF CACHE BOOL "" FORCE)
set(ozz_build_msvc_rt_dll OFF CACHE BOOL "" FORCE)
FetchContent_Declare(
    ozz_animation_dep
    GIT_REPOSITORY https://github.com/guillaumeblanc/ozz-animation.git
    GIT_TAG 0.17.0
    GIT_SHALLOW TRUE
)

FetchContent_Declare(
    cgltf
    GIT_REPOSITORY https://github.com/jkuhlmann/cgltf.git
    GIT_TAG v1.14
    GIT_SHALLOW TRUE
)
FetchContent_Declare(
    stb
    GIT_REPOSITORY https://github.com/nothings/stb.git
    GIT_TAG master
    GIT_SHALLOW TRUE
)

set(MINIAUDIO_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(MINIAUDIO_BUILD_TESTS OFF CACHE BOOL "" FORCE)
FetchContent_Declare(
    miniaudio_dep
    GIT_REPOSITORY https://github.com/mackron/miniaudio.git
    GIT_TAG 0.11.22
    GIT_SHALLOW TRUE
)

# Phase 5B: FreeType (static, zero external compression deps, overrides find_package(Freetype))
set(FT_DISABLE_ZLIB ON CACHE BOOL "" FORCE)
set(FT_DISABLE_BZIP2 ON CACHE BOOL "" FORCE)
set(FT_DISABLE_PNG ON CACHE BOOL "" FORCE)
set(FT_DISABLE_HARFBUZZ ON CACHE BOOL "" FORCE)
set(FT_DISABLE_BROTLI ON CACHE BOOL "" FORCE)
FetchContent_Declare(
    Freetype
    GIT_REPOSITORY https://github.com/freetype/freetype.git
    GIT_TAG VER-2-13-3
    GIT_SHALLOW TRUE
    OVERRIDE_FIND_PACKAGE
)

# Phase 5B: RmlUi 6.1 (Pure Core only — RMLUI_BACKEND NONE prevents any GLAD conflicts!)
set(RMLUI_BACKEND "auto" CACHE STRING "" FORCE)
set(RMLUI_SAMPLES OFF CACHE BOOL "" FORCE)
set(RMLUI_TESTS OFF CACHE BOOL "" FORCE)
set(RMLUI_LUA_BINDINGS OFF CACHE BOOL "" FORCE)
set(RMLUI_SVG_PLUGIN OFF CACHE BOOL "" FORCE)
set(RMLUI_LOTTIE_PLUGIN OFF CACHE BOOL "" FORCE)
set(RMLUI_DEBUGGER OFF CACHE BOOL "" FORCE)
FetchContent_Declare(
    rmlui_dep
    GIT_REPOSITORY https://github.com/mikke89/RmlUi.git
    GIT_TAG 6.1
    GIT_SHALLOW TRUE
)

FetchContent_Declare(
    imgui
    GIT_REPOSITORY https://github.com/ocornut/imgui.git
    GIT_TAG docking
    GIT_SHALLOW TRUE
)

set(IMGUIZMO_BUILD_EXAMPLE OFF CACHE BOOL "" FORCE)
FetchContent_Declare(
    imguizmo
    GIT_REPOSITORY https://github.com/CedricGuillemet/ImGuizmo.git
    GIT_TAG master
    GIT_SHALLOW TRUE
)

# Make FreeType available FIRST and expose Freetype::Freetype alias before RmlUi configures
FetchContent_MakeAvailable(Freetype)
if(TARGET freetype AND NOT TARGET Freetype::Freetype)
    add_library(Freetype::Freetype ALIAS freetype)
endif()
set(FREETYPE_FOUND TRUE CACHE BOOL "" FORCE)
set(FREETYPE_LIBRARIES Freetype::Freetype CACHE STRING "" FORCE)
set(FREETYPE_INCLUDE_DIRS "${freetype_SOURCE_DIR}/include" CACHE PATH "" FORCE)

# Phase 6B: ENet (reliable UDP) for Team Create. Linked to StudioVelvet only, never to exported games.
FetchContent_Declare(
    enet
    GIT_REPOSITORY https://github.com/lsalzman/enet.git
    GIT_TAG v1.3.18
    GIT_SHALLOW TRUE
)

FetchContent_MakeAvailable(enet glfw glad glm entt luau JoltPhysics ozz_animation_dep cgltf stb miniaudio_dep rmlui_dep imgui)

glad_add_library(glad STATIC REPRODUCIBLE API gl:core=3.3)

add_library(imgui STATIC
    ${imgui_SOURCE_DIR}/imgui.cpp
    ${imgui_SOURCE_DIR}/imgui_draw.cpp
    ${imgui_SOURCE_DIR}/imgui_tables.cpp
    ${imgui_SOURCE_DIR}/imgui_widgets.cpp
    ${imgui_SOURCE_DIR}/misc/cpp/imgui_stdlib.cpp
    ${imgui_SOURCE_DIR}/backends/imgui_impl_glfw.cpp
    ${imgui_SOURCE_DIR}/backends/imgui_impl_opengl3.cpp
)
target_include_directories(imgui PUBLIC
    ${imgui_SOURCE_DIR}
    ${imgui_SOURCE_DIR}/backends
    ${imgui_SOURCE_DIR}/misc/cpp
)
target_link_libraries(imgui PUBLIC glfw glad OpenGL::GL)

FetchContent_MakeAvailable(imguizmo)
if(NOT TARGET imguizmo)
    add_library(imguizmo STATIC ${imguizmo_SOURCE_DIR}/ImGuizmo.cpp)
endif()
target_include_directories(imguizmo PUBLIC ${imguizmo_SOURCE_DIR})
target_link_libraries(imguizmo PUBLIC imgui)

# ------------------------------------------------------------------------------
# Runtime Library: VelvetEngineCore (ZERO Editor / ImGui dependencies)
# ------------------------------------------------------------------------------
add_library(VelvetEngineCore STATIC
    engine/core/GraphicsSettings.hpp
    engine/core/GraphicsSettings.cpp
    engine/core/Json.hpp
    engine/core/Legacy.hpp
    engine/core/Log.hpp
    engine/core/Log.cpp
    engine/core/Paths.hpp
    engine/core/Paths.cpp
    engine/core/Uuid.hpp
    engine/core/Uuid.cpp
    engine/ecs/Components.hpp
    engine/ecs/World.hpp
    engine/ecs/World.cpp
    engine/game/GameManifest.hpp
    engine/game/GameManifest.cpp
    engine/input/InputService.hpp
    engine/input/InputService.cpp
    engine/project/AiContext.hpp
    engine/project/Project.hpp
    engine/project/Project.cpp
    engine/physics/PhysicsWorld.hpp
    engine/physics/PhysicsWorld.cpp
    engine/animation/AnimationSystem.hpp
    engine/animation/AnimationSystem.cpp
    engine/vfx/VfxTypes.hpp
    engine/vfx/VfxSerializer.hpp
    engine/vfx/VfxSerializer.cpp
    engine/vfx/VfxSystem.hpp
    engine/vfx/VfxSystem.cpp
    engine/vfx/VfxTypes.cpp
    engine/vfx/VfxPresets.cpp
    engine/vfx/VfxPresetsMore.cpp
    engine/vfx/VfxPresetParts.hpp
    engine/vfx/VfxAdjust.hpp
    engine/vfx/VfxAdjust.cpp
    engine/vfx/VfxMeshes.cpp
    engine/vfx/VfxMeshes.hpp
    engine/vfx/VfxSim.cpp
    engine/vfx/VfxSim.hpp
    engine/vfx/VfxRender.cpp
    engine/vfx/VfxRender.hpp
    engine/vfx/VfxShaders.inl
    engine/vfx/DestructionSystem.hpp
    engine/vfx/DestructionSystem.cpp
    engine/audio/AudioEngine.hpp
    engine/audio/AudioEngine.cpp
    engine/ui/UiSystem.hpp
    engine/ui/UiSystem.cpp
    engine/render/Frustum.hpp
    engine/render/RenderStats.hpp
    engine/render/Shader.hpp
    engine/render/Shader.cpp
    engine/render/ShaderLib.hpp
    engine/render/ShaderLib.cpp
    engine/render/AmbientOcclusion.hpp
    engine/render/AmbientOcclusion.cpp
    engine/render/NoiseTextures.hpp
    engine/render/NoiseTextures.cpp
    engine/render/SkyEnvironment.hpp
    engine/render/SkyEnvironment.cpp
    engine/render/CloudLayer.cpp
    engine/render/UnderwaterLight.cpp
    engine/render/MaterialTextures.cpp
    engine/render/Vegetation.cpp
    engine/ecs/Materials.hpp
    engine/ecs/Materials.cpp
    engine/render/Framebuffer.hpp
    engine/render/Framebuffer.cpp
    engine/render/SceneRenderer.hpp
    engine/render/SceneRenderer.cpp
    engine/terrain/TerrainData.hpp
    engine/terrain/TerrainData.cpp
    engine/terrain/TerrainTextures.hpp
    engine/terrain/TerrainTextures.cpp
    engine/terrain/TerrainRenderer.hpp
    engine/terrain/TerrainRenderer.cpp
    engine/scene/SceneSerializer.hpp
    engine/scene/SceneSerializer.cpp
    engine/script/LuaEngine.hpp
    engine/script/LuaEngine.cpp
    engine/scripting/EnumRegistry.hpp
    engine/scripting/EnumRegistry.cpp
    engine/scripting/TaskScheduler.hpp
    engine/scripting/TaskScheduler.cpp
    engine/scripting/TweenService.hpp
    engine/scripting/TweenService.cpp
)
target_include_directories(VelvetEngineCore
    PUBLIC  ${CMAKE_CURRENT_SOURCE_DIR}
    PRIVATE ${cgltf_SOURCE_DIR} ${stb_SOURCE_DIR} ${miniaudio_dep_SOURCE_DIR}
)
target_link_libraries(VelvetEngineCore
    PUBLIC
        glfw
        glad
        OpenGL::GL
        glm::glm
        EnTT::EnTT
        Luau.VM
        Luau.Compiler
    PRIVATE
        Jolt
        ozz_base
        ozz_animation
        ozz_animation_offline
        RmlUi::Core
        Freetype::Freetype
        Threads::Threads
)
if(UNIX AND NOT APPLE)
    target_link_libraries(VelvetEngineCore PRIVATE dl m)
elseif(APPLE)
    target_link_libraries(VelvetEngineCore PRIVATE "-framework CoreAudio" "-framework AudioToolbox" "-framework CoreFoundation")
endif()

target_compile_definitions(VelvetEngineCore PUBLIC GLFW_INCLUDE_NONE RMLUI_STATIC_LIB VELVET_ENGINE_VERSION="${PROJECT_VERSION}")

if(WIN32)
    target_compile_definitions(VelvetEngineCore PUBLIC NOMINMAX _CRT_SECURE_NO_WARNINGS)
endif()
if(MSVC)
    target_compile_options(VelvetEngineCore PRIVATE /W3 /utf-8)
else()
    target_compile_options(VelvetEngineCore PRIVATE -Wall -Wextra -Wno-unused-parameter)
endif()

# ------------------------------------------------------------------------------
# Standalone Game Runtime: VelvetPlayer (Zero ImGui / Zero Editor Bloat)
# "File > Export Game..." copies and renames this .exe for every exported game.
# ------------------------------------------------------------------------------
add_executable(VelvetPlayer player/player_main.cpp)
target_link_libraries(VelvetPlayer PRIVATE VelvetEngineCore)
target_compile_definitions(VelvetPlayer PRIVATE VELVET_EDITOR=0)
if(MSVC)
    target_compile_options(VelvetPlayer PRIVATE /W3 /utf-8)
    # A game window without a console window behind it (still uses the portable main())
    set_target_properties(VelvetPlayer PROPERTIES WIN32_EXECUTABLE TRUE)
    target_link_options(VelvetPlayer PRIVATE /ENTRY:mainCRTStartup)
endif()

# ------------------------------------------------------------------------------
# Editor Executable: StudioVelvet
# ------------------------------------------------------------------------------
add_executable(StudioVelvet
    editor/building/BuildTools.hpp
    editor/building/BuildTools.cpp
    editor/building/Keybinds.hpp
    editor/building/Keybinds.cpp
    editor/building/Selection.hpp
    editor/building/TerrainBrush.hpp
    editor/building/TerrainBrush.cpp
    editor/building/TerrainGenerator.hpp
    editor/building/TerrainGenerator.cpp
    editor/building/TerrainRing.hpp
    editor/building/TerrainRing.cpp
    editor/building/UndoRedoStack.hpp
    editor/building/UndoRedoStack.cpp
    editor/ui/AnimatedBackground.hpp
    editor/ui/AnimatedBackground.cpp
    editor/ui/CurveEditor.hpp
    editor/ui/CurveEditor.cpp
    editor/ui/CodeColors.hpp
    editor/ui/CodeColors.cpp
    editor/ui/ThemeManager.hpp
    editor/ui/ThemeManager.cpp
    editor/ui/Widgets.hpp
    editor/ui/Widgets.cpp
    editor/EditorCamera.hpp
    editor/EditorCamera.cpp
    editor/VfxStudioPanel.hpp
    editor/VfxStudioPanel.cpp
    editor/VfxStudioInspector.cpp
    editor/VfxStudioSimple.cpp
    editor/VfxGallery.hpp
    editor/VfxGallery.cpp
    editor/VfxStage.hpp
    editor/VfxStage.cpp
    editor/GameExporter.hpp
    editor/GameExporter.cpp
    editor/collab/AssetSync.hpp
    editor/collab/AssetSync.cpp
    editor/collab/ByteStream.hpp
    editor/collab/CollabSession.hpp
    editor/collab/CollabSession.cpp
    editor/collab/Crypto.hpp
    editor/collab/Crypto.cpp
    editor/collab/DirectTransport.hpp
    editor/collab/DirectTransport.cpp
    editor/collab/GitCloudSync.hpp
    editor/collab/GitCloudSync.cpp
    editor/collab/MqttClient.hpp
    editor/collab/MqttClient.cpp
    editor/collab/NetTransport.hpp
    editor/collab/NetTransport.cpp
    editor/collab/OnlineConfig.hpp
    editor/collab/OnlineTransport.hpp
    editor/collab/OnlineTransport.cpp
    editor/collab/PeerSocket.hpp
    editor/collab/PeerSocket.cpp
    editor/collab/SceneSync.hpp
    editor/collab/SceneSync.cpp
    editor/collab/SecureLink.hpp
    editor/collab/SecureLink.cpp
    editor/collab/Sha256.hpp
    editor/collab/Sha256.cpp
    editor/collab/WebSocketClient.hpp
    editor/collab/WebSocketClient.cpp
    editor/ProjectTemplates.hpp
    editor/ProjectTemplates.cpp
    editor/StudioApp.hpp
    editor/StudioApp.cpp
    editor/StudioAssets.cpp
    editor/StudioCollab.cpp
    editor/StudioEdit.cpp
    editor/StudioExplorer.cpp
    editor/StudioHub.cpp
    editor/StudioProject.cpp
    editor/StudioProperties.cpp
    editor/StudioRibbon.cpp
    editor/StudioScriptEditor.cpp
    editor/StudioSettings.cpp
    editor/StudioTerrain.cpp
    editor/StudioViewport.cpp
    editor/UserFiles.hpp
    editor/UserFiles.cpp
    editor/main.cpp
)
target_link_libraries(StudioVelvet PRIVATE VelvetEngineCore imgui imguizmo enet)
target_include_directories(StudioVelvet PRIVATE ${enet_SOURCE_DIR}/include ${stb_SOURCE_DIR})
if(WIN32)
    target_link_libraries(StudioVelvet PRIVATE ws2_32 winmm winhttp bcrypt)
endif()
target_compile_definitions(StudioVelvet PRIVATE VELVET_EDITOR=1)
add_dependencies(StudioVelvet VelvetPlayer) # Export Game needs an up-to-date VelvetPlayer beside it
if(MSVC)
    target_compile_options(StudioVelvet PRIVATE /W3 /utf-8)
endif()

option(VELVET_LIGHTING_TESTS "Build OpenGL lighting integration tests" OFF)
if(VELVET_LIGHTING_TESTS)
    enable_testing()
    add_executable(LightingSmoke tests/LightingSmoke.cpp)
    target_link_libraries(LightingSmoke PRIVATE VelvetEngineCore)
    target_compile_definitions(LightingSmoke PRIVATE VELVET_EDITOR=0)
    add_test(NAME LightingSmoke COMMAND LightingSmoke)
endif()

# ------------------------------------------------------------------------------
# Headless Runtime Verification Tests: VelvetRuntimeTests
# ------------------------------------------------------------------------------
add_executable(VelvetRuntimeTests
    tests/phase8a_test_runner.cpp
    editor/collab/GitCloudSync.hpp
    editor/collab/GitCloudSync.cpp
)
target_link_libraries(VelvetRuntimeTests PRIVATE VelvetEngineCore)
if(MSVC)
    target_compile_options(VelvetRuntimeTests PRIVATE /W3 /utf-8)
endif()

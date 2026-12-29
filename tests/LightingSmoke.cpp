// Run from a build directory on a machine with OpenGL 3.3.
#include "engine/ecs/AeroShowcase.hpp"
#include "engine/render/Framebuffer.hpp"
#include <vector>
#include "engine/render/SceneRenderer.hpp"
#include "engine/scene/SceneSerializer.hpp"
#include "engine/script/LuaEngine.hpp"
#include "engine/core/Log.hpp"
#include <GLFW/glfw3.h>
#include <glm/gtc/matrix_transform.hpp>
#include <cstdio>

using namespace velvet;
#define CHECK(expr) do { if(!(expr)){std::fprintf(stderr,"Failed line %d: %s\n",__LINE__,#expr);return 1;} } while(false)

int main(){
    LightingConfig config;
    for(int i=0;i<int(std::size(kPresetNames));++i){
        auto json=EncodeLightingPreset(BuiltinLighting(i));
        CHECK(DecodeLightingPreset(json,config));
        CHECK(EncodeLightingPreset(config)==json);
    }
    auto before=EncodeLightingPreset(config);
    CHECK(!DecodeLightingPreset(R"({"sunColor":[1,0]})",config));
    CHECK(!DecodeLightingPreset(R"({"exposure":"bad"})",config));
    CHECK(!DecodeLightingPreset(R"({"toneMapping":"bad"})",config));
    CHECK(!DecodeLightingPreset("{}",config));
    CHECK(EncodeLightingPreset(config)==before);
    LightingConfig opposite=config;
    opposite.sunDirection=-config.sunDirection;
    CHECK(std::abs(glm::length(BlendLighting(config,opposite,.5f).sunDirection)-1.f)<.001f);

    World source,world;
    source.ResetEmpty();
    LuaEngine lua;
    CHECK(lua.Start(source));
    lua.ExecuteSnippet(R"lua(
        assert(LightingPresets.Apply("FrutigerAero"))
        Lighting.Exposure = 4
        local saved = LightingPresets.Save()
        assert(LightingPresets.Apply("Noir"))
        assert(not LightingPresets.Apply("invalid"))
        assert(LightingPresets.Apply(saved, 1))
        for _, kind in ipairs({"AreaLight", "EmissiveLight", "PointLight", "SpotLight"}) do
            local light = Instance.new(kind, workspace)
            light.Position = Vector3.new(1, 3, 1)
            light.CastShadows = true
            light.Width = 4
            light.Falloff = 3
        end
        local p = Instance.new("Part", workspace)
        p.Name = "Occluder"
        p.Position = Vector3.new(1, 1, 1)
        p.WorldUV = true
        p.UVScale = 2
    )lua");
    lua.Step(.5f);
    CHECK(std::abs(source.GetLightingSettings().exposure-(BuiltinLighting(5).exposure+4.f)*.5f)<.001f);
    lua.Step(.5f);
    CHECK(source.GetLightingSettings().exposure==4.f);
    lua.Stop();
    {   // A look applied to a scene with terrain must not hide the terrain in fog made for a baseplate
        World land;
        land.ResetEmpty();
        CHECK(lua.Start(land));
        lua.ExecuteSnippet(R"lua(assert(LightingPresets.Apply("FrutigerAero")))lua");
        CHECK(land.GetLightingSettings().fogEnd==BuiltinLighting(0).fogEnd);
        land.Registry().get<TerrainComponent>(land.CreateInstance(ClassType::Terrain,"Terrain",land.GetWorkspace())).worldSize=512;
        lua.ExecuteSnippet(R"lua(assert(LightingPresets.Apply("FrutigerAero")))lua");
        CHECK(land.GetLightingSettings().fogEnd==768.f);
        lua.ExecuteSnippet(R"lua(assert(LightingPresets.Apply("Noir")))lua");
        CHECK(land.GetLightingSettings().fogEnd==BuiltinLighting(5).fogEnd);
        lua.Stop();
    }
    {   // Whether real grass grows is up to the scene, never to a look
        World lawn;
        lawn.ResetEmpty();
        CHECK(!lawn.GetLightingSettings().grassEnabled);
        for(int i=0;i<int(std::size(kPresetNames));++i) CHECK(!BuiltinLighting(i).grassEnabled);
        CHECK(lua.Start(lawn));
        for(const bool on:{true,false}){
            auto& l=lawn.Registry().get<LightingComponent>(lawn.GetLighting());
            l.grassEnabled=on; l.grassHeight=.4f;
            for(auto* name:kPresetNames) lua.ExecuteSnippet(std::string("assert(LightingPresets.Apply('")+name+"'))");
            CHECK(l.grassEnabled==on && l.grassHeight==.4f);
            CHECK(l.sunIntensity==BuiltinLighting(7).sunIntensity);
            lua.ExecuteSnippet("assert(LightingPresets.Apply('FrutigerAero',1)) Lighting.GrassEnabled="+std::string(on?"false":"true"));
            for(int i=0;i<20;++i) lua.Step(.1f);
            CHECK(l.grassEnabled==!on && l.skyMidColor==BuiltinLighting(0).skyMidColor);
        }
        lua.Stop();
    }
    ToggleAero(source);
    SceneCamera cam;
    std::string error;
    CHECK(DeserializeScene(SerializeScene(source,cam),world,cam,error));
    auto& registry=world.Registry();
    CHECK(registry.view<LightComponent>().size()==5);
    for(auto kind:{"AreaLight","EmissiveLight","SpotLight","PointLight"}){
        auto e=world.FindFirstChild(world.GetWorkspace(),kind);
        auto* light=registry.try_get<LightComponent>(e);
        CHECK(light && light->castShadows && light->width==4 && light->falloff==3);
    }
    auto* part=registry.try_get<PartComponent>(world.FindFirstChild(world.GetWorkspace(),"Occluder"));
    CHECK(part && part->worldUV && part->uvScale==2);

    CHECK(glfwInit());
    glfwWindowHint(GLFW_VISIBLE,GL_FALSE);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR,3);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR,3);
    glfwWindowHint(GLFW_OPENGL_PROFILE,GLFW_OPENGL_CORE_PROFILE);
    auto* window=glfwCreateWindow(640,360,"Lighting smoke",nullptr,nullptr);
    CHECK(window);
    glfwMakeContextCurrent(window);
    CHECK(gladLoadGL(glfwGetProcAddress));
    {
        SceneRenderer renderer;
        CHECK(renderer.Init());
        auto v=glm::lookAt(cam.position,cam.position+cam.GetForward(),glm::vec3(0,1,0));
        auto p=glm::perspective(glm::radians(60.f),640.f/360.f,.1f,400.f);
        for(bool game:{false,true}){
            Framebuffer fb;
            fb.SetGameOnly(game);
            for(int q=0;q<4;++q){
                GraphicsSettings g;
                g.SetQuality(GraphicsQuality(q));
                renderer.SetGraphicsSettings(g);
                fb.Resize(640,360,g.renderScale);
                for(int i=0;i<int(std::size(kPresetNames));++i){
                    auto& l=registry.get<LightingComponent>(world.GetLighting());
                    l=BuiltinLighting(i);
                    fb.Bind();
                    fb.Clear(l.fogColor);
                    const auto drawn=fb.NextProjection(p,g);
                    renderer.Render(world,v,drawn,cam.position,{},!game,1.f);
                    fb.CopyDepthForSoftParticles();
                    fb.ResolvePostProcess(l,g,drawn*v,1.f,game,640,360);
                    if(!game){ // Studio draws the picture over its own window, which must not shine through
                        std::vector<unsigned char> image(640*360*4);
                        glActiveTexture(GL_TEXTURE0);
                        glBindTexture(GL_TEXTURE_2D,fb.GetColorTexture());
                        glGetTexImage(GL_TEXTURE_2D,0,GL_RGBA,GL_UNSIGNED_BYTE,image.data());
                        size_t open=0;
                        for(size_t n=3;n<image.size();n+=4) open+=image[n]!=255;
                        CHECK(open==0);
                    }
                    CHECK(glGetError()==GL_NO_ERROR);
                }
            }
        }
    }
    glfwDestroyWindow(window);
    glfwTerminate();
    for(auto& entry:Logger::Snapshot()) CHECK(entry.level!=LogLevel::Error);
    std::puts("Lighting presets, Luau, scene IO and 64 render combinations passed.");
}

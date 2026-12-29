#pragma once
#include <cmath>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>
#include "engine/ecs/Materials.hpp"
#include "engine/ecs/World.hpp"

namespace velvet {
// Only remove a helper we can identify by its tagged child, never an unrelated folder.
inline entt::entity AeroGroup(World& w) {
    for(auto e:w.GetChildren(w.GetWorkspace())){
        const auto& inst=w.Registry().get<InstanceComponent>(e);
        if(inst.classType==ClassType::Folder && inst.name=="Frutiger Aero Showcase" &&
           w.FindFirstChild(e,"Aero Pool")!=entt::null) return e;
    }
    return entt::null;
}
// Clean water, green hills and soap bubbles of every size. Nothing is in the way of players.
inline void ToggleAero(World& w) {
    auto group=AeroGroup(w);
    if(group!=entt::null){ w.DestroyEntity(group); return; }
    group=w.CreateInstance(ClassType::Folder,"Frutiger Aero Showcase",w.GetWorkspace());
    auto& reg=w.Registry();
    entt::entity folder=group;
    const auto part=[&](const char* name,glm::vec3 pos,glm::vec3 size,unsigned color,const char* material="GlossyAero",bool ball=false)->PartComponent& {
        const auto e=w.CreateInstance(ClassType::Part,name,folder);
        auto& tr=reg.get<TransformComponent>(e);
        tr.size=size; tr.position=pos;
        reg.get<PhysicsBodyComponent>(e).canCollide=false;
        auto& p=reg.get<PartComponent>(e);
        p.color=Rgb(color); p.shape=ball?0:1; p.locked=true; p.receiveCaustics=false;
        ApplyMaterial(p,FindMaterial(material));
        return p;
    };

    // Water
    part("Spring bed",{0,.012f,-2},{12,.024f,7},0x70bcc7,"Sand").receiveCaustics=true;
    part("Aero Pool",{0,.158f,-2},{12,.28f,7},0x00eeff,"Water");
    for(const float i:{-1.f,1.f}){
        part("Porcelain",{i*6.12f,.155f,-2},{.24f,.31f,7.48f},0xeaffff);
        part("Porcelain",{0,.155f,-2+i*3.62f},{12,.31f,.24f},0xeaffff);
    }

    // Bubbles
    for(const glm::vec4 v:{glm::vec4(-.6f,3.9f,-4.6f,3.4f),{-4.3f,3.5f,1.4f,1.9f},{4.6f,3.6f,.6f,2.2f},{2.7f,1.5f,1.4f,1.1f},{-1.5f,1.3f,1.8f,.7f},{-5.8f,5.2f,-2.4f,1.f},{2.9f,5.4f,-1.8f,.7f},
        {7.4f,1.9f,1.6f,1.f},{-6.9f,1.7f,2.2f,1.3f},{.8f,2.4f,3.6f,.34f},{8.8f,5.6f,-7,1.6f},{-10.5f,4.4f,-8,1.4f}})
        part("Pearl",glm::vec3(v),glm::vec3(v.w),0xffffff,"SoapBubble",true).bubbleMotion=true;

    // Round hills in the green of the ground
    folder=w.CreateInstance(ClassType::Folder,"Hills",group);
    const auto ground=w.FindFirstChild(w.GetWorkspace(),"Baseplate");
    const auto* plate=ground==entt::null?nullptr:reg.try_get<PartComponent>(ground);
    const auto hill=[&](glm::vec3 at,glm::vec3 size){ auto& p=part("Hill",at,size,0x6f9c38,"Grass",true); if(plate && plate->material=="Grass") p.color=plate->color; };
    hill({-17.5f,-1.4f,-14.5f},{20,7.6f,15}); hill({18,-1.6f,-15.5f},{19,8.6f,16}); hill({-7,-1.8f,-23},{24,6.4f,12}); hill({5,-3.2f,-33},{44,11,20});

    auto lamp=w.CreateInstance(ClassType::SpotLight,"Noir spotlight",group);
    auto& spot=reg.get<LightComponent>(lamp);
    spot.enabled=false; spot.brightness=12; spot.range=19; spot.spotAngle=43;
    auto& mount=reg.get<TransformComponent>(lamp);
    mount.position={-2,7,1}; mount.SetEulerDegrees({-67,0,0});
    auto e=w.CreateInstance(ClassType::VfxSystem,"Sun glints",group);
    reg.get<TransformComponent>(e).position={0,1,-2};
    auto& fx=reg.get<VfxSystemComponent>(e);
    fx=VfxSystemComponent{};
    VfxEmitterConfig star;
    star.name="Pearlescent stars"; star.proceduralShape=4; star.spawnRate=9;
    star.shape=VfxSpawnShape::Box; star.shapeBoxExtents={5,.8f,3};
    star.speedMin=.14f; star.speedMax=.56f; star.dissolveEnabled=false;
    star.emissiveBoost=4; star.sizeMin=.27f; star.sizeMax=.64f;
    star.sizeOverLife={{0,0},{.45f,1},{1,0}};
    star.colorOverLife={{0,{1,1,1,1}},{1,{.48f,.97f,1,0}}};
    fx.emitters.push_back(star);
    w.UpdateTransforms();
}
} // namespace velvet

#pragma once
#include "engine/ecs/World.hpp"

namespace lego {
// Only remove a helper we can identify by its tagged child, never an unrelated folder.
inline entt::entity AeroGroup(World& w) {
    for(auto e:w.GetChildren(w.GetWorkspace())){
        const auto& inst=w.Registry().get<InstanceComponent>(e);
        if(inst.classType==ClassType::Folder && inst.name=="Frutiger Aero Showcase" &&
           w.FindFirstChild(e,"Aero Pool")!=entt::null) return e;
    }
    return entt::null;
}
inline void ToggleAero(World& w) {
    auto group=AeroGroup(w);
    if(group!=entt::null){ w.DestroyEntity(group); return; }
    group=w.CreateInstance(ClassType::Folder,"Frutiger Aero Showcase",w.GetWorkspace());
    auto& reg=w.Registry();
    auto part=[&](const char* name,glm::vec3 pos,glm::vec3 size,unsigned color)->PartComponent& {
        auto e=w.CreateInstance(ClassType::Part,name,group);
        auto& tr=reg.get<TransformComponent>(e);
        tr.size=size; tr.position=pos;
        reg.get<PhysicsBodyComponent>(e).canCollide=false;
        auto& p=reg.get<PartComponent>(e);
        p.color=Rgb(color);
        p.locked=true;
        return p;
    };
    auto& pool=part("Aero Pool",{0,.037f,-2},{12,.072f,7},0x00eeff);
    pool.surfaceType="GlossyWater"; pool.glossiness=.99f; pool.reflectivity=.58f;
    pool.specularStrength=1.7f; pool.fresnelStrength=.94f;
    for(int i:{-1,1}){
        part("Porcelain",{i*6.12f,.06f,-2},{.24f,.12f,7.48f},0xeaffff);
        part("Porcelain",{0,.06f,-2+i*3.62f},{12,.12f,.24f},0xeaffff);
    }
    for(glm::vec4 v:{glm::vec4(-3.4f,2,-1,1.55f),{2.6f,1.45f,0,1.1f},{1.55f,2.8f,-2.7f,1.95f},
        {-1,1.2f,1,.63f},{-2.45f,3.55f,-1.8f,.72f},{3.8f,2.45f,-.55f,.45f}}){
        auto& b=part("Pearl",glm::vec3(v),glm::vec3(v.w),0xc8ffff);
        b.surfaceType="GlassBubble"; b.transparency=.63f; b.iridescence=1;
        b.glossiness=.98f; b.reflectivity=.7f; b.fresnelStrength=1.4f; b.bubbleMotion=true;
    }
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
    star.name="Pearlescent stars"; star.proceduralShape=4; star.spawnRate=16;
    star.shape=VfxSpawnShape::Box; star.shapeBoxExtents={5,.8f,3};
    star.speedMin=.14f; star.speedMax=.56f; star.dissolveEnabled=false;
    star.emissiveBoost=4; star.sizeMin=.11f; star.sizeMax=.35f;
    star.sizeOverLife={{0,0},{.45f,1},{1,0}};
    star.colorOverLife={{0,{1,1,1,1}},{1,{.48f,.97f,1,0}}};
    fx.emitters.push_back(star);
    w.UpdateTransforms();
}
} // namespace lego

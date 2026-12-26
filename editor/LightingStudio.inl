// Shared widgets for the inspector and Lighting Studio.
namespace {
constexpr const char* groups[]={"Presets","Sky & Sun","Surface & Shadows","Fog & God Rays","Caustics","Color Grading & FX"};
constexpr const char* looks[]={"Frutiger Aero","Frutiger Aqua (Underwater)","Anime HoYoverse","PGR Cyber Matrix","Golden Sunset","Dark Horror / Noir"};
LightingComponent Look(int i){
    LightingComponent v;
    if(!i) return v;
    v.causticsEnabled=false;
    v.vibrance=1; v.saturation=1; v.lensFlareEnabled=false;
    v.godRaysEnabled=false;
    if(i==1){
        v.skyZenithColor=Rgb(0x004080); v.skyMidColor=Rgb(0x00a9be); v.skyHorizonColor=Rgb(0x00848e);
        v.cloudsEnabled=false; v.fogStart=0; v.fogEnd=37; v.fogMode="Exp2"; v.fogColor=Rgb(0x006e87);
        v.sunScatterColor=Rgb(0x57faff); v.godRaysEnabled=true; v.godRaysIntensity=1.65f;
        v.godRaysColor=Rgb(0x24eaff); v.causticsEnabled=true; v.causticsMaxHeight=100;
        v.causticsIntensity=1.15f; v.underwaterWaveIntensity=.004f; v.colorFilter=Rgb(0x71efff);
        v.vignetteIntensity=.32f; v.sunDirection=glm::normalize(glm::vec3(-.35f,.12f,-1.f));
    } else if(i==2){
        v.shadingBlend=1; v.celSteps=3; v.celSmoothness=.012f; v.sunColor=Rgb(0xffdbac);
        v.shadowColor=Rgb(0x6871bf); v.outlineEnabled=true; v.outlineThickness=.028f;
        v.skyMidColor=Rgb(0x72beff); v.bloomIntensity=.16f; v.saturation=1.13f;
    } else if(i==4){
        v.clockTime=17.55f; v.sunAzimuth=230; v.UpdateSun();
        v.skyZenithColor=Rgb(0x43328a); v.skyMidColor=Rgb(0xff816b); v.skyHorizonColor=Rgb(0xffda82);
        v.sunColor=Rgb(0xffab53); v.cloudShadowColor=Rgb(0xc96161); v.cloudColor=Rgb(0xffd599);
        v.fogColor=Rgb(0xf98465); v.sunScatterColor=Rgb(0xffd657); v.godRaysEnabled=true;
        v.godRaysIntensity=.75f; v.godRaysColor=Rgb(0xffba66); v.shadowColor=Rgb(0x673358);
        v.skyAmbientColor=Rgb(0xffa480); v.groundBounceColor=Rgb(0xae4857); v.temperature=.35f;
        v.bloomTint=Rgb(0xffb265); v.lensFlareEnabled=true;
    } else {
        bool noir=i==5;
        v.cloudsEnabled=false; v.sunIntensity=noir?.09f:.26f; v.sunColor=Rgb(0x667bff);
        v.skyZenithColor=Rgb(0x030417); v.skyMidColor=Rgb(0x101331); v.skyHorizonColor=Rgb(0x26354c);
        v.groundColor=v.shadowColor=v.ambientColor=Rgb(0x07091b);
        v.skyAmbientColor=Rgb(0x253059); v.groundBounceColor=Rgb(0x141426);
        v.fogStart=1; v.fogEnd=noir?31.f:90.f; v.fogMode="Exp"; v.fogColor=Rgb(noir?0x020203:0x101433);
        v.sunScatterColor=Rgb(0x234292); v.rimColor=Rgb(0x02ecff); v.rimStrength=noir?.06f:1.6f;
        v.bloomThreshold=.68f; v.bloomIntensity=noir?.28f:1.4f; v.bloomTint=Rgb(0x44fcff);
        v.saturation=noir?.15f:1.16f; v.vignetteColor=glm::vec3(0); v.vignetteIntensity=noir?.89f:.4f;
        v.contrast=1.21f; v.toneMapping="ACES Filmic";
        if(noir) v.skyZenithColor=v.skyMidColor=v.skyHorizonColor=v.groundColor=Rgb(0x06080a);
    }
    return v;
}
template<typename T> bool DrawValue(const char* name,T& v,double low,double high){
    if constexpr(std::is_same_v<T,bool>) return EditBool(v);
    else if constexpr(std::is_same_v<T,glm::vec3>){
        if(!strcmp(name,"SunDirection")) return ImGui::DragFloat3("##v",&v.x,.01f,-1,1);
        return EditColor(v);
    } else if constexpr(std::is_same_v<T,int>) return ImGui::SliderInt("##v",&v,int(low),int(high));
    else if constexpr(std::is_same_v<T,float>)
        return ImGui::DragFloat("##v",&v,float(high-low)*.002f,float(low),float(high),high<.1?"%.5f":"%.3f",ImGuiSliderFlags_AlwaysClamp);
    else {
        if(!strcmp(name,"SkyboxTexture")) return ImGui::InputTextWithHint("##v","assets/sky.jpg",&v);
        bool changed=false;
        if(ImGui::BeginCombo("##v",v.c_str())){
            auto options=[&](std::initializer_list<const char*> opts){
                for(auto s:opts) if(ImGui::Selectable(s,v==s)){v=s; changed=true;}
            };
            if(!strcmp(name,"ToneMapping")) options({"Vibrant","Neutral","ACES Filmic","AgX","Reinhard"});
            else if(!strcmp(name,"FogMode")) options({"Linear","Exp","Exp2"});
            else options({"Standard","GlassBubble","GlossyWater"});
            ImGui::EndCombo();
        }
        return changed;
    }
}
void AfterEdit(LightingComponent& l,const char* n){
    if(!strcmp(n,"SunAzimuth")||!strcmp(n,"ClockTime")) l.UpdateSun();
    if(!strcmp(n,"SunDirection") && glm::length(l.sunDirection)<.001f) l.UpdateSun();
}
}
void StudioApp::DrawLightingStudio(){
    ImGui::SetNextWindowSize(ImVec2(490*UiScale(),590*UiScale()),ImGuiCond_FirstUseEver);
    if(!ImGui::Begin("Lighting Studio",&m_showLighting)){ImGui::End();return;}
    auto& w=ActiveWorld();
    auto& l=w.Registry().get<LightingComponent>(w.GetLighting());
    m_fieldsHovered|=ImGui::IsWindowHovered(ImGuiHoveredFlags_RootAndChildWindows);
    ImGui::BeginDisabled(LockedByTeammate(w.GetLighting())!=nullptr);
    ImGui::TextDisabled("LIGHTING & ATMOSPHERE   /   LIVE PREVIEW");
    if(ImGui::CollapsingHeader(groups[0],ImGuiTreeNodeFlags_DefaultOpen)){
        for(int i=0;i<6;i++){
            if(i%2) ImGui::SameLine();
            float width=i%2?-1.f:(ImGui::GetContentRegionAvail().x-ImGui::GetStyle().ItemSpacing.x)*.5f;
            if(ImGui::Button(looks[i],ImVec2(width,32*UiScale()))){
                l=Look(i); m_editName="Apply lighting preset";
                auto scene=AeroGroup(w);
                if(scene!=entt::null){
                    auto ground=w.FindFirstChild(w.GetWorkspace(),"Baseplate");
                    if(auto* p=w.Registry().try_get<PartComponent>(ground)) p->receiveCaustics=i==1;
                    auto lamp=w.FindFirstChild(scene,"Noir spotlight");
                    if(auto* spot=w.Registry().try_get<LightComponent>(lamp)) spot->enabled=i==5;
                }
            }
        }
        if(ImGui::Button(AeroGroup(w)==entt::null?"Add Frutiger Aero Showcase":"Remove Frutiger Aero Showcase",ImVec2(-1,0)))
            RecordEdit("Toggle Aero showcase",[&]{ToggleAero(w);});
        ImGui::SetNextItemWidth(-1);
        ImGui::InputTextWithHint("##preset","Project-relative preset path",&m_presetPath);
        bool save=ImGui::Button("Save Preset");
        ImGui::SameLine();
        bool load=ImGui::Button("Load Preset");
        if(save||load){
            if(!m_presetPath.ends_with(".lighting.json")) m_presetPath+=".lighting.json";
            auto file=ResolveInside(m_project.Root(),m_presetPath);
            std::string bytes;
            JsonValue root;
            if(!file) m_presetStatus="Choose a path inside this project.";
            else if(save){
                auto props=SerializeInstanceProperties(w,w.GetLighting());
                m_presetStatus=WriteFileAtomic(*file,props.front().second)?"Saved "+m_presetPath:"Cannot save preset.";
            } else if(ReadFile(*file,bytes)&&JsonParser(bytes).Parse(root)&&root.Get("skyZenithColor")){
                ApplyInstanceProperty(w,w.GetLighting(),"lighting",root);
                m_editName="Load lighting preset"; m_presetStatus="Loaded "+m_presetPath;
            } else m_presetStatus="Missing or invalid lighting preset.";
        }
        ImGui::TextWrapped("%s",m_presetStatus.c_str());
    }
    for(int section=1;section<=5;section++){
        if(!ImGui::CollapsingHeader(groups[section])) continue;
        if(ImGui::BeginTable(groups[section],2,ImGuiTableFlags_RowBg|ImGuiTableFlags_SizingStretchProp)){
            ImGui::TableSetupColumn("Property",0,.46f);
            ImGui::TableSetupColumn("Value",0,.54f);
            auto row=[&](const char* n,auto& value,double lo,double hi){
                ImGui::TableNextColumn(); ImGui::AlignTextToFramePadding(); ImGui::TextUnformatted(n);
                ImGui::TableNextColumn(); ImGui::PushID(n); ImGui::SetNextItemWidth(-1);
                if(DrawValue(n,value,lo,hi)){AfterEdit(l,n); m_editName=std::string("Change ")+n;}
                ImGui::PopID();
            };
#define FIELD(T,m,N,g,lo,hi,d) if(section==g) row(#N,l.m,lo,hi);
#include "engine/ecs/Lighting.inc"
#undef FIELD
            ImGui::EndTable();
        }
    }
    ImGui::EndDisabled();
    ImGui::End();
}

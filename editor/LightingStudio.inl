// Shared widgets for the inspector and Lighting Studio.
namespace {
constexpr const char* groups[]={"Presets","Sky & Sun","Surface & Shadows","Fog & God Rays","Water & Caustics","Color Grading & FX","Soap film & bubbles"};
constexpr const char* looks[]={"Frutiger Aero","Frutiger Aqua (Underwater)","Anime HoYoverse","PGR Cyber Matrix","Golden Sunset","Dark Horror / Noir","Studio","Natural"};
template<typename T> bool DrawValue(const char* name,T& v,double low,double high){
    if constexpr(std::is_same_v<T,bool>) return EditBool(v);
    else if constexpr(std::is_same_v<T,glm::vec3>){
        if(IsDirectionField(name)) return ImGui::DragFloat3("##v",&v.x,.01f,-1,1);
        if(!strcmp(name,"Shadows")||!strcmp(name,"Midtones")||!strcmp(name,"Highlights"))
            return ImGui::ColorEdit3("##v",&v.x,ImGuiColorEditFlags_PickerHueWheel|ImGuiColorEditFlags_NoInputs);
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
            if(!strcmp(name,"ToneMapping")) options({"Vibrant","Neutral","ACES Filmic","AgX","Reinhard","None"});
            else if(!strcmp(name,"FogMode")) options({"None","Linear","Exp","Exp2","Height"});
            else for (const MaterialInfo& m : Materials()) options({m.name});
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
    if(ToggleSwitch("3D grass",l.grassEnabled)){
        m_editName=l.grassEnabled?"Turn on 3D grass":"Turn off 3D grass";
        if(l.grassEnabled && l.grassHeight<=.01f) l.grassHeight=LightingConfig{}.grassHeight;
    }
    if(ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip)) ImGui::SetTooltip("Real blades on everything made of Grass. Off: a flat lawn. Looks never change this.");
    ImGui::SameLine();
    ImGui::BeginDisabled(!l.grassEnabled);
    ImGui::SetNextItemWidth(-1);
    if(ImGui::SliderFloat("##GrassHeight",&l.grassHeight,.05f,1.f,"Height %.2f m",ImGuiSliderFlags_AlwaysClamp)) m_editName="Change GrassHeight";
    ImGui::EndDisabled();
    if(ImGui::CollapsingHeader(groups[0],ImGuiTreeNodeFlags_DefaultOpen)){
        for(int i=0;i<int(std::size(looks));i++){
            if(i%2) ImGui::SameLine();
            float width=i%2?-1.f:(ImGui::GetContentRegionAvail().x-ImGui::GetStyle().ItemSpacing.x)*.5f;
            if(ImGui::Button(looks[i],ImVec2(width,32*UiScale()))){
                LightingConfig look=BuiltinLighting(i); KeepGrass(l,look); l=look; FitFogToTerrain(w,l); m_editName="Apply lighting preset";
                auto scene=AeroGroup(w);
                if(scene!=entt::null){
                    auto ground=w.FindFirstChild(w.GetWorkspace(),"Baseplate");
                    if(auto* p=w.Registry().try_get<PartComponent>(ground);p && p->receiveCaustics){if(!m_isPlaying) m_undo.Track(w,w.GetUuid(ground)); p->receiveCaustics=false;} // Only the pool; under water everything gets them
                    auto lamp=w.FindFirstChild(scene,"Noir spotlight");
                    if(auto* spot=w.Registry().try_get<LightComponent>(lamp);spot && spot->enabled!=(i==5)){if(!m_isPlaying) m_undo.Track(w,w.GetUuid(lamp)); spot->enabled=i==5;}
                }
            }
        }
        const auto shown=AeroGroup(w);
        if(ImGui::Button(shown==entt::null?"Add Frutiger Aero Showcase":"Remove Frutiger Aero Showcase",ImVec2(-1,0))){
            const CollabUser* user=shown==entt::null?nullptr:AnyLockedByTeammate({shown});
            if(user) ShowPill(user->name+" is editing that");
            else RecordEdit(AeroGroup(w)==entt::null?"Add Aero showcase":"Remove Aero showcase",[&]{
                if(const auto old=AeroGroup(w);old!=entt::null) m_undo.Track(w,w.GetUuid(old),true);
                ToggleAero(w);
                if(const auto made=AeroGroup(w);made!=entt::null) m_undo.TrackCreated(w.GetUuid(made));
            });
        }
        if(ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip)) ImGui::SetTooltip("Scenery that goes with the look: a pool, green hills and soap bubbles.\nAll in one folder. Undo or this button takes it away again.");
        ImGui::SetNextItemWidth(-1);
        ImGui::InputTextWithHint("##preset","Project-relative preset path",&m_presetPath);
        bool save=ImGui::Button("Save Preset");
        ImGui::SameLine();
        bool load=ImGui::Button("Load Preset");
        if(save||load){
            if(!m_presetPath.ends_with(".lighting.json")) m_presetPath+=".lighting.json";
            auto file=ResolveInside(m_project.Root(),m_presetPath);
            std::string bytes;
            LightingConfig next;
            if(!file) m_presetStatus="Choose a path inside this project.";
            else if(save){
                auto props=EncodeLightingPreset(l);
                m_presetStatus=WriteFileAtomic(*file,props)?"Saved "+m_presetPath:"Cannot save preset.";
            } else if(ReadFile(*file,bytes)&&DecodeLightingPreset(bytes,next)){
                KeepGrass(l,next); l=next;
                m_editName="Load lighting preset"; m_presetStatus="Loaded "+m_presetPath;
            } else m_presetStatus="Missing or invalid lighting preset.";
        }
        ImGui::TextWrapped("%s",m_presetStatus.c_str());
    }
    for(int section=1;section<int(std::size(groups));section++){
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

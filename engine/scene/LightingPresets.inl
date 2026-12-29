// Shared by the editor, player and Luau. All preset data uses the scene schema.
LightingConfig BuiltinLighting(int i){
    LightingComponent v;
    if(!i){
        // The picture of the style: a deep blue sky that is almost white at the horizon, white clouds, fresh
        // lime grass, a white sun high in a corner, light shadows and everything clear and sharp
        v.skyZenithColor=Rgb(0x0058c8); v.skyMidColor=Rgb(0x1b93ea); v.skyHorizonColor=Rgb(0xb4e8fb); v.skyCurve=.74f;
        v.groundColor=Rgb(0x7da634); v.rayleigh=.05f; v.mie=.10f;
        v.cloudCoverage=.36f; v.cloudBank=.75f; v.cloudSoftness=.11f; v.cloudDensity=1.1f; v.cloudShadowColor=Rgb(0x9fc8f0); v.cloudShadowStrength=1.05f; v.cloudScale=.9f;
        v.sunAzimuth=248; v.clockTime=16.05f; v.UpdateSun();
        v.kelvinEnabled=false; v.sunColor=Rgb(0xfffdf4); v.sunIntensity=2.05f; v.sunSize=.05f; v.sunCore=9; v.sunGlowRadius=.55f;
        v.haloColor=Rgb(0xe9faff); v.haloIntensity=.85f; v.lensFlareIntensity=.45f;
        v.shadingBlend=0; v.skyAmbientColor=Rgb(0xbfe6ff); v.groundBounceColor=Rgb(0xb8e86a); v.ambientColor=Rgb(0x3a5468); v.bounceIntensity=.98f;
        v.shadowColor=Rgb(0x7fb2dc); v.shadowStrength=.92f; v.aoColor=Rgb(0x2c6a9c); v.aoStrength=.8f; v.colorBleeding=1.3f; v.rimStrength=.12f;
        v.grassTint=Rgb(0x607e26); v.grassTintStrength=.86f;
        v.fogColor=Rgb(0xdff4ff); v.fogStart=45; v.fogEnd=520; v.sunScatterColor=Rgb(0xb9b6a0);
        v.godRaysEnabled=false;
        v.waterColor=Rgb(0x17c3ec); v.underwaterColor=Rgb(0x12a6dc); v.waterGlint=7; v.waveStrength=.28f;
        v.exposure=.88f; v.contrast=1.10f; v.saturation=1.08f; v.vibrance=1.06f;
        v.bloomThreshold=1.35f; v.bloomIntensity=.20f; v.bloomTint=Rgb(0xf2fbff); v.vignetteIntensity=0; v.sharpen=.18f;
        v.bubbleGlint=8; v.bubbleTint=glm::vec3(1);
        return v;
    }
    v.kelvinEnabled=false;
    v.causticsEnabled=false;
    if(i==6 || i==7){
        v.cloudsEnabled=i==7; v.lensFlareEnabled=false; v.godRaysEnabled=false;
        v.saturation=1; v.vibrance=1; v.bloomIntensity=.09f; v.sparklesEnabled=false;
        v.bubbleTint=glm::vec3(1);
        v.toneMapping="ACES Filmic"; v.rimStrength=.04f; v.clockTime=14.5f; v.UpdateSun();
        if(i==6){
            v.skyZenithColor=Rgb(0x717680); v.skyMidColor=Rgb(0xc8cdd2); v.skyHorizonColor=Rgb(0xe1e5ee);
            v.groundColor=v.groundBounceColor=Rgb(0x797980); v.skyAmbientColor=Rgb(0xc4c9d1);
            v.fogEnabled=false; v.shadowColor=Rgb(0x32363c); v.shadowSoftness=3.f;
        } else {
            v.clockTime=15.6f; v.sunAzimuth=235; v.UpdateSun();
            v.skyZenithColor=Rgb(0x2b5fa6); v.skyMidColor=Rgb(0x6fa3d8); v.skyHorizonColor=Rgb(0xc6d6e3); v.skyCurve=.85f; v.rayleigh=.18f; v.mie=.35f;
            v.groundColor=Rgb(0x8b9a62); v.groundBounceColor=Rgb(0x5f6650); v.skyAmbientColor=Rgb(0xaec6de);
            v.ambientColor=Rgb(0x1a1d20); v.shadowColor=Rgb(0x2a333d); v.shadowStrength=1; v.aoColor=Rgb(0x14171a); v.aoStrength=1.3f;
            v.sunColor=Rgb(0xfff0d6); v.sunIntensity=2.7f; v.bounceIntensity=1.35f; v.waterBounce=0; v.shadingBlend=0;
            v.cloudShadowColor=Rgb(0x9aa9ba); v.cloudSoftness=.13f; v.cloudCoverage=.44f; v.sunSize=.03f; v.haloIntensity=.45f; v.haloColor=Rgb(0xffeed0);
            v.exposure=1.05f; v.contrast=1.02f; v.saturation=.98f; v.bloomIntensity=.12f; v.bloomThreshold=1.6f; v.bloomTint=Rgb(0xffffff);
            v.vignetteColor=Rgb(0x000000); v.vignetteIntensity=.10f; v.rimStrength=0;
            v.autoExposure=.4f; v.cloudGroundShadows=.4f; v.roundedEdges=1; v.colorBleeding=1.2f;
            v.fogColor=Rgb(0xb9cbdb); v.fogStart=30; v.fogEnd=750; v.sunScatterColor=Rgb(0x6d6048);
        }
        return v;
    }
    v.vibrance=1; v.saturation=1; v.lensFlareEnabled=false;
    v.godRaysEnabled=false;
    if(i==1){
        v.underwater=true; v.waterSurfaceY=14; v.underwaterColor=Rgb(0x1fb4e0); v.underwaterDensity=.075f; v.absorption=Rgb(0xea5520);
        v.skyZenithColor=Rgb(0x1f7fd8); v.skyMidColor=Rgb(0x6cc6f4); v.skyHorizonColor=Rgb(0xd8f4ff); v.groundColor=Rgb(0x2a7f8e);
        v.cloudsEnabled=false; v.fogEnabled=false; v.sunSize=.05f;
        v.clockTime=14.2f; v.sunAzimuth=235; v.UpdateSun();
        v.sunColor=Rgb(0xfffaf0); v.sunIntensity=2.2f; v.skyAmbientColor=Rgb(0x9fe4ff); v.bounceIntensity=.9f; v.shadingBlend=0; v.shadowStrength=.8f;
        v.shadowColor=Rgb(0x0a5f92); v.waveStrength=.34f; v.sunbeams=1; v.grassTint=Rgb(0xb8b48c); v.grassTintStrength=.65f; // A pale sea bed
        v.causticsEnabled=true; v.causticsMaxHeight=100; v.causticsIntensity=1.3f; v.causticsColor=Rgb(0xf0fff8); v.underwaterWaveIntensity=.0012f;
        v.vignetteIntensity=.18f; v.vignetteColor=Rgb(0x03365f); v.saturation=1.08f; v.sparklesEnabled=false; v.bloomIntensity=.28f; v.bloomThreshold=1.2f;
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
        v.cloudsEnabled=false; v.sunIntensity=noir?.55f:.6f; v.sunColor=Rgb(noir?0xc8d0e0:0x8c9cff);
        v.skyZenithColor=Rgb(0x0b0e30); v.skyMidColor=Rgb(0x20265e); v.skyHorizonColor=Rgb(0x4a5f92);
        v.groundColor=Rgb(0x1c2040); v.shadowColor=Rgb(0x20244c); v.ambientColor=Rgb(noir?0x26272b:0x2b3058);
        v.skyAmbientColor=Rgb(noir?0x5a5e66:0x5668b0); v.groundBounceColor=Rgb(noir?0x303034:0x3c3a6a); v.sunSize=.04f;
        v.fogStart=1; v.fogEnd=noir?70.f:140.f; v.fogMode="Exp"; v.fogColor=Rgb(noir?0x15161a:0x232a5c);
        v.sunScatterColor=Rgb(0x234292); v.rimColor=Rgb(0x02ecff); v.rimStrength=noir?.06f:1.6f;
        v.bloomThreshold=.68f; v.bloomIntensity=noir?.28f:1.4f; v.bloomTint=Rgb(0x44fcff);
        v.saturation=noir?.15f:1.16f; v.vignetteColor=glm::vec3(0); v.vignetteIntensity=noir?.75f:.35f;
        v.contrast=noir?1.1f:1.12f; v.exposure=noir?2.f:1.25f; v.toneMapping="ACES Filmic";
        if(noir) v.skyZenithColor=v.skyMidColor=v.skyHorizonColor=v.groundColor=Rgb(0x15171b);
    }
    return v;
}

std::string EncodeLightingPreset(const LightingConfig& c){
    std::ostringstream stream;
    ObjectWriter o(stream);
#define FIELD(T,m,N,g,l,h,d) o.Field(#m,c.m);
#include "engine/ecs/Lighting.inc"
#undef FIELD
    o.End();
    return stream.str();
}

namespace {
template<class T> bool ReadSetting(const JsonValue& o,const char* name,T& value,double lo,double hi){
    const auto* j=o.Get(name);
    if(!j) return true;
    using K=JsonValue::Kind;
    if constexpr(std::is_same_v<T,glm::vec3>){
        if(j->kind!=K::Array || j->arr.size()!=3) return false;
        for(auto& n:j->arr) if(n.kind!=K::Number || !std::isfinite(float(n.num))) return false;
        value=j->AsVec3(value);
        if(!IsDirectionField(name)) value=glm::clamp(value,0.f,1.f);
        else if(!std::isfinite(glm::dot(value,value))) return false;
    } else if constexpr(std::is_same_v<T,bool>){
        if(j->kind!=K::Bool) return false;
        value=j->boolean;
    } else if constexpr(std::is_same_v<T,std::string>){
        if(j->kind!=K::String) return false;
        value=j->str;
    } else {
        if(j->kind!=K::Number || !std::isfinite(j->num)) return false;
        value=T(std::clamp(j->num,lo,hi));
    }
    return true;
}
template<class T> T BlendSetting(const T& a,const T& b,float t){
    if constexpr(std::is_same_v<T,int>) return int(std::round(a+(b-a)*t));
    else if constexpr(std::is_same_v<T,bool> || std::is_same_v<T,std::string>) return t<.5f?a:b;
    else return glm::mix(a,b,t);
}
}
bool DecodeLightingPreset(const std::string& json,LightingConfig& result){
    JsonValue o;
    if(!JsonParser(json).Parse(o) || o.kind!=JsonValue::Kind::Object) return false;
    LightingConfig c;
    bool any=false;
#define FIELD(T,m,N,g,l,h,d) if(o.Get(#m)){any=true; if(!ReadSetting(o,#m,c.m,l,h))return false;}
#include "engine/ecs/Lighting.inc"
#undef FIELD
    if(!any) return false;
    if(c.fogMode!="None" && c.fogMode!="Linear" && c.fogMode!="Exp" &&
       c.fogMode!="Exp2" && c.fogMode!="Height") return false;
    if(c.toneMapping!="Vibrant" && c.toneMapping!="Neutral" && c.toneMapping!="ACES Filmic" &&
       c.toneMapping!="AgX" && c.toneMapping!="Reinhard" && c.toneMapping!="None") return false;
    if(!o.Get("sunDirection") || glm::length(c.sunDirection)<.0001f)c.UpdateSun();
    result=c;
    return true;
}

LightingConfig BlendLighting(const LightingConfig& a,const LightingConfig& b,float t){
    if(t<=0)return a;
    if(t>=1)return b;
    LightingConfig c;
#define FIELD(T,m,N,g,l,h,d) c.m=BlendSetting(a.m,b.m,t);
#include "engine/ecs/Lighting.inc"
#undef FIELD
    c.environmentRotation=a.environmentRotation+std::remainder(b.environmentRotation-a.environmentRotation,360.f)*t;
    auto unit=[](glm::vec3 d){return glm::length(d)>.0001f?glm::normalize(d):glm::vec3(0,1,0);};
    auto x=unit(a.sunDirection),y=unit(b.sunDirection);
    float cosine=std::clamp(glm::dot(x,y),-1.f,1.f);
    if(cosine>.9999f) c.sunDirection=unit(glm::mix(x,y,t));
    else{
        glm::vec3 tangent=y-x*cosine;
        if(glm::length(tangent)<.0001f) tangent=glm::cross(x,std::abs(x.y)<.9f?glm::vec3(0,1,0):glm::vec3(1,0,0));
        float arc=std::acos(cosine)*t;
        c.sunDirection=x*std::cos(arc)+unit(tangent)*std::sin(arc);
    }
    // Fade energy through switches so a disabled source does not pop on at mid-blend.
#define FADE(sw,v) c.sw=a.sw||b.sw; c.v=glm::mix(a.sw?a.v:0.f,b.sw?b.v:0.f,t)
    FADE(sunEnabled,sunIntensity); FADE(cloudsEnabled,cloudDensity);
    FADE(bloomEnabled,bloomIntensity); FADE(godRaysEnabled,godRaysIntensity);
    FADE(lensFlareEnabled,lensFlareIntensity); FADE(causticsEnabled,causticsIntensity);
    FADE(rimEnabled,rimStrength); FADE(underwater,underwaterDensity);
    FADE(fogEnabled,fogDensity); FADE(heightFogEnabled,heightFogDensity);
    FADE(chromaticEnabled,chromaticAberration); FADE(shadowsEnabled,shadowStrength);
    FADE(aoEnabled,aoStrength); FADE(sparklesEnabled,glintIntensity);
#undef FADE
    return c;
}

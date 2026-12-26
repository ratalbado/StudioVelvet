// Shared procedural environment for the sky and glossy reflections.
const char* kEnvironment = R"GLSL(
uniform vec3 uSkyZenithColor,uSkyMidColor,uSkyHorizonColor,uGroundColor;
uniform float uSkyCurve,uSunSize,uSunGlowRadius,uSunIntensity;
uniform bool uPanorama;
uniform sampler2D uSkyTexture;
vec3 environment(vec3 r) {
    if (uPanorama) return texture(uSkyTexture, vec2(atan(r.z,r.x)*.159155+.5,.5-asin(clamp(r.y,-1.,1.))*.31831)).rgb;
    float y=pow(clamp(r.y,0.,1.),max(.05,uSkyCurve));
    vec3 sky=mix(uSkyHorizonColor,uSkyMidColor,smoothstep(0.,.21,y));
    return mix(mix(sky,uSkyZenithColor,smoothstep(.16,.88,y)),uGroundColor,smoothstep(0.,.45,-r.y));
}
)GLSL";
const char* kSkyVert=R"GLSL(#version 330 core
out vec3 ray;
uniform mat4 uInvVP;
void main(){
    vec2 p=vec2((gl_VertexID<<1)&2,gl_VertexID&2)*2.-1.;
    ray=(uInvVP*vec4(p,1.,1.)).xyz;
    gl_Position=vec4(p,1.,1.);
}
)GLSL";
const std::string kSkyFrag=std::string("#version 330 core\n")+kEnvironment+R"GLSL(
in vec3 ray;
layout(location=0) out vec4 color;
layout(location=1) out uint id;
uniform vec3 uSunDir,uSunColor,uCloudColor,uCloudShadowColor;
uniform bool uCloudsEnabled;
uniform float uTime,uCloudSpeed,uCloudDensity,uCloudCoverage,uCloudSoftness;
uniform int uQuality;
float hash(vec2 p){
    vec3 q=fract(p.xyx*vec3(.1031,.103,.0973));
    q+=dot(q,q.yzx+33.33);
    return fract((q.x+q.y)*q.z);
}
float noise(vec2 p){
    vec2 i=floor(p),f=fract(p);
    f=f*f*(3.-2.*f);
    return mix(mix(hash(i),hash(i+vec2(1,0)),f.x),mix(hash(i+vec2(0,1)),hash(i+1.),f.x),f.y);
}
void main(){
    vec3 r=normalize(ray), c=environment(r);
    float d=length(r-uSunDir);
    float glow=exp(-3.*d/max(.001,uSunGlowRadius));
    c+=uSunColor*uSunIntensity*(glow*.85+5.*(1.-smoothstep(uSunSize,uSunSize+.006,d)));
    if(uCloudsEnabled && r.y>.005 && !uPanorama){
        vec2 p=r.xz*2.4/(r.y+.125)+uTime*uCloudSpeed*vec2(1.,.35);
        float n=.59*noise(p)+.27*noise(p*2.2+3.1);
        n+=uQuality>0?.14*noise(p*5.4):.07;
        float a=smoothstep(1.-uCloudCoverage-uCloudSoftness,1.-uCloudCoverage+uCloudSoftness,n);
        vec3 cloud=mix(uCloudShadowColor,uCloudColor,smoothstep(.26,.71,n)+.2*glow);
        c=mix(c,cloud*(1.+.35*glow),clamp(a*uCloudDensity,0.,1.)*smoothstep(.05,.25,d)*smoothstep(.01,.13,r.y));
    }
    color=vec4(c,1.); id=0u;
}
)GLSL";
const char* kSurface=R"GLSL(
uniform float uShadingBlend,uShadowStrength,uGlossiness,uSpecularStrength,uReflectivity,uFresnelStrength,uIridescence;
uniform vec3 uSkyAmbientColor,uGroundBounceColor,uEmissiveColor;
uniform float uEmissiveIntensity,uTransparency;
uniform int uSurfaceType,uFogMode,uLightCount;
uniform bool uHeightFogEnabled,uCausticsEnabled,uReceiveCaustics;
uniform float uHeightFogY,uHeightFogDensity,uSunScatterPower,uCausticsScale,uCausticsSpeed,uCausticsIntensity,uCausticsMaxHeight;
uniform vec3 uHeightFogColor,uSunScatterColor,uCausticsColor;
struct LocalLight {vec4 posRange; vec4 radiance; vec4 cone;};
layout(std140) uniform LightBlock {LocalLight lights[16];};
float web(vec2 p,float t){
    p+=.54*sin(p.yx*1.51+t);
    float v=sin(p.x+t)+sin(p.y-t*.7)+sin(p.x+p.y+t*.43);
    return 1.-smoothstep(.015,.18,abs(v));
}
void main(){
    vec3 N=normalize(vNormal),V=normalize(uCamPos-vWorldPos),L=uSunDir;
    vec3 base=uColor*texture(uAlbedoMap,vUV).rgb;
    bool water=uSurfaceType==2, bubble=uSurfaceType==1;
    float edge=0.;
    if(water){
        vec2 p=vWorldPos.xz;
        vec2 ripple=sin(p*vec2(1.7,2.3)+uTime*1.3)+.53*cos((p.yx+p*.42)*4.2-uTime*1.7);
        N=normalize(N+vec3(ripple.x,0.,ripple.y)*.066);
        float shore=min(min(vUV.x,vUV.y),min(1.-vUV.x,1.-vUV.y));
        edge=(1.-smoothstep(0.,.055,shore))*(.55+.45*ripple.x);
        base=mix(vec3(.01,.82,.85),vec3(.0,.26,.77),pow(1.-max(dot(V,N),0.),1.5))*mix(vec3(1.),uColor,.24);
    }
    float ndl=max(dot(N,L),0.),f=1.-clamp(dot(V,N),0.,1.);
    float fres=f*f*f*f*f, vis=mix(1.,SampleShadow(N,L),uShadowStrength);
    float steps=float(max(uCelSteps-1,1)), s=max(.001,uCelSmoothness);
    float band=(floor(ndl*steps)+smoothstep(.5-s,.5+s,fract(ndl*steps)))/steps;
    float lit=mix(ndl,band,uShadingBlend)*vis;
    vec3 hemi=mix(uGroundBounceColor,uSkyAmbientColor,.5+.5*N.y);
    vec3 c=base*(uAmbientColor+.35*hemi+mix(.43*uShadowColor,.67*uSunColor*uSunIntensity,lit));
    float gloss=water?.994:uGlossiness;
    float power=exp2(2.+9.*gloss);
    vec3 R=reflect(-V,N);
    float spec=pow(max(dot(R,L),0.),power);
    c+=uSunColor*vis*uSunIntensity*uSpecularStrength*mix(spec,step(.45,spec),uShadingBlend)*(water?5.:1.6);
    for(int i=0;i<uLightCount;++i){
        LocalLight l=lights[i];
        vec3 delta=l.posRange.xyz-vWorldPos;
        float dist=length(delta);
        if(dist>=l.posRange.w) continue;
        vec3 D=delta/max(dist,.0001);
        float a=1.-dist/l.posRange.w;
        a*=a;
        if(l.cone.w>-.5) a*=smoothstep(l.cone.w,mix(l.cone.w,1.,.34),dot(-D,l.cone.xyz));
        c+=l.radiance.rgb*a*(base*max(dot(N,D),0.)+uSpecularStrength*pow(max(dot(R,D),0.),power));
    }
    float refl=clamp(uReflectivity*(.12+.32*gloss)+fres*uFresnelStrength,0.,.94);
    vec3 env=environment(R);
    c=mix(c,env+spec*uSunColor*uSunIntensity,refl);
    c+=uRimColor*uRimStrength*f*f*f;
    vec3 film=.5+.5*cos(f*19.+N.y*3.+vec3(0.,2.09,4.19));
    c=mix(c,c*(.2+film)+film*(.25+f),uIridescence);
    if(bubble) c=c*.56+env*(.09+.45*fres)+vec3(2.)*smoothstep(.94,.997,dot(R,normalize(vec3(-.65,.65,.4))));
    c+=uEmissiveColor*uEmissiveIntensity+edge*vec3(.4,.8,.86);
    if(uReceiveCaustics && uCausticsEnabled && vWorldPos.y<=uCausticsMaxHeight){
        vec2 p=(vWorldPos.xz+vWorldPos.y*vec2(.38,.24))*uCausticsScale;
        float t=uTime*uCausticsSpeed;
        c+=uCausticsColor*uCausticsIntensity*(web(p,t)+.58*web(p.yx*1.31,-t*.76))*(.25+.75*max(N.y,0.));
    }
    float dist=distance(uCamPos,vWorldPos);
    if(uHeightFogEnabled){
        float h=max(0.,uHeightFogY-vWorldPos.y);
        c=mix(c,uHeightFogColor,1.-exp(-h*uHeightFogDensity*min(dist*.12,1.)));
    }
    if(uFogEnabled!=0){
        float z=max(0.,dist-uFogStart)/max(.001,uFogEnd-uFogStart);
        float fog=uFogMode==0?min(z,1.):1.-exp(-2.6*(uFogMode==1?z:z*z));
        c=mix(c,uFogColor+uSunScatterColor*uSunIntensity*pow(max(dot(-V,L),0.),uSunScatterPower),fog);
    }
    if(uSelected!=0)c=mix(c,vec3(.24,.7,1.),.24);
    float alpha=1.-uTransparency;
    if(bubble) alpha=clamp(alpha*(.46+f*1.95+spec*4.),0.,1.);
    FragColor=vec4(c,alpha);
    FragEntityID=uEntityID;
}
)GLSL";

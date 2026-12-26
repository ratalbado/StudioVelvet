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
uniform sampler2D uWaterNoise;
uniform int uQuality;

// The same two currents bend the light on the bottom and tilt the surface.
// RG = wave slopes, B = concentrated flux, A = softer transmitted light.
vec2 current(vec2 p, float t, vec2 dx, vec2 dy) {
    vec2 a=textureGrad(uWaterNoise,p*.61+t*vec2(.048,-.032),dx*.61,dy*.61).rg-.5;
    if(uQuality==0) return a;
    vec2 b=textureGrad(uWaterNoise,p.yx*1.07+t*vec2(-.035,.041),dx.yx*1.07,dy.yx*1.07).gr-.5;
    return a+.58*b;
}
vec3 causticLight(vec2 uv,vec2 flow,float t,vec2 dx,vec2 dy) {
    vec2 q=uv+.061*flow+t*vec2(-.011,.008);
    vec4 ray=textureGrad(uWaterNoise,q,dx,dy);
    vec3 core=vec3(ray.b);
    if(uQuality==3){
        // Small spectral separation along the refracting normal.
        vec2 split=flow*.0038;
        core.r=textureGrad(uWaterNoise,q-split,dx,dy).b;
        core.b=textureGrad(uWaterNoise,q+split,dx,dy).b;
    }
    vec3 light=3.05*core+.16*ray.a;
    if(uQuality>=2){
        mat2 crossWave=mat2(1.04,.77,-.77,1.04);
        vec2 q2=crossWave*uv-.05*flow.yx+t*vec2(.017,.012);
        vec4 crossing=textureGrad(uWaterNoise,q2,crossWave*dx,crossWave*dy);
        // Shift focus between the moving wave groups instead of sliding a fixed decal.
        float focus=smoothstep(-.28,.28,flow.x-flow.y);
        light*=.57+.58*focus;
        light+=crossing.b*(1.45-1.22*focus+1.18*ray.a)+.06*crossing.a;
    }
    return light*clamp(1.+.87*flow.x-.54*flow.y,.5,1.6);
}
void main(){
    vec3 N=normalize(vNormal),V=normalize(uCamPos-vWorldPos),L=uSunDir;
    vec3 base=uColor*texture(uAlbedoMap,vUV).rgb;
    bool water=uSurfaceType==2, bubble=uSurfaceType==1;
    float edge=0.;
    float t=uTime*uCausticsSpeed;
    // Refract the sunlight into the water (air/water IOR ratio ~0.75).
    vec3 sunRay=refract(-L,vec3(0.,1.,0.),.75);
    vec2 uv=(vWorldPos.xz+vWorldPos.y*sunRay.xz/max(.1,-sunRay.y))*(uCausticsScale*.094);
    // Evaluate gradients before the per-fragment waterline test.
    vec2 dx=dFdx(uv),dy=dFdy(uv);
    bool project=uReceiveCaustics && uCausticsEnabled && uCausticsIntensity>0.
                 && uSunIntensity>0. && L.y>0. && vWorldPos.y<=uCausticsMaxHeight;
    vec2 flow=vec2(0.);
    if(water || project) flow=current(uv,t,dx,dy);
    if(water){
        vec2 fine=vec2(0.);
        if(uQuality>0) fine=texture(uWaterNoise,uv*3.4+vec2(.081,.037)*t).rg-.5;
        vec2 ripple=flow+.52*fine;
        // Capillary waves perturb the refraction less than the reflected sky.
        flow+=.19*fine;
        N=normalize(N+vec3(ripple.x,0.,ripple.y)*.54);
        float shore=min(min(vUV.x,vUV.y),min(1.-vUV.x,1.-vUV.y));
        edge=(1.-smoothstep(0.,.036,shore))*clamp(.32+ripple.x,0.,1.);
        float grazing=1.-clamp(dot(V,N),0.,1.);
        base=mix(vec3(.006,.48,.52),vec3(.002,.09,.19),grazing)*mix(vec3(1.),uColor,.36);
        base*=clamp(1.+.85*ripple.y-.44*ripple.x,.68,1.36);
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
    if(water) {
        refl=clamp(uReflectivity*.18+fres*uFresnelStrength,0.,.97);
        env+=uSunColor*uSunIntensity*.35*pow(max(dot(R,L),0.),48.);
    }
    c=mix(c,env+spec*uSunColor*uSunIntensity,refl);
    c+=uRimColor*uRimStrength*f*f*f;
    vec3 film=.5+.5*cos(f*19.+N.y*3.+vec3(0.,2.09,4.19));
    c=mix(c,c*(.2+film)+film*(.25+f),uIridescence);
    if(bubble) c=c*.56+env*(.09+.45*fres)+vec3(2.)*smoothstep(.94,.997,dot(R,normalize(vec3(-.65,.65,.4))));
    c+=uEmissiveColor*uEmissiveIntensity+edge*vec3(.4,.8,.86);
    if(project){
        if(water) uv-=.024*V.xz;
        vec3 rays=causticLight(uv,flow,t,dx,dy);
        float facing=max(dot(N,-sunRay),0.);
        float transmission=water ? 1.60*(1.-refl) : .54;
        c+=uCausticsColor*uCausticsIntensity*rays*transmission*vis*(.12+.88*facing)*min(uSunIntensity,2.)*smoothstep(0.,.09,L.y);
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

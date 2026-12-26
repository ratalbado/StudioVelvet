// Sky and reflection rays share one weather model and the same moving horizon.
const char* kEnvironment = R"GLSL(
uniform vec3 uSkyZenithColor,uSkyMidColor,uSkyHorizonColor,uGroundColor;
uniform float uSkyCurve,uSunSize,uSunGlowRadius,uSunIntensity,uSunCore;
uniform bool uPanorama,uCloudsEnabled;
uniform sampler2D uSkyTexture,uCloudAtlas,uDetail;
uniform vec3 uCloudColor,uCloudShadowColor,uHaloColor;
uniform float uEnvAngle,uRayleigh,uMie,uHaloIntensity,uSilverLining;
uniform float uCloudScale,uCloudSpeed,uCloudCoverage,uCloudDensity,uCloudSoftness;
uniform int uQuality;
vec3 linearColor(vec3 x){
    return mix(x/12.92,pow(max((x+.055)/1.055,vec3(0)),vec3(2.4)),step(vec3(.04045),x));
}
vec3 environment(vec3 r,vec3 sun,vec3 tint,float time,bool detailed){
    float elevation=asin(clamp(r.y,-1.,1.));
    float az=(atan(r.z,r.x+.000001)+uEnvAngle)*.15915494+.5;
    if(uPanorama)return texture(uSkyTexture,vec2(az,.5-elevation*.31831)).rgb;
    float y=pow(clamp(r.y,0.,1.),max(.05,uSkyCurve));
    vec3 sky=mix(linearColor(uSkyHorizonColor),linearColor(uSkyMidColor),smoothstep(0.,.145,y));
    sky=mix(sky,linearColor(uSkyZenithColor),smoothstep(.06,.36,y));
    sky=mix(sky,linearColor(uGroundColor),smoothstep(.0,.24,-r.y));
    float d=length(r-sun);
    float halo=exp(-5.5*d/max(.001,uSunGlowRadius));
    sky+=uRayleigh*linearColor(uSkyMidColor)*(.22+.24*dot(r,sun)*dot(r,sun));
    sky+=uSunIntensity*(uHaloColor*halo*uHaloIntensity+tint*uMie*halo*halo);
    if(uCloudsEnabled && detailed && r.y>0. && uCloudCoverage>0.){
        vec2 uv=vec2(az+time*uCloudSpeed*.035,elevation*.85/uCloudScale);
        vec2 w=uv*vec2(5.33,1.);
        vec3 n=texture(uDetail,w*1.65+time*uCloudSpeed*vec2(.13,-.034)).rgb-.5;
        vec3 fine=texture(uDetail,w*8.3-n.xy*.06).rgb-.5;
        vec2 warp=(n.xy*.035+fine.xy*.010)*vec2(.1875,1.);
        vec4 puff=texture(uCloudAtlas,uv+warp);
        float density=puff.g+n.z*.36+fine.z*.19+uCloudCoverage-.46;
        density*=smoothstep(.0,.16,puff.g);
        float edge=max(.018,uCloudSoftness);
        float cover=smoothstep(.45-edge,.45+edge,density)*smoothstep(0.,.041,r.y);
        cover*=1.-smoothstep(.87,1.,uv.y);
        float h=clamp(puff.r+.38*n.z+.21*fine.z,.0,1.);
        float lit=smoothstep(.22,.92,h);
        vec3 cloud=mix(linearColor(uCloudShadowColor),linearColor(uCloudColor),lit);
        cloud*=.68+.36*min(uSunIntensity,1.7);
        cloud+=tint*uSilverLining*(1.-smoothstep(.12,.63,puff.b))*(.16+halo*2.)*uSunIntensity;
        sky=mix(sky,cloud,clamp(cover*uCloudDensity,0.,1.));
    }
    float disc=1.-smoothstep(uSunSize,uSunSize+.004,d);
    return sky+tint*uSunIntensity*(uSunCore*disc+halo*halo*halo);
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
uniform vec3 uSunDir,uSunColor;
uniform float uTime;
uniform bool uUnderwater;
uniform float uUnderwaterDensity;
uniform vec3 uUnderwaterColor;
void main(){
    vec3 c=environment(normalize(ray),uSunDir,uSunColor,uTime,true);
    if(uUnderwater)c=mix(c,linearColor(uUnderwaterColor),1.-exp(-20.*uUnderwaterDensity));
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
struct LocalLight {vec4 posRange; vec4 radiance; vec4 cone; vec4 axisX; vec4 axisY; vec4 params;};
uniform int uBoxCount;
uniform mat4 uBoxes[12];
uniform float uBounceIntensity,uEnvironmentIntensity,uFogDensity,uRimPower,uFresnelBoost,uGlossBoost,uSpecularMultiplier,uWaterBounce;
uniform vec3 uWaterBounceColor;
uniform mat4 uProjection,uViewRotation;
uniform sampler2D uSceneColor,uSceneDepth;
uniform vec4 uMaterialParams;
uniform bool uUnderwater;
uniform vec3 uWaterColor,uAbsorption,uUnderwaterColor,uBubbleTint;
uniform float uWaterDepthScale,uUnderwaterDensity,uWaterIOR,uWaveStrength,uMicroRipples,uRefraction,uFoamWidth,uWaterGlint;
uniform float uBubbleRim,uFilmStrength,uBubbleBend,uBubbleGlint;
float eyeDepth(float z){
    return uProjection[3][2]/min(-.000001,z*2.-1.+uProjection[2][2]);
}
vec2 refractedUV(vec2 uv,vec2 offset){
    vec2 sampleUV=clamp(uv+offset,vec2(.001),vec2(.999));
    return texture(uSceneDepth,sampleUV).r>gl_FragCoord.z ? sampleUV:uv;
}
float localVisibility(vec3 origin,vec3 segment){
    for(int i=0;i<uBoxCount;++i){
        vec3 p=(uBoxes[i]*vec4(origin,1)).xyz;
        vec3 d=mat3(uBoxes[i])*segment;
        vec3 inv=mix(vec3(-1),vec3(1),step(vec3(0),d))/max(abs(d),vec3(.000001));
        vec3 a=(-.5-p)*inv,b=(.5-p)*inv;
        vec3 lo=min(a,b),hi=max(a,b);
        float start=max(lo.x,max(lo.y,lo.z)),end=min(hi.x,min(hi.y,hi.z));
        if(start>0. && start<.999 && start<end)return 0.;
    }
    return 1.;
}
layout(std140) uniform LightBlock {LocalLight lights[16];};
uniform sampler2D uWaterNoise;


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
    vec3 major=abs(N);
    vec2 planar=major.y>=max(major.x,major.z)?vWorldPos.xz:(major.x>major.z?vWorldPos.zy:vWorldPos.xy);
    vec2 texUV=(uMaterialParams.w>.5?planar:vUV)*uMaterialParams.x;
    vec3 albedo=texture(uAlbedoMap,texUV).rgb;
    vec3 base=linearColor(uColor)*albedo;
    bool natural=uSurfaceType>=3;
    if(natural || uMaterialParams.y>0.){
        vec2 p=planar*uMaterialParams.x;
        vec4 macro=texture(uDetail,p*.014);
        vec4 grain=texture(uDetail,mat2(.74,.65,-.65,.74)*p*.34+macro.rg*.12);
        vec4 micro=texture(uDetail,p*vec2(.048,.019)+grain.xy*.012);
        float strength=uMaterialParams.y;
        if(natural){
            float variation=dot(macro.rgb-.5,vec3(.37,.29,.31))+.65*(grain.g-.5);
            float blades=(micro.a-.5)+.45*(grain.a-.5);
            if(uSurfaceType==3 && uQuality>0){
                vec2 uvGrass=mat2(.91,.415,-.415,.91)*p;
                float second=texture(uDetail,uvGrass*vec2(.13,.025)).a-.5;
                blades+=second*.79;
            }
            base*=clamp(1.+strength*(variation+.72*blades),.5,1.52);
            if(uSurfaceType==3)base.r*=.82+macro.b*.39;
            vec2 slope=(grain.rg+micro.bg-1.)*uMaterialParams.z*.53;
            vec3 tangent=major.y>.9?vec3(1,0,0):normalize(cross(N,vec3(0,1,0)));
            N=normalize(N+tangent*slope.x+cross(tangent,N)*slope.y);
        }else{
            if(uMaterialParams.w>.5){
                vec2 turned=mat2(.68,.74,-.74,.68)*texUV*.67;
                base=mix(base,linearColor(uColor)*texture(uAlbedoMap,turned).rgb,strength*macro.r);
            }
            base*=1.+strength*(macro.g-.5)*.42;
        }
    }
    bool water=uSurfaceType==2, bubble=uSurfaceType==1;

    float t=uTime*uCausticsSpeed;
    // Refract the sunlight into the water (air/water IOR ratio ~0.75).
    vec3 sunRay=refract(-L,vec3(0.,1.,0.),1./max(1.01,uWaterIOR));
    vec2 uv=(vWorldPos.xz+vWorldPos.y*sunRay.xz/max(.1,-sunRay.y))*(uCausticsScale*.094);
    // Evaluate gradients before the per-fragment waterline test.
    vec2 dx=dFdx(uv),dy=dFdy(uv);
    bool project=uReceiveCaustics && uCausticsEnabled && uCausticsIntensity>0.
                 && uSunIntensity>0. && L.y>0. && vWorldPos.y<=uCausticsMaxHeight;
    vec2 flow=vec2(0.),ripple=vec2(0.);
    if(water || project) flow=current(uv,t,dx,dy);
    if(water){
        vec2 fine=vec2(0.);
        if(uQuality>0) fine=texture(uWaterNoise,uv*3.4+vec2(.081,.037)*t).rg-.5;
        ripple=flow+uMicroRipples*fine;
        // Capillary waves perturb the refraction less than the reflected sky.
        flow+=.19*fine;
        N=normalize(N+vec3(ripple.x,0.,ripple.y)*uWaveStrength);
        base=linearColor(uWaterColor);
    }
    float ndl=max(dot(N,L),0.),f=1.-clamp(dot(V,N),0.,1.);
    float fres=f*f*f*f*f, vis=mix(1.,SampleShadow(N,L),uShadowStrength);
    float steps=float(max(uCelSteps-1,1)), s=max(.001,uCelSmoothness);
    float band=(floor(ndl*steps)+smoothstep(.5-s,.5+s,fract(ndl*steps)))/steps;
    float lit=mix(ndl,band,uShadingBlend)*vis;
    vec3 hemi=mix(uGroundBounceColor,uSkyAmbientColor,.5+.5*N.y);
    vec3 c=base*(uAmbientColor+uBounceIntensity*hemi+uWaterBounceColor*uWaterBounce+
        mix(.38*uShadowColor,.68*uSunColor*uSunIntensity,lit));
    float specStrength=uSpecularStrength*uSpecularMultiplier*(natural?.16:1.);
    float gloss=clamp((natural?min(.38,uGlossiness):uGlossiness)+uGlossBoost,0.,1.);
    float power=exp2(2.+9.*gloss);
    vec3 R=reflect(-V,N);
    float spec=pow(max(dot(R,L),0.),power);
    c+=uSunColor*vis*uSunIntensity*specStrength*mix(spec,step(.45,spec),uShadingBlend)*1.6;
    vec3 localGloss=vec3(0.);
    for(int i=0;i<uLightCount;++i){
        LocalLight l=lights[i];
        vec3 delta=l.posRange.xyz-vWorldPos;
        if(l.radiance.a==2.){
            vec2 off=clamp(vec2(dot(-delta,l.axisX.xyz),dot(-delta,l.axisY.xyz)),
                -vec2(l.axisX.w,l.axisY.w),vec2(l.axisX.w,l.axisY.w));
            delta+=off.x*l.axisX.xyz+off.y*l.axisY.xyz;
        }
        float dist=length(delta);
        if(dist>=l.posRange.w)continue;
        vec3 D=delta/max(dist,.0001);
        float a=pow(max(0.,1.-dist/l.posRange.w),max(.1,l.params.y));
        if(l.radiance.a==1.) a*=smoothstep(l.cone.w,max(l.cone.w+.00001,l.params.x),dot(-D,l.cone.xyz));
        if(l.radiance.a==2.) a*=max(0.,dot(-D,l.cone.xyz));
        if(l.params.z>.5 && a>.001)a*=localVisibility(vWorldPos+N*.006,delta);
        float diffuse=max(dot(N,D),0.);
        if(l.radiance.a==3.)diffuse=clamp(diffuse+l.axisX.w/max(.01,dist),0.,1.);
        c+=l.radiance.rgb*a*base*diffuse;
        localGloss+=l.radiance.rgb*a*specStrength*pow(max(dot(R,D),0.),power);
    }
    vec3 env=environment(R,L,uSunColor,uTime,water||bubble||(!natural && gloss>.74 && uQuality>=2))*uEnvironmentIntensity;
    float refl=clamp(uReflectivity*(.12+.32*gloss)+fres*uFresnelStrength*uFresnelBoost,0.,.96);
    if(!water && !bubble){
        c=mix(c,env,natural?refl*.12:refl);
        c+=uRimColor*uRimStrength*pow(f,uRimPower)*(natural?.06:1.);
        if(uIridescence>0.){
            vec3 film=.5+.5*cos(f*19.+N.y*3.+vec3(0.,2.09,4.19));
            c=mix(c,c*(.2+film)+film*(.25+f),uIridescence);
        }
    }
    if(water || bubble){
        vec2 screen=gl_FragCoord.xy/vec2(textureSize(uSceneColor,0));
        vec3 viewN=mat3(uViewRotation)*N;
        if(water){
            float front=eyeDepth(gl_FragCoord.z);
            float path=max(0.,eyeDepth(texture(uSceneDepth,screen).r)-front);
            float edge=smoothstep(0.,max(.001,uFoamWidth),path);
            vec2 offset=(mat3(uViewRotation)*vec3(ripple.x,0.,ripple.y)).xy;
            vec2 coord=refractedUV(screen,offset*uRefraction*edge*min(path*3.,1.));
            float depth=max(0.,eyeDepth(texture(uSceneDepth,coord).r)-front);
            vec3 through=texture(uSceneColor,coord).rgb;
            vec3 tr=exp(-uAbsorption*depth*uWaterDepthScale);
            vec3 transmitted=mix(linearColor(uWaterColor),through,tr);
            float r0=(uWaterIOR-1.)/(uWaterIOR+1.);
            float F=clamp(r0*r0+(1.-r0*r0)*fres*uFresnelBoost*uFresnelStrength,0.,1.);
            float glossSun=pow(max(dot(R,L),0.),max(64.,power*.33));
            vec3 waterLight=mix(transmitted,env,F)+uRimColor*uRimStrength*pow(f,uRimPower)+uWaterGlint*glossSun*uSunColor*vis*specStrength*uSunIntensity;
            float foam=uFoamWidth>0.?4.*edge*(1.-edge)*smoothstep(.1,.48,ripple.x+ripple.y):0.;
            c=mix(through,waterLight,edge*(1.-uTransparency))+uRimColor*foam*.38;
        }else{
            float ring=pow(f,3.2);
            vec2 coord=refractedUV(screen,-viewN.xy*uBubbleBend*(.08+f*f));
            vec3 behind=texture(uSceneColor,coord).rgb;
            float thickness=4.6+1.5*N.y+.28*sin(3.*N.x+uTime*.64);
            vec3 interference=.5+.5*cos(thickness*sqrt(1.-.55*(1.-(1.-f)*(1.-f)))*vec3(6.2,7.4,8.8));
            vec3 film=mix(uBubbleTint,interference,min(1.,uFilmStrength*uIridescence));
            float upper=smoothstep(-.2,.78,viewN.y);
            float crescent=smoothstep(.75,1.16,viewN.y-.84*viewN.x);
            float arc=exp(-81.*(f-.6)*(f-.6))*crescent;
            float glint=pow(max(dot(R,L),0.),240.)*uSunIntensity*specStrength;
            float lower=smoothstep(.75,1.18,-viewN.y+.86*viewN.x);
            arc+=.76*exp(-125.*(f-.52)*(f-.52))*lower;
            float rim=ring*(.22+.4*crescent+.38*lower);
            float sheen=smoothstep(.02,.5,f)*(1.-smoothstep(.56,.95,f));
            c=mix(behind,env,clamp((ring*.72*uFresnelBoost*uFresnelStrength+upper*sqrt(f)*.97)*uReflectivity,0.,.94));
            c*=mix(vec3(1.),film,clamp(sheen*uIridescence*uFilmStrength,0.,1.));
            c+=uRimColor*uRimStrength*ring+film*uBubbleRim*(rim+.105*sheen)+uBubbleTint*uBubbleGlint*(.46*arc+glint)*min(1.,uSunIntensity);
        }
    }
    c+=localGloss+uEmissiveColor*uEmissiveIntensity;
    if(project && !bubble && !water){
        vec3 rays=causticLight(uv,flow,t,dx,dy);
        float facing=max(dot(N,-sunRay),0.);
        c+=uCausticsColor*uCausticsIntensity*rays*vis*(.12+.88*facing)*min(uSunIntensity,2.)*smoothstep(0.,.09,L.y);
    }
    float dist=distance(uCamPos,vWorldPos);
    if(uHeightFogEnabled && !bubble){
        float h=max(0.,uHeightFogY-vWorldPos.y);
        c=mix(c,uHeightFogColor,1.-exp(-h*uHeightFogDensity*min(dist*.12,1.)));
    }
    if(uFogEnabled!=0 && !bubble){
        float z=uFogDensity*max(0.,dist-uFogStart)/max(.001,uFogEnd-uFogStart);
        float fog=uFogMode==0?min(z,1.):1.-exp(-2.6*(uFogMode==1?z:z*z));
        c=mix(c,uFogColor+uSunScatterColor*uSunIntensity*pow(max(dot(-V,L),0.),uSunScatterPower),fog);
    }
    if(uUnderwater && !bubble){
        vec3 tr=exp(-uAbsorption*uUnderwaterDensity*dist);
        c=mix(linearColor(uUnderwaterColor),c,tr);
    }
    if(uSelected!=0)c=mix(c,vec3(.24,.7,1.),.24);
    float alpha=1.-uTransparency;
    if(bubble) alpha=clamp(alpha*2.7,0.,1.);
    FragColor=vec4(c,alpha);
    FragEntityID=uEntityID;
}
)GLSL";

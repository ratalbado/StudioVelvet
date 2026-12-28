const char* kRays=R"GLSL(#version 330 core
in vec2 vUV;
out float mask;
uniform sampler2D depthMap;
uniform vec2 sun;
uniform float density,decay;
uniform int taps;
void main(){
    vec2 uv=vUV,delta=(sun-uv)*density/float(taps);
    float weight=1.,sum=0.,total=0.;
    for(int i=0;i<16;i++){
        if(i>=taps) break;
        uv+=delta;
        sum+=weight*step(.999999,texture(depthMap,uv).r)*max(0.,1.-1.6*length(uv-sun));
        total+=weight;
        weight*=decay;
    }
    // Modulate the radial mask at low resolution, so open water still has light shafts.
    vec2 deltaSun=vUV-sun;
    float angle=atan(deltaSun.y,deltaSun.x+.000001);
    float streak=.47+.19*sin(17.*angle)+.15*sin(39.*angle+1.3)+.12*sin(67.*angle);
    float spread=smoothstep(.03,.24,length(deltaSun));
    mask=sum/max(total,.001)*mix(1.,streak,spread);
}
)GLSL";
const char* kCompositeFragSrc=R"GLSL(#version 330 core
in vec2 vUV;
out vec4 FragColor;
uniform sampler2D uHdrTex,uBloomTex,rays,depthMap,uEye;
uniform bool forSmoothing;
uniform float uAdapt; // How far the exposure follows the light, 0 to 1
uniform int uBloomEnabled,op;
uniform float glintThreshold,glintPower;
uniform vec2 sun;
uniform float time,flare,shafts,uBloomIntensity,Exposure,Brightness,Contrast,Saturation,Vibrance,Temperature,Tint;
uniform float VignetteIntensity,VignetteSmoothness,ChromaticAberration,Sharpen,UnderwaterWaveIntensity;
uniform vec3 BloomTint,ColorFilter,Shadows,Midtones,Highlights,VignetteColor,GodRaysColor,SunColor;
float luma(vec3 c){return dot(c,vec3(.2126,.7152,.0722));}
vec3 tone(vec3 c){
    if(op==5)return c;
    if(op==1) return c/(1.+c);
    if(op==2){
        // The film curve of the ACES reference, fitted by Stephen Hill: bright colors wash out like on film
        c=mat3(.59719,.07600,.02840,.35458,.90834,.13383,.04823,.01566,.83777)*c;
        c=(c*(c+.0245786)-.000090537)/(c*(.983729*c+.4329510)+.238081);
        return clamp(mat3(1.60475,-.10208,-.00327,-.53108,1.10813,-.07276,-.07367,-.00605,1.07602)*c,0.,1.);
    }
    if(op==3){
        // AgX log encoding, polynomial contrast approximation, display RGB.
        mat3 inset=mat3(.842479,.042328,.042375,.0784336,.878469,.078434,.0792237,.079166,.879142);
        vec3 x=clamp((log2(max(inset*c,vec3(.000001)))+12.47393)/16.5,0.,1.);
        vec3 x2=x*x,x4=x2*x2;
        vec3 y=15.5*x4*x2-40.14*x4*x+31.96*x4-6.868*x2*x+.4298*x2+.1191*x-.00232;
        return pow(max(vec3(0.),inverse(inset)*y),vec3(2.2));
    }
    float peak=max(c.x,max(c.y,c.z));
    float knee=op==4?.65:.85;
    float high=max(peak-knee,0.);
    return mix(c*((peak-high+high/(1.+high/(1.-knee)))/max(.00001,peak)),vec3(1.),high/(high+3.)*.56);
}
void main(){
    vec2 uv=vUV,p=uv-.5;
    vec2 texel=1./vec2(textureSize(uHdrTex,0));
    if(UnderwaterWaveIntensity>0.)uv+=UnderwaterWaveIntensity*sin(uv.yx*vec2(31,23)+time*vec2(1.6,1.2));
    vec3 c=texture(uHdrTex,uv).rgb;
    if(ChromaticAberration>0.){
        vec2 d=p*ChromaticAberration*dot(p,p)*2.;
        c.r=texture(uHdrTex,uv+d).r;
        c.b=texture(uHdrTex,uv-d).b;
    }
    if(Sharpen>0.){
        vec2 dx=vec2(texel.x,0.),dy=vec2(0.,texel.y);
        vec3 a=texture(uHdrTex,uv+dx).rgb,b=texture(uHdrTex,uv-dx).rgb,d=texture(uHdrTex,uv+dy).rgb,e=texture(uHdrTex,uv-dy).rgb;
        // Never beyond its neighbors, or a tiny highlight would get a black ring
        c=clamp(c+Sharpen*(c-.25*(a+b+d+e)),min(c,min(min(a,b),min(d,e))),max(c,max(max(a,b),max(d,e))));
    }
    if(glintPower>0.){
        vec3 sparkle=vec3(0.);
        for(int i=0;i<4;++i){
            vec2 axis=i==0?vec2(1,0):i==1?vec2(0,1):i==2?vec2(-1,0):vec2(0,-1);
            for(int k=1;k<=3;k++){
                vec3 sampleColor=texture(uHdrTex,uv+axis*texel*float(k*k)).rgb;
                sparkle+=sampleColor*smoothstep(glintThreshold,glintThreshold+1.,luma(sampleColor))/float(k*k);
            }
        }
        c+=min(sparkle,vec3(9))*glintPower*.12;
    }
    if(uBloomEnabled!=0)c+=texture(uBloomTex,uv).rgb*BloomTint*uBloomIntensity;
    if(shafts>0.) c+=texture(rays,uv).r*shafts*GodRaysColor*.46;
    if(flare>0. && texture(depthMap,sun).r>.999999){
        // Nothing when a cloud hides the sun
        float open=smoothstep(2.,8.,luma(texture(uHdrTex,sun).rgb));
        float glare=flare*open;
        vec2 aspect=vec2(texel.y/texel.x,1.);
        vec2 axis=sun-.5;
        float d=length((uv-sun)*aspect);
        c+=glare*SunColor*(.014/(d+.026)+.28*exp(-abs(d-.135)*160.));
        for(int i=0;i<4;i++){
            float t=float(i);
            float r=length((p+axis*(t*.43-.2))*aspect);
            float rad=.024+t*.018;
            c+=glare*mix(vec3(.32,.88,1.),vec3(1.,.77,.45),t/3.)*
                (.28*(1.-smoothstep(rad-.008,rad,r))+.5*exp(-abs(r-rad)*340.));
        }
    }
    // 0.18 is the gray a camera aims for
    float follow=uAdapt>0.?exp2(clamp((log2(.18)-texelFetch(uEye,ivec2(0),0).r)*uAdapt,-2.,2.)):1.;
    c=tone(max(c*Exposure*follow,vec3(0.)));
    c=mix(12.92*c,1.055*pow(max(c,vec3(0)),vec3(1./2.4))-.055,step(vec3(.0031308),c));
    float y=luma(c);
    float a=1.-smoothstep(0.,.5,y),b=smoothstep(.5,1.,y);
    // Lift, gamma and gain are neutral at white. Restrict each to its tonal range.
    c*=ColorFilter;
    c+=a*(Shadows-1.)*.25;
    if(any(notEqual(Midtones,vec3(1.))))
        c=mix(c,pow(max(c,vec3(0.)),1./max(Midtones,vec3(.01))),1.-a-b);
    c*=mix(vec3(1.),Highlights,b);
    c*=1.+vec3(Temperature*.25,-Tint*.23,-Temperature*.25);
    c=(c-.5)*Contrast+.5+Brightness;
    float chroma=clamp(max(c.r,max(c.b,c.g))-min(c.r,min(c.g,c.b)),0.,1.);
    c=mix(vec3(luma(c)),c,Saturation*mix(Vibrance,1.,chroma));
    c=mix(c,VignetteColor,VignetteIntensity*smoothstep(1.-VignetteSmoothness,1.,length(p)*1.45));
    // Below what 8 bits can show: keeps smooth skies free of bands
    float grain=fract(52.9829189*fract(dot(gl_FragCoord.xy,vec2(.06711056,.00583715))))-.5;
    c=clamp(c+grain/255.,0.,1.);
    FragColor=vec4(c,forSmoothing?luma(c):1.); // The edge smoothing after this reads the brightness from alpha
}
)GLSL";

// Smooths jagged edges: finds the direction of an edge from the brightness around a pixel and blurs along it (FXAA)
const char* kSmoothFrag=R"GLSL(#version 330 core
in vec2 vUV;
out vec4 FragColor;
uniform sampler2D image;
void main(){
    vec2 px=1./vec2(textureSize(image,0));
    vec4 m=textureLod(image,vUV,0.);
    float nw=textureLod(image,vUV+vec2(-.5,-.5)*px,0.).a,ne=textureLod(image,vUV+vec2(.5,-.5)*px,0.).a;
    float sw=textureLod(image,vUV+vec2(-.5,.5)*px,0.).a,se=textureLod(image,vUV+vec2(.5,.5)*px,0.).a;
    float low=min(m.a,min(min(nw,ne),min(sw,se))),high=max(m.a,max(max(nw,ne),max(sw,se)));
    FragColor=vec4(m.rgb,1.);
    if(high-low<max(.035,high*.10)) return;
    vec2 dir=vec2((sw+se)-(nw+ne),(nw+sw)-(ne+se));
    float weak=max((nw+ne+sw+se)*.03125,.0078);
    dir=clamp(dir/(min(abs(dir.x),abs(dir.y))+weak),-8.,8.)*px;
    vec4 a=.5*(textureLod(image,vUV-dir*.1667,0.)+textureLod(image,vUV+dir*.1667,0.));
    vec4 b=.5*a+.25*(textureLod(image,vUV-dir*.5,0.)+textureLod(image,vUV+dir*.5,0.));
    FragColor.rgb=b.a<low||b.a>high?a.rgb:b.rgb;
}
)GLSL";

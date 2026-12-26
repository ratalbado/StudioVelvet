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
uniform sampler2D uHdrTex,uBloomTex,rays,depthMap;
uniform int uBloomEnabled,op;
uniform float aoStrength,aoRadius,glintThreshold,glintPower;
uniform vec3 aoColor;
uniform mat4 invVP;
vec3 unproject(vec2 uv,float depth){
    vec4 q=invVP*vec4(vec3(uv,depth)*2.-1.,1.);
    return q.xyz/q.w;
}
float occlusion(vec2 uv){
    float z=texture(depthMap,uv).r;
    vec3 p=unproject(uv,z);
    vec3 dx=dFdx(p),dy=dFdy(p);
    vec3 normal=normalize(cross(dx,dy));
    if(z>.99999)return 0.;
    vec2 stepUV=min(vec2(.06),aoRadius/max(vec2(length(dx),length(dy)),vec2(.0001))/vec2(textureSize(depthMap,0)));
    float sum=0.;
    for(int i=0;i<8;i++){
        float a=float(i)*2.39996;
        vec2 q=uv+vec2(cos(a),sin(a))*stepUV*(.2+.095*float(i));
        vec3 d=unproject(q,texture(depthMap,q).r)-p;
        float len=length(d);
        sum+=max(0.,dot(normal,d)/max(len,.0001)-.085)*(1.-smoothstep(.0,aoRadius,len));
    }
    return clamp(sum*aoStrength*.36,0.,1.);
}
uniform vec2 sun;
uniform float time,flare,shafts,uBloomIntensity,Exposure,Brightness,Contrast,Saturation,Vibrance,Temperature,Tint;
uniform float VignetteIntensity,VignetteSmoothness,ChromaticAberration,Sharpen,UnderwaterWaveIntensity;
uniform vec3 BloomTint,ColorFilter,Shadows,Midtones,Highlights,VignetteColor,GodRaysColor,SunColor;
float luma(vec3 c){return dot(c,vec3(.2126,.7152,.0722));}
vec3 tone(vec3 c){
    if(op==5)return c;
    if(op==1) return c/(1.+c);
    if(op==2) return clamp((c*(2.51*c+.03))/(c*(2.43*c+.59)+.14),0.,1.);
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
        c+=Sharpen*(c-.25*(texture(uHdrTex,uv+dx).rgb+texture(uHdrTex,uv-dx).rgb+texture(uHdrTex,uv+dy).rgb+texture(uHdrTex,uv-dy).rgb));
    }
    if(aoStrength>0.) c*=mix(vec3(1.),aoColor,occlusion(uv));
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
        vec2 aspect=vec2(texel.y/texel.x,1.);
        vec2 axis=sun-.5;
        float d=length((uv-sun)*aspect);
        c+=flare*SunColor*(.014/(d+.026)+.28*exp(-abs(d-.135)*160.));
        for(int i=0;i<4;i++){
            float t=float(i);
            float r=length((p+axis*(t*.43-.2))*aspect);
            float rad=.024+t*.018;
            c+=flare*mix(vec3(.32,.88,1.),vec3(1.,.77,.45),t/3.)*
                (.28*(1.-smoothstep(rad-.008,rad,r))+.5*exp(-abs(r-rad)*340.));
        }
    }
    c=tone(max(c*Exposure,vec3(0.)));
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
    FragColor=vec4(clamp(c,0.,1.),1.);
}
)GLSL";

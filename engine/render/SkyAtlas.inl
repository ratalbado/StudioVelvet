// One panoramic layer of linked, sunlit lobes. Bake coverage, elevation and
// surface shading separately so lighting, wind and color remain live settings.
GLuint UploadTile(int w,int h,const std::vector<unsigned char>& bytes,bool verticalRepeat){
    GLuint texture=0;
    glGenTextures(1,&texture);
    glBindTexture(GL_TEXTURE_2D,texture);
    glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA8,w,h,0,GL_RGBA,GL_UNSIGNED_BYTE,bytes.data());
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,verticalRepeat?GL_REPEAT:GL_CLAMP_TO_EDGE);
    glGenerateMipmap(GL_TEXTURE_2D);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_LINEAR_MIPMAP_LINEAR);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
    return texture;
}

struct WeatherSeed {
    unsigned state=49171;
    float next(){state=state*1664525u+1013904223u;return float(state>>8)/16777216.f;}
};
GLuint BuildCloudAtlas(){
    constexpr int w=4096,h=768;
    std::vector<unsigned char> cloud(w*h*4,0);
    WeatherSeed seed;
    auto stamp=[&](float cx,float cy,float rx,float ry,float floor,float top,float rank){
        for(int y=std::max(0,int(cy-ry));y<=std::min(h-1,int(cy+ry));++y){
            float v=(y-cy)/ry;
            for(int x=int(cx-rx);x<=int(cx+rx);++x){
                float u=(x-cx)/rx;
                float r=1-u*u-v*v;
                if(r<=0) continue;
                float z=std::sqrt(r);
                auto* p=&cloud[(y*w+(x&(w-1)))*4];
                float height=std::clamp((y-floor)/top,0.f,1.f);
                float coverage=std::clamp(.38f+r*.92f,0.f,1.f);
                float shade=std::clamp(.27f+.6f*height+.26f*v+.19f*z-.09f*u,.03f,1.f);
                float depth=(.22f+.72f*rank)*z;
                if(depth>p[2]/255.f){
                    p[0]=static_cast<unsigned char>(shade*255);
                    p[2]=static_cast<unsigned char>(depth*255);
                }
                p[1]=std::max(p[1],static_cast<unsigned char>(coverage*255));
                p[3]=std::max(p[3],static_cast<unsigned char>(height*255));
            }
        }
    };
    for(int band=0;band<3;++band){
        const int count=band==0?39:band==1?17:10;
        for(int i=0;i<count;++i){
            float x=(i+seed.next()*.68f)*w/count;
            float y=band==0?16+seed.next()*48:band==1?65+seed.next()*84:335+seed.next()*220;
            float size=(band==0?26.f:band==1?67.f:123.f)*(.47f+.72f*seed.next());
            float span=size*(1.24f+.8f*seed.next());
            for(int j=0;j<12;++j){
                float a=2.f*j/11.f-1.f;
                float rad=size*(.33f+.41f*seed.next())*(1-.62f*std::abs(a));
                float cx=x+span*a,cy=y+rad*(.48f+seed.next()*.64f);
                stamp(cx,cy,rad*1.32f,rad,y,size,1);
                for(int k=0;k<20;++k){
                    float t=seed.next()*6.2831853f;
                    float r=rad*(.105f+.32f*seed.next());
                    float sx=cx+std::cos(t)*rad*1.11f;
                    float sy=cy+std::sin(t)*rad*.81f;
                    if(sy>y) stamp(sx,sy,r*1.1f,r,y,size,.7f);
                }
            }
        }
    }
    return UploadTile(w,h,cloud,false);
}

GLuint BuildDetailNoise(){
    constexpr int n=512;
    WeatherSeed seed;
    std::vector<unsigned char> data(n*n*4);
    std::vector<float> values(n*n);
    for(int ch=0;ch<4;++ch){
        std::vector<float> height(n*n,.5f);
        for(int k=8;k<=512;k*=2){
            for(int i=0;i<k*k;++i)values[i]=seed.next()-.5f;
            float weight=ch==3?(k==512?1.f:0.f):.65f*std::pow(8.f/k,.56f);
            if(weight==0)continue;
            auto sample=[&](int x,int y){return values[(y&(k-1))*k+(x&(k-1))];};
            for(int y=0;y<n;++y)for(int x=0;x<n;++x){
                float u=float(x*k)/n,v=float(y*k)/n;
                int a=int(u),b=int(v);
                u-=a;v-=b;u=u*u*(3-2*u);v=v*v*(3-2*v);
                height[y*n+x]+=weight*glm::mix(glm::mix(sample(a,b),sample(a+1,b),u),
                     glm::mix(sample(a,b+1),sample(a+1,b+1),u),v);
            }
        }
        for(int i=0;i<n*n;i++)data[i*4+ch]=static_cast<unsigned char>(255*glm::clamp(height[i],0.f,1.f));
    }
    return UploadTile(n,n,data,true);
}

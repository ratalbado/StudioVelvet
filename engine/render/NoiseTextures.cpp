#include "engine/render/NoiseTextures.hpp"

#include <algorithm>
#include <cmath>
#include <vector>

#include <glm/glm.hpp>

#include "engine/render/TextureFilter.hpp"

namespace velvet {

namespace {

GLuint UploadTile(int w,int h,const std::vector<unsigned char>& bytes){
    GLuint texture=0;
    glGenTextures(1,&texture);
    glBindTexture(GL_TEXTURE_2D,texture);
    glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA8,w,h,0,GL_RGBA,GL_UNSIGNED_BYTE,bytes.data());
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_REPEAT);
    glGenerateMipmap(GL_TEXTURE_2D);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_LINEAR_MIPMAP_LINEAR);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
    return texture;
}

struct WeatherSeed {
    unsigned state=49171;
    float next(){state=state*1664525u+1013904223u;return float(state>>8)/16777216.f;}
};

} // namespace

// Build one periodic slope and irradiance texture. Integer wave vectors keep
// both the height derivatives and the refracted rays seamless across the tile.
GLuint CreateWaterNoise() {
    constexpr int n = 512, mask = n - 1;
    constexpr float tau = 6.28318530718f;
    const auto at = [](int x, int y) { return (y & mask) * n + (x & mask); };
    float wave[n];
    for (int i = 0; i < n; ++i) wave[i] = std::sin(tau * i / n);

    std::vector<glm::vec2> slope(n*n, glm::vec2(0));
    unsigned seed = 1729;
    auto random = [&] {
        seed = 1664525u * seed + 1013904223u;
        return float(seed >> 8) / 16777216.f;
    };
    for (int i = 0; i < 40; ++i) {
        float angle = i * 2.39996323f;
        float frequency = 5.f + 6.f * random();
        int kx = int(std::round(frequency * std::cos(angle)));
        int ky = int(std::round(frequency * std::sin(angle)));
        int phase = int(n * random());
        glm::vec2 amplitude = glm::normalize(glm::vec2(kx, ky)) * .215f;
        for (int y = 0; y < n; ++y)
            for (int x = 0; x < n; ++x)
                slope[y*n+x] += amplitude * wave[(kx*x + ky*y + phase) & mask];
    }

    // Small-angle refraction onto a flat receiver. Accumulate four subpixel
    // rays per texel with bilinear weights so convergent rays form bright folds.
    std::vector<float> energy(n*n, 0.f);
    for (int y = 0; y < n; ++y) for (int x = 0; x < n; ++x) {
        auto a = slope[at(x,y)], b = slope[at(x+1,y)];
        auto c = slope[at(x,y+1)], d = slope[at(x+1,y+1)];
        for (float v : {.25f,.75f}) for (float u : {.25f,.75f}) {
            auto grad = glm::mix(glm::mix(a,b,u), glm::mix(c,d,u), v);
            auto ray = glm::vec2(x+u,y+v) - grad * 10.4f;
            int px = int(std::floor(ray.x)), py = int(std::floor(ray.y));
            float fx = ray.x - px, fy = ray.y - py;
            energy[at(px,py)]     += .25f*(1-fx)*(1-fy);
            energy[at(px+1,py)]   += .25f*fx*(1-fy);
            energy[at(px,py+1)]   += .25f*(1-fx)*fy;
            energy[at(px+1,py+1)] += .25f*fx*fy;
        }
    }
    auto pack = [](float f) { return static_cast<unsigned char>(255.f*std::clamp(f,0.f,1.f)+.5f); };
    std::vector<unsigned char> pixels(n*n*4);
    for (int i = 0; i < n*n; ++i) {
        pixels[4*i]   = pack(.5f + .21f*slope[i].x);
        pixels[4*i+1] = pack(.5f + .21f*slope[i].y);
        pixels[4*i+2] = pack((energy[i]-1.f)/8.f);
        pixels[4*i+3] = pack(energy[i]*.42f);
    }
    GLuint tex;
    glGenTextures(1,&tex);
    glBindTexture(GL_TEXTURE_2D,tex);
    glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA8,n,n,0,GL_RGBA,GL_UNSIGNED_BYTE,pixels.data());
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_LINEAR_MIPMAP_LINEAR);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_REPEAT);
    glGenerateMipmap(GL_TEXTURE_2D);
    return tex;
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
    const GLuint texture=UploadTile(n,n,data);
    FilterSurfaceTexture(4);
    return texture;
}

// Draws thousands of bent blades over each other, the lowest first, wrapping around the edges
GLuint BuildGrassBlades() {
    constexpr int n = 1024, kBlades = 30000;
    WeatherSeed seed;
    std::vector<float> height(n * n, 0.0f);
    std::vector<unsigned char> data(n * n * 4);
    for (int i = 0; i < n * n; ++i) { data[i * 4] = 10; data[i * 4 + 1] = 110; data[i * 4 + 2] = data[i * 4 + 3] = 128; }
    for (int b = 0; b < kBlades; ++b) {
        const float level = static_cast<float>(b) / kBlades; // Later blades stand higher
        const float angle = seed.next() * 6.2831853f, bend = (seed.next() - 0.5f) * 1.5f, length = 26.0f + 62.0f * seed.next();
        const float width = 1.5f + 1.9f * seed.next();
        const float tone = std::clamp(0.45f + (seed.next() - 0.5f) * 0.55f + (seed.next() > 0.94f ? 0.4f : 0.0f), 0.0f, 1.0f); // A few dry ones
        glm::vec2 at(seed.next() * n, seed.next() * n);
        const int steps = static_cast<int>(length * 1.4f);
        for (int s = 0; s < steps; ++s) {
            const float t = static_cast<float>(s) / static_cast<float>(steps), a = angle + bend * t;
            const glm::vec2 along(std::cos(a), std::sin(a)), across(-along.y, along.x);
            at += along * (length / static_cast<float>(steps));
            const float half = width * (1.0f - t * t) + 0.3f;
            const float rise = (0.25f + 0.75f * level) * (0.45f + 0.55f * std::sin(t * 2.6f));
            for (float w = -half; w <= half; w += 0.7f) {
                const glm::vec2 p = at + across * w;
                const int i = (static_cast<int>(std::floor(p.y)) & (n - 1)) * n + (static_cast<int>(std::floor(p.x)) & (n - 1));
                if (rise < height[i] - 0.06f) continue;
                height[i] = rise;
                const float side = w / (half + 0.01f);
                const glm::vec2 slope = across * side * 0.55f - along * std::cos(t * 2.6f) * 0.45f;
                const float vein = 1.0f - 0.16f * std::exp(-w * w * 3.0f);
                data[i * 4]     = static_cast<unsigned char>(255.0f * std::clamp(rise * vein, 0.0f, 1.0f));
                data[i * 4 + 1] = static_cast<unsigned char>(255.0f * tone);
                data[i * 4 + 2] = static_cast<unsigned char>(127.5f + 127.0f * std::clamp(slope.x, -1.0f, 1.0f));
                data[i * 4 + 3] = static_cast<unsigned char>(127.5f + 127.0f * std::clamp(slope.y, -1.0f, 1.0f));
            }
        }
    }
    const GLuint texture = UploadTile(n, n, data);
    FilterSurfaceTexture(8);
    return texture;
}

} // namespace velvet

#pragma once
#include <glad/gl.h>
#include <algorithm>
#include <cstring>
namespace velvet {
// Call only on color/detail textures with a complete mip chain.
inline void FilterSurfaceTexture(float requested=8.f){
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_LINEAR_MIPMAP_LINEAR);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
    GLint count=0;
    glGetIntegerv(GL_NUM_EXTENSIONS,&count);
    for(int i=0;i<count;++i){
        auto name=reinterpret_cast<const char*>(glGetStringi(GL_EXTENSIONS,i));
        if(name && (!std::strcmp(name,"GL_EXT_texture_filter_anisotropic") ||
                    !std::strcmp(name,"GL_ARB_texture_filter_anisotropic"))){
            float limit=1.f;
            glGetFloatv(0x84FF,&limit);
            glTexParameterf(GL_TEXTURE_2D,0x84FE,std::min(limit,requested));
            break;
        }
    }
}
}

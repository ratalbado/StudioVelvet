#pragma once

#include <initializer_list>

#include <glad/gl.h>

namespace velvet {

// One texture with its framebuffer, for passes that draw a picture other passes read.
struct RenderTarget {
    GLuint fbo = 0, texture = 0;
    int width = 0, height = 0;

    // True if the size changed and the old picture is gone. Binds the texture to the active unit.
    bool Resize(int w, int h, GLenum internalFormat, GLenum filter = GL_LINEAR) {
        if (texture && w == width && h == height) return false;
        width = w;
        height = h;
        if (!texture) glGenTextures(1, &texture);
        if (!fbo) glGenFramebuffers(1, &fbo);
        glBindTexture(GL_TEXTURE_2D, texture);
        const bool one = internalFormat == GL_R16F || internalFormat == GL_R8, two = internalFormat == GL_RG16F;
        glTexImage2D(GL_TEXTURE_2D, 0, static_cast<GLint>(internalFormat), w, h, 0, one ? GL_RED : two ? GL_RG : GL_RGBA, GL_FLOAT, nullptr);
        for (const GLenum f : {GL_TEXTURE_MIN_FILTER, GL_TEXTURE_MAG_FILTER}) glTexParameteri(GL_TEXTURE_2D, f, static_cast<GLint>(filter));
        for (const GLenum a : {GL_TEXTURE_WRAP_S, GL_TEXTURE_WRAP_T}) glTexParameteri(GL_TEXTURE_2D, a, GL_CLAMP_TO_EDGE);
        glBindFramebuffer(GL_FRAMEBUFFER, fbo);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, texture, 0);
        return true;
    }
    void Bind() const { glBindFramebuffer(GL_FRAMEBUFFER, fbo); glViewport(0, 0, width, height); }
    void Destroy() {
        if (texture) glDeleteTextures(1, &texture);
        if (fbo) glDeleteFramebuffers(1, &fbo);
        *this = {};
    }
};

// The depth texture of the framebuffer being drawn to, 0 if it has none that can be read
inline GLuint BoundDepthTexture() {
    GLint fbo = 0, kind = 0, name = 0;
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &fbo);
    if (!fbo) return 0;
    glGetFramebufferAttachmentParameteriv(GL_DRAW_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_FRAMEBUFFER_ATTACHMENT_OBJECT_TYPE, &kind);
    if (kind != GL_TEXTURE) return 0;
    glGetFramebufferAttachmentParameteriv(GL_DRAW_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_FRAMEBUFFER_ATTACHMENT_OBJECT_NAME, &name);
    return static_cast<GLuint>(name);
}

} // namespace velvet

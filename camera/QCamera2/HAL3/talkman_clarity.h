#ifndef TALKMAN_CLARITY_H
#define TALKMAN_CLARITY_H

#include <EGL/egl.h>
#include <GLES3/gl3.h>
#include <dlfcn.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "talkman_blockread.h"

// Optional GLES3 path. Load only when requested, retain the dispatch libraries
// for the life of the process (EGL thread-local destructors may outlive us).
#define CLARITY_EGL(X) X(eglGetDisplay) X(eglInitialize) X(eglChooseConfig) \
    X(eglCreateContext) X(eglCreatePbufferSurface) X(eglMakeCurrent) \
    X(eglGetCurrentContext) X(eglDestroySurface) X(eglDestroyContext) X(eglQueryAPI)
#define CLARITY_GL(X) X(glCreateShader) X(glShaderSource) X(glCompileShader) \
    X(glGetShaderiv) X(glCreateProgram) X(glAttachShader) X(glLinkProgram) \
    X(glGetProgramiv) X(glDeleteShader) X(glUseProgram) X(glGetUniformLocation) \
    X(glUniform1i) X(glUniform1f) X(glGenTextures) X(glBindTexture) X(glActiveTexture) \
    X(glTexParameteri) X(glTexImage2D) X(glTexSubImage2D) X(glGenFramebuffers) \
    X(glBindFramebuffer) X(glFramebufferTexture2D) X(glCheckFramebufferStatus) \
    X(glViewport) X(glPixelStorei) X(glDisable) X(glDrawArrays) X(glReadPixels) X(glGetError) X(glFlush) \
    X(glGenBuffers) X(glBindBuffer) X(glBufferData) X(glMapBufferRange) X(glUnmapBuffer)

class TalkmanClarity {
    struct Api {
#define DECL(fn) decltype(&::fn) fn = nullptr;
        CLARITY_EGL(DECL)
        CLARITY_GL(DECL)
#undef DECL
        EGLDisplay display = EGL_NO_DISPLAY;
        bool ok = false;
        Api() {
#ifdef __ANDROID__
            void *egl = dlopen("libEGL.so", RTLD_NOW | RTLD_LOCAL);
            void *gl = dlopen("libGLESv3.so", RTLD_NOW | RTLD_LOCAL);
#else
            void *egl = dlopen("libEGL.so.1", RTLD_NOW | RTLD_LOCAL);
            void *gl = dlopen("libGLESv2.so.2", RTLD_NOW | RTLD_LOCAL);
#endif
            if (!egl || !gl) return;
#define LOAD(lib,fn) if (!(fn = reinterpret_cast<decltype(fn)>(dlsym(lib,#fn)))) return;
#define E(fn) LOAD(egl,fn)
#define G(fn) LOAD(gl,fn)
            CLARITY_EGL(E)
            CLARITY_GL(G)
#undef G
#undef E
#undef LOAD
            display = eglGetDisplay(EGL_DEFAULT_DISPLAY);
            ok = display && eglInitialize(display,nullptr,nullptr);
        }
    };
#undef CLARITY_EGL
#undef CLARITY_GL

    static const Api &api() {
        static const Api instance;
        return instance;
    }
    const Api &a = api();
    EGLDisplay display = a.display;
    EGLContext context = EGL_NO_CONTEXT;
    EGLSurface surface = EGL_NO_SURFACE;
    GLuint textures[4] = {}, gridProgram = 0, clarityProgram = 0;
    int width = 0, height = 0;
    // Pixel buffers: one CPU copy into and one out of GPU memory per frame.
    GLuint upload = 0, readback = 0;
    size_t inputBytes = 0;
    bool failed = false;

    bool create() {
        const EGLint attr[] = {EGL_SURFACE_TYPE,EGL_PBUFFER_BIT,EGL_RENDERABLE_TYPE,
                               0x40 /* ES3 */,EGL_NONE};
        const EGLint pb[] = {EGL_WIDTH,1,EGL_HEIGHT,1,EGL_NONE};
        const EGLint ctx[] = {EGL_CONTEXT_CLIENT_VERSION,3,EGL_NONE};
        EGLint count = 0;
        EGLConfig config;
        if (!a.eglChooseConfig(display,attr,&config,1,&count) || !count) return false;
        surface = a.eglCreatePbufferSurface(display,config,pb);
        context = a.eglCreateContext(display,config,EGL_NO_CONTEXT,ctx);
        return surface && context;
    }

    GLuint compile(GLenum type, const char *src) {
        GLuint shader = a.glCreateShader(type);
        a.glShaderSource(shader,1,&src,nullptr);
        a.glCompileShader(shader);
        GLint ok = 0;
        a.glGetShaderiv(shader,GL_COMPILE_STATUS,&ok);
        return ok ? shader : 0;
    }

    GLuint link(GLuint vertex, const char *src) {
        GLuint fragment = compile(GL_FRAGMENT_SHADER,src);
        if (!vertex || !fragment) return 0;
        GLuint program = a.glCreateProgram();
        a.glAttachShader(program,vertex);
        a.glAttachShader(program,fragment);
        a.glLinkProgram(program);
        a.glDeleteShader(fragment);
        GLint ok = 0;
        a.glGetProgramiv(program,GL_LINK_STATUS,&ok);
        return ok ? program : 0;
    }

    bool setup(int w, int h) {
        GLuint vertex = compile(GL_VERTEX_SHADER,R"(#version 300 es
void main() {
    vec2 p = vec2((gl_VertexID << 1) & 2, gl_VertexID & 2);
    gl_Position = vec4(2.0*p-1.0,0.0,1.0);
})");
        // NIE 1:1 z Windows. Preview lacks ARC statsGrid. Approximate the
        // observed 72x54 grid by averaging 8x8 bilinear taps in each cell.
        gridProgram = link(vertex,R"(#version 300 es
precision highp float;
uniform highp sampler2D luma;
out vec4 color;
void main() {
    vec2 cell = floor(gl_FragCoord.xy);
    float sum = 0.0;
    for (int j=0;j<8;j++) for (int i=0;i<8;i++)
        sum += texture(luma,(cell+(vec2(i,j)+0.5)/8.0)/vec2(72,54)).r;
    color = vec4(sum/64.0,0,0,1);
})");
        // Icaros 1017191e -> 10171e48, DXBC 24e6f5488bcb14c0.
        // Four consecutive Y values per RGBA8 texel for portable readback.
        clarityProgram = link(vertex,R"(#version 300 es
precision highp float;
precision highp int;
uniform highp sampler2D luma, chroma, statsGrid;
uniform float minWei;
out vec4 color;
// luma value, blur and bilinear chroma of one pixel
float clarity(float y0, float blur, vec2 c, float gridY) {
    // Keep sub-code chroma precision at the steep edge of the skin mask.
    vec2 uv = c - vec2(0.41318681836,0.61147743464);
    float x = dot(uv,vec2(0.375,0.3125));
    float y = dot(uv,vec2(-0.3125,0.375));
    vec2 d = max(abs(vec2(x,0.5*y))-vec2(0.25*y+0.00293040299,0.00586080598),0.0);
    float weight = min(minWei+max(2048.0*dot(d,d)-0.48828125,0.0),1.0);
    const float mid = 0.50012212992;
    float delta = weight*(mid-abs(blur-mid))*(blur-gridY);
    return clamp(y0+2.0*(76.0/256.0)*delta,0.0,1.0);
}
void main() {
    vec2 stepUV = 1.0/vec2(textureSize(luma,0));
    ivec2 q = ivec2(int(gl_FragCoord.x)*4,int(gl_FragCoord.y));
    vec2 p = vec2(q)+0.5;
    // Chroma of 4 neighbours: 4x2 texels, weights 3/4 1/4 in both directions.
    ivec2 hi = textureSize(chroma,0)-1;
    int cx = q.x/2, cy = (q.y+1)/2-1;
    float fy = (q.y&1)==0 ? 0.75 : 0.25;
    int r0 = max(cy,0), r1 = min(cy+1,hi.y);
    vec2 c[4];
    for (int i=0;i<4;i++) {
        int cl = clamp(cx-1+i,0,hi.x);
        c[i] = mix(texelFetch(chroma,ivec2(cl,r0),0).rg,texelFetch(chroma,ivec2(cl,r1),0).rg,fy);
    }
    vec2 uv[4] = vec2[4](mix(c[0],c[1],0.75),mix(c[1],c[2],0.25),mix(c[1],c[2],0.75),mix(c[2],c[3],0.25));
    // Bilinear taps at texel corners implement [1 2 1]^2 / 16; neighbours share them.
    float corner[5];
    for (int i=0;i<5;i++) {
        float x = p.x+float(i)-0.5;
        corner[i] = texture(luma,vec2(x,p.y-0.5)*stepUV).r+texture(luma,vec2(x,p.y+0.5)*stepUV).r;
    }
    for (int i=0;i<4;i++)
        color[i] = clarity(texelFetch(luma,q+ivec2(i,0),0).r,0.25*(corner[i]+corner[i+1]),
                           uv[i],texture(statsGrid,(p+vec2(i,0))*stepUV).r);
})");
        if (!gridProgram || !clarityProgram) return false;
        a.glDeleteShader(vertex);
        a.glUseProgram(clarityProgram);
        a.glUniform1i(a.glGetUniformLocation(clarityProgram,"chroma"),1);
        a.glUniform1i(a.glGetUniformLocation(clarityProgram,"statsGrid"),2);
        a.glDisable(GL_DITHER);
        GLuint fbo;
        a.glGenFramebuffers(1,&fbo);
        a.glBindFramebuffer(GL_FRAMEBUFFER,fbo);
        a.glGenTextures(4,textures);
        const int widths[] = {w,w/2,72,w/4}, heights[] = {h,h/2,54,h};
        const GLint formats[] = {GL_R8,GL_RG8,GL_R8,GL_RGBA8};
        const GLenum channels[] = {GL_RED,GL_RG,GL_RED,GL_RGBA};
        for (int i=0;i<4;i++) {
            a.glActiveTexture(GL_TEXTURE0+i);
            a.glBindTexture(GL_TEXTURE_2D,textures[i]);
            a.glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_LINEAR);
            a.glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
            a.glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE);
            a.glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);
            a.glTexImage2D(GL_TEXTURE_2D,0,formats[i],widths[i],heights[i],0,
                           channels[i],GL_UNSIGNED_BYTE,nullptr);
        }
        width=w;
        height=h;
        a.glGenBuffers(1,&upload);
        a.glGenBuffers(1,&readback);
        a.glBindBuffer(GL_PIXEL_PACK_BUFFER,readback);
        a.glBufferData(GL_PIXEL_PACK_BUFFER,w*h,nullptr,GL_STREAM_READ);
        a.glBindBuffer(GL_PIXEL_UNPACK_BUFFER,upload);
        return a.glGetError()==GL_NO_ERROR;
    }

    bool draw(GLuint program,int target,int w,int h) {
        a.glFramebufferTexture2D(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_TEXTURE_2D,textures[target],0);
        if (a.glCheckFramebufferStatus(GL_FRAMEBUFFER)!=GL_FRAMEBUFFER_COMPLETE) return false;
        a.glUseProgram(program);
        a.glViewport(0,0,w,h);
        a.glDrawArrays(GL_TRIANGLES,0,3);
        return a.glGetError()==GL_NO_ERROR;
    }

    template<class F>
    bool render(uint8_t *data,size_t used,int w,int h,int stride,int offset,unsigned camera,F &whileGpu) {
        if (!upload && !setup(w,h)) return false;
        if (w!=width || h!=height) return false;
        if (inputBytes!=used) {
            a.glBufferData(GL_PIXEL_UNPACK_BUFFER,used,nullptr,GL_STREAM_DRAW);
            inputBytes=used;
        }
        void *in=a.glMapBufferRange(GL_PIXEL_UNPACK_BUFFER,0,used,
                                    GL_MAP_WRITE_BIT|GL_MAP_INVALIDATE_BUFFER_BIT);
        if (!in) return false;
        talkman_block_read(in,data,used);
        if (!a.glUnmapBuffer(GL_PIXEL_UNPACK_BUFFER)) return false;
        a.glActiveTexture(GL_TEXTURE0);
        a.glPixelStorei(GL_UNPACK_ROW_LENGTH,stride);
        a.glTexSubImage2D(GL_TEXTURE_2D,0,0,0,w,h,GL_RED,GL_UNSIGNED_BYTE,nullptr);
        a.glActiveTexture(GL_TEXTURE1);
        a.glPixelStorei(GL_UNPACK_ROW_LENGTH,stride/2);
        a.glTexSubImage2D(GL_TEXTURE_2D,0,0,0,w/2,h/2,GL_RG,GL_UNSIGNED_BYTE,
                          reinterpret_cast<const void *>(intptr_t(offset)));
        if (!draw(gridProgram,2,72,54)) return false;
        a.glUseProgram(clarityProgram);
        a.glUniform1f(a.glGetUniformLocation(clarityProgram,"minWei"),(camera ? 127 : 102)/256.f);
        if (!draw(clarityProgram,3,w/4,h)) return false;
        a.glReadPixels(0,0,w/4,h,GL_RGBA,GL_UNSIGNED_BYTE,nullptr);
        a.glFlush();
        whileGpu();
        if (a.glGetError()!=GL_NO_ERROR) return false;
        const auto *out=static_cast<const uint8_t *>(
                a.glMapBufferRange(GL_PIXEL_PACK_BUFFER,0,w*h,GL_MAP_READ_BIT));
        if (!out) return false;
        alignas(64) uint8_t line[4096];
        for (int row=0;row<h;row++) {
            talkman_block_read(line,out+w*row,w);
            memcpy(data+stride*row,line,w);
        }
        return a.glUnmapBuffer(GL_PIXEL_PACK_BUFFER)==GL_TRUE;
    }

public:
    TalkmanClarity() = default;
    TalkmanClarity(const TalkmanClarity &) = delete;
    TalkmanClarity &operator=(const TalkmanClarity &) = delete;
    ~TalkmanClarity() {
        if (context) a.eglDestroyContext(display,context);
        if (surface) a.eglDestroySurface(display,surface);
        // Default display is process-wide. Other HAL users may still own it.
    }

    // whileGpu runs once, while the GPU draws, and may change the chroma plane:
    // it was copied before. It is not called when apply() fails early.
    template<class F>
    bool apply(uint8_t *data,size_t bytes,int w,int h,int stride,int offset,unsigned camera,F &&whileGpu) {
        if (!data || camera>1 || w<4 || w>4096 || h<2 || h>4096 || (w&3) || (h&1) ||
            stride!=((w+127)&~127) || offset!=stride*((h+31)&~31) ||
            bytes<size_t(offset)+size_t(stride)*(h/2) || failed || !a.ok) return false;
        // The channel callback is serialized. Never replace another EGL client.
        if (a.eglGetCurrentContext() || a.eglQueryAPI()!=EGL_OPENGL_ES_API) return false;
        if ((!context && !create()) || !a.eglMakeCurrent(display,surface,surface,context)) {
            failed=true;
            return false;
        }
        // The buffer may be mapped uncached; the GL driver would read it slowly.
        const size_t used=size_t(offset)+size_t(stride)*(h/2);
        bool ok=render(data,used,w,h,stride,offset,camera,whileGpu);
        if (!a.eglMakeCurrent(display,EGL_NO_SURFACE,EGL_NO_SURFACE,EGL_NO_CONTEXT) || !ok) {
            failed=true;
            return false;
        }
        return true;
    }
};
#endif

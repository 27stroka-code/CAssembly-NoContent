#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <GL/gl.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include "gpu.h"
#include "gl_shaders.h"

#define GL_PROCS(X) \
    X(GLuint, CreateShader, (GLenum)) \
    X(void, ShaderSource, (GLuint, GLsizei, const char *const*, const GLint*)) \
    X(void, CompileShader, (GLuint)) \
    X(void, GetShaderiv, (GLuint, GLenum, GLint*)) \
    X(void, GetShaderInfoLog, (GLuint, GLsizei, GLsizei*, char*)) \
    X(void, DeleteShader, (GLuint)) \
    X(GLuint, CreateProgram, (void)) \
    X(void, AttachShader, (GLuint, GLuint)) \
    X(void, LinkProgram, (GLuint)) \
    X(void, GetProgramiv, (GLuint, GLenum, GLint*)) \
    X(void, GetProgramInfoLog, (GLuint, GLsizei, GLsizei*, char*)) \
    X(void, UseProgram, (GLuint)) \
    X(GLint, GetUniformLocation, (GLuint, const char*)) \
    X(void, Uniform1i, (GLint, GLint)) \
    X(void, Uniform4fv, (GLint, GLsizei, const GLfloat*)) \
    X(void, Uniform4iv, (GLint, GLsizei, const GLint*)) \
    X(void, GenFramebuffers, (GLsizei, GLuint*)) \
    X(void, BindFramebuffer, (GLenum, GLuint)) \
    X(void, FramebufferTexture2D, (GLenum, GLenum, GLenum, GLuint, GLint)) \
    X(GLenum, CheckFramebufferStatus, (GLenum)) \
    X(void, DrawBuffers, (GLsizei, const GLenum*)) \
    X(void, ActiveTexture, (GLenum))
#define GL3_PROCS(X) \
    X(GLuint, GetUniformBlockIndex, (GLuint, const char*)) \
    X(void, UniformBlockBinding, (GLuint, GLuint, GLuint)) \
    X(void, GenBuffers, (GLsizei, GLuint*)) \
    X(void, BindBuffer, (GLenum, GLuint)) \
    X(void, BufferData, (GLenum, ptrdiff_t, const void*, GLenum)) \
    X(void, BindBufferBase, (GLenum, GLuint, GLuint)) \
    X(void, GenVertexArrays, (GLsizei, GLuint*)) \
    X(void, BindVertexArray, (GLuint))
#define DECLARE(result, name, args) static result (APIENTRY *p##name) args;
GL_PROCS(DECLARE)
GL3_PROCS(DECLARE)
#undef DECLARE

enum {
    VERTEX_SHADER=0x8B31, FRAGMENT_SHADER=0x8B30, COMPILE_STATUS=0x8B81,
    LINK_STATUS=0x8B82, UNIFORM_BUFFER=0x8A11, STREAM_DRAW=0x88E0,
    FRAMEBUFFER=0x8D40, FRAMEBUFFER_COMPLETE=0x8CD5, COLOR0=0x8CE0,
    TEXTURE0=0x84C0, RGBA8=0x8058, SRGB8_ALPHA8=0x8C43,
    CLAMP_TO_EDGE=0x812F, BGRA=0x80E1, R32F=0x822E, TEXTURE_MAX_LEVEL=0x813D
};

static struct {
    HWND window;
    HDC dc;
    HGLRC context;
    GLuint scene,resolve,fbo,ubo,vao;
    GLuint concrete,room,color,depth[2],history[2];
    int width,height,sw,sh,back,scaling,failed;
} gl;
static char error[512];
static int modern;

void gpu_select_version(int version){modern=(version==3);}

const char *gpu_description(void){return error[0]?error:(modern?"hardware OpenGL 3.3":"hardware OpenGL 2.1");}

void gpu_close(void){
    if(gl.context){wglMakeCurrent(NULL,NULL);wglDeleteContext(gl.context);}
    if(gl.dc)ReleaseDC(gl.window,gl.dc);
    if(gl.window)DestroyWindow(gl.window);
    memset(&gl,0,sizeof gl);
    gpu_reset_history();
}

static GLuint shader(GLenum type,const char *source){
    const GLuint id=pCreateShader(type);
    pShaderSource(id,1,&source,NULL);
    pCompileShader(id);
    GLint ok=0;
    pGetShaderiv(id,COMPILE_STATUS,&ok);
    if(ok)return id;
    pGetShaderInfoLog(id,sizeof error,NULL,error);
    pDeleteShader(id);
    return 0;
}

static GLuint program(const char *fragment,const char *block){
    static const char vertex[]="#version 120\nvoid main(){gl_Position=gl_Vertex;}";
    static const char vertex_gl3[]="#version 330 core\n"
        "void main(){vec2 pos=vec2((gl_VertexID<<1)&2,gl_VertexID&2);"
        "gl_Position=vec4(pos*2.0-1.0,0.0,1.0);}";
    const GLuint vs=shader(VERTEX_SHADER,modern?vertex_gl3:vertex);
    if(!vs)return 0;
    const GLuint fs=shader(FRAGMENT_SHADER,fragment);
    if(!fs){pDeleteShader(vs);return 0;}
    const GLuint id=pCreateProgram();
    pAttachShader(id,vs);
    pAttachShader(id,fs);
    pLinkProgram(id);
    pDeleteShader(vs);
    pDeleteShader(fs);
    GLint ok=0;
    pGetProgramiv(id,LINK_STATUS,&ok);
    if(!ok){pGetProgramInfoLog(id,sizeof error,NULL,error);return 0;}
    if(modern){
        const GLuint index=pGetUniformBlockIndex(id,block);
        if(index==(GLuint)-1){snprintf(error,sizeof error,"OpenGL uniform block %s missing",block);return 0;}
        pUniformBlockBinding(id,index,0);
    }
    return id;
}

static void bind_texture(unsigned unit,GLuint texture){
    pActiveTexture(TEXTURE0+unit);
    glBindTexture(GL_TEXTURE_2D,texture);
}

static GLuint texture(GLint filter,GLint wrap){
    GLuint id;
    glGenTextures(1,&id);
    bind_texture(0,id);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,filter);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,filter);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,wrap);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,wrap);
    return id;
}

static int init(const float *concrete){
    snprintf(error,sizeof error,"Could not initialize hardware OpenGL %s",modern?"3.3":"2.1");
    static const char class_name[]="CAssemblyOpenGLContext";
    const HINSTANCE instance=GetModuleHandleA(NULL);
    WNDCLASSA window_class={0};
    window_class.style=CS_OWNDC;
    window_class.lpfnWndProc=DefWindowProcA;
    window_class.hInstance=instance;
    window_class.lpszClassName=class_name;
    if(!RegisterClassA(&window_class) && GetLastError()!=ERROR_CLASS_ALREADY_EXISTS)return 0;
    gl.window=CreateWindowExA(0,class_name,"",WS_POPUP,0,0,1,1,NULL,NULL,instance,NULL);
    if(!gl.window)return 0;
    gl.dc=GetDC(gl.window);
    if(!gl.dc)return 0;
    PIXELFORMATDESCRIPTOR descriptor={0};
    descriptor.nSize=sizeof descriptor;
    descriptor.nVersion=1;
    descriptor.dwFlags=PFD_DRAW_TO_WINDOW|PFD_SUPPORT_OPENGL;
    descriptor.iPixelType=PFD_TYPE_RGBA;
    descriptor.cColorBits=32;
    const int format=ChoosePixelFormat(gl.dc,&descriptor);
    if(!format || !SetPixelFormat(gl.dc,format,&descriptor))return 0;
    gl.context=wglCreateContext(gl.dc);
    if(!gl.context || !wglMakeCurrent(gl.dc,gl.context))return 0;
    int major=0,minor=0;
    const char *version=(const char*)glGetString(GL_VERSION);
    const int minimum_major=modern?3:2, minimum_minor=modern?3:1;
    if(!version || sscanf(version,"%d.%d",&major,&minor)!=2 || major<minimum_major ||
       (major==minimum_major && minor<minimum_minor))return 0;
#define LOAD(result,name,args) do{ \
        PROC address=wglGetProcAddress("gl" #name); \
        if((uintptr_t)address<=3 || (uintptr_t)address==UINTPTR_MAX) \
            address=wglGetProcAddress("gl" #name "EXT"); \
        if((uintptr_t)address<=3 || (uintptr_t)address==UINTPTR_MAX)return 0; \
        p##name=(result (APIENTRY *)args)address; \
    }while(0);
    GL_PROCS(LOAD)
    if(modern){GL3_PROCS(LOAD)}
#undef LOAD
    gl.scene=program(modern?scene_source_gl3:scene_source,"Frame");
    if(!gl.scene)return 0;
    gl.resolve=program(modern?resolve_source_gl3:resolve_source,"Resolve");
    if(!gl.resolve)return 0;
    pGenFramebuffers(1,&gl.fbo);
    if(modern){
        pGenBuffers(1,&gl.ubo);
        pGenVertexArrays(1,&gl.vao);
        pBindVertexArray(gl.vao);
        pBindBuffer(UNIFORM_BUFFER,gl.ubo);
        pBindBufferBase(UNIFORM_BUFFER,0,gl.ubo);
    }
    pUseProgram(gl.scene);
    pUniform1i(pGetUniformLocation(gl.scene,"concrete"),0);
    pUniform1i(pGetUniformLocation(gl.scene,"roomConcrete"),1);
    pUseProgram(gl.resolve);
    const char *inputs[]={"source","depth","history","oldDepth"};
    for(int i=0;i<4;i++)pUniform1i(pGetUniformLocation(gl.resolve,inputs[i]),i);
    if(modern){
        gl.concrete=texture(GL_NEAREST,GL_REPEAT);
        glTexImage2D(GL_TEXTURE_2D,0,R32F,128,128,0,GL_RED,GL_FLOAT,concrete);
        gl.room=texture(GL_LINEAR,GL_REPEAT);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_LINEAR_MIPMAP_NEAREST);
        glTexParameteri(GL_TEXTURE_2D,TEXTURE_MAX_LEVEL,9);
        const uint32_t *pixels=room_concrete_atlas();
        for(int level=0,size=512;size;level++,size/=2){
            glTexImage2D(GL_TEXTURE_2D,level,SRGB8_ALPHA8,size,size,0,GL_RGBA,GL_UNSIGNED_BYTE,pixels);
            pixels+=size*size;
        }
    }else{
        gl.concrete=texture(GL_NEAREST,GL_REPEAT);
        uint16_t classic[128*128];
        for(size_t i=0;i<sizeof classic/sizeof *classic;i++)
            classic[i]=(uint16_t)(concrete[i]*32767.5f+.5f);
        glTexImage2D(GL_TEXTURE_2D,0,GL_LUMINANCE16,128,128,0,GL_LUMINANCE,GL_UNSIGNED_SHORT,classic);
        gl.room=texture(GL_NEAREST,GL_REPEAT);
        glTexImage2D(GL_TEXTURE_2D,0,SRGB8_ALPHA8,1024,512,0,GL_RGBA,GL_UNSIGNED_BYTE,NULL);
        const uint32_t *pixels=room_concrete_atlas();
        for(int size=512;size;size/=2){
            glTexSubImage2D(GL_TEXTURE_2D,0,1024-2*size,0,size,size,GL_RGBA,GL_UNSIGNED_BYTE,pixels);
            pixels+=size*size;
        }
    }
    glDisable(GL_DITHER);
    return glGetError()==GL_NO_ERROR;
}

static GLuint target(int w,int h,GLint filter){
    const GLuint id=texture(filter,CLAMP_TO_EDGE);
    glTexImage2D(GL_TEXTURE_2D,0,RGBA8,w,h,0,GL_RGBA,GL_UNSIGNED_BYTE,NULL);
    return id;
}

static int resize(int w,int h,int sw,int sh,int scaling){
    if(gl.width==w && gl.height==h && gl.sw==sw && gl.sh==sh && gl.scaling==scaling)return 0;
    glDeleteTextures(1,&gl.color);
    glDeleteTextures(2,gl.depth);
    glDeleteTextures(2,gl.history);
    memset(gl.depth,0,sizeof gl.depth);
    memset(gl.history,0,sizeof gl.history);
    gl.color=target(sw,sh,GL_LINEAR);
    if(scaling)for(int i=0;i<2;i++){
        gl.depth[i]=target(sw,sh,GL_NEAREST);
        gl.history[i]=target(w,h,GL_LINEAR);
    }
    gl.width=w;gl.height=h;gl.sw=sw;gl.sh=sh;gl.scaling=scaling;gl.back=0;
    return 1;
}

static int attachments(GLuint color,GLuint depth){
    const GLenum draw[]={COLOR0,COLOR0+1};
    pFramebufferTexture2D(FRAMEBUFFER,COLOR0,GL_TEXTURE_2D,color,0);
    pFramebufferTexture2D(FRAMEBUFFER,COLOR0+1,GL_TEXTURE_2D,depth,0);
    pDrawBuffers(depth?2:1,draw);
    return pCheckFramebufferStatus(FRAMEBUFFER)==FRAMEBUFFER_COMPLETE;
}


typedef struct { const char *name; size_t offset; GLsizei count; } Uniform;
#define U(type,name,member,count) {name,offsetof(type,member),count}
static const Uniform frame_uniforms[]={
    U(GpuFrame,"camera",camera,1),U(GpuFrame,"forward",forward,1),
    U(GpuFrame,"right",right,1),U(GpuFrame,"up",up,1),
    U(GpuFrame,"roomLo",room.lo,1),U(GpuFrame,"roomHi",room.hi,1),
    U(GpuFrame,"avatarLo",avatar.lo,1),U(GpuFrame,"avatarHi",avatar.hi,1),
    U(GpuFrame,"decor",decor_scale,1),U(GpuFrame,"view",viewport,1),
    U(GpuFrame,"boxLo[0]",box_lo,12),U(GpuFrame,"boxHi[0]",box_hi,12),
    U(GpuFrame,"boxColor[0]",box_color,12),U(GpuFrame,"lampAt[0]",lamp_at,4),
    U(GpuFrame,"lampColor[0]",lamp_color,4),U(GpuFrame,"patchAt[0]",patch_at,2),
    U(GpuFrame,"bounce[0]",patch_bounce,2),U(GpuFrame,"triangles[0]",triangles,120)
};
static const Uniform resolve_uniforms[]={
    U(GpuResolve,"sizes",sizes,1),U(GpuResolve,"flags",flags,1),
    U(GpuResolve,"delta",delta,1),U(GpuResolve,"forward",forward,1),
    U(GpuResolve,"right",right,1),U(GpuResolve,"up",up,1),
    U(GpuResolve,"oldForward",old_forward,1),U(GpuResolve,"oldRight",old_right,1),
    U(GpuResolve,"oldUp",old_up,1),U(GpuResolve,"boxDelta[0]",box_delta,12)
};
#undef U

static void uniforms(GLuint program,const void *data,const Uniform *layout,size_t count){
    for(size_t i=0;i<count;i++)
        pUniform4fv(pGetUniformLocation(program,layout[i].name),layout[i].count,
                    (const GLfloat*)((const char*)data+layout[i].offset));
}

static void triangle(void){
    if(modern){glDrawArrays(GL_TRIANGLES,0,3);return;}
    glBegin(GL_TRIANGLES);
    glVertex2f(-1,-1);
    glVertex2f(3,-1);
    glVertex2f(-1,3);
    glEnd();
}

static int draw(const Scene *scene,const Player *player,uint32_t *pixels,int w,int h,
                const RenderOptions *options,float previous_ms){
    if(gl.failed)return 0;
    const int scaling=options && options->mode!=UPSCALE_OFF;
    GpuFrame frame;
    GpuResolve resolve;
    const float *concrete=scaling?gpu_prepare_resolve(&frame,&resolve,scene,player,w,h,options,previous_ms):
                                  gpu_prepare_frame(&frame,scene,player,w,h);
    if(!scaling)gpu_reset_history();
    if(!gl.context && !init(concrete))goto fail;
    const int sw=(int)frame.viewport.x,sh=(int)frame.viewport.y;
    if(resize(w,h,sw,sh,scaling) && scaling)resolve.flags.y=0;
    const int next=1-gl.back;
    snprintf(error,sizeof error,"OpenGL framebuffer or readback failed");
    pBindFramebuffer(FRAMEBUFFER,gl.fbo);
    if(!attachments(gl.color,scaling?gl.depth[next]:0))goto fail;
    pUseProgram(gl.scene);
    if(modern)pBufferData(UNIFORM_BUFFER,sizeof frame,&frame,STREAM_DRAW);
    else{
        uniforms(gl.scene,&frame,frame_uniforms,sizeof frame_uniforms/sizeof *frame_uniforms);
        pUniform4iv(pGetUniformLocation(gl.scene,"counts"),1,frame.counts);
    }
    bind_texture(0,gl.concrete);
    bind_texture(1,gl.room);
    glViewport(0,0,sw,sh);
    triangle();
    if(scaling){
        if(!attachments(gl.history[next],0))goto fail;
        pUseProgram(gl.resolve);
        if(modern)pBufferData(UNIFORM_BUFFER,sizeof resolve,&resolve,STREAM_DRAW);
        else uniforms(gl.resolve,&resolve,resolve_uniforms,sizeof resolve_uniforms/sizeof *resolve_uniforms);
        bind_texture(0,gl.color);
        bind_texture(1,gl.depth[next]);
        bind_texture(2,gl.history[gl.back]);
        bind_texture(3,gl.depth[gl.back]);
        glViewport(0,0,w,h);
        triangle();
        gl.back=next;
    }
    glReadBuffer(COLOR0);
    glReadPixels(0,0,w,h,BGRA,GL_UNSIGNED_BYTE,pixels);
    if(glGetError()!=GL_NO_ERROR)goto fail;
    for(int y=0;y<h/2;y++){
        uint32_t *top=pixels+(size_t)y*w,*bottom=pixels+(size_t)(h-1-y)*w;
        for(int x=0;x<w;x++){
            const uint32_t swap=top[x];
            top[x]=bottom[x]&0xffffffu;
            bottom[x]=swap&0xffffffu;
        }
    }
    if(h&1)for(int x=0;x<w;x++)pixels[(size_t)(h/2)*w+x]&=0xffffffu;
    error[0]=0;
    return 1;
fail:
    gpu_close();
    gl.failed=1;
    return 0;
}

int gpu_draw(const Scene *scene,const Player *player,uint32_t *pixels,int w,int h){
    return draw(scene,player,pixels,w,h,NULL,0);
}

int gpu_draw_scaled(const Scene *scene,const Player *player,uint32_t *pixels,int w,int h,
                    const RenderOptions *options,float previous_ms){
    return draw(scene,player,pixels,w,h,options,previous_ms);
}

int gpu_source_height(void){return gl.sh;}

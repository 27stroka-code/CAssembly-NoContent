#define COBJMACROS
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <d3d11.h>
#include <string.h>
#include "gpu.h"
#include "gpu_cs.h"
#include "gpu_resolve_cs.h"

typedef HRESULT (WINAPI *CreateDeviceFn)(IDXGIAdapter*,D3D_DRIVER_TYPE,HMODULE,UINT,
    const D3D_FEATURE_LEVEL*,UINT,UINT,ID3D11Device**,D3D_FEATURE_LEVEL*,ID3D11DeviceContext**);

typedef struct {
    ID3D11Texture2D *texture;
    ID3D11UnorderedAccessView *uav;
    ID3D11ShaderResourceView *srv;
} GpuTarget;

static struct {
    HMODULE library;
    ID3D11Device *device;
    ID3D11DeviceContext *context;
    ID3D11ComputeShader *shader,*resolve;
    ID3D11Buffer *constants,*resolve_constants;
    ID3D11ShaderResourceView *texture,*room_texture;
    ID3D11SamplerState *room_sampler;
    GpuTarget result,depth[2],history[2];
    ID3D11Texture2D *readback;
    int width,height,sw,sh,back,scaling,failed;
} gpu;
static const char *description;

#define RELEASE(x) do{if(x){IUnknown_Release((IUnknown*)(x));x=NULL;}}while(0)

static void release_target(GpuTarget *target){
    RELEASE(target->uav);RELEASE(target->srv);RELEASE(target->texture);
}
static void release_targets(void){
    release_target(&gpu.result);
    for(int i=0;i<2;i++){release_target(&gpu.depth[i]);release_target(&gpu.history[i]);}
    RELEASE(gpu.readback);
}

void gpu_close(void){
    if(gpu.context)ID3D11DeviceContext_ClearState(gpu.context);
    release_targets();
    gpu_reset_history();
    RELEASE(gpu.resolve);RELEASE(gpu.resolve_constants);
    RELEASE(gpu.room_sampler);RELEASE(gpu.room_texture);
    RELEASE(gpu.texture);RELEASE(gpu.constants);RELEASE(gpu.shader);
    RELEASE(gpu.context);RELEASE(gpu.device);
    if(gpu.library)FreeLibrary(gpu.library);
    memset(&gpu,0,sizeof gpu);
}

const char *gpu_description(void){return description?description:"hardware Direct3D 11";}

static int init(const float *texture){
    gpu.library=LoadLibraryW(L"d3d11.dll");
    if(!gpu.library)return 0;
    CreateDeviceFn create=(CreateDeviceFn)GetProcAddress(gpu.library,"D3D11CreateDevice");
    const D3D_FEATURE_LEVEL level=D3D_FEATURE_LEVEL_11_0;
    if(!create || FAILED(create(NULL,D3D_DRIVER_TYPE_HARDWARE,NULL,0,&level,1,D3D11_SDK_VERSION,
                                &gpu.device,NULL,&gpu.context)))return 0;
    if(FAILED(ID3D11Device_CreateComputeShader(gpu.device,fa_gpu_cs,sizeof fa_gpu_cs,NULL,&gpu.shader)))return 0;
    if(FAILED(ID3D11Device_CreateComputeShader(gpu.device,fa_gpu_resolve_cs,sizeof fa_gpu_resolve_cs,NULL,&gpu.resolve)))return 0;
    const D3D11_BUFFER_DESC resolve={sizeof(GpuResolve),D3D11_USAGE_DEFAULT,D3D11_BIND_CONSTANT_BUFFER,0,0,0};
    if(FAILED(ID3D11Device_CreateBuffer(gpu.device,&resolve,NULL,&gpu.resolve_constants)))return 0;
    const D3D11_BUFFER_DESC constants={sizeof(GpuFrame),D3D11_USAGE_DEFAULT,D3D11_BIND_CONSTANT_BUFFER,0,0,0};
    if(FAILED(ID3D11Device_CreateBuffer(gpu.device,&constants,NULL,&gpu.constants)))return 0;
    const D3D11_TEXTURE2D_DESC desc={128,128,1,1,DXGI_FORMAT_R32_FLOAT,{1,0},
                                     D3D11_USAGE_IMMUTABLE,D3D11_BIND_SHADER_RESOURCE,0,0};
    const D3D11_SUBRESOURCE_DATA data={texture,128*sizeof(float),0};
    ID3D11Texture2D *concrete=NULL;
    if(FAILED(ID3D11Device_CreateTexture2D(gpu.device,&desc,&data,&concrete)))return 0;
    HRESULT hr=ID3D11Device_CreateShaderResourceView(gpu.device,(ID3D11Resource*)concrete,NULL,&gpu.texture);
    ID3D11Texture2D_Release(concrete);
    if(FAILED(hr))return 0;
    const D3D11_TEXTURE2D_DESC room_desc={512,512,10,1,DXGI_FORMAT_R8G8B8A8_UNORM_SRGB,{1,0},
                                         D3D11_USAGE_IMMUTABLE,D3D11_BIND_SHADER_RESOURCE,0,0};
    D3D11_SUBRESOURCE_DATA levels[10];
    const uint32_t *texels=room_concrete_atlas();
    for(unsigned i=0,size=512;i<10;i++,size>>=1){
        levels[i]=(D3D11_SUBRESOURCE_DATA){texels,size*sizeof *texels,0};
        texels+=size*size;
    }
    if(FAILED(ID3D11Device_CreateTexture2D(gpu.device,&room_desc,levels,&concrete)))return 0;
    hr=ID3D11Device_CreateShaderResourceView(gpu.device,(ID3D11Resource*)concrete,NULL,&gpu.room_texture);
    ID3D11Texture2D_Release(concrete);
    if(FAILED(hr))return 0;
    D3D11_SAMPLER_DESC sampler={0};
    sampler.Filter=D3D11_FILTER_MIN_MAG_LINEAR_MIP_POINT;
    sampler.AddressU=sampler.AddressV=sampler.AddressW=D3D11_TEXTURE_ADDRESS_WRAP;
    sampler.ComparisonFunc=D3D11_COMPARISON_NEVER;
    sampler.MaxLOD=9;
    return SUCCEEDED(ID3D11Device_CreateSamplerState(gpu.device,&sampler,&gpu.room_sampler));
}

static int create_target(int w,int h,GpuTarget *out,int readable){
    const D3D11_TEXTURE2D_DESC desc={(UINT)w,(UINT)h,1,1,DXGI_FORMAT_R32_UINT,{1,0},
        D3D11_USAGE_DEFAULT,D3D11_BIND_UNORDERED_ACCESS|(readable?D3D11_BIND_SHADER_RESOURCE:0),0,0};
    ID3D11Device *device=gpu.device;
    if(FAILED(ID3D11Device_CreateTexture2D(device,&desc,NULL,&out->texture)) ||
       FAILED(ID3D11Device_CreateUnorderedAccessView(device,(ID3D11Resource*)out->texture,NULL,&out->uav)))return 0;
    return !readable || SUCCEEDED(ID3D11Device_CreateShaderResourceView(
        device,(ID3D11Resource*)out->texture,NULL,&out->srv));
}

static int resize(int w,int h,int sw,int sh,int scaling){
    if(w==gpu.width && h==gpu.height && sw==gpu.sw && sh==gpu.sh && scaling==gpu.scaling)return 1;
    release_targets();
    if(!create_target(sw,sh,&gpu.result,scaling))return 0;
    if(scaling)for(int i=0;i<2;i++)
        if(!create_target(sw,sh,&gpu.depth[i],1) || !create_target(w,h,&gpu.history[i],1))return 0;
    const D3D11_TEXTURE2D_DESC staging={(UINT)w,(UINT)h,1,1,DXGI_FORMAT_R32_UINT,{1,0},
        D3D11_USAGE_STAGING,0,D3D11_CPU_ACCESS_READ,0};
    if(FAILED(ID3D11Device_CreateTexture2D(gpu.device,&staging,NULL,&gpu.readback)))return 0;
    gpu.width=w;gpu.height=h;gpu.sw=sw;gpu.sh=sh;gpu.scaling=scaling;
    return 1;
}

static int draw(const Scene *scene,const Player *player,uint32_t *pixels,int w,int h,
                const RenderOptions *options,float previous_ms){
    if(gpu.failed)return 0;
    const int scaling=options && options->mode!=UPSCALE_OFF;
    GpuFrame frame;
    GpuResolve resolve;
    const float *texture=scaling?
        gpu_prepare_resolve(&frame,&resolve,scene,player,w,h,options,previous_ms):
        gpu_prepare_frame(&frame,scene,player,w,h);
    if(!scaling)gpu_reset_history();
    if(!gpu.device && !init(texture)){description="hardware D3D11 feature level 11_0 unavailable";goto fail;}
    const int sw=(int)frame.viewport.x,sh=(int)frame.viewport.y;
    const int old_size=gpu.width==w && gpu.height==h && gpu.sw==sw && gpu.sh==sh && gpu.scaling==scaling;
    if(!resize(w,h,sw,sh,scaling)){description="could not create GPU framebuffer";goto fail;}
    if(scaling && !old_size)resolve.flags.y=0;
    ID3D11DeviceContext *ctx=gpu.context;
    const int next=1-gpu.back;
    ID3D11UnorderedAccessView *targets[]={gpu.result.uav,scaling?gpu.depth[next].uav:NULL};
    ID3D11UnorderedAccessView *none[2]={0};
    ID3D11ShaderResourceView *unused[4]={0};
    ID3D11DeviceContext_UpdateSubresource(ctx,(ID3D11Resource*)gpu.constants,0,NULL,&frame,0,0);
    ID3D11DeviceContext_CSSetShader(ctx,gpu.shader,NULL,0);
    ID3D11DeviceContext_CSSetConstantBuffers(ctx,0,1,&gpu.constants);
    ID3D11ShaderResourceView *scene_textures[]={gpu.texture,gpu.room_texture};
    ID3D11DeviceContext_CSSetShaderResources(ctx,0,2,scene_textures);
    ID3D11DeviceContext_CSSetSamplers(ctx,0,1,&gpu.room_sampler);
    ID3D11DeviceContext_CSSetUnorderedAccessViews(ctx,0,2,targets,NULL);
    ID3D11DeviceContext_Dispatch(ctx,((UINT)sw+7)/8,((UINT)sh+7)/8,1);
    ID3D11DeviceContext_CSSetUnorderedAccessViews(ctx,0,2,none,NULL);
    ID3D11Texture2D *finished=gpu.result.texture;
    if(scaling){
        ID3D11ShaderResourceView *inputs[]={gpu.result.srv,gpu.depth[next].srv,gpu.history[gpu.back].srv,gpu.depth[gpu.back].srv};
        ID3D11DeviceContext_UpdateSubresource(ctx,(ID3D11Resource*)gpu.resolve_constants,0,NULL,&resolve,0,0);
        ID3D11DeviceContext_CSSetShader(ctx,gpu.resolve,NULL,0);
        ID3D11DeviceContext_CSSetConstantBuffers(ctx,0,1,&gpu.resolve_constants);
        ID3D11DeviceContext_CSSetShaderResources(ctx,0,4,inputs);
        ID3D11DeviceContext_CSSetUnorderedAccessViews(ctx,0,1,&gpu.history[next].uav,NULL);
        ID3D11DeviceContext_Dispatch(ctx,((UINT)w+7)/8,((UINT)h+7)/8,1);
        ID3D11DeviceContext_CSSetUnorderedAccessViews(ctx,0,1,none,NULL);
        ID3D11DeviceContext_CSSetShaderResources(ctx,0,4,unused);
        gpu.back=next;
        finished=gpu.history[next].texture;
    }
    ID3D11DeviceContext_CopyResource(ctx,(ID3D11Resource*)gpu.readback,(ID3D11Resource*)finished);
    D3D11_MAPPED_SUBRESOURCE read;
    if(FAILED(ID3D11DeviceContext_Map(ctx,(ID3D11Resource*)gpu.readback,0,D3D11_MAP_READ,0,&read))){
        description="GPU framebuffer readback failed";goto fail;
    }
    for(int y=0;y<h;y++)
        memcpy(pixels+(size_t)y*w,(char*)read.pData+(size_t)y*read.RowPitch,(size_t)w*sizeof *pixels);
    ID3D11DeviceContext_Unmap(ctx,(ID3D11Resource*)gpu.readback,0);
    description=NULL;
    return 1;
fail:
    gpu_close();
    gpu.failed=1;
    return 0;
}

int gpu_draw(const Scene *scene,const Player *player,uint32_t *pixels,int w,int h){
    return draw(scene,player,pixels,w,h,NULL,0);
}
int gpu_draw_scaled(const Scene *scene,const Player *player,uint32_t *pixels,int w,int h,
                    const RenderOptions *options,float previous_ms){
    return draw(scene,player,pixels,w,h,options,previous_ms);
}
int gpu_source_height(void){return gpu.sh;}


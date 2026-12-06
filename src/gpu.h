#pragma once
#include "game.h"

typedef struct { Vec a, edge1, edge2, normal, color; } RenderTriangle;
typedef struct {
    Vec camera, forward, right, up;
    Bounds room, avatar;
    Vec decor_scale, viewport;
    int counts[4];
    Vec box_lo[12], box_hi[12], box_color[12];
    Vec lamp_at[4], lamp_color[4], patch_at[2], patch_bounce[2];
    RenderTriangle triangles[24];
} GpuFrame;

const uint32_t *room_concrete_atlas(void);
const float *gpu_prepare_frame(GpuFrame *frame, const Scene *scene, const Player *player, int width, int height);
#ifdef __wasm__
#define GPU_PRIMARY_TILE 32
void gpu_prepare_primary_tiles(const GpuFrame *frame,uint16_t *tiles);
#endif
int gpu_draw(const Scene *scene, const Player *player, uint32_t *pixels, int width, int height);
typedef struct {
    Vec sizes,flags,delta,forward,right,up,old_forward,old_right,old_up,box_delta[12];
} GpuResolve;
const float *gpu_prepare_resolve(GpuFrame *frame,GpuResolve *resolve,const Scene *scene,const Player *player,
                                 int w,int h,const RenderOptions *options,float previous_ms);
#ifdef __wasm__
const uint32_t *cpu_prepare_resolve(GpuResolve *resolve,const Scene *scene,const Player *player,
                                    int w,int h,const RenderOptions *options,float previous_ms,
                                    const uint16_t **depth);
#endif
void gpu_reset_history(void);
int gpu_draw_scaled(const Scene *scene,const Player *player,uint32_t *pixels,int w,int h,
                    const RenderOptions *options,float previous_ms);
int gpu_source_height(void);
void gpu_select_version(int version);
void gpu_close(void);
const char *gpu_description(void);

#include "game.h"
#include "gpu.h"
#include <math.h>
#include <string.h>
#include <stdlib.h>

static Scene scene;
static Player player;
static uint32_t *pixels;
static size_t pixel_capacity;
static uint8_t source[MOD_BINARY_LIMIT];
static int width=320,height=180;
static float carry;
static int queued_jump;
static RenderOptions render_options={.scale=75,.fps=60};
static float render_ms;
static int spatial_fallback;

int fa_slab(const Vec *o,const Vec *inv,const Bounds *b,float *entry,float *exit){
    Vec near=vec((b->lo.x-o->x)*inv->x,(b->lo.y-o->y)*inv->y,(b->lo.z-o->z)*inv->z);
    Vec far=vec((b->hi.x-o->x)*inv->x,(b->hi.y-o->y)*inv->y,(b->hi.z-o->z)*inv->z);
    *entry=fmaxf(fmaxf(fminf(near.x,far.x),fminf(near.y,far.y)),fminf(near.z,far.z));
    *exit=fminf(fminf(fmaxf(near.x,far.x),fmaxf(near.y,far.y)),fmaxf(near.z,far.z));
    return *entry<=*exit;
}

void web_reset(void){
    render_reset_history();
    player=(Player){.fov=1.22173048f,.gi=1,.mirror=1};
    scene_init(&scene);
    scene_add_room_cubes(&scene);
    player_spawn(&player,&scene);
    carry=0;
    queued_jump=0;
}
void web_set_quality(int q){
    if(q < -1 || q >= QUALITY_COUNT)return;
    width=q==-1?240:width_for((unsigned)q);
    height=q==-1?135:height_for((unsigned)q);
}
uint8_t *web_source(void){return source;}
const char *web_load_mod(int bytes){
    if(bytes<0 || bytes>MOD_BINARY_LIMIT)return "Invalid C mod size";
    Scene next;
    ModError error;
    scene_init(&next);
    if(!mod_load_binary(&next,source,(size_t)bytes,"browser mod",&error))return error.reason;
    if(next.gpu_render && !next.box_count && next.light_count==2 &&
       !next.program.tick && !next.program.contact)scene.gpu_render=1;
    else {scene=next;render_reset_history();}
    return 0;
}
void web_features(int gi,int mirror,int third){player.gi=gi;player.mirror=mirror;player.third=third;}
#ifdef FA_MOBILE
static struct { Scene scene; Player player; } mobile_state;
size_t web_state_size(void){return sizeof mobile_state;}
void *web_save_state(void){
    mobile_state.scene=scene;
    mod_checkpoint(&mobile_state.scene.program);
    mobile_state.player=player;
    return &mobile_state;
}
static int state_vec(Vec v,float limit){
    return fabsf(v.x)<=limit && fabsf(v.y)<=limit && fabsf(v.z)<=limit;
}
int web_load_state(void){
    const Scene *s=&mobile_state.scene;
    const Player *p=&mobile_state.player;
    if(!mod_valid_program(&s->program) || s->box_count<0 || s->box_count>12 || s->light_count<2 || s->light_count>4 ||
       s->gpu_render<0 || s->gpu_render>1 || !state_vec(p->feet,64) ||
       !isfinite(p->yaw) || !(fabsf(p->pitch)<=1.43f) || !(p->fov>=.2f && p->fov<=2.f) ||
       !isfinite(p->gait) || !isfinite(p->lift) || !(fabsf(p->crouch_offset)<=1.f) ||
       !(fabsf(p->crouch_velocity)<=16.f))return 0;
    for(int i=0;i<s->box_count;i++){
        const Box *b=&s->boxes[i];
        if(!state_vec(b->at,64) || !state_vec(b->half,4) || !state_vec(b->velocity,1000) ||
           !state_vec(b->color,1) || b->half.x<=0 || b->half.y<=0 || b->half.z<=0)return 0;
    }
    for(int i=0;i<s->light_count;i++){
        const Light *l=&s->lights[i];
        if(!state_vec(l->at,64) || !state_vec(l->color,1) || !(l->power>=0 && (i==0 && scene_original_room(&scene) ? isfinite(l->power) : l->power<=100)))return 0;
    }
    const MapSetup map=scene.map; /* Android C mods use the fixed base room. */
    scene=*s;
    scene.program.serial=0;
    render_reset_history();
    scene.map=map;
    scene_refresh_room_lights(&scene);
    player=*p;
    carry=0;
    queued_jump=0;
    follow_player_camera(&scene,&player);
    return 1;
}
#endif
const char *web_mod_error(void){return mod_last_error();}
int web_mod_failed(void){return scene.program.failed;}
void web_push(void){push_object(&scene,&player);}
void web_step(float dt,float dx,float dy,float forward,float strafe,unsigned controls){
    player.yaw=fmodf(player.yaw-.0024f*dx,6.2831853f);
    player.pitch=clampf(player.pitch-.0024f*dy,-1.43f,1.43f);
    queued_jump|=controls&MOVE_JUMP;
    carry+=clampf(dt,0,.16f);
    while(carry>=1.f/120.f){
        simulation_step(&scene,&player,forward,strafe,(controls&~MOVE_JUMP)|queued_jump);
        queued_jump=0;
        carry-=1.f/120.f;
    }
    follow_player_camera(&scene,&player);
}
void web_render_options(int mode,int scale,int sharp,int stream,int target){
    render_options=(RenderOptions){mode>=0&&mode<=UPSCALE_AUTO?mode:UPSCALE_OFF,
                                  scale>=50&&scale<=100?scale:75,sharp>=0&&sharp<=100?sharp:0,
                                  !!stream,target>=30&&target<=120?target:60};
}
void web_render_cost(float ms){render_ms=ms;}
void web_render_fallback(int enabled){spatial_fallback=enabled;}
int web_render_height(void){return render_internal_height();}
uint32_t *web_render_cpu(void){
    const size_t count=(size_t)width*height;
    if(count!=pixel_capacity){
        uint32_t *next=realloc(pixels,count*sizeof *pixels);
        if(!next)return NULL;
        pixels=next;
        pixel_capacity=count;
    }
    RenderOptions options=render_options;
    if(spatial_fallback && options.mode>=UPSCALE_TEMPORAL){
        if(options.mode==UPSCALE_AUTO)options.scale=67;
        options.mode=UPSCALE_SPATIAL;
    }
    gpu_reset_history();
    render_frame(&scene,&player,pixels,width,height,&options,render_ms);
    return pixels;
}

uint32_t *web_frame(float dt,float dx,float dy,float forward,float strafe,unsigned controls){
    web_step(dt,dx,dy,forward,strafe,controls);
    return web_render_cpu();
}

int web_wants_gpu(void){return scene.gpu_render;}
static GpuFrame gpu_frame;
static GpuResolve resolve_frame;
static const float *gpu_texture;
static const uint16_t *cpu_depth;
const uint32_t *web_cpu_scaled_frame(void){
    return cpu_prepare_resolve(&resolve_frame,&scene,&player,width,height,&render_options,render_ms,&cpu_depth);
}
const uint16_t *web_cpu_depth(void){return cpu_depth;}
const GpuFrame *web_gpu_frame(void){
    gpu_reset_history();
    gpu_texture=gpu_prepare_frame(&gpu_frame,&scene,&player,width,height);
    return &gpu_frame;
}
const uint16_t *web_gpu_primary_tiles(void){
    static uint16_t tiles[((1280+GPU_PRIMARY_TILE-1)/GPU_PRIMARY_TILE)*((720+GPU_PRIMARY_TILE-1)/GPU_PRIMARY_TILE)];
    if(gpu_frame.viewport.x<=0.f || gpu_frame.viewport.x>1280.f ||
       gpu_frame.viewport.y<=0.f || gpu_frame.viewport.y>720.f)return NULL;
    gpu_prepare_primary_tiles(&gpu_frame,tiles);
    return tiles;
}
const GpuFrame *web_gpu_scaled_frame(float ms){
    gpu_texture=gpu_prepare_resolve(&gpu_frame,&resolve_frame,&scene,&player,width,height,&render_options,ms);
    if(render_options.mode<UPSCALE_TEMPORAL)gpu_frame.counts[3]&=~16;
    return &gpu_frame;
}
const GpuResolve *web_gpu_resolve(void){return &resolve_frame;}
int web_gpu_resolve_size(void){return sizeof resolve_frame;}
const uint32_t *web_room_concrete(void){return room_concrete_atlas();}
const float *web_gpu_texture(void){return gpu_texture;}
int web_gpu_size(void){return sizeof gpu_frame;}

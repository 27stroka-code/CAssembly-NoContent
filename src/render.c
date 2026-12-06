#include "game.h"
#if defined(_WIN32) || defined(__wasm__)
#include "gpu.h"
#endif
#include <math.h>
#include <stdlib.h>
#include <string.h>
#ifndef __wasm__
#include <xmmintrin.h>
#ifdef _MSC_VER
#include <intrin.h>
#endif
#endif

#ifndef FA_TILE_SIZE
#define FA_TILE_SIZE 16
#endif
enum { TILE_SIZE=FA_TILE_SIZE };

#ifndef __wasm__
typedef struct { float lo[3][4], hi[3][4]; } BoxPack;
#endif

#if defined(_WIN32) || defined(__wasm__)
typedef RenderTriangle Triangle;
#else
typedef struct { Vec a, edge1, edge2, normal, color; } Triangle;
#endif
typedef struct { Vec origin, direction, inverse; } Ray;
typedef struct { float distance; Vec normal, albedo; int material; unsigned surface; } Hit;
typedef struct {
    const Scene *scene;
    Bounds boxes[12], avatar, room;
    Triangle triangles[24];
    Vec bounce[2], patches[2], decor_scale;
    float ambient_scale;
    float spot_range, spot_outer, spot_inner;
    int ceiling, scaled_room, original_room;
    int count, gi, mirror, stream;
    unsigned box_mask;
#ifndef __wasm__
    BoxPack packs[3];
#endif
} RenderContext;

enum { CONCRETE, METAL, COLOR_PANEL, MIRROR, LAMP, SKY, ORIGINAL_PANEL };
/* First Room mirror on the wall facing the spawn. Half-width, bottom, top, frame width. */
static const Vec first_room_mirror={1.8f,.65f,2.85f,.055f};
static const Vec patch_position[]={{-5.65f,1.85f,7.99f,0},{7.99f,1.85f,5.55f,0}};
static const Vec patch_normal[]={{0,0,-1,0},{-1,0,0,0}};
static const Vec patch_albedo[]={{.72f,.16f,.055f,0},{.045f,.52f,.55f,0}};
static float concrete[128*128];
#include "assets/concrete_rgba.inc"
static uint32_t room_texels[sizeof concrete_blue];
static float srgb_to_linear[256];

const uint32_t *room_concrete_atlas(void){
    static int decoded;
    if(!decoded){
        for(size_t i=0;i<sizeof concrete_blue;i++){
            const uint32_t b=concrete_blue[i];
            const int16_t *d=concrete_chroma[concrete_indices[i]];
            const uint32_t r=(uint32_t)((int)b+d[0]),g=(uint32_t)((int)b+d[1]);
            room_texels[i]=0xff000000u|(b<<16)|(g<<8)|r;
        }
        decoded=1;
    }
    return room_texels;
}
static int texture_ready,tone_ready;

static Vec cross(Vec a,Vec b) { return vec(a.y*b.z-a.z*b.y,a.z*b.x-a.x*b.z,a.x*b.y-a.y*b.x); }
static Vec unit(Vec a) { return scale(a,1.f/sqrtf(dot(a,a))); }
static Vec product(Vec a,Vec b) { return vec(a.x*b.x,a.y*b.y,a.z*b.z); }
static int band(float x,float lo,float hi) {return x>=lo && x<=hi;}
#ifndef __wasm__
static Ray ray(Vec o,Vec d) {
    const __m128 direction=_mm_loadu_ps(&d.x);
    const __m128 sign=_mm_set1_ps(-0.f);
    const __m128 magnitude=_mm_max_ps(_mm_andnot_ps(sign,direction),_mm_set1_ps(1.e-7f));
    Vec inverse;
    _mm_storeu_ps(&inverse.x,_mm_div_ps(_mm_set1_ps(1.f),_mm_or_ps(magnitude,_mm_and_ps(sign,direction))));
    return (Ray){o,d,inverse};
}

#else
static float reciprocal(float d) {
    return 1.f/(fabsf(d)<1.e-7f?copysignf(1.e-7f,d):d);
}
static Ray ray(Vec o,Vec d) {
    return (Ray){o,d,vec(reciprocal(d.x),reciprocal(d.y),reciprocal(d.z))};
}
static int segment_hits(const Ray *ray,const Bounds *box) {
    float entry,leave;
    return fa_slab(&ray->origin,&ray->inverse,box,&entry,&leave) && entry<.995f && leave>.001f;
}
#endif

static float inverse_length(float squared) {
#if defined(__wasm__)
    return 1.f/sqrtf(squared);
#else
#if defined(FA_FISR)
    uint32_t bits;
    memcpy(&bits,&squared,sizeof bits);
    bits=0x5f3759dfu-(bits>>1);
    float r;
    memcpy(&r,&bits,sizeof r);
#else
    float r=_mm_cvtss_f32(_mm_rsqrt_ss(_mm_set_ss(squared)));
#endif
    return r*(1.5f-.5f*squared*r*r);
#endif
}

static float hash_value(unsigned x,unsigned y) {
    uint32_t n=x*1597334677u+y*3812015801u;
    n=(n^(n>>13))*2246822519u;
    return ((n^(n>>16))&1023u)/1023.f;
}

static float blend(float a,float b,float t){return a+(b-a)*t;}
static float smooth_noise(unsigned x,unsigned y,unsigned cell) {
    const unsigned count=128/cell, gx=x/cell, gy=y/cell;
    float u=(float)(x%cell)/cell,v=(float)(y%cell)/cell;
    u=u*u*(3-2*u); v=v*v*(3-2*v);
    unsigned nx=(gx+1)%count, ny=(gy+1)%count;
    return blend(blend(hash_value(gx,gy),hash_value(nx,gy),u),
                 blend(hash_value(gx,ny),hash_value(nx,ny),u),v);
}

static float concrete_texel(unsigned x,unsigned y) {
    return .89f+.13f*smooth_noise(x,y,32)+.055f*smooth_noise(x,y,8)+.038f*hash_value(x,y);
}
static void build_texture(void) {
    if(texture_ready) return;
    for(unsigned y=0;y<128;y++) for(unsigned x=0;x<128;x++)
        concrete[y*128+x]=concrete_texel(x,y);
    texture_ready=1;
}

static unsigned first_bit(unsigned mask);

enum { STREAM_TILES=12 };
static struct {
    float coarse[32*32], tile[STREAM_TILES][32*32];
    unsigned stamp[STREAM_TILES], born[STREAM_TILES], frame, direct, reflected, older_direct;
    int slots[16], key[STREAM_TILES];
} textures;

static int stream_work=2;

static void stream_begin(void){
    if(!textures.frame){
        for(unsigned y=0;y<32;y++)for(unsigned x=0;x<32;x++)
            textures.coarse[y*32+x]=.909f+.13f*smooth_noise(x*4+2,y*4+2,32)
                                        +.055f*smooth_noise(x*4+2,y*4+2,8);
        for(int i=0;i<16;i++)textures.slots[i]=-1;
        for(int i=0;i<STREAM_TILES;i++)textures.key[i]=-1;
    }
    ++textures.frame;
    const unsigned direct=textures.direct, reflected=textures.reflected;
    unsigned near=(direct&0xeeeeu)>>1 | (direct&0x7777u)<<1 | direct<<4 | direct>>4;
    const unsigned priorities[]={direct,(near | textures.older_direct)&~reflected,reflected};
    textures.older_direct=direct;
    textures.direct=textures.reflected=0;
    for(int i=0;i<STREAM_TILES;i++)
        if(textures.key[i]>=0 && ((direct|reflected)&(1u<<textures.key[i])))
            textures.stamp[i]=textures.frame;
    for(int priority=0,jobs=0;priority<3 && jobs<stream_work;priority++)
        for(unsigned mask=priorities[priority]&0xffffu;mask && jobs<stream_work;mask&=mask-1){
            unsigned tile=first_bit(mask);
            if(textures.slots[tile]>=0)continue;
            int slot=-1;
            for(int i=0;i<STREAM_TILES;i++)
                if(textures.stamp[i]+1<textures.frame &&
                   (slot<0 || textures.stamp[i]<textures.stamp[slot]))slot=i;
            if(slot<0)break;
            if(textures.key[slot]>=0)textures.slots[textures.key[slot]]=-1;
            textures.key[slot]=(int)tile;textures.slots[tile]=slot;
            textures.born[slot]=textures.stamp[slot]=textures.frame;
            for(unsigned y=0;y<32;y++)for(unsigned x=0;x<32;x++)
                textures.tile[slot][y*32+x]=concrete_texel((tile%4)*32+x,(tile/4)*32+y);
            ++jobs;
        }
}

static float stream_texel(unsigned index,int secondary){
    const unsigned x=index%128,y=index/128,tile=(y/32)*4+x/32;
    if(secondary)textures.reflected|=1u<<tile;
    else textures.direct|=1u<<tile;
    const int slot=textures.slots[tile];
    const float coarse=textures.coarse[(y/4)*32+x/4];
    if(slot<0)return coarse;
    const float fine=textures.tile[slot][(y%32)*32+x%32];
    return textures.born[slot]==textures.frame?(coarse+fine)*.5f:fine;
}

static float panel_texture(Vec p,Vec normal,float footprint,int stream,int secondary) {
    float u=fabsf(normal.x)>.5f?p.z:p.x,v=fabsf(normal.y)>.5f?p.z:p.y;
    float col=(u+16)*.5f,row=(v+16)*.5f;
    /* The coordinate bias makes integer truncation equivalent to floor. */
    float seam=col-(int)col, edge=row-(int)row;
    unsigned texel_index=((int)((v+16)*61)&127)*128+((int)((u+16)*61)&127);
    float texel=stream?stream_texel(texel_index,secondary):concrete[texel_index];
    float a=seam<.5f?seam:1-seam, b=edge<.5f?edge:1-edge;
    float seam_distance=a<b?a:b;
    float groove=clampf((.009f+footprint*.5f-seam_distance)/footprint,0,1);
    return blend(texel,1,clampf(footprint*5,0,.7f))*(1-.21f*groove*clampf(.02f/footprint,0,1));
}

static Vec unpack_concrete(uint32_t rgb){
    return (Vec){srgb_to_linear[rgb&255],srgb_to_linear[(rgb>>8)&255],srgb_to_linear[(rgb>>16)&255],0};
}

static Vec original_concrete(const RenderContext *ctx,Vec p,Vec n,float footprint){
    const float u=(fabsf(n.x)>.5f?ctx->room.hi.z-p.z:p.x-ctx->room.lo.x)*.5f;
    const float v=(n.y>.5f?p.z-ctx->room.lo.z:n.y<-.5f?ctx->room.hi.z-p.z:ctx->room.hi.y-p.y)*.5f;
    const float texels_per_pixel=footprint*256.f;
    uint32_t bits;
    memcpy(&bits,&texels_per_pixel,sizeof bits);
    const int level=(int)clampf((float)((int)(bits>>23)-127),0,9);
    const unsigned size=512u>>level,mask=size-1;
    const uint32_t *data=room_texels+(512u*512u-size*size)*4/3;
    const float x=u*size-.5f,y=v*size-.5f;
    const float xfloor=floorf(x),yfloor=floorf(y);
    const unsigned x0=(unsigned)(int)xfloor&mask,y0=(unsigned)(int)yfloor&mask;
    const unsigned x1=(x0+1)&mask,y1=(y0+1)&mask;
    const Vec a=unpack_concrete(data[y0*size+x0]),b=unpack_concrete(data[y0*size+x1]);
    const Vec c=unpack_concrete(data[y1*size+x0]),d=unpack_concrete(data[y1*size+x1]);
    const float fx=x-xfloor,fy=y-yfloor;
    return (Vec){blend(blend(a.x,b.x,fx),blend(c.x,d.x,fx),fy),
                 blend(blend(a.y,b.y,fx),blend(c.y,d.y,fx),fy),
                 blend(blend(a.z,b.z,fx),blend(c.z,d.z,fx),fy),0};
}

static Vec box_normal(Vec p,const Bounds *b) {
    float distance=fabsf(p.x-b->lo.x);
    Vec n=vec(-1,0,0);
    const float other[]={fabsf(p.x-b->hi.x),fabsf(p.y-b->lo.y),fabsf(p.y-b->hi.y),
                         fabsf(p.z-b->lo.z),fabsf(p.z-b->hi.z)};
    const Vec normals[]={{1,0,0,0},{0,-1,0,0},{0,1,0,0},{0,0,-1,0},{0,0,1,0}};
    for(int i=0;i<5;i++) if(other[i]<distance){distance=other[i];n=normals[i];}
    return n;
}

static int trace_triangle(const Triangle *tri,const Ray *r,float *distance) {
    const Vec p=cross(r->direction,tri->edge2);
    const float determinant=dot(tri->edge1,p);
    if(fabsf(determinant)<1.e-7f) return 0;
    const float inv=1.f/determinant;
    const Vec s=sub(r->origin,tri->a);
    const float u=dot(s,p)*inv;
    if(u<0 || u>1) return 0;
    const Vec q=cross(s,tri->edge1);
    const float v=dot(r->direction,q)*inv;
    if(v<0 || u+v>1) return 0;
    const float t=dot(tri->edge2,q)*inv;
    if(t<.0001f || t>=*distance) return 0;
    *distance=t;
    return 1;
}

static unsigned first_bit(unsigned mask){
#ifdef _MSC_VER
    unsigned long index;
    _BitScanForward(&index,mask);
    return (unsigned)index;
#else
    return (unsigned)__builtin_ctz(mask);
#endif
}

static Hit trace(const RenderContext *ctx,const Ray *r,unsigned boxes,int avatar) {
    float start,t;
    const int room_hit=fa_slab(&r->origin,&r->inverse,&ctx->room,&start,&t) && t>0;
    if(!room_hit && ctx->ceiling)return (Hit){0,vec(0,1,0),vec(0,0,0),METAL,0};
    const float room_end=room_hit?t:0.f;
    int sky=!room_hit;
    if(room_hit && !ctx->ceiling){
        Vec exit=add(r->origin,scale(r->direction,room_end));
        sky=box_normal(exit,&ctx->room).y>0;
    }
    Hit hit={.distance=sky?INFINITY:room_end};
    if(ctx->original_room && ctx->ceiling){
        const float h=ctx->room.hi.y;
        const Bounds fixture[]={
            {{-.475f,h-.14f,-.475f,0},{.475f,h,.475f,0}},
            {{-.39f,h-.1675f,-.39f,0},{.39f,h-.1425f,.39f,0}}
        };
        for(int i=1;i>=0;i--){
            float enter,leave;
            if(fa_slab(&r->origin,&r->inverse,&fixture[i],&enter,&leave) && enter>.001f && enter<hit.distance){
                const Vec pos=add(r->origin,scale(r->direction,enter));
                hit=(Hit){enter,box_normal(pos,&fixture[i]),i?vec(.8f,.9f,1):vec(.012f,.017f,.025f),
                          i?ORIGINAL_PANEL:METAL,0};
            }
        }
    }
    int nearest_box=-1;
    while(boxes){
        unsigned i=first_bit(boxes);
        boxes&=boxes-1;
        float enter,leave_at;
        if(!fa_slab(&r->origin,&r->inverse,&ctx->boxes[i],&enter,&leave_at)) continue;
        t=enter>.001f?enter:leave_at;
        if(t<.001f || t>=hit.distance) continue;
        hit.distance=t;
        nearest_box=i;
    }
    const Triangle *winner=NULL;
    if(avatar && ctx->count && fa_slab(&r->origin,&r->inverse,&ctx->avatar,&start,&t) && t>0 && start<hit.distance){
        for(int i=0;i<ctx->count;i++){
            const Triangle *tri=&ctx->triangles[i];
            if(trace_triangle(tri,r,&hit.distance)){
                winner=tri;
            }
        }
    }
    if(winner) {
        hit.normal=dot(winner->normal,r->direction)<0?winner->normal:scale(winner->normal,-1);
        hit.albedo=winner->color; hit.material=METAL;
        return hit;
    }
    if(nearest_box>=0){
        Vec pos=add(r->origin,scale(r->direction,hit.distance));
        return (Hit){hit.distance,box_normal(pos,&ctx->boxes[nearest_box]),ctx->scene->boxes[nearest_box].color,METAL,(unsigned)nearest_box+2};
    }
    if(hit.material)return hit;
    if(sky)return (Hit){0,vec(0,1,0),vec(0,0,0),SKY,0};
    Vec p=add(r->origin,scale(r->direction,room_end));
    hit=(Hit){room_end,scale(box_normal(p,&ctx->room),-1),vec(.45f,.45f,.43f),CONCRETE,1};
    if(ctx->original_room){
        const Vec mirror=first_room_mirror;
        if(hit.normal.z>.5f && fabsf(p.x)<=mirror.x && band(p.y,mirror.y,mirror.z)){
            hit.albedo=vec(.023f,.028f,.036f);
            hit.material=fabsf(p.x)<=mirror.x-mirror.padding &&
                         band(p.y,mirror.y+mirror.padding,mirror.z-mirror.padding)?MIRROR:METAL;
        }else hit.albedo=vec(1,1,1);
        return hit;
    }
    if(ctx->scaled_room) p=product(p,ctx->decor_scale);
    if(hit.normal.y>0) hit.albedo=vec(.32f,.33f,.35f);
    if(hit.normal.z<0){
        if(band(p.x,-6.9f,-4.4f) && band(p.y,.70f,3.f)){
            hit.albedo=patch_albedo[0]; hit.material=COLOR_PANEL;
        }
        if(band(p.x,2.0f,5.65f) && band(p.y,.38f,3.45f)){
            hit.material=METAL; hit.albedo=vec(.11f,.13f,.15f);
            if(band(p.x,2.08f,5.57f) && band(p.y,.46f,3.37f)) hit.material=MIRROR;
        }
    }
    if(hit.normal.x<0 && band(p.z,4.2f,6.9f) && band(p.y,.7f,3.f)){
        hit.albedo=patch_albedo[1]; hit.material=COLOR_PANEL;
    }
    if(hit.normal.y<0 && band(p.x,-3.25f,-1.55f) && band(p.z,2.1f,2.7f)){
        hit.material=LAMP; hit.albedo=vec(1,.79f,.55f);
    }
    if(hit.normal.y<0 && band(p.x,3.3f,4.7f) && band(p.z,-4.7f,-4.42f)){
        hit.material=LAMP; hit.albedo=vec(.58f,.75f,1);
    }

    return hit;
}

static int blocked(const RenderContext *ctx,Vec p,Vec q) {
    if(!ctx->box_mask) return 0;
    const Ray r=ray(p,sub(q,p));
#ifndef __wasm__
    const __m128 ox=_mm_set1_ps(p.x),oy=_mm_set1_ps(p.y),oz=_mm_set1_ps(p.z);
    const __m128 ix=_mm_set1_ps(r.inverse.x),iy=_mm_set1_ps(r.inverse.y),iz=_mm_set1_ps(r.inverse.z);
    unsigned mask=ctx->box_mask;
    for(int i=0;mask;i++,mask>>=4){
        const BoxPack *box=&ctx->packs[i];
        const __m128 ax=_mm_mul_ps(_mm_sub_ps(_mm_loadu_ps(box->lo[0]),ox),ix);
        const __m128 bx=_mm_mul_ps(_mm_sub_ps(_mm_loadu_ps(box->hi[0]),ox),ix);
        const __m128 ay=_mm_mul_ps(_mm_sub_ps(_mm_loadu_ps(box->lo[1]),oy),iy);
        const __m128 by=_mm_mul_ps(_mm_sub_ps(_mm_loadu_ps(box->hi[1]),oy),iy);
        const __m128 az=_mm_mul_ps(_mm_sub_ps(_mm_loadu_ps(box->lo[2]),oz),iz);
        const __m128 bz=_mm_mul_ps(_mm_sub_ps(_mm_loadu_ps(box->hi[2]),oz),iz);
        const __m128 near=_mm_max_ps(_mm_max_ps(_mm_min_ps(ax,bx),_mm_min_ps(ay,by)),_mm_min_ps(az,bz));
        const __m128 far=_mm_min_ps(_mm_min_ps(_mm_max_ps(ax,bx),_mm_max_ps(ay,by)),_mm_max_ps(az,bz));
        const __m128 interval=_mm_and_ps(_mm_cmple_ps(near,far),
                              _mm_and_ps(_mm_cmplt_ps(near,_mm_set1_ps(.995f)),_mm_cmpgt_ps(far,_mm_set1_ps(.001f))));
        if((unsigned)_mm_movemask_ps(interval)&mask&15u) return 1;
    }
#else
    for(int i=0;i<ctx->scene->box_count;i++)
        if(segment_hits(&r,&ctx->boxes[i])) return 1;
#endif
    return 0;
}

/* Boost only the lamp energy before the Pine grade. The same value
   drives lighting and diffuse bounce on CPU, D3D11 and WebGL. */
static const float direct_light_gain=1.70f;

static Vec bounce_normal(const RenderContext *ctx,int i){
    return ctx->original_room?vec(0,1,0):patch_normal[i];
}

static Vec direct(const RenderContext *ctx,Vec p,Vec n,Vec biased) {
    Vec rgb=vec(0,0,0);
    for(int i=0;i<ctx->scene->light_count;i++){
        const Light *light=&ctx->scene->lights[i];
        const Vec delta=sub(light->at,p);
        const float nd=dot(n,delta);
        if(nd<=0) continue;
        const float d2=dot(delta,delta);
        if(blocked(ctx,biased,light->at)) continue;
        if(light->power<=0.f)continue;
        const float inv=inverse_length(d2);
        if(ctx->original_room && i==0){
            float cone=clampf((delta.y*inv-ctx->spot_outer)/(ctx->spot_inner-ctx->spot_outer),0,1);
            cone*=cone*(3.f-2.f*cone);
            const float distance_ratio=d2*ctx->spot_range;
            const float attenuation=fmaxf(0,1-distance_ratio*distance_ratio);
            /* Match the original SDR spotlight response in the lightweight renderer. */
            const Vec response=product(light->color,vec(.23f,.257f,.303f));
            rgb=add(rgb,scale(response,light->power*(nd*inv*cone*attenuation)/d2));
        }else rgb=add(rgb,scale(light->color,((light->power*direct_light_gain)*nd*inv)/(d2+.7f)));
    }
    return rgb;
}

static Vec shade(const RenderContext *ctx,Hit hit,const Ray *r,float pixel,int secondary) {
    if(hit.material==SKY) return vec(.23f,.40f,.61f);
    if(hit.material==ORIGINAL_PANEL) return vec(.52f,.70f,.88f);
    if(hit.material==LAMP) return scale(hit.albedo,3.8f*ctx->ambient_scale);
    if(hit.material==MIRROR) return vec(.055f,.065f,.079f);
    const Vec p=add(r->origin,scale(r->direction,hit.distance));
    const Vec biased=add(p,scale(hit.normal,.004f));
    const Vec ambient=ctx->original_room?vec(.027f,.032f,.037f):vec(.072f,.076f,.084f);
    Vec light=add(scale(ambient,ctx->ambient_scale),direct(ctx,p,hit.normal,biased));
    float ceiling_fill=0;
    if(ctx->gi && ctx->original_room && ctx->ceiling){
        if(hit.normal.y<-.5f){
            const float edge=fminf(fminf(p.x-ctx->room.lo.x,ctx->room.hi.x-p.x),
                                  fminf(p.z-ctx->room.lo.z,ctx->room.hi.z-p.z));
            const float t=clampf(edge/1.8f,0,1);
            ceiling_fill=.28f+.72f*t*t*(3-2*t);
        }else if(fabsf(hit.normal.y)<.5f){
            const float t=clampf(1-(ctx->room.hi.y-p.y)/1.4f,0,1);
            ceiling_fill=.28f*t*t*(3-2*t);
        }
        // Broad floor bounce, with a continuous transition across the upper corners.
        light=add(light,scale(vec(.026f,.030f,.036f),ctx->ambient_scale*ceiling_fill));
    }
    if(ctx->gi) for(int i=0;i<2;i++){
        // One diffuse bounce from a rectangular patch, evaluated at its centroid.
        const Vec d=sub(ctx->patches[i],p);
        const float r2=dot(d,d), receive=dot(hit.normal,d), emit=-dot(bounce_normal(ctx,i),d);
        if(receive>0 && emit>0 && !blocked(ctx,biased,ctx->patches[i])){
            const float weight=clampf((5.75f/3.141593f)*receive*emit/(r2*(r2+.85f)),0,.65f);
            light=add(light,scale(ctx->bounce[i],weight*(1.f+1.3f*ceiling_fill)));
        }
    }
    float texture=1.f;
    if(hit.material==CONCRETE){
        float incidence=fmaxf(.14f,fabsf(dot(r->direction,hit.normal)));
        const float footprint=fmaxf(.004f,hit.distance*pixel/incidence);
        if(ctx->original_room)return product(light,original_concrete(ctx,p,hit.normal,footprint));
        texture=panel_texture(p,hit.normal,fmaxf(.004f,footprint*.5f),ctx->stream,secondary);
    }
    return scale(product(light,hit.albedo),texture);
}

static void add_triangle(RenderContext *ctx,Vec a,Vec b,Vec c,Vec color) {
    Vec e1=sub(b,a),e2=sub(c,a);
    ctx->triangles[ctx->count++]=(Triangle){a,e1,e2,unit(cross(e1,e2)),color};
}

static void build_avatar(RenderContext *ctx,const Player *p) {
    static const unsigned faces[6][3]={{0,1,2},{0,2,3},{0,3,4},{0,4,1},{1,3,2},{1,4,3}};
    const float pose=1.f+clampf(p->crouch_offset,-.8f,0.f)*.535f;
    const Vec joint=add(p->feet,vec(0,.72f*pose,0));
    const float tilt=.23f*sinf(p->gait)*(p->moving?1.f:0.f);
    const float s=sinf(p->yaw),c=cosf(p->yaw);
    const float height[]={.30f,-.54f,-.67f,-.67f};
    const float widths[]={.42f,.36f,.24f,.24f};
    const float depths[]={.34f,.28f,.187f,.187f};
    ctx->avatar=(Bounds){add(p->feet,vec(-.57f,-.05f,-.57f)),add(p->feet,vec(.57f,1.08f,.57f))};
    for(int part=0;part<4;part++){
        Vec v[5]={joint};
        const float swing=part==2?tilt:part==3?-tilt:0;
        const float slant=part==2?-.32f:part==3?.32f:0;
        for(int i=0;i<4;i++){
            float x=(i==1 || i==2?.5f:-.5f)*widths[part];
            float z=(i>=2?.5f:-.5f)*depths[part];
            float y=height[part];
            float x2=x*cosf(slant)-y*sinf(slant),y2=x*sinf(slant)+y*cosf(slant);
            float z2=z*cosf(swing)+y2*sinf(swing);
            y2=y2*cosf(swing)-z*sinf(swing);
            v[i+1]=add(joint,vec(c*x2+s*z2,y2*pose,c*z2-s*x2));
        }
        Vec color=part==0?vec(.57f,.61f,.60f):vec(.41f,.47f,.49f);
        for(int j=0;j<6;j++) add_triangle(ctx,v[faces[j][0]],v[faces[j][1]],v[faces[j][2]],color);
    }
}

static float pine_curve(float linear){
    const float exposed=linear*.95f;
    const float shoulder=exposed/sqrtf(1.f+exposed*exposed);
    return powf(shoulder,(1.10f+.20f*sqrtf(shoulder))/2.2f);
}

/* Sample the Pine curve at 7-bit mantissa bucket centres in [2^-12, 2^10).
   Keep the subsequent RGB grade in floating point until the final pack. */
enum { tone_low=115*128, tone_size=22*128 };
static float tone[tone_size];

static void build_tone_table(void){
    for(unsigned i=0;i<256;i++){
        const float x=(float)i/255.f;
        srgb_to_linear[i]=x<=.04045f?x/12.92f:powf((x+.055f)/1.055f,2.4f);
    }
    for(unsigned i=0;i<tone_size;i++){
        const uint32_t bits=((tone_low+i)<<16)+32768;
        float linear;
        memcpy(&linear,&bits,sizeof linear);
        tone[i]=pine_curve(linear);
    }
}

static float pine_tone(float linear){
    if(linear<=0.f) return 0.f;
    uint32_t bits;
    memcpy(&bits,&linear,sizeof bits);
    const unsigned bucket=(bits>>16)-tone_low;
    return bucket<tone_size?tone[bucket]:pine_curve(linear);
}

static Vec pine_grade(Vec linear){
    const Vec rgb={pine_tone(linear.x),pine_tone(linear.y),pine_tone(linear.z),0};
    const float low_rg=rgb.x<rgb.y?rgb.x:rgb.y;
    const float high_rg=rgb.x>rgb.y?rgb.x:rgb.y;
    const float low=low_rg<rgb.z?low_rg:rgb.z;
    const float high=high_rg>rgb.z?high_rg:rgb.z;
    const float mid=(low+high)*.5f;
    const float response=(1.f-(high-low))*(1.f-high)*(rgb.x+rgb.y+rgb.z)*(5.f/3.f);
    /* Pine's vibrance is 1.85. Combine its two mixes about the same midpoint. */
    const float chroma=(1.f+.85f*response)*(1.f-.06375f*(1.f-mid));
    return (Vec){mid+(rgb.x-mid)*chroma,mid+(rgb.y-mid)*chroma,mid+(rgb.z-mid)*chroma,0};
}

static unsigned display_byte(float channel){
    if(channel<=0.f) return 0;
    if(channel>=1.f) return 255;
    return (unsigned)(255.f*channel+.5f);
}

static uint32_t render_pixel(const RenderContext *ctx,const Ray *r,float pixel,unsigned boxes,int avatar,uint16_t *depth) {
    Hit hit=trace(ctx,r,boxes,avatar);
    if(depth){
        const unsigned surface=(hit.material==MIRROR && ctx->mirror)?0:hit.surface;
        const unsigned quantized=(hit.distance>0 && hit.distance<63.99f)?(unsigned)(hit.distance*64.f+.5f):0;
        *depth=surface && quantized && quantized<4096?(uint16_t)(quantized*16+surface):0;
    }
    Vec color=shade(ctx,hit,r,pixel,0);
    if(hit.material==MIRROR && ctx->mirror){
        Vec origin=add(r->origin,scale(r->direction,hit.distance));
        origin=add(origin,scale(hit.normal,.004f));
        Ray reflected=ray(origin,sub(r->direction,scale(hit.normal,2*dot(r->direction,hit.normal))));
        Hit next=trace(ctx,&reflected,ctx->box_mask,1);
        color=add(scale(shade(ctx,next,&reflected,pixel,1),.76f),vec(.018f,.024f,.028f));
    }
    const Vec rgb=pine_grade(color);
#if defined(__wasm__)
    /* ImageData reads RGBA bytes from the little-endian Wasm buffer. */
    return 0xff000000u|(display_byte(rgb.z)<<16)|(display_byte(rgb.y)<<8)|display_byte(rgb.x);
#else
    return (display_byte(rgb.x)<<16)|(display_byte(rgb.y)<<8)|display_byte(rgb.z);
#endif
}

typedef struct { int xmin,ymin,xmax,ymax; } ScreenBounds;

static ScreenBounds project_bounds(Bounds bounds,Vec camera,Vec forward,Vec right,Vec up,int width,int height,float pixel){
    float xmin=(float)width,ymin=(float)height,xmax=0,ymax=0;
    for(unsigned corner=0;corner<8;corner++){
        Vec point=vec(corner&1?bounds.hi.x:bounds.lo.x,corner&2?bounds.hi.y:bounds.lo.y,
                      corner&4?bounds.hi.z:bounds.lo.z);
        Vec d=sub(point,camera);
        const float depth=dot(d,forward);
        /* At the eye plane the AABB's projection can cover any tile. */
        if(depth<.05f) return (ScreenBounds){0,0,width,height};
        float reciprocal=1.f/(depth*pixel);
        float x=width*.5f+dot(d,right)*reciprocal, y=height*.5f-dot(d,up)*reciprocal;
        if(x<xmin) xmin=x;
        if(x>xmax) xmax=x;
        if(y<ymin) ymin=y;
        if(y>ymax) ymax=y;
    }
    return (ScreenBounds){(int)floorf(xmin)-2,(int)floorf(ymin)-2,
                          (int)ceilf(xmax)+2,(int)ceilf(ymax)+2};
}

#ifdef __wasm__
void gpu_prepare_primary_tiles(const GpuFrame *frame,uint16_t *tiles){
    const int width=(int)frame->viewport.x,height=(int)frame->viewport.y;
    const int columns=(width+GPU_PRIMARY_TILE-1)/GPU_PRIMARY_TILE;
    const int rows=(height+GPU_PRIMARY_TILE-1)/GPU_PRIMARY_TILE;
    const int box_count=frame->counts[0],avatar=(frame->counts[3]&1) && frame->counts[2];
    memset(tiles,0,(size_t)columns*rows*sizeof *tiles);
    for(int i=0;i<box_count+avatar;i++){
        const int is_avatar=i==box_count;
        const Bounds bounds=is_avatar?frame->avatar:(Bounds){frame->box_lo[i],frame->box_hi[i]};
        const Vec forward=frame->forward;
        const Vec far_corner=vec(forward.x>=0?bounds.hi.x:bounds.lo.x,
                                 forward.y>=0?bounds.hi.y:bounds.lo.y,
                                 forward.z>=0?bounds.hi.z:bounds.lo.z);
        if(dot(sub(far_corner,frame->camera),forward)<=0.f)continue;
        const ScreenBounds rect=project_bounds(bounds,frame->camera,forward,frame->right,frame->up,
                                                width,height,frame->viewport.z);
        if(rect.xmin>=width || rect.ymin>=height || rect.xmax<0 || rect.ymax<0)continue;
        const int left=(rect.xmin>0?rect.xmin:0)/GPU_PRIMARY_TILE;
        const int top=(rect.ymin>0?rect.ymin:0)/GPU_PRIMARY_TILE;
        const int right=(rect.xmax<width?rect.xmax:width-1)/GPU_PRIMARY_TILE;
        const int bottom=(rect.ymax<height?rect.ymax:height-1)/GPU_PRIMARY_TILE;
        const uint16_t bit=(uint16_t)(1u<<(is_avatar?12:i));
        for(int y=top;y<=bottom;y++)
            for(int x=left;x<=right;x++)tiles[y*columns+x]|=bit;
    }
}
#endif

static void prepare_context(RenderContext *ctx,const Scene *scene,const Player *player,int stream){
    const int third=player->third;
    ctx->count=0;
    ctx->avatar=(Bounds){0};
    ctx->scene=scene; ctx->gi=player->gi; ctx->mirror=player->mirror;
    ctx->room=room_bounds(scene);
    ctx->ceiling=scene->map.ceiling;
    ctx->original_room=scene_original_room(scene);
    if(ctx->original_room)room_concrete_atlas();
    if(ctx->original_room){
        const float h=ctx->room.hi.y-.19f,x=ctx->room.hi.x,z=ctx->room.hi.z;
        const float range=fmaxf(20.f,sqrtf(h*h+x*x+z*z)*1.6f);
        const float distance=fmaxf(x,z);
        const float outer=clampf(atan2f(distance,fmaxf(.3f,ctx->room.hi.y/3.f-.19f)),.13089969f,1.56206968f);
        const float tall=clampf((ctx->room.hi.y-5.f)/15.f,0,1);
        const float inner=outer-.06981317f;
        const float tall_inner=atan2f(distance,fmaxf(.3f,h-ctx->room.hi.y*.25f));
        ctx->spot_range=1/(range*range);
        ctx->spot_outer=cosf(outer);
        ctx->spot_inner=cosf(blend(inner,fminf(inner,tall_inner),tall));
    }
    ctx->ambient_scale=scene->map.light/100.f;
    ctx->scaled_room=scene->map.width!=1600||scene->map.height!=500||scene->map.depth!=1600;
    ctx->decor_scale=vec(8.f/ctx->room.hi.x,5.f/ctx->room.hi.y,8.f/ctx->room.hi.z);
    ctx->box_mask=(1u<<scene->box_count)-1u;
    ctx->stream=stream;
    if(stream)stream_begin();
    else build_texture();
    if(!tone_ready){build_tone_table();tone_ready=1;}
#ifndef __wasm__
    if(scene->box_count%4)
        memset(&ctx->packs[scene->box_count/4],0,sizeof ctx->packs[0]);
#endif
    for(int i=0;i<scene->box_count;i++){
        const Box *b=&scene->boxes[i];
        Bounds bounds={sub(b->at,b->half),add(b->at,b->half)};
        ctx->boxes[i]=bounds;
#ifndef __wasm__
        BoxPack *pack=&ctx->packs[i/4];
        unsigned lane=(unsigned)i%4;
        pack->lo[0][lane]=bounds.lo.x;pack->hi[0][lane]=bounds.hi.x;
        pack->lo[1][lane]=bounds.lo.y;pack->hi[1][lane]=bounds.hi.y;
        pack->lo[2][lane]=bounds.lo.z;pack->hi[2][lane]=bounds.hi.z;
#endif
    }
    if(third||ctx->mirror) build_avatar(ctx,player);
    if(player->gi) for(int i=0;i<2;i++){
        ctx->patches[i]=ctx->scaled_room?product(patch_position[i],vec(ctx->room.hi.x/8.f,ctx->room.hi.y/5.f,ctx->room.hi.z/8.f)):patch_position[i];
        if(ctx->original_room)ctx->patches[i]=vec((i?1:-1)*ctx->room.hi.x*.20f,.002f,0);
        const Vec n=bounce_normal(ctx,i);
        const Vec biased=add(ctx->patches[i],scale(n,.004f));
        const Vec albedo=ctx->original_room?vec(.37f,.35f,.34f):patch_albedo[i];
        const float gain=ctx->original_room?1.50f:1.f;
        ctx->bounce[i]=scale(product(albedo,direct(ctx,ctx->patches[i],n,biased)),gain);
    }
}
#if defined(_WIN32) || defined(__wasm__)
const float *gpu_prepare_frame(GpuFrame *g,const Scene *scene,const Player *player,int width,int height){
    RenderContext ctx;
    prepare_context(&ctx,scene,player,0);
    memset(g,0,sizeof *g);
    const float cy=cosf(player->yaw),sy=sinf(player->yaw);
    const float cp=cosf(player->pitch),sp=sinf(player->pitch);
    g->camera=player->camera;
    g->forward=vec(sy*cp,sp,cy*cp);g->right=vec(cy,0,-sy);g->up=cross(g->forward,g->right);
    if(ctx.original_room)g->right=scale(g->right,-1);
    g->room=ctx.room;g->avatar=ctx.avatar;g->decor_scale=ctx.original_room?first_room_mirror:ctx.decor_scale;
    g->viewport=(Vec){(float)width,(float)height,2*tanf(player->fov*.5f)/height,ctx.ambient_scale};
    g->counts[0]=scene->box_count;g->counts[1]=scene->light_count;g->counts[2]=ctx.count;
    g->counts[3]=(player->third?1:0)|(ctx.gi?2:0)|(ctx.mirror?4:0)|(ctx.ceiling?8:0)|(ctx.original_room?32:0);
    if(ctx.original_room){g->room.lo.padding=ctx.spot_outer;g->room.hi.padding=ctx.spot_inner;}
    for(int i=0;i<scene->box_count;i++){
        g->box_lo[i]=ctx.boxes[i].lo;g->box_hi[i]=ctx.boxes[i].hi;g->box_color[i]=scene->boxes[i].color;
    }
    for(int i=0;i<scene->light_count;i++){
        g->lamp_at[i]=scene->lights[i].at;g->lamp_at[i].padding=scene->lights[i].power*direct_light_gain;
        g->lamp_color[i]=scene->lights[i].color;
        if(ctx.original_room && i==0){
            g->lamp_at[i].padding=scene->lights[i].power;
            g->lamp_color[i].padding=ctx.spot_range;
        }
    }
    if(ctx.gi)for(int i=0;i<2;i++){
        g->patch_at[i]=ctx.patches[i];g->patch_bounce[i]=ctx.bounce[i];
    }
    memcpy(g->triangles,ctx.triangles,(size_t)ctx.count*sizeof g->triangles[0]);
    return concrete;
}
#endif

static void render_samples(const Scene *scene,const Player *player,uint32_t *pixels,uint16_t *depth,
                           int width,int height,float jx,float jy,int stream) {
    const int third=player->third;
    RenderContext ctx;
    prepare_context(&ctx,scene,player,stream);
    const float cy=cosf(player->yaw),sy=sinf(player->yaw);
    const float cp=cosf(player->pitch),sp=sinf(player->pitch);
    const Vec forward=vec(sy*cp,sp,cy*cp),base_right=vec(cy,0,-sy),up=cross(forward,base_right);
    const Vec right=ctx.original_room?scale(base_right,-1):base_right;
    const float pixel=2*tanf(player->fov*.5f)/height;
    Vec column[FRAME_MAX_WIDTH];
    if(width<=FRAME_MAX_WIDTH) for(int x=0;x<width;x++) column[x]=scale(right,(x+.5f+jx-width*.5f)*pixel);
    if(width<=FRAME_MAX_WIDTH && height<=FRAME_MAX_HEIGHT){
        ScreenBounds bounds[13];
        for(int i=0;i<scene->box_count;i++)
            bounds[i]=project_bounds(ctx.boxes[i],player->camera,forward,right,up,width,height,pixel);
        const unsigned active=ctx.box_mask | ((unsigned)(third!=0)<<12);
        if(third) bounds[12]=project_bounds(ctx.avatar,player->camera,forward,right,up,width,height,pixel);
        for(int y0=0;y0<height;y0+=TILE_SIZE){
            const int y1=y0+TILE_SIZE<height?y0+TILE_SIZE:height;
            Vec rows[TILE_SIZE];
            for(int y=y0;y<y1;y++)
                rows[y-y0]=add(forward,scale(up,(height*.5f-y-.5f-jy)*pixel));
            unsigned band_mask=0;
            for(unsigned bits=active;bits;bits&=bits-1){
                unsigned i=first_bit(bits);
                if(bounds[i].ymin<y1 && bounds[i].ymax>=y0) band_mask|=1u<<i;
            }
            for(int x0=0;x0<width;x0+=TILE_SIZE){
                const int x1=x0+TILE_SIZE<width?x0+TILE_SIZE:width;
                unsigned tile_mask=0;
                for(unsigned bits=band_mask;bits;bits&=bits-1){
                    unsigned i=first_bit(bits);
                    if(bounds[i].xmin<x1 && bounds[i].xmax>=x0) tile_mask|=1u<<i;
                }
                for(int y=y0;y<y1;y++){
                    uint32_t *dst=pixels+y*width;
                    for(int x=x0;x<x1;x++){
                        const Ray r=ray(player->camera,add(rows[y-y0],column[x]));
                        dst[x]=render_pixel(&ctx,&r,pixel,tile_mask&4095u,(tile_mask&4096u)!=0,
                                            depth?depth+y*width+x:NULL);
                    }
                }
            }
        }
        return;
    }
    for(int y=0;y<height;y++){
        const Vec row=add(forward,scale(up,(height*.5f-y-.5f-jy)*pixel));
        for(int x=0;x<width;x++){
            const Ray r=ray(player->camera,add(row,width<=FRAME_MAX_WIDTH?column[x]:scale(right,(x+.5f+jx-width*.5f)*pixel)));
            pixels[y*width+x]=render_pixel(&ctx,&r,pixel,ctx.box_mask,third,depth?depth+y*width+x:NULL);
        }
    }
}

void render(const Scene *scene,const Player *player,uint32_t *pixels,int width,int height) {
    render_samples(scene,player,pixels,NULL,width,height,0,0,0);
}

typedef struct {
    Vec eye,forward,right,up;
    float pixel,jx,jy;
} SampleView;

static struct {
    uint32_t *samples,*history;
    uint16_t *depth[2];
    size_t sample_capacity,depth_capacity[2],history_capacity;
    SampleView previous;
    Vec box_at[12],box_half[12];
    MapSetup map;
    int valid,buffer,width,height,low_w,low_h,box_count,gi,mirror,third,stream,sequence,mode;
} upscale;
typedef struct { int step,streak,mode; float cost; } RenderBudget;
static RenderBudget cpu_budget;

static int capacity(void *old,size_t *available,size_t count,size_t bytes,void **p){
    *p=old;
    if(count<=*available)return 1;
    void *storage=realloc(old,count*bytes);
    if(!storage)return 0;
    *p=storage; *available=count;
    return 1;
}

static SampleView sample_view(const Scene *scene,const Player *p,int height,float jx,float jy){
    const float c=cosf(p->yaw),s=sinf(p->yaw),cp=cosf(p->pitch),sp=sinf(p->pitch);
    const Vec forward=vec(s*cp,sp,c*cp),right=vec(c,0,-s);
    return (SampleView){p->camera,forward,scene_original_room(scene)?scale(right,-1):right,cross(forward,right),2*tanf(p->fov*.5f)/height,jx,jy};
}

static float halton(unsigned n,unsigned base){
    float result=0, weight=1;
    for(;n;n/=base){weight/=base;result+=(n%base)*weight;}
    return result;
}

static int luminance(uint32_t c){
    return (int)((((c>>8)&255)*2+(c&255)+((c>>16)&255))>>2);
}

static uint32_t color_mix(uint32_t a,uint32_t b,unsigned weight){
    const unsigned inv=256-weight;
    const uint32_t rb=(((a&0xff00ff)*inv+(b&0xff00ff)*weight)>>8)&0xff00ff;
    const uint32_t g=(((a&0x00ff00)*inv+(b&0x00ff00)*weight)>>8)&0x00ff00;
    return (a&0xff000000)|rb|g;
}

static uint32_t sharpen_pixel(uint32_t c,uint32_t left,uint32_t right,int strength){
    if(!strength)return c;
    const int l=luminance(left),r=luminance(right);
    if(abs(l-r)>24)return c;
    int adjust=(2*luminance(c)-l-r)*strength/400;
    if(adjust>10)adjust=10;
    if(adjust< -10)adjust=-10;
    uint32_t result=c&0xff000000;
    for(int bit=0;bit<24;bit+=8){
        int channel=(int)((c>>bit)&255)+adjust;
        result|=(uint32_t)(channel<0?0:channel>255?255:channel)<<bit;
    }
    return result;
}

static void spatial_resolve(uint32_t *dst,int w,int h,int sw,int sh,int sharp){
    unsigned sx[FRAME_MAX_WIDTH], fx[FRAME_MAX_WIDTH];
    for(int x=0;x<w;x++){
        const int u=(int)((((int64_t)(2*x+1)*sw)<<7)/w)-128;
        sx[x]=(unsigned)(u>0?u>>8:0);
        fx[x]=u>0?(unsigned)(u&255):0;
    }
    for(int y=0;y<h;y++){
        const int v=(int)((((int64_t)(2*y+1)*sh)<<7)/h)-128;
        const int sy=v>0?v>>8:0;
        const unsigned fy=v>0?(unsigned)(v&255):0;
        const uint32_t *row=upscale.samples+sy*sw,*next=sy+1<sh?row+sw:row;
        for(int x=0;x<w;x++){
            const unsigned a=sx[x],b=a+1<(unsigned)sw?a+1:a;
            const uint32_t c=color_mix(color_mix(row[a],row[b],fx[x]),color_mix(next[a],next[b],fx[x]),fy);
            dst[y*w+x]=sharpen_pixel(c,row[a?a-1:a],row[b],sharp);
        }
    }
}

static void temporal_resolve(uint32_t *dst,int w,int h,int sw,int sh,SampleView view,const uint16_t *depth,
                             const Vec offsets[13],int use_history,int sharp){
    const SampleView old=upscale.previous;
    const uint16_t *old_depth=upscale.depth[upscale.buffer];
    int source_x[FRAME_MAX_WIDTH];
    float ray_x[FRAME_MAX_WIDTH];
    for(int x=0;x<w;x++){
        const float output_x=(x+.5f)*sw/w;
        const int sx=(int)(output_x-view.jx);
        source_x[x]=sx<sw?sx:sw-1;
        ray_x[x]=(output_x-sw*.5f)*view.pixel;
    }
    const Vec camera_delta=sub(view.eye,old.eye);
    const float inv_pixel=use_history?1.f/old.pixel:0;
    for(int y=0;y<h;y++){
        const float output_y=(y+.5f)*sh/h;
        const int source_y=(int)(output_y-view.jy);
        const int sy=source_y<sh?source_y:sh-1;
        const uint32_t *row=upscale.samples+sy*sw;
        const Vec ray_y=add(view.forward,scale(view.up,(sh*.5f-output_y)*view.pixel));
        for(int x=0;x<w;x++){
            const int sx=source_x[x];
            uint32_t color=row[sx];
            const uint32_t left=row[sx?sx-1:sx],right=row[sx+1<sw?sx+1:sx];
            const unsigned sample=depth[sy*sw+sx],tag=sample&15;
            if(use_history && tag && tag<14){
                const Vec ray_dir=add(ray_y,scale(view.right,ray_x[x]));
                const Vec world=add(add(camera_delta,offsets[tag-1]),scale(ray_dir,(sample>>4)*.015625f));
                const float z=dot(world,old.forward);
                if(z>.05f){
                    const float ratio=inv_pixel/z;
                    const float px=sw*.5f+dot(world,old.right)*ratio;
                    const float py=sh*.5f-dot(world,old.up)*ratio;
                    const float dx=px-old.jx, dy=py-old.jy;
                    if(dx>=0 && dy>=0 && dx<sw && dy<sh && px>=0 && py>=0 && px<sw && py<sh){
                        const unsigned previous=old_depth[(int)dy*sw+(int)dx];
                        if((previous&15)==tag && fabsf((previous>>4)*.015625f-z)<.065f+.007f*z){
                            const int hx=(int)(px*w/sw),hy=(int)(py*h/sh);
                            const uint32_t history=upscale.history[(hy<h?hy:h-1)*w+(hx<w?hx:w-1)];
                            const int l=luminance(color),hl=luminance(history);
                            const int nl=luminance(left),nr=luminance(right);
                            const int lo=l<nl?(l<nr?l:nr):(nl<nr?nl:nr);
                            const int hi=l>nl?(l>nr?l:nr):(nl>nr?nl:nr);
                            if(hl>=lo-3 && hl<=hi+3 && abs(hl-l)<17)
                                color=color_mix(color,history,abs(hl-l)<6?165:90);
                        }
                    }
                }
            }
            dst[y*w+x]=sharpen_pixel(color,left,right,sharp);
        }
    }
}

void render_reset_history(void){
    upscale.valid=upscale.sequence=0;
#if defined(_WIN32) || defined(__wasm__)
    gpu_reset_history();
#endif
}

int render_internal_height(void){return upscale.low_h;}

static int adaptive_scale(RenderBudget *state,const RenderOptions *options,float previous_ms){
    static const int scales[]={90,85,75,67};
    if(state->mode!=options->mode)*state=(RenderBudget){.mode=options->mode};
    if(options->mode!=UPSCALE_AUTO)return options->scale>=50 && options->scale<=100?options->scale:75;
    if(previous_ms>0 && previous_ms<2000){
        state->cost=state->cost?.86f*state->cost+.14f*previous_ms:previous_ms;
        const float budget=1000.f/(options->fps>0?options->fps:60);
        if(state->cost>budget*1.06f){
            if(state->streak<0)state->streak=0;
            if(++state->streak>=8){if(state->step<3)++state->step;state->streak=0;}
        }else if(state->cost<budget*.70f){
            if(state->streak>0)state->streak=0;
            if(--state->streak<=-32){if(state->step>0)--state->step;state->streak=0;}
        }else state->streak=0;
    }
    return scales[state->step];
}

static void texture_budget(const Player *p,const RenderOptions *options,float previous_ms){
    if(options->stream){
        static float last_yaw,last_pitch;
        static int had_camera;
        const float turn=fabsf(remainderf(p->yaw-last_yaw,6.2831853f))+fabsf(p->pitch-last_pitch);
        const float budget=1000.f/(options->fps>0?options->fps:60);
        stream_work=had_camera && turn>.22f?0:previous_ms>budget?1:2;
        last_yaw=p->yaw;last_pitch=p->pitch;had_camera=1;
    }
}

void render_frame(const Scene *scene,const Player *p,uint32_t *dst,int w,int h,
                  const RenderOptions *options,float previous_ms){
    const int mode=options->mode;
    texture_budget(p,options,previous_ms);
    if(mode==UPSCALE_OFF || w>FRAME_MAX_WIDTH || h>FRAME_MAX_HEIGHT){
        if(upscale.mode!=UPSCALE_OFF){
            free(upscale.samples); free(upscale.history);
            free(upscale.depth[0]); free(upscale.depth[1]);
            memset(&upscale,0,sizeof upscale);
        }
        cpu_budget=(RenderBudget){0};
        upscale.low_h=h;
        upscale.valid=upscale.sequence=0;
        render_samples(scene,p,dst,NULL,w,h,0,0,options->stream);
        return;
    }
    const int scale_percent=adaptive_scale(&cpu_budget,options,previous_ms);
    const int sw=(w*scale_percent+50)/100,sh=(h*scale_percent+50)/100;
    upscale.mode=mode;
    void *memory;
    const size_t low=(size_t)sw*sh;
    if(!capacity(upscale.samples,&upscale.sample_capacity,low,sizeof *upscale.samples,&memory)){
        upscale.low_h=h;render_reset_history();
        render_samples(scene,p,dst,NULL,w,h,0,0,options->stream);
        return;
    }
    upscale.samples=memory;
    const int next=1-upscale.buffer;
    int temporal=mode>=UPSCALE_TEMPORAL;
    if(temporal){
        temporal=capacity(upscale.depth[next],&upscale.depth_capacity[next],low,sizeof(uint16_t),&memory);
        upscale.depth[next]=memory;
        if(temporal){
            temporal=capacity(upscale.history,&upscale.history_capacity,(size_t)w*h,sizeof(uint32_t),&memory);
            upscale.history=memory;
        }
    }
    const SampleView camera=sample_view(scene,p,sh,0,0);
    if(!temporal || upscale.width!=w || upscale.height!=h || upscale.low_w!=sw || upscale.low_h!=sh ||
       upscale.box_count!=scene->box_count || upscale.gi!=p->gi || upscale.mirror!=p->mirror ||
       upscale.third!=p->third || upscale.stream!=options->stream ||
       memcmp(&upscale.map,&scene->map,sizeof scene->map) ||
       dot(camera.forward,upscale.previous.forward)<.92f ||
       fabsf(upscale.previous.pixel-camera.pixel)>1.e-6f ||
       dot(sub(camera.eye,upscale.previous.eye),sub(camera.eye,upscale.previous.eye))>1.f)
        render_reset_history();
    upscale.low_w=sw;upscale.low_h=sh;
    if(!temporal){
        render_samples(scene,p,upscale.samples,NULL,sw,sh,0,0,options->stream);
        spatial_resolve(dst,w,h,sw,sh,options->sharpen);
        return;
    }
    const unsigned phase=(unsigned)upscale.sequence+1;
    upscale.sequence=(upscale.sequence+1)%8;
    const SampleView jittered=sample_view(scene,p,sh,halton(phase,2)-.5f,halton(phase,3)-.5f);
    render_samples(scene,p,upscale.samples,upscale.depth[next],sw,sh,jittered.jx,jittered.jy,options->stream);
    Vec offsets[13]={0};
    for(int i=0;i<scene->box_count;i++){
        offsets[i+1]=sub(upscale.box_at[i],scene->boxes[i].at);
        if(memcmp(&upscale.box_half[i],&scene->boxes[i].half,sizeof(Vec)))upscale.valid=0;
        upscale.box_at[i]=scene->boxes[i].at;
        upscale.box_half[i]=scene->boxes[i].half;
    }
    temporal_resolve(dst,w,h,sw,sh,jittered,upscale.depth[next],offsets,upscale.valid,options->sharpen);
    memcpy(upscale.history,dst,(size_t)w*h*sizeof *dst);
    upscale.previous=jittered;upscale.buffer=next;
    upscale.width=w;upscale.height=h;upscale.box_count=scene->box_count;upscale.map=scene->map;
    upscale.gi=p->gi;upscale.mirror=p->mirror;upscale.third=p->third;upscale.stream=options->stream;
    upscale.valid=1;
}


#if defined(_WIN32) || defined(__wasm__)
static struct {
    RenderBudget budget;
    SampleView view;
    Vec boxes[12],halves[12];
    MapSetup map;
    int valid,sequence,w,h,sw,sh,features,box_count,sharp;
} gpu_history;

void gpu_reset_history(void){
    gpu_history.valid=gpu_history.sequence=0;
}

static void prepare_resolve(GpuResolve *resolve,const Scene *scene,const Player *p,
                            int w,int h,int sw,int sh,int features,const RenderOptions *options){
    const SampleView current=sample_view(scene,p,sh,0,0), previous=gpu_history.view;
    const int temporal=options->mode>=UPSCALE_TEMPORAL;
    const Vec delta=sub(current.eye,previous.eye);
    if(!temporal || w!=gpu_history.w || h!=gpu_history.h || sw!=gpu_history.sw || sh!=gpu_history.sh ||
       gpu_history.box_count!=scene->box_count || gpu_history.features!=features ||
       gpu_history.sharp!=options->sharpen || memcmp(&gpu_history.map,&scene->map,sizeof scene->map) ||
       dot(current.forward,previous.forward)<.92f || dot(delta,delta)>1.f ||
       fabsf(current.pixel-previous.pixel)>1.e-6f)
        gpu_reset_history();
    *resolve=(GpuResolve){0};
    for(int i=0;i<scene->box_count;i++){
        const Box *box=&scene->boxes[i];
        if(memcmp(&box->half,&gpu_history.halves[i],sizeof(Vec)))gpu_history.valid=0;
        resolve->box_delta[i]=sub(gpu_history.boxes[i],box->at);
        gpu_history.boxes[i]=box->at;
        gpu_history.halves[i]=box->half;
    }
    float jx=0,jy=0;
    if(temporal){
        const unsigned phase=(unsigned)gpu_history.sequence+1;
        gpu_history.sequence=(gpu_history.sequence+1)%8;
        jx=halton(phase,2)-.5f;jy=halton(phase,3)-.5f;
    }
    resolve->sizes=(Vec){(float)sw,(float)sh,(float)w,(float)h};
    resolve->flags=(Vec){(float)temporal,(float)gpu_history.valid,options->sharpen*.01f,current.pixel};
    resolve->delta=delta;
    resolve->forward=current.forward;resolve->forward.padding=jx;
    resolve->right=current.right;resolve->right.padding=jy;
    resolve->up=current.up;
    resolve->old_forward=previous.forward;resolve->old_forward.padding=previous.pixel;
    resolve->old_right=previous.right;resolve->old_right.padding=previous.jx;
    resolve->old_up=previous.up;resolve->old_up.padding=previous.jy;
    gpu_history.view=current;gpu_history.view.jx=jx;gpu_history.view.jy=jy;
    gpu_history.valid=temporal;gpu_history.features=features;
    gpu_history.w=w;gpu_history.h=h;gpu_history.sw=sw;gpu_history.sh=sh;
    gpu_history.box_count=scene->box_count;gpu_history.map=scene->map;gpu_history.sharp=options->sharpen;
}

const float *gpu_prepare_resolve(GpuFrame *frame,GpuResolve *resolve,const Scene *scene,const Player *p,
                                 int w,int h,const RenderOptions *options,float previous_ms){
    const int factor=adaptive_scale(&gpu_history.budget,options,previous_ms);
    const int sw=(w*factor+50)/100,sh=(h*factor+50)/100;
    const float *texels=gpu_prepare_frame(frame,scene,p,sw,sh);
    prepare_resolve(resolve,scene,p,w,h,sw,sh,frame->counts[3],options);
    frame->camera.padding=resolve->forward.padding;
    frame->forward.padding=resolve->right.padding;
    frame->counts[3]|=16; /* Write depth/object metadata into the second target. */
    return texels;
}

#ifdef __wasm__
const uint32_t *cpu_prepare_resolve(GpuResolve *resolve,const Scene *scene,const Player *p,
                                    int w,int h,const RenderOptions *options,float previous_ms,
                                    const uint16_t **depth){
    const int factor=adaptive_scale(&cpu_budget,options,previous_ms);
    const int sw=(w*factor+50)/100,sh=(h*factor+50)/100;
    const size_t count=(size_t)sw*sh;
    void *memory;
    *depth=NULL;
    if(!capacity(upscale.samples,&upscale.sample_capacity,count,sizeof(uint32_t),&memory))return NULL;
    upscale.samples=memory;
    upscale.mode=options->mode;
    upscale.valid=0;
    if(options->mode>=UPSCALE_TEMPORAL){
        if(!capacity(upscale.depth[0],&upscale.depth_capacity[0],count,sizeof(uint16_t),&memory))return NULL;
        upscale.depth[0]=memory;
        *depth=upscale.depth[0];
    }
    const int features=16|(!!p->third)|(!!p->gi<<1)|(!!p->mirror<<2)|(!!options->stream<<3);
    prepare_resolve(resolve,scene,p,w,h,sw,sh,features,options);
    texture_budget(p,options,previous_ms);
    render_samples(scene,p,upscale.samples,*depth?upscale.depth[0]:NULL,sw,sh,
                   resolve->forward.padding,resolve->right.padding,options->stream);
    return upscale.samples;
}
#endif
#endif


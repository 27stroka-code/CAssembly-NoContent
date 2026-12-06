#include "game.h"
#include <math.h>
#include <string.h>

Vec vec(float x, float y, float z) { return (Vec){x,y,z,0}; }
Vec add(Vec a, Vec b) { return vec(a.x+b.x,a.y+b.y,a.z+b.z); }
Vec sub(Vec a, Vec b) { return vec(a.x-b.x,a.y-b.y,a.z-b.z); }
Vec scale(Vec a, float k) { return vec(a.x*k,a.y*k,a.z*k); }
float dot(Vec a, Vec b) { return a.x*b.x+a.y*b.y+a.z*b.z; }
float clampf(float x, float lo, float hi) { return x<lo ? lo : x>hi ? hi : x; }

int width_for(unsigned q){
    static const int widths[]={320,480,640,1280,1920};
    return widths[q<QUALITY_COUNT?q:0];
}
int height_for(unsigned q){
    static const int heights[]={180,270,360,720,1080};
    return heights[q<QUALITY_COUNT?q:0];
}

void default_map(MapSetup *map) {
    *map=(MapSetup){.id="standard",.width=1600,.height=500,.depth=1600,.ceiling=1,.light=100};
}

Bounds room_bounds(const Scene *s) {
    const float x=s->map.width/200.f,z=s->map.depth/200.f;
    return (Bounds){vec(-x,0,-z),vec(x,s->map.height/100.f,z)};
}

int scene_original_room(const Scene *scene) {
    return !strcmp(scene->map.id,"standard");
}

void scene_refresh_room_lights(Scene *scene) {
    if(!scene_original_room(scene))return;
    const float h=scene->map.height/100.f-.19f;
    const float x=scene->map.width/200.f,z=scene->map.depth/200.f;
    const float range=fmaxf(20.f,sqrtf(h*h+x*x+z*z)*1.6f);
    const float reference_ratio=4.81f/20.f;
    const float ratio=h/range;
    const float attenuation=(1.f-reference_ratio*reference_ratio*reference_ratio*reference_ratio)/
                            (1.f-ratio*ratio*ratio*ratio);
    const float height=h/4.81f;
    /* Keep the two reserved light handles so old C mods retain their IDs. */
    scene->lights[0]=(Light){vec(0,h,0),vec(.80f,.88f,1),
        scene->map.ceiling?140.f*height*height*attenuation*scene->map.light/100.f:0};
    scene->lights[1]=(Light){0};
}

void scene_init_map(Scene *scene,const MapSetup *map) {
    MapSetup setup=*map;
    memset(scene,0,sizeof *scene);
    scene->map=setup;
    const float x=setup.width/1600.f,y=setup.height/500.f,z=setup.depth/1600.f;
    const float light=setup.light/100.f;
    scene->lights[0]=(Light){vec(-2.4f*x,4.65f*y,2.4f*z),vec(1,.78f,.54f),10*light};
    scene->lights[1]=(Light){vec(6.2f*x,2.5f*y,5.4f*z),vec(.65f,.81f,1),4.f*light};
    scene->light_count=2;
    scene_refresh_room_lights(scene);
}

void scene_add_room_cubes(Scene *scene) {
    if(!scene_original_room(scene) || scene->box_count)return;
    const Bounds room=room_bounds(scene);
    const Box cubes[]={
        {{-1.25f,.30f,-.5f,0},{.30f,.30f,.30f,0},{0},{.57f,.30f,.09f,0}},
        {{0,.55f,-1.7f,0},{.55f,.55f,.55f,0},{0},{.09f,.38f,.46f,0}},
        {{1.65f,.85f,-.3f,0},{.85f,.85f,.85f,0},{0},{.46f,.49f,.52f,0}}
    };
    const float narrow_x[]={-1.65f,-.65f,.85f};
    for(int i=0;i<3;i++){
        Box cube=cubes[i];
        if(room.hi.x<4.f)cube.at.x=narrow_x[i];
        cube.at.z*=fminf(1.f,room.hi.z/4.f);
        scene->boxes[scene->box_count++]=cube;
    }
}

void player_spawn(Player *player,const Scene *scene) {
    const float limit=scene->map.depth/200.f-.5f;
    if(scene_original_room(scene)){
        player->feet=vec(0,0,fminf(2.4f,limit));
        player->yaw=3.14159265f;
        player->pitch=0;
    }else{
        player->feet=vec(-1.4f,0,clampf(-4.25f,-limit,limit));
        player->yaw=.30f;
        player->pitch=-.06f;
    }
    follow_player_camera(scene,player);
}

void scene_init(Scene *scene) {
    MapSetup map;
    default_map(&map);
    scene_init_map(scene,&map);
}

float player_eye_height(const Player *p) {
    return 1.65f+p->crouch_offset;
}

void follow_player_camera(const Scene *s,Player *p) {
    p->camera=add(p->feet,vec(0,player_eye_height(p),0));
    if(!p->third)return;
    const float cp=cosf(p->pitch);
    Vec d=vec(-sinf(p->yaw)*cp,-sinf(p->pitch),-cosf(p->yaw)*cp);
    Vec inverse=vec(1.f/(d.x?d.x:1.e-7f),1.f/(d.y?d.y:1.e-7f),1.f/(d.z?d.z:1.e-7f));
    Bounds walls=room_bounds(s);
    walls.lo=add(walls.lo,vec(.15f,.15f,.15f));
    walls.hi=add(walls.hi,vec(-.15f,s->map.ceiling?-.14f:1000.f,-.15f));
    float entry,leave,distance=2.75f;
    if(fa_slab(&p->camera,&inverse,&walls,&entry,&leave))distance=clampf(leave-.03f,.04f,distance);
    for(int i=0;i<s->box_count;i++){
        const Box *b=&s->boxes[i];
        Bounds bounds={sub(b->at,b->half),add(b->at,b->half)};
        if(fa_slab(&p->camera,&inverse,&bounds,&entry,&leave) && entry>0 && entry<distance)
            distance=clampf(entry-.08f,.04f,distance);
    }
    p->camera=add(p->camera,scale(d,distance));
}

static int overlaps(Vec p, float height, Box b) {
    return fabsf(p.x-b.at.x)<b.half.x+.28f && fabsf(p.z-b.at.z)<b.half.z+.28f &&
           p.y<b.at.y+b.half.y-.01f && p.y+height>b.at.y-b.half.y;
}

static Vec move_axis(const Scene *scene, Vec p, float delta, int axis,float half,float height) {
    Vec next=p;
    if(axis==0) next.x=clampf(p.x+delta,-half+.28f,half-.28f);
    else next.z=clampf(p.z+delta,-half+.28f,half-.28f);
    for(int i=0;i<scene->box_count;i++) if(overlaps(next,height,scene->boxes[i])) return p;
    return next;
}

void simulation_step(Scene *scene, Player *p, float forward, float strafe, unsigned controls) {
    const float dt=1.f/120.f;
    const float sy=sinf(p->yaw), cy=cosf(p->yaw);
    const Bounds room=room_bounds(scene);
    if(controls&MOVE_CROUCH)p->crouched=1;
    else if(p->crouched){
        int clearance=!scene->map.ceiling || p->feet.y+1.90f<=room.hi.y+.005f;
        for(int i=0;clearance && i<scene->box_count;i++)
            clearance=!overlaps(p->feet,1.90f,scene->boxes[i]);
        if(clearance)p->crouched=0;
    }
    const float height=p->crouched?1.04f:1.90f;
    const float speed=p->crouched?.55f:controls&MOVE_SPRINT?1.7f:1.f;
    const float target=p->crouched?-.8f:0.f;
    p->crouch_velocity+=((target-p->crouch_offset)*49.f-10.92f*p->crouch_velocity)*dt;
    p->crouch_offset+=p->crouch_velocity*dt;
    const float lateral=scene_original_room(scene)?-strafe:strafe;
    Vec delta=vec(sy*forward+cy*lateral,0,cy*forward-sy*lateral);
    if(forward*forward+strafe*strafe>1.f)delta=scale(delta,.7071068f);
    delta=scale(delta,4.5f*speed*dt);
    Vec before=p->feet;
    p->feet=move_axis(scene,p->feet,delta.x,0,scene->map.width/200.f,height);
    p->feet=move_axis(scene,p->feet,delta.z,1,scene->map.depth/200.f,height);
    p->moving=dot(sub(p->feet,before),sub(p->feet,before))>1.e-7f;
    if(p->moving) p->gait+=dt*8*speed;
    float support=0;
    for(int i=0;i<scene->box_count;i++) {
        const Box *b=&scene->boxes[i];
        const float top=b->at.y+b->half.y;
        if(top>support && top<=p->feet.y+.035f && fabsf(b->at.x-p->feet.x)<b->half.x+.22f &&
           fabsf(b->at.z-p->feet.z)<b->half.z+.22f) support=top;
    }
    if((controls&MOVE_JUMP) && p->feet.y<=support+.015f && p->lift<=0) p->lift=4.3f;
    p->lift-=9.81f*dt;
    const float head=p->feet.y+height;
    p->feet.y+=p->lift*dt;
    if(p->lift>0)for(int i=0;i<scene->box_count;i++){
        const Box *b=&scene->boxes[i];
        const float underside=b->at.y-b->half.y;
        if(head<=underside+.005f && p->feet.y+height>underside &&
           fabsf(b->at.x-p->feet.x)<b->half.x+.28f && fabsf(b->at.z-p->feet.z)<b->half.z+.28f){
            p->feet.y=underside-height;
            p->lift=0;
        }
    }
    if(p->feet.y<support){p->feet.y=support;p->lift=0;}
    const float cap=room.hi.y-height;
    if(scene->map.ceiling && p->feet.y>cap){p->feet.y=cap;p->lift=0;}

    unsigned contacts[12]={0};
    for(int i=0;i<scene->box_count;i++){
        Box *b=&scene->boxes[i];
        b->velocity.y-=9.81f*dt;
        b->at=add(b->at,scale(b->velocity,dt));
        float x=clampf(b->at.x,room.lo.x+b->half.x,room.hi.x-b->half.x);
        float z=clampf(b->at.z,room.lo.z+b->half.z,room.hi.z-b->half.z);
        if(x!=b->at.x){if(fabsf(b->velocity.x)>.15f)contacts[i]|=4;b->velocity.x=0;}
        if(z!=b->at.z){if(fabsf(b->velocity.z)>.15f)contacts[i]|=4;b->velocity.z=0;}
        b->at.x=x; b->at.z=z;
        if(scene->map.ceiling && b->at.y>room.hi.y-b->half.y){
            if(b->velocity.y>.15f)contacts[i]|=2;
            b->at.y=room.hi.y-b->half.y;b->velocity.y=0;
        }
        if(b->at.y<b->half.y){
            if(b->velocity.y<-.15f)contacts[i]|=1;
            b->at.y=b->half.y; b->velocity.y=0;
            b->velocity.x*=.976f; b->velocity.z*=.976f;
        }
    }
    if(!scene->program.failed && (scene->program.tick || scene->program.contact))mod_step(scene,p,forward,strafe,controls,contacts);
}

int push_object(Scene *scene, const Player *p) {
    const Vec eye=add(p->feet,vec(0,player_eye_height(p),0));
    const Vec dir=vec(sinf(p->yaw)*cosf(p->pitch),sinf(p->pitch),cosf(p->yaw)*cosf(p->pitch));
    const Vec inv=vec(1.f/(dir.x==0?1.e-7f:dir.x),1.f/(dir.y==0?1.e-7f:dir.y),1.f/(dir.z==0?1.e-7f:dir.z));
    int selected=-1; float nearest=4.5f;
    for(int i=0;i<scene->box_count;i++){
        const Box *b=&scene->boxes[i];
        const Bounds bounds={sub(b->at,b->half),add(b->at,b->half)};
        float enter, leaveAt;
        if(fa_slab(&eye,&inv,&bounds,&enter,&leaveAt) && enter>0 && enter<nearest){selected=i;nearest=enter;}
    }
    if(selected<0) return 0;
    scene->boxes[selected].velocity=add(scale(dir,3.1f),vec(0,2.5f,0));
    return 1;
}

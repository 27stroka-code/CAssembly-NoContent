#include "game.h"
#include "launcher.h"
#include <math.h>
#include <stdio.h>
#include <string.h>

static int load(Scene *scene,const char *name) {
    ModError error;
    if (mod_load_file(scene,name,&error)) return 1;
    fprintf(stderr,"%s [%s]: %s\n",name,error.word,error.reason);
    return 0;
}

static int check(int result,const char *name) {
    printf("%s %s\n",result?"PASS":"FAIL",name);
    return result;
}

int main(void) {
    Scene scene;
    Player player={.fov=1.13f};
    ModError error;
    int passed=1;
    scene_init(&scene);
    passed&=check(load(&scene,"mods/first-room.wasm") && scene.box_count==3 && scene.light_count==3,"first room");
    passed&=check(!mod_load_file(&scene,"test-mods/setup-error.wasm",&error) && scene.box_count==3 &&
                  strstr(error.reason,"invalid box handle"),"setup rollback and diagnostic");

    scene_init(&scene);
    passed&=check(load(&scene,"test-mods/box-array.wasm") && scene.box_count==3,"C structs and arrays");
    float bounce[3]={0};
    for (int step=0;step<80;step++) {
        simulation_step(&scene,&player,0,0,0);
        for (int i=0;i<3;i++) if (scene.boxes[i].velocity.y>bounce[i]) bounce[i]=scene.boxes[i].velocity.y;
    }
    printf("bounce %.2f / %.2f / %.2f m/s\n",bounce[0],bounce[1],bounce[2]);
    passed&=check(!scene.program.failed && fabsf(bounce[0]-1.2f)<.01f &&
                  fabsf(bounce[1]-2.4f)<.01f && fabsf(bounce[2]-3.6f)<.01f,"contact-driven f32 bounce");

    const char *names[]={"out-of-bounds","loop","division"};
    const char *reasons[]={"out of bounds","instruction","divide"};
    for (int i=0;i<3;i++) {
        char path[80];
        snprintf(path,sizeof path,"test-mods/%s.wasm",names[i]);
        scene_init(&scene);
        int ready=load(&scene,path);
        if (ready) simulation_step(&scene,&player,0,0,0);
        printf("diagnostic: %s\n",mod_last_error());
        passed&=check(ready && scene.program.failed && strstr(mod_last_error(),reasons[i]) &&
                      scene.boxes[0].velocity.x==0 && scene.boxes[0].velocity.y<0,names[i]);
    }

    scene_init(&scene);
    int ok=load(&scene,"test-mods/state.wasm");
    for (int step=0;step<5;step++) simulation_step(&scene,&player,0,0,0);
    ok=ok && save_session(3,&scene,&player);
    scene_init(&scene);
    ok=ok && load_session(3,&scene,&player)==1;
    for (int step=0;step<5;step++) simulation_step(&scene,&player,0,0,0);
    passed&=check(ok && scene.box_count==1 && fabsf(scene.boxes[0].velocity.y-6)<.01f,"save restored C static state");

    Options options={0};
    char *args[]={"check","--map","crate_yard","--param","CRATES=9","--param","EXTRA_LIGHT=1"};
    ok=command_line(&options,7,args)!=FA_BAD && generate_scene(&options,&options.map,&scene,&error);
    passed&=check(ok && scene.box_count==9 && scene.light_count==3,"C map and custom settings");
    return !passed;
}


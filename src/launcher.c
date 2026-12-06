#include "launcher.h"
#include <errno.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <dirent.h>
#endif

FILE *fa_open(const char *path,const char *mode){
#ifdef _WIN32
    wchar_t wpath[1024], wmode[8];
    if(!MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,path,-1,wpath,1024) ||
       !MultiByteToWideChar(CP_UTF8,0,mode,-1,wmode,8)) return NULL;
    return _wfopen(wpath,wmode);
#else
    return fopen(path,mode);
#endif
}

static int line(char *text, int length){
    fflush(stdout);
    if(!fgets(text,length,stdin)) return 0;
    size_t n=strcspn(text,"\r\n");
    if(!text[n] && !feof(stdin)){
        int c;
        while((c=getchar())!='\n' && c!=EOF){}
        text[0]=0;
    }else text[n]=0;
    return 1;
}

static int integer(const char *text,int lo,int hi,int *result){
    char *end;
    errno=0;
    long n=strtol(text,&end,10);
    if(errno || end==text || *end || n<lo || n>hi) return 0;
    *result=(int)n;
    return 1;
}

static int real(const char *text,float lo,float hi,float *result){
    char *end;
    float n=strtof(text,&end);
    if(end==text || *end || !isfinite(n) || n<lo || n>hi) return 0;
    *result=n;
    return 1;
}


typedef struct { const char *name; int lo,hi; size_t offset; } RoomField;
static const RoomField room_fields[]={
    {"WIDTH",400,6400,offsetof(MapSetup,width)}, {"HEIGHT",300,2000,offsetof(MapSetup,height)},
    {"DEPTH",400,6400,offsetof(MapSetup,depth)}, {"CEILING",0,1,offsetof(MapSetup,ceiling)},
    {"LIGHT",0,200,offsetof(MapSetup,light)}
};

typedef struct {
    MapSetup settings;
    char title[80];
    int low[MAP_PARAMS],high[MAP_PARAMS];
} MapDefinition;

static int token_name(const char *s,int upper,size_t max){
    size_t n=strlen(s);
    const char a=upper?'A':'a',z=upper?'Z':'z';
    if(!n || n>max || *s<a || *s>z)return 0;
    for(;*s;s++)if(!(*s>=a && *s<=z) && !(*s>='0' && *s<='9') && *s!='_')return 0;
    return 1;
}

static int *field_at(MapSetup *map,size_t offset){return (int*)((char*)map+offset);}

static void map_path(char path[48],const char *id){snprintf(path,48,"maps/%s.map",id);}

static int read_definition(const char *id,MapDefinition *def,ModError *error){
    memset(def,0,sizeof *def);
    default_map(&def->settings);
    memset(error,0,sizeof *error);
    if(!token_name(id,0,31)){error->reason="invalid map ID (use lowercase ASCII, digits and underscores)";return 0;}
    strcpy(def->settings.id,id);
    if(!strcmp(id,"standard")){strcpy(def->title,"First Room");return 1;}
    char path[48],line[256];
    map_path(path,id);
    FILE *file=fa_open(path,"rb");
    if(!file){error->reason="map file could not be opened";return 0;}
    int has_map=0,has_room=0,ok=0;
    error->line=1;
    if(!fgets(line,sizeof line,file)){error->reason="missing map title";goto end;}
    const char *head=line;
    if(!strncmp(line,"\xef\xbb\xbf",3))head+=3;
    size_t n=strcspn(head,"\r\n");
    if(strncmp(head,"\\ CA-MOD 1 ",11) || n<=11 || n-11>=sizeof def->title){
        error->reason="expected \\ CA-MOD 1 Map title";goto end;
    }
    memcpy(def->title,head+11,n-11);
    for(size_t i=0;i<n-11;i++)if((unsigned char)def->title[i]<32){
        error->reason="control character in map title";goto end;
    }
    while(fgets(line,sizeof line,file)){
        error->line++;
        const char *start=line+strspn(line," \t\r\n");
        if(!*start)continue;
        if(*start!='\\')break;
        char *key=strtok((char*)start+1," \t\r\n");
        if(!key)continue;
        if(!strcmp(key,"CA-MAP")){
            const char *version=strtok(NULL," \t\r\n");
            if(has_map || !version || strcmp(version,"1") || strtok(NULL," \t\r\n")){
                error->reason="expected one \\ CA-MAP 1 marker";goto end;
            }
            has_map=1;
        }else if(!strcmp(key,"MAP-ROOM")){
            if(has_room){error->reason="duplicate MAP-ROOM";goto end;}
            for(size_t i=0;i<sizeof room_fields/sizeof *room_fields;i++){
                const RoomField *field=&room_fields[i];
                const char *value=strtok(NULL," \t\r\n");
                if(!value || !integer(value,field->lo,field->hi,field_at(&def->settings,field->offset))){
                    error->reason="MAP-ROOM requires WIDTH HEIGHT DEPTH CEILING LIGHT in range";goto end;
                }
            }
            if(strtok(NULL," \t\r\n")){error->reason="too many MAP-ROOM values";goto end;}
            has_room=1;
        }else if(!strcmp(key,"MAP-PARAM")){
            int i=def->settings.count,lo,hi,value;
            const char *name=strtok(NULL," \t\r\n"), *lower=strtok(NULL," \t\r\n"),
                       *upper=strtok(NULL," \t\r\n"), *initial=strtok(NULL," \t\r\n");
            if(i==MAP_PARAMS || !name || !token_name(name,1,23) || !lower || !upper || !initial ||
               !integer(lower,-1000000,1000000,&lo) || !integer(upper,lo,1000000,&hi) ||
               !integer(initial,lo,hi,&value) || strtok(NULL," \t\r\n")){
                error->reason="invalid MAP-PARAM (NAME MIN MAX DEFAULT; up to 8)";goto end;
            }
            for(int j=0;j<i;j++)if(!strcmp(name,def->settings.params[j].name)){
                error->reason="duplicate MAP-PARAM";goto end;
            }
            for(size_t j=0;j<sizeof room_fields/sizeof *room_fields;j++)if(!strcmp(name,room_fields[j].name)){
                error->reason="MAP-PARAM name is reserved";goto end;
            }
            strcpy(def->settings.params[i].name,name);
            def->settings.params[i].value=value;
            def->low[i]=lo;def->high[i]=hi;def->settings.count++;
        }
    }
    if(!has_map){error->reason="missing \\ CA-MAP 1 marker";goto end;}
    ok=1;
end:
    fclose(file);
    return ok;
}

static void map_diagnostic(const char *id,const ModError *error){
    fprintf(stderr,"Map %s:%u: %s%s%s\n",id,error->line,error->reason,
            error->word[0]?" at ":"",error->word);
}

int generate_scene(const Options *o,const MapSetup *map,Scene *scene,ModError *error){
    Scene next;
    scene_init_map(&next,map);
    memset(error,0,sizeof *error);
    if(strcmp(map->id,"standard")){
        char path[48];
        snprintf(path,sizeof path,"maps/%s.wasm",map->id);
        if(!mod_load_file(&next,path,error))return 0;
    }else if(o && o->mod[0]){
        if(!mod_load_file(&next,o->mod,error))return 0;
    }else scene_add_room_cubes(&next);
    *scene=next;
    return 1;
}

void describe_generation(FILE *out,const Scene *s,double ms){
    const MapSetup *m=&s->map;
    fprintf(out,"Map %s | %dx%dx%d cm | ceiling %d | light %d%% | %d boxes, %d lights | generation %.3f ms\n",
            m->id,m->width,m->height,m->depth,m->ceiling,m->light,s->box_count,s->light_count,ms);
}

static int preview_map(const MapSetup *map,Scene *test,ModError *error){
    char path[48];
    snprintf(path,sizeof path,"maps/%s.wasm",map->id);
    scene_init_map(test,map);
    return mod_probe_file(test,path,error);
}

static int add_map(MapDefinition maps[],int count,const char *name){
    const size_t n=strlen(name);
    if(count>=24 || n<=4 || n>=36 || strcmp(name+n-4,".map"))return count;
    char id[32];
    memcpy(id,name,n-4);id[n-4]=0;
    if(!strcmp(id,"standard"))return count;
    ModError error;
    Scene test;
    if(!read_definition(id,&maps[count],&error) ||
       !preview_map(&maps[count].settings,&test,&error)){
        map_diagnostic(name,&error);return count;
    }
    return count+1;
}

static void choose_map(Options *o){
    MapDefinition maps[24];
    ModError error;
    read_definition("standard",&maps[0],&error);
    int count=1;
#ifdef _WIN32
    WIN32_FIND_DATAA item;
    HANDLE scan=FindFirstFileA("maps/*.map",&item);
    if(scan!=INVALID_HANDLE_VALUE){
        do{if(!(item.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY))count=add_map(maps,count,item.cFileName);}
        while(FindNextFileA(scan,&item));
        FindClose(scan);
    }
#else
    DIR *scan=opendir("maps");
    if(scan){
        struct dirent *item;
        while((item=readdir(scan)))count=add_map(maps,count,item->d_name);
        closedir(scan);
    }
#endif
    printf("Map for a new session: %s\n",o->map.id);
    for(int i=0;i<count;i++)printf("%d %s [%s]\n",i+1,maps[i].title,maps[i].settings.id);
    printf("0 Back\n> ");
    char text[80];int index;
    if(!line(text,sizeof text) || !integer(text,1,count,&index))return;
    MapDefinition *def=&maps[index-1];
    if(!strcmp(o->map.id,def->settings.id)){
        def->settings.width=o->map.width;def->settings.height=o->map.height;def->settings.depth=o->map.depth;
        def->settings.ceiling=o->map.ceiling;def->settings.light=o->map.light;
    }
    puts("Dimensions in centimetres. Enter keeps the value.");
    for(size_t i=0;i<sizeof room_fields/sizeof *room_fields;i++){
        const RoomField *field=&room_fields[i];
        int *value=field_at(&def->settings,field->offset);
        do{
            printf("%s [%d] (%d..%d): ",field->name,*value,field->lo,field->hi);
            if(!line(text,sizeof text))return;
        }while(*text && !integer(text,field->lo,field->hi,value));
    }
    for(int i=0;i<def->settings.count;i++){
        MapValue *v=&def->settings.params[i];
        if(!strcmp(o->map.id,def->settings.id))for(int j=0;j<o->map.count;j++)
            if(!strcmp(v->name,o->map.params[j].name) && o->map.params[j].value>=def->low[i] && o->map.params[j].value<=def->high[i])
                v->value=o->map.params[j].value;
        int value=v->value;
        do{
            printf("%s [%d] (%d..%d): ",v->name,value,def->low[i],def->high[i]);
            if(!line(text,sizeof text))return;
        }while(*text && !integer(text,def->low[i],def->high[i],&value));
        v->value=value;
    }
    Scene validation;
    if(!generate_scene(o,&def->settings,&validation,&error)){map_diagnostic(def->settings.id,&error);return;}
    o->map=def->settings;
    printf("Selected %s for your next new session.\n",o->map.id);
}
static int publish(const char *from,const char *to,FILE *file,int ok){
    if(fclose(file)) ok=0;
    if(ok){
#ifdef _WIN32
        ok=MoveFileExA(from,to,MOVEFILE_REPLACE_EXISTING)!=0;
#else
        ok=!rename(from,to);
#endif
    }
    if(!ok) remove(from);
    return ok;
}

void load_options(Options *o){
    *o=(Options){.gi=1,.mirror=1,.hud=1,.slot=1,.sensitivity=.0024f,.fov=1.22173048f,
                 .keys={'W','S','A','D',32},.render={.scale=75,.fps=60}};
    default_map(&o->map);
    FILE *file=fopen("settings.ca","r");
    if(!file) return;
    int q,gi,mirror,third,hud,slot;
    float sensitivity,fov;
    unsigned keys[5];
    if(fscanf(file,"FA1 %d %d %d %d %d %d %f %f %u %u %u %u %u\n",
              &q,&gi,&mirror,&third,&hud,&slot,&sensitivity,&fov,
              &keys[0],&keys[1],&keys[2],&keys[3],&keys[4])==13 &&
       q>=0 && q<QUALITY_COUNT && slot>=1 && slot<=3 && sensitivity>=.001f && sensitivity<=.012f && fov>=.62f && fov<=1.65f){
        o->quality=(unsigned)q;o->gi=!!gi;o->mirror=!!mirror;o->third=!!third;o->hud=!!hud;
        o->slot=slot;o->fov=fov;o->sensitivity=sensitivity;
        for(int i=0;i<5;i++) if(keys[i]>=32 && keys[i]<=254) o->keys[i]=keys[i];
        char path[1024];
        if(fgets(path,sizeof path,file)){
            path[strcspn(path,"\r\n")]=0;
            if(path[0]=='P') strcpy(o->mod,path+1);
            if(fgets(path,sizeof path,file) && path[0]=='G'){
                int renderer;
                if(sscanf(path+1,"%d",&renderer)==1 && renderer>=-1 && renderer<=2)
                    o->gpu_mod=renderer;
            }
            RenderOptions r;
            if(fgets(path,sizeof path,file) &&
               sscanf(path,"U%d %d %d %d %d",&r.mode,&r.scale,&r.sharpen,&r.stream,&r.fps)==5 &&
               r.mode>=UPSCALE_OFF && r.mode<=UPSCALE_AUTO && r.scale>=50 && r.scale<=100 &&
               r.sharpen>=0 && r.sharpen<=100 && (r.stream==0 || r.stream==1) &&
               r.fps>=30 && r.fps<=120 && r.fps%30==0)o->render=r;
        }
    }
    fclose(file);
}

int save_options(const Options *o){
    FILE *file=fopen("settings.ca.tmp","w");
    if(!file) return 0;
    int ok=fprintf(file,"FA1 %u %d %d %d %d %d %.8g %.8g %u %u %u %u %u\nP%s\nG%d\nU%d %d %d %d %d\n",
                   o->quality,o->gi,o->mirror,o->third,o->hud,o->slot,o->sensitivity,o->fov,
                   o->keys[0],o->keys[1],o->keys[2],o->keys[3],o->keys[4],o->mod,o->gpu_mod,
                   o->render.mode,o->render.scale,o->render.sharpen,o->render.stream,o->render.fps)>0;
    return publish("settings.ca.tmp","settings.ca",file,ok);
}

static void store_options(const Options *o){
    if(!save_options(o)) fputs("Could not save settings. Check write access.\n",stderr);
}

static int copy_mod(Options *o,const char *path){
    if(strlen(path)>=sizeof o->mod || strpbrk(path,"\r\n")) return 0;
    strcpy(o->mod,path);
    return 1;
}

static const char *const upscale_names[]={"off","spatial","temporal","auto"};
static int set_upscale(const char *name,RenderOptions *options){
    for(int i=0;i<=UPSCALE_AUTO;i++)if(!strcmp(name,upscale_names[i])){
        options->mode=i;
        return 1;
    }
    return 0;
}
static int set_target(const char *text,RenderOptions *options){
    int value;
    if(!integer(text,30,120,&value) || value%30)return 0;
    options->fps=value;
    return 1;
}

int command_line(Options *o,int argc,char **argv){
    int action=FA_PLAY;
    MapDefinition definition;
    ModError error;
    if(!read_definition("standard",&definition,&error)) return FA_BAD;
    for(int i=1;i<argc;i++){
        const char *a=argv[i];
        if(!strcmp(a,"--play")) action=FA_PLAY;
        else if(!strcmp(a,"--bench")) action=FA_BENCH;
        else if(!strcmp(a,"--self-test")) action=FA_TEST;
        else if(!strcmp(a,"--window-test")) action=FA_WINDOW_TEST;
        else if(!strcmp(a,"--gpu") || !strcmp(a,"--gl2"))o->gpu_mod=1;
        else if(!strcmp(a,"--gl3"))o->gpu_mod=2;
        else if(!strcmp(a,"--cpu"))o->gpu_mod=-1;
        else if(!strcmp(a,"--texture-streaming"))o->render.stream=1;
        else if(!strcmp(a,"--no-texture-streaming"))o->render.stream=0;
        else if(!strcmp(a,"--upscale")){
            if(++i==argc || !set_upscale(argv[i],&o->render))goto bad;
        }else if(!strcmp(a,"--render-scale")){
            if(++i==argc || !integer(argv[i],50,100,&o->render.scale))goto bad;
        }else if(!strcmp(a,"--sharpen")){
            if(++i==argc || !integer(argv[i],0,100,&o->render.sharpen))goto bad;
        }else if(!strcmp(a,"--target-fps")){
            if(++i==argc || !set_target(argv[i],&o->render))goto bad;
        }else if(!strcmp(a,"--help")) {action=FA_EXIT;goto help;}
        else if(!strcmp(a,"--map")){
            if(++i==argc) goto bad;
            if(!read_definition(argv[i],&definition,&error)){map_diagnostic(argv[i],&error);return FA_BAD;}
        }else if(!strcmp(a,"--param")){
            if(++i==argc) goto bad;
            const char *equals=strchr(argv[i],'=');
            if(!equals || equals==argv[i] || equals-argv[i]>=24)goto bad;
            char name[24]={0};
            memcpy(name,argv[i],(size_t)(equals-argv[i]));
            int found=0;
            for(size_t j=0;j<sizeof room_fields/sizeof *room_fields;j++){
                const RoomField *field=&room_fields[j];
                if(!strcmp(name,field->name)){
                    if(!integer(equals+1,field->lo,field->hi,field_at(&definition.settings,field->offset)))goto bad;
                    found=1;
                }
            }
            for(int j=0;j<definition.settings.count;j++)
                if(!strcmp(name,definition.settings.params[j].name)){
                    int value;
                    if(!integer(equals+1,definition.low[j],definition.high[j],&value))goto bad;
                    definition.settings.params[j].value=value;
                    found=1;
                }
            if(!found)goto bad;
        }else if(!strcmp(a,"--session")){
            if(++i==argc || !integer(argv[i],1,3,&o->slot)) goto bad;
        }else if(!strcmp(a,"--quality")){
            int q;
            if(++i==argc || !integer(argv[i],1,QUALITY_COUNT,&q)) goto bad;
            o->quality=(unsigned)(q-1);
        }else if(!strcmp(a,"--no-mod")) o->mod[0]=0;
        else if(!strcmp(a,"--mod")){
            if(++i==argc || !copy_mod(o,argv[i]) || !o->mod[0]) goto bad;
        }else goto bad;
    }
    o->map=definition.settings;
    return action;
bad:
    action=FA_BAD;
help:
    puts("CAssembly [--play | --bench | --self-test | --window-test]");
    puts("  [--session 1..3] [--quality 1..5] [--mod PATH | --no-mod]");
    puts("  [--gpu | --gl2 | --gl3 | --cpu] (OpenGL on Windows)");
    puts("  [--upscale off|spatial|temporal|auto] [--render-scale 50..100] [--sharpen 0..100]");
    puts("  [--target-fps 30|60|90|120] [--texture-streaming | --no-texture-streaming] (texture streaming uses CPU)");
    puts("  [--map ID] [--param NAME=VALUE] (select map before parameters)");
    return action;
}

static void settings(Options *o,int windows){
    char text[64];
    for(;;){
        printf("1 Resolution: %dx%d\n2 GI: %s\n3 Mirror: %s\n4 Camera: %s\n5 FOV: %.1f degrees\n",
               width_for(o->quality),height_for(o->quality),o->gi?"on":"off",o->mirror?"on":"off",
               o->third?"third person":"first person",o->fov*57.29578f);
        if(windows) printf("6 Mouse sensitivity: %.4f\n7 HUD: %s\n",o->sensitivity,o->hud?"on":"off");
        printf("8 Upscaling: %s, scale %d%%, sharpness %d, target %d FPS\n9 CPU texture streaming: %s\n",
               upscale_names[o->render.mode],o->render.scale,o->render.sharpen,o->render.fps,o->render.stream?"on":"off");
        if(windows)printf("10 Renderer: %s\n",o->gpu_mod==2?"GPU (OpenGL 3.3)":o->gpu_mod==1?"GPU (OpenGL 2.1)":o->gpu_mod<0?"CPU":"Auto");
        printf("0 Back\n> ");
        if(!line(text,sizeof text) || !strcmp(text,"0")) return;
        if(!strcmp(text,"1")){
            int q;
            for(unsigned i=0;i<QUALITY_COUNT;i++)printf("%u %dx%d\n",i+1,width_for(i),height_for(i));
            printf("> ");
            if(!line(text,sizeof text))return;
            if(!integer(text,1,QUALITY_COUNT,&q)) continue;
            o->quality=(unsigned)(q-1);
        }else if(!strcmp(text,"2")) o->gi=!o->gi;
        else if(!strcmp(text,"3")) o->mirror=!o->mirror;
        else if(!strcmp(text,"4")) o->third=!o->third;
        else if(!strcmp(text,"5")){
            float deg;
            printf("FOV in degrees (36-94): ");
            if(!line(text,sizeof text)) return;
            if(!real(text,36,94,&deg)) continue;
            o->fov=deg*.0174532925f;
        }else if(windows && !strcmp(text,"6")){
            printf("Sensitivity (.001-.012): ");
            if(!line(text,sizeof text))return;
            if(!real(text,.001f,.012f,&o->sensitivity)) continue;
        }else if(windows && !strcmp(text,"7")) o->hud=!o->hud;
        else if(!strcmp(text,"8")){
            char mode[16],fps[8]; RenderOptions r=o->render;
            printf("Mode (off/spatial/temporal/auto), scale (50-100), sharpness (0-100), target FPS (30/60/90/120)\n> ");
            if(!line(text,sizeof text))return;
            if(sscanf(text,"%15s %d %d %7s",mode,&r.scale,&r.sharpen,fps)!=4 ||
               !set_upscale(mode,&r) || !set_target(fps,&r) || r.scale<50 || r.scale>100 ||
               r.sharpen<0 || r.sharpen>100)continue;
            o->render=r;
        }else if(!strcmp(text,"9"))o->render.stream=!o->render.stream;
        else if(windows && !strcmp(text,"10")){
            printf("1 Auto\n2 CPU\n3 GPU (OpenGL 2.1)\n4 GPU (OpenGL 3.3)\n0 Back\n> ");
            if(!line(text,sizeof text))return;
            if(!strcmp(text,"1"))o->gpu_mod=0;
            else if(!strcmp(text,"2"))o->gpu_mod=-1;
            else if(!strcmp(text,"3"))o->gpu_mod=1;
            else if(!strcmp(text,"4"))o->gpu_mod=2;
            else continue;
        }else continue;
        store_options(o);
    }
}

static void mods(Options *o){
    char text[1024];
    printf("Mod: %s\n1 Demo crates\n2 Select .wasm by path\n3 No world mod\n",
           o->mod[0]?o->mod:"none");
    printf("0 Back\n> ");
    if(!line(text,sizeof text)) return;
    if(!strcmp(text,"1")) copy_mod(o,"mods/first-room.wasm");
    else if(!strcmp(text,"3")) o->mod[0]=0;
    else if(!strcmp(text,"2")){
        printf("Path (relative to the game or absolute): ");
        if(!line(text,sizeof text) || !text[0])return;
        FILE *file=fa_open(text,"rb");
        if(!file){puts("File could not be opened.");return;}
        fclose(file);
        copy_mod(o,text);
    }else return;
    store_options(o);
}

static void session_name(char path[32],int slot){
    snprintf(path,32,"session-%d.ca",slot);
}

int menu(Options *o,int windows){
    char text[64];
    for(;;){
        printf("1 Play\n2 Sessions\n3 Mods\n4 Settings\n5 Benchmark\n6 Exit\n7 Maps\n> ");
        if(!line(text,sizeof text) || !strcmp(text,"6"))return FA_EXIT;
        if(!strcmp(text,"1"))return FA_PLAY;
        if(!strcmp(text,"2")){
            for(int i=1;i<=3;i++){
                char path[32];
                session_name(path,i);
                FILE *file=fopen(path,"rb");
                printf("%d %s\n",i,file?"Resume":"New session");
                if(file) fclose(file);
            }
            printf("0 Back\n> ");
            int slot;
            if(!line(text,sizeof text))return FA_EXIT;
            if(integer(text,1,3,&slot)){
                o->slot=slot;
                store_options(o);
                return FA_PLAY;
            }
        }else if(!strcmp(text,"3"))mods(o);
        else if(!strcmp(text,"4"))settings(o,windows);
        else if(!strcmp(text,"5"))return FA_BENCH;
        else if(!strcmp(text,"7"))choose_map(o);
    }
}

/* Snapshots of the room and player, versioned independently of settings. */
typedef struct { Scene scene; Player player; } Snapshot;

static int valid_vec(Vec v,float limit){
    return fabsf(v.x)<=limit && fabsf(v.y)<=limit && fabsf(v.z)<=limit;
}

static int valid_setup(const MapSetup *m){
    if(!memchr(m->id,0,sizeof m->id) || !token_name(m->id,0,31) || m->count<0 || m->count>MAP_PARAMS)return 0;
    for(size_t i=0;i<sizeof room_fields/sizeof *room_fields;i++){
        const RoomField *f=&room_fields[i];
        const int v=*(const int*)((const char*)m+f->offset);
        if(v<f->lo || v>f->hi)return 0;
    }
    for(int i=0;i<m->count;i++){
        const MapValue *v=&m->params[i];
        if(!memchr(v->name,0,sizeof v->name) || !token_name(v->name,1,23) ||
           v->value<-1000000 || v->value>1000000)return 0;
    }
    return 1;
}

static int valid_snapshot(const Snapshot *snapshot){
    const Scene *s=&snapshot->scene;
    const Player *p=&snapshot->player;
    if(!valid_setup(&s->map) || s->box_count<0 || s->box_count>12 || s->light_count<2 || s->light_count>4 ||
       !valid_vec(p->feet,64) || !isfinite(p->yaw) || fabsf(p->pitch)>1.5f ||
       !isfinite(p->pitch) || !isfinite(p->gait) || !isfinite(p->lift) ||
       p->crouched<0 || p->crouched>1 || !(fabsf(p->crouch_offset)<=1) ||
       !(fabsf(p->crouch_velocity)<=16) || s->gpu_render<0 || s->gpu_render>1) return 0;
    for(int i=0;i<s->box_count;i++){
        const Box *b=&s->boxes[i];
        if(!valid_vec(b->at,64) || !valid_vec(b->half,4) ||
           b->half.x<=0 || b->half.y<=0 || b->half.z<=0 ||
           !valid_vec(b->color,1) || !valid_vec(b->velocity,1000))return 0;
    }
    for(int i=0;i<s->light_count;i++){
        const Light *l=&s->lights[i];
        if(!valid_vec(l->at,64) || !valid_vec(l->color,1) || !(l->power>=0 && (i==0 && scene_original_room(s) ? isfinite(l->power) : l->power<=100)))return 0;
    }
    return mod_valid_program(&s->program);
}

int load_session(int slot,Scene *s,Player *p){
    char path[32],magic[4];
    session_name(path,slot);
    FILE *file=fopen(path,"rb");
    if(!file)return 0;
    Snapshot snapshot={0};
    int ok=fread(magic,4,1,file)==1 && !memcmp(magic,"CAS1",4) &&
           fread(&snapshot,sizeof snapshot,1,file)==1;
    snapshot.scene.program.serial=0;
    ok=ok && valid_snapshot(&snapshot);
    fclose(file);
    if(!ok){fprintf(stderr,"Invalid snapshot: %s\n",path);return -1;}
    *s=snapshot.scene;
    scene_refresh_room_lights(s);
    p->feet=snapshot.player.feet;
    p->yaw=snapshot.player.yaw;p->pitch=snapshot.player.pitch;
    p->lift=snapshot.player.lift;p->gait=snapshot.player.gait;
    p->crouched=snapshot.player.crouched;
    p->crouch_offset=snapshot.player.crouch_offset;
    p->crouch_velocity=snapshot.player.crouch_velocity;
    return 1;
}

int save_session(int slot,const Scene *s,const Player *p){
    char path[32],temp[32];
    session_name(path,slot);
    snprintf(temp,sizeof temp,"session-%d.ca.tmp",slot);
    FILE *file=fopen(temp,"wb");
    if(!file)return 0;
    Snapshot snapshot={*s,*p};
    mod_checkpoint(&snapshot.scene.program);
    int ok=fwrite("CAS1",4,1,file)==1 && fwrite(&snapshot,sizeof snapshot,1,file)==1;
    return publish(temp,path,file,ok);
}


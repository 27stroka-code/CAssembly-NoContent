#include "game.h"
#define CA_HOST_BUILD
#include "../sdk/ca_mod.h"
#include "wasm_export.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

typedef struct {
    uint8_t binary[MOD_BINARY_LIMIT];
    wasm_module_t module;
    wasm_module_inst_t instance;
    wasm_exec_env_t exec;
    wasm_function_inst_t setup, tick, contact;
    uint32_t serial;
} Instance;

static Instance instances[2];
static Instance *active;
static uint32_t serial;
static union { uint64_t align; uint8_t data[512 * 1024]; } pool;
static int initialized;
static char diagnostic[192];
static struct {
    Scene *scene;
    const Player *player;
    float forward, strafe;
    unsigned controls;
    int box, surfaces, setup;
} context;

static int reject(ModError *error, const char *hook, const char *reason) {
    snprintf(diagnostic, sizeof diagnostic, "%s", reason);
    if (error) {
        memset(error, 0, sizeof *error);
        error->reason = diagnostic;
        snprintf(error->word, sizeof error->word, "%s", hook);
    }
    return 0;
}

const char *mod_last_error(void) { return diagnostic; }

static int trap(wasm_exec_env_t exec, const char *reason) {
    wasm_runtime_set_exception(wasm_runtime_get_module_inst(exec), reason);
    return 0;
}

static int range3(int a, int b, int c, int lo, int hi) {
    return a >= lo && a <= hi && b >= lo && b <= hi && c >= lo && c <= hi;
}

static int dispatch(wasm_exec_env_t exec, int op, int a, int b, int c, int d, int e, int f) {
    Scene *s = context.scene;
    if (!s) return trap(exec, "host operation outside callback");
    switch (op) {
    case CA_OP_BOX:
    case CA_OP_LIGHT: {
        if (!context.setup) return trap(exec, "object creation requires ca_setup");
        if (!range3(a,b,c,-3200,3200) || b<0 || b>2000) return trap(exec,"position outside supported room range");
        Vec at=scale(vec((float)a,(float)b,(float)c),.01f);
        const Bounds room=room_bounds(s);
        if (op==CA_OP_BOX) {
            if (s->box_count==12) return trap(exec,"box limit reached");
            if (!range3(d,e,f,12,240)) return trap(exec,"box dimensions must be 12..240 cm");
            const Vec half=scale(vec((float)d,(float)e,(float)f),.005f);
            at=vec(clampf(at.x,room.lo.x+half.x,room.hi.x-half.x),
                   clampf(at.y,half.y,room.hi.y-half.y),
                   clampf(at.z,room.lo.z+half.z,room.hi.z-half.z));
            s->boxes[s->box_count++]=(Box){at,half,vec(0,0,0),vec(.43f,.31f,.17f)};
            return s->box_count;
        }
        if (s->light_count==4) return trap(exec,"light limit reached");
        if (!range3(d,e,f,0,255)) return trap(exec,"RGB must be 0..255");
        at=vec(clampf(at.x,room.lo.x+.05f,room.hi.x-.05f),clampf(at.y,.05f,room.hi.y-.05f),
               clampf(at.z,room.lo.z+.05f,room.hi.z-.05f));
        s->lights[s->light_count++]=(Light){at,scale(vec((float)d,(float)e,(float)f),1.f/255.f),2.2f};
        return s->light_count;
    }
    case CA_OP_COLOR:
    case CA_OP_IMPULSE:
    case CA_OP_SET_VELOCITY:
    case CA_OP_VELOCITY: {
        if (a<1 || a>s->box_count) return trap(exec,"invalid box handle");
        Box *box=&s->boxes[a-1];
        if (op==CA_OP_VELOCITY) {
            if (b<0 || b>2) return trap(exec,"invalid velocity axis");
            const float value=b==0?box->velocity.x:b==1?box->velocity.y:box->velocity.z;
            return (int32_t)roundf(clampf(value,-1000,1000)*100);
        }
        if (op==CA_OP_COLOR) {
            if (!range3(b,c,d,0,255)) return trap(exec,"RGB must be 0..255");
            box->color=scale(vec((float)b,(float)c,(float)d),1.f/255.f);
        } else {
            const int limit=op==CA_OP_IMPULSE?1000:5000;
            if (!range3(b,c,d,-limit,limit)) return trap(exec,"velocity argument exceeds limit");
            const Vec value=scale(vec((float)b,(float)c,(float)d),.01f);
            Vec speed=op==CA_OP_IMPULSE?add(box->velocity,value):value;
            box->velocity=vec(clampf(speed.x,-50,50),clampf(speed.y,-50,50),clampf(speed.z,-50,50));
        }
        return 0;
    }
    case CA_OP_MAP: {
        const int props[]={s->map.width,s->map.height,s->map.depth,s->map.ceiling,s->map.light};
        if (a<0 || a>=5) return trap(exec,"invalid map property");
        return props[a];
    }
    case CA_OP_GPU:
        if (!context.setup) return trap(exec,"GPU request requires ca_setup");
        s->gpu_render=1;
        return 0;
    case CA_OP_CONTACT:
        if (!context.box || (a!=0 && a!=1)) return trap(exec,"contact data requires ca_contact");
        return a==0?context.box:context.surfaces;
    case CA_OP_INPUT:
        if (!context.player || a<0 || a>2) return trap(exec,"input requires a simulation callback");
        return a==0?(int)context.controls:(int)roundf(1000*clampf(a==1?context.forward:context.strafe,-1,1));
    case CA_OP_PLAYER: {
        if (!context.player || a<0 || a>2) return trap(exec,"player position requires a simulation callback");
        const Vec feet=context.player->feet;
        return (int)roundf(100*(a==0?feet.x:a==1?feet.y:feet.z));
    }
    default:
        return trap(exec,"unknown SDK operation");
    }
}

static void host_api(wasm_exec_env_t exec, uint64_t *args) {
    int a[7];
    for (unsigned i=0;i<7;i++) a[i]=(int32_t)args[i];
    args[0]=(uint32_t)dispatch(exec,a[0],a[1],a[2],a[3],a[4],a[5],a[6]);
}

static void host_map_param(wasm_exec_env_t exec, uint64_t *args) {
    const wasm_module_inst_t inst=wasm_runtime_get_module_inst(exec);
    const uint32_t address=(uint32_t)args[0];
    const char *name=wasm_runtime_addr_app_to_native(inst,address);
    if (!context.scene || !name || address>=MOD_MEMORY_SIZE ||
        !memchr(name,0,MOD_MEMORY_SIZE-address<24?MOD_MEMORY_SIZE-address:24)) {
        args[0]=trap(exec,"invalid map parameter name");
        return;
    }
    const MapSetup *map=&context.scene->map;
    for (int i=0;i<map->count;i++) if (!strcmp(name,map->params[i].name)) {
        args[0]=(uint32_t)map->params[i].value;
        return;
    }
    args[0]=trap(exec,"unknown map parameter");
}

static int init_runtime(void) {
    static NativeSymbol imports[]={
        {"ca_host",(void *)host_api,"(iiiiiii)i",NULL},
        {"ca_map_param",(void *)host_map_param,"(i)i",NULL},
    };
    if (initialized) return initialized>0;
    RuntimeInitArgs options={0};
    options.mem_alloc_type=Alloc_With_Pool;
    options.mem_alloc_option.pool.heap_buf=pool.data;
    options.mem_alloc_option.pool.heap_size=sizeof pool.data;
    if (!wasm_runtime_full_init(&options)) {
        initialized=-1;
        return 0;
    }
    initialized=wasm_runtime_register_natives_raw("env",imports,2)?1:-1;
    return initialized>0;
}

static void destroy(Instance *i) {
    if (i->exec) wasm_runtime_destroy_exec_env(i->exec);
    if (i->instance) wasm_runtime_deinstantiate(i->instance);
    if (i->module) wasm_runtime_unload(i->module);
    i->exec=NULL;
    i->instance=NULL;
    i->module=NULL;
}

static int read_leb(const uint8_t **at, const uint8_t *end, uint32_t *value) {
    *value=0;
    for (unsigned shift=0;shift<=28 && *at<end;shift+=7) {
        const unsigned byte=*(*at)++;
        if (shift==28 && byte>15) return 0;
        *value|=(uint32_t)(byte&127)<<shift;
        if (!(byte&128)) return 1;
    }
    return 0;
}

static int valid_binary(const uint8_t *bytes, size_t size) {
    static const char header[]={0,'a','s','m',1,0,0,0};
    if (size<8 || size>MOD_BINARY_LIMIT || memcmp(bytes,header,sizeof header)) return 0;
    const uint8_t *at=bytes+8,*end=bytes+size;
    int memory=0;
    while (at<end) {
        unsigned id=*at++;
        uint32_t length;
        if (id==8 || !read_leb(&at,end,&length) || length>(size_t)(end-at)) return 0;
        if (id==5) {
            uint32_t count,flags,initial,maximum;
            const uint8_t *section=at+length;
            if (memory++ || !read_leb(&at,section,&count) || count!=1 ||
                !read_leb(&at,section,&flags) || flags!=1 ||
                !read_leb(&at,section,&initial) || initial!=1 ||
                !read_leb(&at,section,&maximum) || maximum!=1 || at!=section) return 0;
            at=section;
        } else at+=length;
    }
    return memory==1;
}

static wasm_function_inst_t callback(Instance *i, const char *name, int returns_abi) {
    wasm_function_inst_t fn=wasm_runtime_lookup_function(i->instance,name);
    if (!fn || wasm_func_get_param_count(fn,i->instance)!=0 ||
        wasm_func_get_result_count(fn,i->instance)!=(unsigned)returns_abi) return NULL;
    if (returns_abi) {
        wasm_valkind_t type;
        wasm_func_get_result_types(fn,i->instance,&type);
        if (type!=WASM_I32) return NULL;
    }
    return fn;
}

static int call(Instance *i, wasm_function_inst_t fn, unsigned fuel, const char *hook, ModError *error) {
    uint32_t argv[1]={0};
    wasm_runtime_set_instruction_count_limit(i->exec,fuel);
    if (!wasm_runtime_call_wasm(i->exec,fn,0,argv)) {
        const char *exception=wasm_runtime_get_exception(i->instance);
        return reject(error,hook,exception?exception:"module trapped");
    }
    if (!strcmp(hook,"ca_abi") && argv[0]!=1) return reject(error,hook,"unsupported C mod ABI");
    return 1;
}

static int create(Instance *i, const uint8_t *bytes, size_t size, ModError *error) {
    char message[192];
    if (!valid_binary(bytes,size))
        return reject(error,"load","expected a Wasm mod up to 32 KiB with one fixed 64 KiB memory and no start section");
    if (!init_runtime()) return reject(error,"load","could not initialize the C mod interpreter");
    destroy(i);
    memcpy(i->binary,bytes,size);
    const LoadArgs load_options={0};
    i->module=wasm_runtime_load_ex(i->binary,(uint32_t)size,&load_options,message,sizeof message);
    if (!i->module) return reject(error,"validation",message);
    const char *failure=NULL;
    for (int32_t n=0;n<wasm_runtime_get_import_count(i->module);n++) {
        wasm_import_t entry={0};
        wasm_runtime_get_import_type(i->module,n,&entry);
        if (entry.kind!=WASM_IMPORT_EXPORT_KIND_FUNC || !entry.linked || strcmp(entry.module_name,"env") ||
            (strcmp(entry.name,"ca_host") && strcmp(entry.name,"ca_map_param"))) {
            snprintf(message,sizeof message,"unsupported import %.60s.%.60s",entry.module_name,entry.name);
            failure=message;
            goto bad;
        }
    }
    int tick=0,contact=0;
    for (int32_t n=0;n<wasm_runtime_get_export_count(i->module);n++) {
        wasm_export_t entry={0};
        wasm_runtime_get_export_type(i->module,n,&entry);
        if (entry.kind==WASM_IMPORT_EXPORT_KIND_MEMORY && !strcmp(entry.name,"memory")) continue;
        if (entry.kind!=WASM_IMPORT_EXPORT_KIND_FUNC ||
            (strcmp(entry.name,"ca_abi") && strcmp(entry.name,"ca_setup") &&
             strcmp(entry.name,"ca_tick") && strcmp(entry.name,"ca_contact"))) {
            snprintf(message,sizeof message,"unsupported export %.80s",entry.name);
            failure=message;
            goto bad;
        }
        tick|=!strcmp(entry.name,"ca_tick");
        contact|=!strcmp(entry.name,"ca_contact");
    }
    InstantiationArgs options={16384,0,1};
    i->instance=wasm_runtime_instantiate_ex(i->module,&options,message,sizeof message);
    if (!i->instance) { failure=message; goto bad; }
    i->exec=wasm_runtime_create_exec_env(i->instance,16384);
    if (!i->exec) { failure="interpreter stack allocation failed"; goto bad; }
    wasm_function_inst_t abi=callback(i,"ca_abi",1);
    i->setup=callback(i,"ca_setup",0);
    i->tick=callback(i,"ca_tick",0);
    i->contact=callback(i,"ca_contact",0);
    if (!abi || !i->setup || tick!=!!i->tick || contact!=!!i->contact) {
        failure="C mod has missing or incompatible SDK entry points";
        goto bad;
    }
    if (!call(i,abi,256,"ca_abi",error)) { destroy(i); return 0; }
    return 1;
bad:
    destroy(i);
    return reject(error,"load",failure);
}

static Instance *spare(void) {
    return active==&instances[0]?&instances[1]:&instances[0];
}

static void promote(Instance *i, ModProgram *program) {
    if (active) destroy(active);
    active=i;
    if (++serial==0) serial++;
    i->serial=serial;
    program->serial=serial;
}

static void *memory(Instance *i) {
    return wasm_memory_get_base_address(wasm_runtime_get_default_memory(i->instance));
}

static int load_binary(Scene *scene, const uint8_t *bytes, size_t size, const char *name, ModError *error, int retain) {
    Instance *i=spare();
    if (!create(i,bytes,size,error)) return 0;
    Scene next=*scene;
    memset(&next.program,0,sizeof next.program);
    context.scene=&next;
    context.setup=1;
    const int ok=call(i,i->setup,32000,"ca_setup",error);
    context.scene=NULL;
    context.setup=0;
    if (!ok) { destroy(i); return 0; }
    if (retain && (i->tick || i->contact)) {
        ModProgram *p=&next.program;
        p->size=(uint32_t)size;
        p->tick=!!i->tick;
        p->contact=!!i->contact;
        snprintf(p->name,sizeof p->name,"%s",name);
        memcpy(p->binary,bytes,size);
        memcpy(p->memory,memory(i),MOD_MEMORY_SIZE);
        promote(i,p);
    } else destroy(i);
    *scene=next;
    return 1;
}

int mod_load_binary(Scene *scene, const uint8_t *bytes, size_t size, const char *name, ModError *error) {
    return load_binary(scene,bytes,size,name,error,1);
}

int mod_valid_program(const ModProgram *p) {
    if (!p->size) return !p->tick && !p->contact && !p->failed;
    if (p->tick>1 || p->contact>1 || p->failed>1 || (!p->tick && !p->contact) ||
        !memchr(p->name,0,sizeof p->name)) return 0;
    Instance *i=spare();
    if (!create(i,p->binary,p->size,NULL)) return 0;
    const int ok=p->tick==!!i->tick && p->contact==!!i->contact;
    destroy(i);
    return ok;
}

void mod_checkpoint(ModProgram *p) {
    if (active && p->size && p->serial==active->serial && !p->failed)
        memcpy(p->memory,memory(active),MOD_MEMORY_SIZE);
    p->serial=0;
}

void mod_step(Scene *scene, const Player *player, float forward, float strafe,
              unsigned controls, const unsigned contacts[12]) {
    ModProgram *p=&scene->program;
    ModError error={0};
    if (!active || active->serial!=p->serial) {
        Instance *i=spare();
        if (!create(i,p->binary,p->size,&error)) goto failed;
        memcpy(memory(i),p->memory,MOD_MEMORY_SIZE);
        promote(i,p);
    }
    Box before[12];
    memcpy(before,scene->boxes,(size_t)scene->box_count*sizeof *before);
    context.scene=scene;
    context.player=player;
    context.forward=forward;
    context.strafe=strafe;
    context.controls=controls;
    int ok=!active->tick || call(active,active->tick,4096,"ca_tick",&error);
    for (int j=0;ok && active->contact && j<scene->box_count;j++) if (contacts[j]) {
        context.box=j+1;
        context.surfaces=(int)contacts[j];
        ok=call(active,active->contact,2048,"ca_contact",&error);
    }
    context.scene=NULL;
    context.player=NULL;
    context.box=0;
    if (ok) return;
    memcpy(scene->boxes,before,(size_t)scene->box_count*sizeof *before);
failed:
    p->failed=1;
#ifndef __wasi__
    fprintf(stderr,"C mod %s [%s]: %s\n",p->name,error.word,error.reason);
    FILE *log=fopen("cassembly-errors.log","a");
    if (log) { fprintf(log,"C mod %s [%s]: %s\n",p->name,error.word,error.reason); fclose(log); }
#endif
}

#ifndef __wasi__
static int load_file(Scene *scene,const char *path,ModError *error,int retain) {
    uint8_t buffer[MOD_BINARY_LIMIT+1];
    FILE *f=fopen(path,"rb");
    if (!f) return reject(error,"load","could not open C mod");
    const size_t size=fread(buffer,1,sizeof buffer,f);
    const int ok=!ferror(f);
    fclose(f);
    if (!ok) return reject(error,"load","could not read C mod");
    return load_binary(scene,buffer,size,path,error,retain);
}
int mod_load_file(Scene *scene,const char *path,ModError *error) {
    return load_file(scene,path,error,1);
}

int mod_probe_file(Scene *scene,const char *path,ModError *error) {
    return load_file(scene,path,error,0);
}
#endif


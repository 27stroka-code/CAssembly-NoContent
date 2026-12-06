#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <shellapi.h>
#include <psapi.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <wchar.h>
#include "launcher.h"
#include "gpu.h"
#include <stdlib.h>

int fa_present(HDC dc,int dx,int dy,int width,int height,const void *pixels,const BITMAPINFO *info);

static Scene scene;
static Player player={.yaw=.30f,.pitch=-.06f,.fov=1.13f,.gi=1,.mirror=1};
static uint32_t framebuffer[FRAME_MAX_WIDTH*FRAME_MAX_HEIGHT];
static int width=320,height=180, hud=1, captured, mouse_dx,mouse_dy,jump, modifiers;
static int rebind=-1;
static float sensitivity=.0024f;
static UINT movement[]={ 'W','S','A','D',VK_SPACE };
static UINT next_keys[5];
static const UINT alternate[]={VK_NUMPAD8,VK_NUMPAD5,VK_NUMPAD4,VK_NUMPAD6,VK_NUMPAD0};
static const UINT standard[]={ 'W','S','A','D',VK_SPACE };
static Options options;
static char status[235]="";
static LARGE_INTEGER frequency;

static double now(void) {
    LARGE_INTEGER t;
    QueryPerformanceCounter(&t);
    return (double)t.QuadPart/(double)frequency.QuadPart;
}

static BITMAPINFO bitmap_info(int w,int h) {
    BITMAPINFO i={0};
    i.bmiHeader.biSize=sizeof(BITMAPINFOHEADER);
    i.bmiHeader.biWidth=w;
    i.bmiHeader.biHeight=-h;
    i.bmiHeader.biPlanes=1;
    i.bmiHeader.biBitCount=32;
    i.bmiHeader.biCompression=BI_RGB;
    return i;
}

static void capture(HWND window,int active) {
    if(active==captured) return;
    captured=active;
    mouse_dx=mouse_dy=0;
    if(active){
        RECT r;
        GetClientRect(window,&r);
        MapWindowPoints(window,NULL,(POINT*)&r,2);
        ClipCursor(&r);
        ShowCursor(FALSE);
    }else{
        ClipCursor(NULL);
        ShowCursor(TRUE);
    }
}

static double generation_ms;

static int load_map(const MapSetup *map) {
    ModError error;
    double start=now();
    if(generate_scene(&options,map,&scene,&error)){
        generation_ms=(now()-start)*1000.;
        render_reset_history();
        snprintf(status,sizeof status,"Map %s / %d boxes, %d lights",scene.map.id,scene.box_count,scene.light_count);
        return 1;
    }
    snprintf(status,sizeof status,"Map %s, line %u: %s (%s)",map->id,error.line,error.reason,error.word);
    fprintf(stderr,"%s\n",status);
    FILE *file=fopen("cassembly-errors.log","a");
    if(file){
        fprintf(file,"%s | file %s\n",status,strcmp(map->id,"standard")?map->id:options.mod);
        fclose(file);
    }
    return 0;
}

static unsigned quality_index;

static void quality(unsigned index) {
    quality_index=index;
    width=width_for(index);height=height_for(index);
}

static void key(HWND window,UINT k) {
    if(k==VK_F7){rebind=0;return;}
    if(rebind>=0){
        if(k==VK_ESCAPE){rebind=-1;return;}
        if(k==VK_SHIFT || k==VK_CONTROL || k<0x20 || k==VK_F3 || k==VK_F5 || k==VK_F6 || k==VK_F7) return;
        if(k<128 && strchr("12345FGHM",(int)k)) return;
        if(k>=VK_LEFT && k<=VK_DOWN) return;
        for(int i=0;i<rebind;i++) if(next_keys[i]==k) return;
        next_keys[rebind++]=k;
        if(rebind==5){memcpy(movement,next_keys,sizeof movement);rebind=-1;modifiers=0;}
        return;
    }
    if(k==movement[4]) jump=1;
    switch(k){
        case VK_ESCAPE: if(captured) capture(window,0); else DestroyWindow(window); break;
        case 'H': hud=!hud; break;
        case 'G': player.gi=!player.gi; break;
        case 'M': player.mirror=!player.mirror; break;
        case 'F': push_object(&scene,&player);break;
        case '1': case '2': case '3': case '4': case '5': quality(k-'1');break;
        case VK_F3: player.third=!player.third;break;
        case VK_F5: load_map(&scene.map);break;
        case VK_F6:
            modifiers=!modifiers;
            for(int i=0;i<5;i++) movement[i]=modifiers?alternate[i]:standard[i];
            break;
        case VK_OEM_PLUS: player.fov=clampf(player.fov+.075f,.62f,1.65f);break;
        case VK_OEM_MINUS: player.fov=clampf(player.fov-.075f,.62f,1.65f);break;
        case VK_OEM_4: sensitivity=clampf(sensitivity*.8f,.001f,.012f);break;
        case VK_OEM_6: sensitivity=clampf(sensitivity*1.25f,.001f,.012f);break;
    }
}

static LRESULT CALLBACK wndproc(HWND h,UINT message,WPARAM wp,LPARAM lp) {
    switch(message) {
        case WM_LBUTTONDOWN: capture(h,1); return 0;
        case WM_KILLFOCUS: capture(h,0); return 0;
        case WM_KEYDOWN: if(!(lp&(1L<<30))) key(h,(UINT)wp); return 0;
        case WM_ERASEBKGND: return 1;
        case WM_DESTROY: capture(h,0); PostQuitMessage(0); return 0;
        case WM_INPUT: {
            RAWINPUT data; UINT size=sizeof data;
            if(captured && GetRawInputData((HRAWINPUT)lp,RID_INPUT,&data,&size,sizeof(RAWINPUTHEADER))==sizeof data &&
               data.header.dwType==RIM_TYPEMOUSE && !(data.data.mouse.usFlags&MOUSE_MOVE_ABSOLUTE)){
                mouse_dx+=data.data.mouse.lLastX;mouse_dy+=data.data.mouse.lLastY;
            }
            break;
        }
    }
    return DefWindowProcW(h,message,wp,lp);
}

static int pressed(UINT k){return (GetAsyncKeyState(k)&0x8000)!=0;}

static void move_light(float dt) {
    Light *light=&scene.lights[0];
    const Bounds room=room_bounds(&scene);
    light->at.x=clampf(light->at.x+(pressed(VK_RIGHT)-pressed(VK_LEFT))*dt*3.4f,room.lo.x+.35f,room.hi.x-.35f);
    light->at.z=clampf(light->at.z+(pressed(VK_UP)-pressed(VK_DOWN))*dt*3.4f,room.lo.z+.35f,room.hi.z-.35f);
}


static int gpu_addon,gpu_active,gpu_failed;

static void setup_renderer(void){
    gpu_addon=gpu_active=gpu_failed=0;
    if(options.gpu_mod>0){
        Scene mod;
        ModError error;
        scene_init(&mod);
        if(mod_load_file(&mod,"mods/gpu-render.wasm",&error))gpu_addon=mod.gpu_render;
        else fprintf(stderr,"GPU mod: %s. Using CPU.\n",error.reason);
    }
}

static float last_render_ms;

static void draw_frame(const Player *p){
    const double start=now();
    const int upscaling=options.render.mode!=UPSCALE_OFF;
    const int wanted=options.gpu_mod>=0 && (upscaling || gpu_addon || scene.gpu_render);
    gpu_active=wanted && !gpu_failed && gpu_draw_scaled(&scene,p,framebuffer,width,height,&options.render,last_render_ms);
    if(!gpu_active){
        if(wanted && !gpu_failed){
            fprintf(stderr,"GPU Renderer: %s. Using CPU.\n",gpu_description());
            gpu_failed=1;
        }
        RenderOptions fallback=options.render;
        if(wanted && upscaling && fallback.mode>=UPSCALE_TEMPORAL){
            if(fallback.mode==UPSCALE_AUTO)fallback.scale=67;
            fallback.mode=UPSCALE_SPATIAL;
        }
        render_frame(&scene,p,framebuffer,width,height,&fallback,last_render_ms);
    }
    last_render_ms=(float)((now()-start)*1000.);
}

static int present(HWND h,double ms) {
    RECT r;
    GetClientRect(h,&r);
    int w=r.right-r.left, height_window=r.bottom-r.top;
    if(!w || !height_window) return 0;
    int dx=w,dy=height_window;
    if(w*height>height_window*width) dx=height_window*width/height;
    else dy=w*height/width;
    BITMAPINFO info=bitmap_info(width,height);
    HDC dc=GetDC(h);
    if(!dc) return 0;
    const int left=(w-dx)/2, top=(height_window-dy)/2;
    SetViewportOrgEx(dc,left,top,NULL);
    /* BLACKONWHITE combines colour bits when shrinking the window. */
    const int stretch=SetStretchBltMode(dc,COLORONCOLOR);
    int lines=fa_present(dc,dx,dy,width,height,framebuffer,&info);
    if(stretch)SetStretchBltMode(dc,stretch);
    SetViewportOrgEx(dc,0,0,NULL);
    if(left){PatBlt(dc,0,0,left,height_window,BLACKNESS);PatBlt(dc,left+dx,0,w-left-dx,height_window,BLACKNESS);}
    if(top){PatBlt(dc,0,0,w,top,BLACKNESS);PatBlt(dc,0,top+dy,w,height_window-top-dy,BLACKNESS);}
    if(hud){
        char text[240];
        SelectObject(dc,GetStockObject(DEFAULT_GUI_FONT));
        SetBkMode(dc,TRANSPARENT);
        RECT bar={left,top,left+dx,top+43};
        FillRect(dc,&bar,GetStockObject(BLACK_BRUSH));
        SetTextColor(dc,RGB(232,230,222));
        snprintf(text,sizeof text,"CASSEMBLY   /   %d x %d (%dp source)   /   %s %.1f ms   /   GI %s   /   mirror %s",
                 width,height,gpu_active?gpu_source_height():render_internal_height(),gpu_active?"GPU":"CPU",
                 ms,player.gi?"on":"off",player.mirror?"on":"off");
        TextOutA(dc,left+14,top+6,text,(int)strlen(text));
        SetTextColor(dc,RGB(186,186,172));
        if(rebind>=0){
            static const char *names[]={"forward","backward","left","right","jump"};
            snprintf(text,sizeof text,"Press a new key for %s  /  Esc cancels",names[rebind]);
        }else snprintf(text,sizeof text,"%s   |   %s",status,captured?"Shift sprint  /  Ctrl crouch  /  F3 camera":"click to look   /   H hides this bar");
        TextOutA(dc,left+14,top+24,text,(int)strlen(text));
        if(captured) PatBlt(dc,w/2-1,height_window/2-1,3,3,WHITENESS);
    }
    ReleaseDC(h,dc);
    return lines!=0 && lines!=(int)GDI_ERROR;
}

static int write_image(const wchar_t *path,int w,int h){
    BITMAPFILEHEADER file={0};
    BITMAPINFO info=bitmap_info(w,h);
    file.bfType=0x4d42;
    file.bfOffBits=sizeof file+sizeof info.bmiHeader;
    file.bfSize=file.bfOffBits+w*h*4;
    FILE *stream=NULL;
    if(_wfopen_s(&stream,path,L"wb")) return 0;
    int ok=fwrite(&file,sizeof file,1,stream)==1 &&
           fwrite(&info.bmiHeader,sizeof info.bmiHeader,1,stream)==1 &&
           fwrite(framebuffer,4,(size_t)w*h,stream)==(size_t)w*h;
    return fclose(stream)==0 && ok;
}

static uint32_t pixel_hash(int w,int h){
    uint32_t hash=2166136261u;
    for(int i=0;i<w*h;i++) hash=(hash^framebuffer[i])*16777619u;
    return hash;
}

static Player showcase(void) {
    Player p=player;
    p.feet=vec(-.42f,0,-.46f);
    p.camera=vec(.05f,1.52f,-3.3f);
    p.yaw=.22f;p.pitch=-.045f;p.fov=1.18f;p.third=1;p.moving=1;p.gait=.85f;
    return p;
}

static void test(int condition,int *passed,FILE *f,const char *label) {
    fprintf(f,"%s %s\n",condition?"PASS":"FAIL",label);
    *passed &= !!condition;
}

static int self_test(void) {
    FILE *f=fopen("self-test.txt","w");
    if(!f) return 2;
    int passed=1;
    Bounds b={vec(-1,-1,2),vec(1,1,4)};
    Vec origin=vec(0,0,0), inverse=vec(1.e7f,1.e7f,1);
    float start=0,end=0;
    test(fa_slab(&origin,&inverse,&b,&start,&end) && start==2 && end==4,&passed,f,"x86 SSE2 ray hit");
    origin.x=2;
    test(!fa_slab(&origin,&inverse,&b,&start,&end),&passed,f,"parallel ray miss");
    Scene original;
    scene_init(&original);
    Player spawn={.fov=1.22173048f};
    player_spawn(&spawn,&original);
    const Bounds original_bounds=room_bounds(&original);
    test(original_bounds.hi.x==8 && original_bounds.hi.y==5 && original_bounds.hi.z==8 &&
         original.box_count==0 && original.lights[0].at.y==4.81f && original.lights[1].power==0 &&
         spawn.feet.x==0 && spawn.feet.z==2.4f && spawn.camera.y==1.65f &&
         fabsf(spawn.yaw-3.14159265f)<.00001f,&passed,f,"original room extents, fixture and player spawn");
    Player mirror_view=spawn;
    mirror_view.mirror=1;
    render(&original,&mirror_view,framebuffer,240,135);
    const uint32_t reflected_room=pixel_hash(240,135);
    original.boxes[0]=(Box){.at={.65f,1.5f,4,0},.half={.35f,.35f,.35f,0},.color={.95f,.14f,.05f,0}};
    original.box_count=1;
    render(&original,&mirror_view,framebuffer,240,135);
    test(pixel_hash(240,135)!=reflected_room,&passed,f,"First Room mirror reflects an object behind the camera");
    mirror_view.mirror=0;
    render(&original,&mirror_view,framebuffer,240,135);
    const uint32_t unreflected=pixel_hash(240,135);
    original.box_count=0;
    render(&original,&mirror_view,framebuffer,240,135);
    test(pixel_hash(240,135)==unreflected,&passed,f,"object behind camera only appears in the mirror");
    mirror_view.mirror=1;
    mirror_view.feet.x+=.7f;
    render(&original,&mirror_view,framebuffer,240,135);
    test(pixel_hash(240,135)!=reflected_room,&passed,f,"First Room mirror tracks the player model");
    MapSetup showcase_map;
    default_map(&showcase_map);
    strcpy(showcase_map.id,"showcase");
    Scene next;
    ModError error;
    scene_init_map(&next,&showcase_map);
    test(mod_load_file(&next,"mods/first-room.wasm",&error) && next.box_count==3,
         &passed,f,"C99/C11 mod executed");
    Scene bundled;
    scene_init_map(&bundled,&showcase_map);
    test(mod_load_file(&bundled,"mods/first-room.wasm",&error) && bundled.box_count==3 && bundled.light_count==3,
         &passed,f,"shipped mod loaded from disk");
    Player p=showcase();
    for(int i=0;i<400;i++) simulation_step(&next,&p,0,0,0);
    test(fabsf(next.boxes[0].at.y-next.boxes[0].half.y)<.001f,&passed,f,"gravity and floor");
    p.feet=vec(7.70f,0,0);p.yaw=0;
    for(int i=0;i<240;i++) simulation_step(&next,&p,0,1,0);
    test(p.feet.x<=7.721f,&passed,f,"wall collision");
    p=showcase();render(&next,&p,framebuffer,240,135);
    uint32_t full=pixel_hash(240,135);
    p.gi=0;render(&next,&p,framebuffer,240,135);
    test(full!=pixel_hash(240,135),&passed,f,"diffuse transport changes real output");
    p.gi=1;p.mirror=0;render(&next,&p,framebuffer,240,135);
    test(full!=pixel_hash(240,135),&passed,f,"planar reflection changes real output");
    p.mirror=1;p.third=0;render(&next,&p,framebuffer,240,135);
    test(full!=pixel_hash(240,135),&passed,f,"original Pilgrim geometry is visible");
    const RenderOptions streaming={.stream=1};
    render_frame(&next,&p,framebuffer,240,135,&streaming,0);
    uint32_t coarse=pixel_hash(240,135);
    for(int i=0;i<8;i++)render_frame(&next,&p,framebuffer,240,135,&streaming,0);
    test(coarse!=pixel_hash(240,135),&passed,f,"showcase texture streaming refines visible tiles");
    MapSetup map;
    map=showcase_map;
    map.width=1000;map.height=400;map.depth=1200;map.light=60;
    Scene configurable;
    scene_init_map(&configurable,&map);
    const Bounds bounds=room_bounds(&configurable);
    test(bounds.hi.x==5 && bounds.hi.y==4 && bounds.hi.z==6 && configurable.lights[0].power==6,
         &passed,f,"room extents and light intensity");
    Player roof=showcase();
    roof.camera=vec(0,1.f,0);roof.pitch=1.2f;roof.third=0;
    render(&configurable,&roof,framebuffer,240,135);
    uint32_t covered=pixel_hash(240,135);
    roof.feet=vec(0,4.2f,0);
    simulation_step(&configurable,&roof,0,0,0);
    float capped=roof.feet.y;
    configurable.map.ceiling=0;
    roof.feet.y=4.2f;roof.lift=0;
    simulation_step(&configurable,&roof,0,0,0);
    render(&configurable,&roof,framebuffer,240,135);
    test(capped<4 && roof.feet.y>4 && covered!=pixel_hash(240,135),&passed,f,"open roof affects rendering and physics");
    Scene walk;
    scene_init(&walk);
    Player runner={0},walker={0},duck={0};
    for(int i=0;i<60;i++){
        simulation_step(&walk,&walker,1,0,0);
        simulation_step(&walk,&runner,1,0,MOVE_SPRINT);
        simulation_step(&walk,&duck,1,0,MOVE_CROUCH|MOVE_SPRINT);
    }
    test(fabsf(runner.feet.z/walker.feet.z-1.7f)<.001f &&
         fabsf(duck.feet.z/walker.feet.z-.55f)<.001f && duck.crouched &&
         fabsf(player_eye_height(&duck)-.85f)<.08f,&passed,f,"original sprint/crouch speeds and camera");
    walk.box_count=1;
    walk.boxes[0]=(Box){.at={0,1.43f,0,0},.half={.8f,.18f,1,0}};
    duck.feet=vec(0,0,0);
    simulation_step(&walk,&duck,0,0,0);
    const int stayed=duck.crouched;
    duck.feet.x=2.f;
    simulation_step(&walk,&duck,0,0,0);
    test(stayed&&!duck.crouched,&passed,f,"crouch remains under a low obstacle");
    if(options.gpu_mod>0){
        test(mod_load_file(&walk,"mods/gpu-render.wasm",&error)&&walk.gpu_render,&passed,f,"GPU render mod");
        p=showcase();
        render(&bundled,&p,framebuffer,240,135);
        uint32_t cpu[240*135];
        memcpy(cpu,framebuffer,sizeof cpu);
        int ok=gpu_draw(&bundled,&p,framebuffer,240,135);
        test(ok,&passed,f,"hardware Direct3D 11 compute dispatch and readback");
        if(ok){
            unsigned mismatches=0;
            for(int i=0;i<240*135;i++)for(int shift=0;shift<24;shift+=8)
                if(abs((int)((cpu[i]>>shift)&255)-(int)((framebuffer[i]>>shift)&255))>2)mismatches++;
            fprintf(f,"GPU vs CPU: %u channels differ by over 2 / 97200\n",mismatches);
            test(mismatches<972,&passed,f,"GPU image agrees with software renderer");
            uint32_t gpu_full=pixel_hash(240,135);
            p.gi=0;
            test(gpu_draw(&bundled,&p,framebuffer,240,135)&&gpu_full!=pixel_hash(240,135),&passed,f,"GPU indirect light");
            p.gi=1;p.mirror=0;
            test(gpu_draw(&bundled,&p,framebuffer,240,135)&&gpu_full!=pixel_hash(240,135),&passed,f,"GPU mirror");
            const RenderOptions temporal={UPSCALE_TEMPORAL,75,20,0,60};
            gpu_reset_history();
            const int scaled=gpu_draw_scaled(&bundled,&p,framebuffer,240,135,&temporal,0);
            const uint32_t first=pixel_hash(240,135);
            test(scaled && gpu_source_height()==101,&passed,f,"GPU temporal dispatch at reduced source resolution");
            const float yaw=p.yaw;
            p.yaw+=.04f;
            test(gpu_draw_scaled(&bundled,&p,framebuffer,240,135,&temporal,0) &&
                 first!=pixel_hash(240,135),&passed,f,"GPU camera reprojection");
            p.yaw=yaw;
            gpu_reset_history();
            test(gpu_draw_scaled(&bundled,&p,framebuffer,240,135,&temporal,0) &&
                 first==pixel_hash(240,135),&passed,f,"GPU temporal history reset");
        }else fprintf(f,"%s\n",gpu_description());
        spawn.gi=1;
        spawn.mirror=1;
        original.box_count=1;
        render(&original,&spawn,framebuffer,240,135);
        memcpy(cpu,framebuffer,sizeof cpu);
        ok=gpu_draw(&original,&spawn,framebuffer,240,135);
        unsigned differences=0;
        if(ok) for(int i=0;i<240*135;i++)for(int shift=0;shift<24;shift+=8)
            if(abs((int)((cpu[i]>>shift)&255)-(int)((framebuffer[i]>>shift)&255))>2)differences++;
        fprintf(f,"First Room GPU vs CPU: %u channels differ by over 2 / 97200\n",differences);
        test(ok && differences<972,&passed,f,"First Room mirror agrees on CPU and GPU");
        gpu_close();
    }
    fclose(f);
    return passed?0:1;
}

static int benchmark(void) {
    FILE *f=fopen("benchmark.txt","w");
    if(!f) return 2;
    describe_generation(f,&scene,generation_ms);
    Player view=showcase();
    if(scene_original_room(&scene)){
        view.camera=vec(5,1.65f,6);
        view.yaw=atan2f(-5,-6);
        view.pitch=.06f;
        view.fov=1.22173048f;
        view.third=0;
    }
    const Bounds room=room_bounds(&scene);
    view.camera.z=clampf(view.camera.z,room.lo.z+.2f,room.hi.z-.2f);
    for(unsigned q=0;q<3+(options.quality>=3?1u:0u);q++){
        quality(q==3?options.quality:q);
        draw_frame(&view);
        double total=0,worst=0;
        for(int i=0;i<22;i++){
            double start=now();
            draw_frame(&view);
            double ms=(now()-start)*1000.;
            total+=ms;
            if(ms>worst) worst=ms;
        }
        fprintf(f,"%d x %d | source %dp | mean %s render %.2f ms | max %.2f ms | %.1f render FPS | 22 frames\n",width,height,
                gpu_active?gpu_source_height():render_internal_height(),gpu_active?"GPU+readback":"CPU",total/22,worst,22000./total);
    }
    PROCESS_MEMORY_COUNTERS usage={0};
    usage.cb=sizeof usage;
    if(K32GetProcessMemoryInfo(GetCurrentProcess(),&usage,sizeof usage)){
        fprintf(f,"Working set %.2f MiB, peak %.2f MiB\n",usage.WorkingSetSize/1048576.,usage.PeakWorkingSetSize/1048576.);
    }
    int ok=write_image(L"room.bmp",width,height);
    view.gi=0;
    draw_frame(&view);
    ok &= write_image(L"room-no-bounce.bmp",width,height);
    if(fclose(f)) return 2;
    f=fopen("benchmark.txt","r");
    if(f){char line[200]; while(fgets(line,sizeof line,f))fputs(line,stdout);fclose(f);}
    return ok?0:2;
}

static void prepare_game(void){
    player=(Player){.feet={-1.4f,0,-4.25f,0},.yaw=.30f,.pitch=-.06f,.fov=options.fov,
                    .gi=options.gi,.mirror=options.mirror,.third=options.third};
    quality(options.quality);
    sensitivity=options.sensitivity;
    hud=options.hud;
    memcpy(movement,options.keys,sizeof movement);
    memcpy(next_keys,movement,sizeof next_keys);
    modifiers=!memcmp(movement,alternate,sizeof movement);
    rebind=-1;
    jump=0;
}

static int run_window(HINSTANCE instance,int window_test,HANDLE frame_timer){
    SetProcessDPIAware();
    WNDCLASSW cls={0};
    cls.lpfnWndProc=wndproc;cls.hInstance=instance;
    cls.hCursor=LoadCursor(NULL,IDC_ARROW);cls.lpszClassName=L"CAssemblyGame";
    if(!RegisterClassW(&cls) && GetLastError()!=ERROR_CLASS_ALREADY_EXISTS) return 2;
    HWND window=CreateWindowExW(0,cls.lpszClassName,L"CAssembly NoContent",WS_OVERLAPPEDWINDOW,
                                 CW_USEDEFAULT,CW_USEDEFAULT,1030,640,NULL,NULL,instance,NULL);
    if(!window) return 2;
    RAWINPUTDEVICE mouse={1,2,0,window};
    if(!RegisterRawInputDevices(&mouse,1,sizeof mouse)){
        MessageBoxW(window,L"Raw mouse input could not be initialized.",L"CAssembly",MB_ICONERROR);
        DestroyWindow(window);
        return 2;
    }
    ShowWindow(window,SW_SHOW);
    float remainder=0;
    double previous_frame=now();
    unsigned frames=0, frames_drawn=0;
    const double window_start=now();
    for(;;){
        MSG message;
        while(PeekMessageW(&message,NULL,0,0,PM_REMOVE)){
            if(message.message==WM_QUIT) return (int)message.wParam;
            TranslateMessage(&message);DispatchMessageW(&message);
        }
        if(IsIconic(window)){Sleep(60);previous_frame=now();continue;}
        const double start=now();
        remainder+=clampf((float)(start-previous_frame),0,.16f);
        previous_frame=start;
        player.yaw=fmodf(player.yaw+(scene_original_room(&scene)?-sensitivity:sensitivity)*mouse_dx,6.2831853f);
        player.pitch=clampf(player.pitch-sensitivity*mouse_dy,-1.43f,1.43f);
        mouse_dx=mouse_dy=0;
        const int active=GetForegroundWindow()==window && rebind<0;
        const float forward=active?(float)(pressed(movement[0])-pressed(movement[1])):0.f;
        const float strafe=active?(float)(pressed(movement[3])-pressed(movement[2])):0.f;
        while(remainder>=1.f/120.f){
            remainder-=1.f/120.f;
            unsigned controls=(jump?MOVE_JUMP:0) |
                (active && pressed(VK_SHIFT)?MOVE_SPRINT:0) |
                (active && pressed(VK_CONTROL)?MOVE_CROUCH:0);
            simulation_step(&scene,&player,forward,strafe,controls);
            if(active) move_light(1.f/120.f);
            jump=0;
        }
        follow_player_camera(&scene,&player);
        draw_frame(&player);
        int presented=present(window,(now()-start)*1000.);
        if(window_test && presented) frames_drawn++;
        if(window_test && ++frames==45){
            FILE *result=fopen("window-test.txt","w");
            if(result){
                const double elapsed=now()-window_start;
                fprintf(result,"%u/45 window frames with GDI | %.2f s | %.1f FPS\n",frames_drawn,elapsed,frames_drawn/elapsed);
                fclose(result);
            }
            DestroyWindow(window);
            return frames_drawn==45 && result?0:1;
        }
        const double idle=1./60-(now()-start);
        if(idle>.001){
            LARGE_INTEGER due;
            due.QuadPart=-(LONGLONG)(idle*10000000.);
            if(frame_timer && SetWaitableTimer(frame_timer,&due,0,NULL,NULL,FALSE))
                WaitForSingleObject(frame_timer,INFINITE);
            else Sleep((DWORD)(idle*1000));
        }
    }
}

int wmain(int argc,wchar_t **wide){
    QueryPerformanceFrequency(&frequency);
    SetConsoleOutputCP(CP_UTF8);
    SetConsoleCP(CP_UTF8);
    char **args=calloc((size_t)argc,sizeof *args);
    if(!args) return 2;
    for(int i=0;i<argc;i++){
        const wchar_t *arg=wide[i];
        wchar_t full[1024];
        if(i>1 && !wcscmp(wide[i-1],L"--mod")){
            DWORD size=GetFullPathNameW(arg,1024,full,NULL);
            if(!size || size>=1024) return 2;
            arg=full;
        }
        int bytes=WideCharToMultiByte(CP_UTF8,0,arg,-1,NULL,0,NULL,NULL);
        if(!bytes || !(args[i]=malloc((size_t)bytes))) return 2;
        WideCharToMultiByte(CP_UTF8,0,arg,-1,args[i],bytes,NULL,NULL);
    }
    wchar_t folder[MAX_PATH];
    DWORD length=GetModuleFileNameW(NULL,folder,MAX_PATH);
    if(length && length<MAX_PATH){
        wchar_t *slash=wcsrchr(folder,L'\\');
        if(slash){*slash=0;SetCurrentDirectoryW(folder);}
    }
    load_options(&options);
    int next=argc>1?command_line(&options,argc,args):FA_EXIT;
    int explicit_mod=0;
    for(int i=1;i<argc;i++) if(!strcmp(args[i],"--mod") || !strcmp(args[i],"--no-mod")) explicit_mod=1;
    for(int i=0;i<argc;i++)free(args[i]);
    free(args);

    int interactive=argc==1;
    do{
        int action=interactive?menu(&options,1):next;
        if(action==FA_EXIT || action==FA_BAD)return action==FA_EXIT?0:2;
        prepare_game();
        if(action==FA_TEST)return self_test();
        int use_slot=action==FA_PLAY && !explicit_mod;
        int restored=use_slot?load_session(options.slot,&scene,&player):0;
        if(restored>0)render_reset_history();
        if(restored<0 || (!restored && !load_map(&options.map))){
            if(!interactive)return 2;
            continue;
        }
        if(restored)snprintf(status,sizeof status,"Map %s / saved session",scene.map.id);
        else player_spawn(&player,&scene);
        setup_renderer();
        if(action==FA_BENCH){
            int status_code=benchmark();
            gpu_close();
            if(!interactive)return status_code;
            if(status_code)fputs("Benchmark failed.\n",stderr);
            continue;
        }
        /* Windows 10 and later accept the high-resolution flag. Older hosts use Sleep. */
        HANDLE frame_timer=CreateWaitableTimerExW(NULL,NULL,0x2,TIMER_MODIFY_STATE|SYNCHRONIZE);
        int result=run_window(GetModuleHandleW(NULL),action==FA_WINDOW_TEST,frame_timer);
        if(frame_timer)CloseHandle(frame_timer);
        gpu_close();
        MSG pending;
        while(PeekMessageW(&pending,NULL,WM_QUIT,WM_QUIT,PM_REMOVE)){}
        if(!result && use_slot && !save_session(options.slot,&scene,&player))fputs("Session could not be saved.\n",stderr);
        if(interactive && !result){
            options.quality=quality_index;options.gi=player.gi;options.mirror=player.mirror;
            options.third=player.third;options.hud=hud;options.fov=player.fov;options.sensitivity=sensitivity;
            memcpy(options.keys,movement,sizeof movement);
            if(!save_options(&options)) fputs("Settings could not be saved.\n",stderr);
        }
        if(!interactive)return result;
    }while(1);
}

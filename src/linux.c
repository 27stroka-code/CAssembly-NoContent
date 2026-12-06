#define _POSIX_C_SOURCE 200809L
#include "launcher.h"
#include <fcntl.h>
#include <linux/fb.h>
#include <linux/kd.h>
#include <math.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/resource.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>

static uint32_t pixels[FRAME_MAX_WIDTH*FRAME_MAX_HEIGHT];
static volatile sig_atomic_t interrupted;

static double now(void){
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC,&t);
    return (double)t.tv_sec+t.tv_nsec*1.e-9;
}

static void sleep_frame(double start){
    double idle=1./60-(now()-start);
    if(idle>0){
        struct timespec duration={0,(long)(idle*1.e9)};
        nanosleep(&duration,NULL);
    }
}

int fa_slab(const Vec *o,const Vec *inv,const Bounds *b,float *entry,float *exit){
    const float a[]={ (b->lo.x-o->x)*inv->x,(b->lo.y-o->y)*inv->y,(b->lo.z-o->z)*inv->z };
    const float z[]={ (b->hi.x-o->x)*inv->x,(b->hi.y-o->y)*inv->y,(b->hi.z-o->z)*inv->z };
    float low=-INFINITY,high=INFINITY;
    for(int i=0;i<3;i++){
        const float first=a[i]<z[i]?a[i]:z[i], last=a[i]<z[i]?z[i]:a[i];
        if(first>low)low=first;
        if(last<high)high=last;
    }
    if(high<low)return 0;
    *entry=low;*exit=high;
    return 1;
}

static int load_room(const Options *o,const MapSetup *map,Scene *s){
    ModError error;
    if(generate_scene(o,map,s,&error)){render_reset_history();return 1;}
    fprintf(stderr,"Map %s:%u: %s (%s)\n",map->id,error.line,error.reason,error.word);
    return 0;
}

static int benchmark(const Scene *s,const Player *options,unsigned quality,const RenderOptions *settings){
    Player p=*options;
    p.feet=vec(-.42f,0,-.46f);p.camera=vec(.05f,1.52f,-3.3f);
    p.yaw=.22f;p.pitch=-.045f;p.fov=1.18f;p.third=1;p.moving=1;p.gait=.85f;
    const Bounds room=room_bounds(s);
    p.camera.z=clampf(p.camera.z,room.lo.z+.2f,room.hi.z-.2f);
    for(unsigned q=0;q<3+(quality>=3?1u:0u);q++){
        const unsigned preset=q==3?quality:q;
        const int w=width_for(preset),h=height_for(preset);
        float previous_ms=0;
        render_frame(s,&p,pixels,w,h,settings,0);
        double total=0,worst=0;
        for(int i=0;i<22;i++){
            double start=now();
            render_frame(s,&p,pixels,w,h,settings,previous_ms);
            double ms=(now()-start)*1000.;
            previous_ms=(float)ms;
            total+=ms;
            if(ms>worst)worst=ms;
        }
        printf("%d x %d | source %dp | mean CPU render %.2f ms | max %.2f ms | %.1f render FPS | 22 frames\n",w,h,render_internal_height(),total/22,worst,22000./total);
    }
    struct rusage usage;
    if(!getrusage(RUSAGE_SELF,&usage))printf("Peak RSS %.2f MiB\n",usage.ru_maxrss/1024.);
    return 0;
}

static uint32_t frame_hash(void){
    uint32_t n=2166136261u;
    for(int i=0;i<160*90;i++)n=(n^pixels[i])*16777619u;
    return n;
}

static int framebuffer_format_test(void);

static int self_test(void){
    Scene s;
    MapSetup profile;
    default_map(&profile);
    strcpy(profile.id,"showcase");
    scene_init_map(&s,&profile);
    ModError error;
    if(!mod_load_file(&s,"mods/first-room.wasm",&error) || s.box_count!=3 || s.light_count!=3){fputs("FAIL shipped C mods mod\n",stderr);return 1;}
    Player p={.feet={-.42f,0,-.46f,0},.camera={.05f,1.52f,-3.3f,0},
              .yaw=.22f,.pitch=-.045f,.fov=1.18f,.third=1,.gi=1,.mirror=1};
    for(int i=0;i<400;i++)simulation_step(&s,&p,0,0,0);
    if(fabsf(s.boxes[0].at.y-s.boxes[0].half.y)>.001f){fputs("FAIL floor contact\n",stderr);return 1;}
    render(&s,&p,pixels,160,90);
    uint32_t full=frame_hash();
    p.gi=0;render(&s,&p,pixels,160,90);
    if(frame_hash()==full){fputs("FAIL GI\n",stderr);return 1;}
    p.gi=1;p.mirror=0;render(&s,&p,pixels,160,90);
    if(frame_hash()==full){fputs("FAIL mirror\n",stderr);return 1;}
    p.third=0;p.mirror=1;render(&s,&p,pixels,160,90);
    if(frame_hash()==full){fputs("FAIL Pilgrim\n",stderr);return 1;}
    if(!framebuffer_format_test())return 1;
    puts("PASS C mods, floor physics, GI, mirror, Pilgrim and RGB565/XRGB8888 scaling");
    return 0;
}

static void stop(int signal_number){(void)signal_number;interrupted=1;}

static uint32_t component(unsigned channel,struct fb_bitfield field){
    return ((channel*((1u<<field.length)-1u)+127u)/255u)<<field.offset;
}

static void present(unsigned char *fb,const struct fb_var_screeninfo *v,
                    const struct fb_fix_screeninfo *f,int w,int h){
    unsigned dw=v->xres,dh=v->yres;
    if(dw*(unsigned)h>dh*(unsigned)w)dw=dh*(unsigned)w/(unsigned)h;
    else dh=dw*(unsigned)h/(unsigned)w;
    const unsigned bytes=v->bits_per_pixel/8, left=(v->xres-dw)/2, top=(v->yres-dh)/2;
    const unsigned step=((unsigned)w<<16)/dw;
    for(unsigned y=0;y<dh;y++){
        unsigned char *row=fb+(v->yoffset+top+y)*f->line_length+(v->xoffset+left)*bytes;
        const uint32_t *source=pixels+(y*(unsigned)h/dh)*(unsigned)w;
        unsigned u=0;
        for(unsigned x=0;x<dw;x++,u+=step){
            uint32_t rgb=source[u>>16];
            uint32_t packed=component(rgb>>16,v->red)+component((rgb>>8)&255,v->green)+component(rgb&255,v->blue);
            row[0]=(unsigned char)packed;row[1]=(unsigned char)(packed>>8);
            if(bytes==4){row[2]=(unsigned char)(packed>>16); row[3]=0;}
            row+=bytes;
        }
    }
}

static int framebuffer_format_test(void){
    unsigned char image[64]={0};
    struct fb_var_screeninfo v={.xres=4,.yres=4,.bits_per_pixel=32,
                              .red={16,8,0},.green={8,8,0},.blue={0,8,0}};
    struct fb_fix_screeninfo f={.line_length=16};
    pixels[0]=0xff0000;pixels[1]=0x00ff00;
    pixels[2]=0x0000ff;pixels[3]=0xffffff;
    present(image,&v,&f,2,2);
    if(image[2]!=255 || image[6]!=255 || image[9]!=255 || image[32]!=255 || image[42]!=255)return 0;
    v.bits_per_pixel=16;v.red=(struct fb_bitfield){11,5,0};
    v.green=(struct fb_bitfield){5,6,0};v.blue=(struct fb_bitfield){0,5,0};
    f.line_length=8;
    present(image,&v,&f,2,2);
    return image[0]==0 && image[1]==0xf8 && image[4]==0xe0 && image[5]==0x07 &&
           image[16]==0x1f && image[17]==0 && image[20]==255 && image[21]==255;
}

static int good_field(struct fb_bitfield f,unsigned bits){
    return !f.msb_right && f.length>=1 && f.length<=8 && f.offset<bits && f.offset+f.length<=bits;
}

static int play(Scene *s,Player *p,Options *o,int test){
    const char *device=getenv("FRAMEBUFFER");
    int fd=open(device&&*device?device:"/dev/fb0",O_RDWR);
    struct fb_var_screeninfo v;
    struct fb_fix_screeninfo f;
    int tty=open("/dev/tty",O_RDWR);
    struct termios previous,raw;
    if(fd<0 || tty<0 || ioctl(fd,FBIOGET_VSCREENINFO,&v)<0 || ioctl(fd,FBIOGET_FSCREENINFO,&f)<0 ||
       f.type!=FB_TYPE_PACKED_PIXELS || f.visual!=FB_VISUAL_TRUECOLOR ||
       (v.bits_per_pixel!=16 && v.bits_per_pixel!=32) || v.xres<160 || v.yres<90 ||
       !good_field(v.red,v.bits_per_pixel) || !good_field(v.green,v.bits_per_pixel) || !good_field(v.blue,v.bits_per_pixel) ||
       ((size_t)v.yoffset+v.yres)*f.line_length>f.smem_len ||
       ((size_t)v.xoffset+v.xres)*v.bits_per_pixel/8>f.line_length ||
       tcgetattr(tty,&previous)<0){
        fputs("Play requires access to a Linux virtual console and a 16/32-bpp truecolor framebuffer.\n",stderr);
        if(fd>=0)close(fd);
        if(tty>=0)close(tty);
        return 2;
    }
    unsigned char *fb=mmap(NULL,f.smem_len,PROT_READ|PROT_WRITE,MAP_SHARED,fd,0);
    const int flags=fcntl(tty,F_GETFL);
    int old_mode=KD_TEXT;
    int result=2;
    if(fb==MAP_FAILED || flags<0 || ioctl(tty,KDGETMODE,&old_mode)<0 || ioctl(tty,KDSETMODE,KD_GRAPHICS)<0)goto done;
    raw=previous;
    raw.c_lflag&= ~(tcflag_t)(ICANON|ECHO);
    raw.c_cc[VMIN]=0;raw.c_cc[VTIME]=0;
    if(tcsetattr(tty,TCSAFLUSH,&raw)<0)goto restore;
    fcntl(tty,F_SETFL,flags|O_NONBLOCK);
    int mouse=open("/dev/input/mice",O_RDONLY|O_NONBLOCK);
    memset(fb,0,f.smem_len);
    interrupted=0;
    signal(SIGINT,stop);signal(SIGTERM,stop);
    double last=now(),total=0;
    float carry=0,last_render_ms=0;
    unsigned frames=0;
    double movement[4]={0};
    int jump=0,sprint=0,crouch=0;
    while(!interrupted){
        double start=now();
        unsigned char k;
        int quit=0;
        for(unsigned i=0;i<64 && read(tty,&k,1)==1;i++){
            if(k=='q')quit=1;
            if(k=='w')movement[0]=start+.20;
            if(k=='s')movement[1]=start+.20;
            if(k=='a')movement[2]=start+.20;
            if(k=='d')movement[3]=start+.20;
            if(k==' ')jump=1;
            if(k=='x')sprint=!sprint;
            if(k=='z')crouch=!crouch;
            if(k>='1' && k<'1'+QUALITY_COUNT)o->quality=(unsigned)(k-'1');
            if(k=='j')p->yaw+=scene_original_room(s)?.10f:-.10f;
            if(k=='l')p->yaw+=scene_original_room(s)?-.10f:.10f;
            if(k=='i')p->pitch=clampf(p->pitch+.08f,-1.43f,1.43f);
            if(k=='k')p->pitch=clampf(p->pitch-.08f,-1.43f,1.43f);
            if(k=='c')p->third=!p->third;
            if(k=='g')p->gi=!p->gi;
            if(k=='m')p->mirror=!p->mirror;
            if(k=='f')push_object(s,p);
            if(k=='r')load_room(o,&s->map,s);
        }
        if(quit)break;
        if(mouse>=0){
            signed char packet[3];
            for(int i=0;i<32 && read(mouse,packet,sizeof packet)==sizeof packet;i++){
                p->yaw+=(scene_original_room(s)?-o->sensitivity:o->sensitivity)*packet[1];
                p->pitch=clampf(p->pitch+o->sensitivity*packet[2],-1.43f,1.43f);
            }
        }
        carry+=clampf((float)(start-last),0,.16f);
        last=start;
        while(carry>=1.f/120.f){
            simulation_step(s,p,(float)((movement[0]>start)-(movement[1]>start)),
                            (float)((movement[3]>start)-(movement[2]>start)),
                            (jump?MOVE_JUMP:0)|(sprint?MOVE_SPRINT:0)|(crouch?MOVE_CROUCH:0));
            carry-=1.f/120.f;
            jump=0;
        }
        const int w=width_for(o->quality),h=height_for(o->quality);
        follow_player_camera(s,p);
        const double render_start=now();
        render_frame(s,p,pixels,w,h,&o->render,last_render_ms);
        last_render_ms=(float)((now()-render_start)*1000.);
        present(fb,&v,&f,w,h);
        total+=now()-start;
        if(test && ++frames==45)break;
        sleep_frame(start);
    }
    if(test)printf("%u framebuffer frames | %.2f ms/frame\n",frames,frames?total*1000/frames:0);
    result=!test || frames==45?0:1;
    if(mouse>=0)close(mouse);
    tcsetattr(tty,TCSAFLUSH,&previous);
restore:
    ioctl(tty,KDSETMODE,old_mode);
done:
    if(fb!=MAP_FAILED)munmap(fb,f.smem_len);
    close(tty);close(fd);
    return result;
}

int main(int argc,char **argv){
    char absolute[1024],base[1024],folder[1024];
    for(int i=1;i+1<argc;i++)if(!strcmp(argv[i],"--mod") && argv[i+1][0]!='/'){
        if(!getcwd(base,sizeof base) || snprintf(absolute,sizeof absolute,"%s/%s",base,argv[i+1])>=(int)sizeof absolute)return 2;
        argv[i+1]=absolute;
        break;
    }
    ssize_t n=readlink("/proc/self/exe",folder,sizeof folder-1);
    if(n>0 && (size_t)n<sizeof folder-1){
        folder[n]=0;
        char *slash=strrchr(folder,'/');
        if(slash){*slash=0;if(chdir(slash==folder?"/":folder)<0)return 2;}
    }
    Options o;
    load_options(&o);
    const int interactive=argc==1, next=interactive?FA_EXIT:command_line(&o,argc,argv);
    int explicit_mod=0;
    for(int i=1;i<argc;i++)if(!strcmp(argv[i],"--mod") || !strcmp(argv[i],"--no-mod"))explicit_mod=1;
    for(;;){
        int action=interactive?menu(&o,0):next;
        if(action==FA_EXIT || action==FA_BAD)return action==FA_EXIT?0:2;
        if(action==FA_TEST)return self_test();
        Scene s;
        Player p={.feet={-1.4f,0,-4.25f,0},.yaw=.30f,.pitch=-.06f,.fov=o.fov,
                  .gi=o.gi,.mirror=o.mirror,.third=o.third};
        const int slot=action==FA_PLAY && !explicit_mod;
        int restored=slot?load_session(o.slot,&s,&p):0;
        if(restored>0)render_reset_history();
        double start=now();
        if(restored<0 || (!restored && !load_room(&o,&o.map,&s))){if(!interactive)return 2;continue;}
        if(!restored)player_spawn(&p,&s);
        if(o.gpu_mod>0 || (o.gpu_mod>=0 && s.gpu_render))fputs("GPU Renderer requires Windows Direct3D 11; using CPU.\n",stderr);
        if(action==FA_BENCH){
            describe_generation(stdout,&s,(now()-start)*1000.);
            benchmark(&s,&p,o.quality,&o.render);
            if(!interactive)return 0;
            continue;
        }
        puts("WASD move, Space jump, X sprint, Z crouch, IJKL look, C camera, F push, G GI, M mirror, R reload, Q exit");
        int result=play(&s,&p,&o,action==FA_WINDOW_TEST);
        if(!result && slot && !save_session(o.slot,&s,&p))fputs("Session could not be saved.\n",stderr);
        if(!interactive)return result;
        if(!result){
            o.gi=p.gi;o.mirror=p.mirror;o.third=p.third;
            if(!save_options(&o))fputs("Settings could not be saved.\n",stderr);
        }
    }
}



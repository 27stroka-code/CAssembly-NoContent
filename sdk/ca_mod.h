#ifndef CA_MOD_H
#define CA_MOD_H
#include <stdint.h>

typedef int32_t ca_box;
typedef int32_t ca_light;
enum { CA_FLOOR = 1, CA_CEILING = 2, CA_WALL = 4 };
enum { CA_JUMP = 1, CA_SPRINT = 2, CA_CROUCH = 4 };

#if defined(__wasm__) && !defined(CA_HOST_BUILD)
#define CA_EXPORT __attribute__((visibility("default")))
#define CA_IMPORT(name) __attribute__((import_module("env"), import_name(name)))
#else
#define CA_EXPORT
#define CA_IMPORT(name)
#endif
CA_EXPORT void ca_setup(void);
CA_EXPORT void ca_tick(void);
CA_EXPORT void ca_contact(void);
CA_EXPORT int ca_abi(void);
#define CA_MOD() int ca_abi(void) { return 1; }

/* Wire values shared with the host. Mods should use the typed functions below. */
enum ca_operation {
    CA_OP_BOX = 1, CA_OP_LIGHT, CA_OP_COLOR, CA_OP_IMPULSE, CA_OP_SET_VELOCITY,
    CA_OP_VELOCITY, CA_OP_MAP, CA_OP_GPU, CA_OP_CONTACT, CA_OP_INPUT, CA_OP_PLAYER
};
CA_IMPORT("ca_host") int32_t ca_host(int32_t op, int32_t a, int32_t b, int32_t c, int32_t d, int32_t e, int32_t f);
CA_IMPORT("ca_map_param") int32_t ca_map_param(const char *name);
static inline ca_box ca_box_create(int x,int y,int z,int w,int h,int d)
{ return ca_host(CA_OP_BOX,x,y,z,w,h,d); }
static inline ca_light ca_light_create(int x,int y,int z,int r,int g,int b)
{ return ca_host(CA_OP_LIGHT,x,y,z,r,g,b); }
static inline void ca_box_color(ca_box box,int r,int g,int b)
{ ca_host(CA_OP_COLOR,box,r,g,b,0,0); }
static inline void ca_box_impulse(ca_box box,int x,int y,int z)
{ ca_host(CA_OP_IMPULSE,box,x,y,z,0,0); }
static inline void ca_box_set_velocity(ca_box box,int x,int y,int z)
{ ca_host(CA_OP_SET_VELOCITY,box,x,y,z,0,0); }
static inline int ca_box_velocity(ca_box box,int axis)
{ return ca_host(CA_OP_VELOCITY,box,axis,0,0,0,0); }
enum { CA_MAP_WIDTH, CA_MAP_HEIGHT, CA_MAP_DEPTH, CA_MAP_CEILING, CA_MAP_LIGHT };
static inline int ca_map_property(int property)
{ return ca_host(CA_OP_MAP,property,0,0,0,0,0); }
static inline void ca_request_gpu(void)
{ ca_host(CA_OP_GPU,0,0,0,0,0,0); }
static inline ca_box ca_contact_box(void)
{ return ca_host(CA_OP_CONTACT,0,0,0,0,0,0); }
static inline int ca_contact_surfaces(void)
{ return ca_host(CA_OP_CONTACT,1,0,0,0,0,0); }
enum { CA_CONTROLS, CA_FORWARD, CA_STRAFE };
static inline int ca_input(int axis)
{ return ca_host(CA_OP_INPUT,axis,0,0,0,0,0); }
static inline int ca_player_position(int axis)
{ return ca_host(CA_OP_PLAYER,axis,0,0,0,0,0); }
#endif

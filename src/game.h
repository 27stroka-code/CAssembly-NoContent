#pragma once
#include <stddef.h>
#include <stdint.h>

typedef struct { float x, y, z, padding; } Vec;
typedef struct { Vec lo, hi; } Bounds;
typedef struct { Vec at, half, velocity, color; } Box;
typedef struct { Vec at, color; float power; } Light;
enum { MAP_PARAMS=8 };
typedef struct { char name[24]; int32_t value; } MapValue;
typedef struct {
    char id[32];
    int width, height, depth, ceiling, light;
    int count;
    MapValue params[MAP_PARAMS];
} MapSetup;
enum { MOD_BINARY_LIMIT=32768, MOD_MEMORY_SIZE=65536 };
typedef struct {
    uint32_t size, serial;
    uint8_t tick, contact, failed;
    char name[96];
    uint8_t binary[MOD_BINARY_LIMIT], memory[MOD_MEMORY_SIZE];
} ModProgram;
typedef struct {
    Box boxes[12];
    Light lights[4];
    int box_count, light_count;
    MapSetup map;
    int gpu_render;
    ModProgram program;
} Scene;
typedef struct {
    Vec feet, camera;
    float yaw, pitch, fov, lift, gait;
    int third, moving, gi, mirror;
    int crouched;
    float crouch_offset, crouch_velocity;
} Player;

typedef struct {
    unsigned line;
    const char *reason;
    char word[32];
} ModError;

#ifdef FA_MOBILE
enum { QUALITY_COUNT=4, FRAME_MAX_WIDTH=1280, FRAME_MAX_HEIGHT=720 };
#else
enum { QUALITY_COUNT=5, FRAME_MAX_WIDTH=1920, FRAME_MAX_HEIGHT=1080 };
#endif
int width_for(unsigned q);
int height_for(unsigned q);

Vec vec(float x, float y, float z);
Vec add(Vec a, Vec b);
Vec sub(Vec a, Vec b);
Vec scale(Vec a, float factor);
float dot(Vec a, Vec b);
float clampf(float x, float lo, float hi);
void default_map(MapSetup *map);
void scene_init(Scene *scene);
int scene_original_room(const Scene *scene);
void scene_refresh_room_lights(Scene *scene);
void scene_add_room_cubes(Scene *scene);
void player_spawn(Player *player,const Scene *scene);
void scene_init_map(Scene *scene, const MapSetup *map);
Bounds room_bounds(const Scene *scene);
void follow_player_camera(const Scene *scene, Player *player);
enum { MOVE_JUMP=1, MOVE_SPRINT=2, MOVE_CROUCH=4 };
void simulation_step(Scene *scene, Player *player, float forward, float strafe, unsigned controls);
float player_eye_height(const Player *player);
int push_object(Scene *scene, const Player *player);
void render(const Scene *scene, const Player *player, uint32_t *pixels, int width, int height);
enum { UPSCALE_OFF, UPSCALE_SPATIAL, UPSCALE_TEMPORAL, UPSCALE_AUTO };
typedef struct { int mode, scale, sharpen, stream, fps; } RenderOptions;
void render_reset_history(void);
void render_frame(const Scene *scene,const Player *player,uint32_t *pixels,int width,int height,
                  const RenderOptions *options,float previous_ms);
int render_internal_height(void);
int mod_load_binary(Scene *scene, const uint8_t *bytes, size_t size, const char *name, ModError *error);
const char *mod_last_error(void);
void mod_checkpoint(ModProgram *program);
int mod_valid_program(const ModProgram *program);
void mod_step(Scene *scene, const Player *player, float forward, float strafe,
              unsigned controls, const unsigned contacts[12]);
int mod_load_file(Scene *scene, const char *path, ModError *error);
int mod_probe_file(Scene *scene, const char *path, ModError *error);
int fa_slab(const Vec *origin, const Vec *inverse, const Bounds *box, float *entry, float *exit);

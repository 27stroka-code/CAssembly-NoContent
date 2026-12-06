#pragma once
#include "game.h"
#include <stdio.h>

enum { FA_PLAY, FA_BENCH, FA_TEST, FA_WINDOW_TEST, FA_EXIT, FA_BAD };
typedef struct {
    unsigned quality, keys[5];
    int gi, mirror, third, hud, slot;
    float sensitivity, fov;
    char mod[1024];
    int gpu_mod;
    MapSetup map;
    RenderOptions render;

} Options;

FILE *fa_open(const char *path, const char *mode);
void load_options(Options *o);
int save_options(const Options *o);
int menu(Options *o, int windows);
int command_line(Options *o, int argc, char **argv);
int load_session(int slot, Scene *s, Player *p);
int save_session(int slot, const Scene *s, const Player *p);
int generate_scene(const Options *o, const MapSetup *map, Scene *scene, ModError *error);
void describe_generation(FILE *out, const Scene *scene, double milliseconds);


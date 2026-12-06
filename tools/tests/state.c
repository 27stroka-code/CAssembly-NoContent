#include "ca_mod.h"
CA_MOD()

static unsigned steps;

void ca_setup(void) { ca_box_create(0,150,-100,60,60,60); }
void ca_tick(void) {
    ++steps;
    if (steps==10) ca_box_set_velocity(1,0,600,0);
}

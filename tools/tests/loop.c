#include "ca_mod.h"
CA_MOD()

static volatile unsigned counter;
void ca_setup(void) { ca_box_create(0,150,-100,60,60,60); }
void ca_tick(void) {
    ca_box_set_velocity(1,1200,1200,0);
    while (1) ++counter;
}

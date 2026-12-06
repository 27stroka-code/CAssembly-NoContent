#include "ca_mod.h"
CA_MOD()

void ca_setup(void) {
    ca_box_color(ca_box_create(130,80,270,110,150,100),32,84,98);
    ca_box_color(ca_box_create(-240,48,95,122,96,115),137,87,38);
    ca_box_color(ca_box_create(404,42,580,180,84,85),113,117,115);
    ca_light_create(-570,200,685,255,233,200);
}

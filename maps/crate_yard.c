#include "ca_mod.h"
CA_MOD()
void ca_setup(void) {
    int count=ca_map_param("CRATES");
    for (int i=0;i<count;i++) ca_box_create(i*95-520,65,i*45+100,80,120,75);
    if (ca_map_param("EXTRA_LIGHT")) ca_light_create(-440,340,520,255,143,75);
}

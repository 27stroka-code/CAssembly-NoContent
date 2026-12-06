#include "ca_mod.h"
CA_MOD()

static ca_box crate;

void ca_setup(void) {
    crate=ca_box_create(0,150,-100,60,60,60);
}

void ca_contact(void) {
    if (ca_contact_box()==crate && (ca_contact_surfaces()&CA_FLOOR))
        ca_box_set_velocity(crate,ca_box_velocity(crate,0),540,ca_box_velocity(crate,2));
}

void ca_tick(void) {
    const int vertical=ca_box_velocity(crate,1);
    if (vertical>0) ca_box_color(crate,245,150,48);
    if (vertical<0) ca_box_color(crate,40,125,200);
}

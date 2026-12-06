#include "ca_mod.h"
CA_MOD()

void ca_setup(void) {
    ca_box crate=ca_box_create(0,150,-100,60,60,60);
    ca_box_color(crate,245,150,48);
    ca_box_impulse(crate,180,0,0);
}

void ca_contact(void) {
    const ca_box crate=ca_contact_box();
    if (crate!=1 || !(ca_contact_surfaces()&CA_FLOOR)) return;
    ca_box_set_velocity(crate,(int)(ca_box_velocity(crate,0)*.75f),
                        (int)(480.f*.625f),(int)(ca_box_velocity(crate,2)*.75f));
}

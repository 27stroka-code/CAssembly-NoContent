#include "ca_mod.h"
CA_MOD()

typedef struct { float restitution, grip; } Surface;
static const Surface surfaces[]={{.25f,.50f},{.50f,.75f},{.75f,1.f}};
static ca_box crates[3];

void ca_setup(void) {
    for (int i=0;i<3;i++) {
        crates[i]=ca_box_create(i*200-200,150,-100,60,60,60);
        ca_box_impulse(crates[i],180,0,0);
    }
}

void ca_contact(void) {
    if (!(ca_contact_surfaces()&CA_FLOOR)) return;
    const ca_box body=ca_contact_box();
    for (int i=0;i<3;i++) if (crates[i]==body) {
        const Surface *surface=&surfaces[i];
        /* The host reports post-contact velocity. Use the same reference for each box. */
        const int lift=(int)(480.f*surface->restitution);
        const int sideways=(int)(ca_box_velocity(body,0)*surface->grip);
        ca_box_set_velocity(body,sideways,lift,0);
    }
}

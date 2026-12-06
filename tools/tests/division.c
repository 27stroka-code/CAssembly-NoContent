#include "ca_mod.h"
CA_MOD()

static volatile int zero;
static volatile int result;

void ca_setup(void) { ca_box_create(0,150,-100,60,60,60); }
void ca_tick(void) { result=7/zero; }

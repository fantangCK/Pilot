/* Separate client translation unit, using the upstream SDK lookup wrappers. */
#include "../pilot_canvas/shared.h"
#include "pilot_ui.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
static void *host;
int pilot_fx30_canvas_host_v1(int (*active)(void),void (*consume)(void),void (*update)(void *)) {
    return active && consume && update && host;
}
int main(int argc,char **argv) {
    assert(argc==2 && !pilot_shared_canvas());
    host=dlopen(argv[1],RTLD_NOW|RTLD_GLOBAL);
    assert(host && pilot_shared_canvas() && pilot_shared_canvas_ext());
    assert(pilot_canvas_probe()==PILOT_STATUS_DISABLED);
    assert(!pilot_canvas_create(641,480,PILOT_CANVAS_BACKEND_RECT));
    assert(pilot_canvas_commit(NULL)!=PILOT_STATUS_OK);
    PilotStatus (*init)(const PilotApi *)=dlsym(host,"pilot_module_init");
    PilotUiOption *(*get)(size_t *)=dlsym(host,"pilot_fx30_scope_options_v1");
    size_t n=0;
    assert(init && get && !get(&n) && !dlsym(host,"pilot_monitor_bind_opd_v1"));
    PilotApi api={.abi_version=PILOT_ABI_VERSION,.struct_size=sizeof api};
    assert(init(&api)==PILOT_STATUS_OK);
    PilotUiOption *scope=get(&n);
    assert(scope && n==4 && scope->choice_count==5 && !strcmp(scope->label,"OPD Scope"));
    assert(!get(NULL));
    assert(!dlclose(host));
    puts("OK: standalone upstream Canvas client, late binding, absent presenter");
}

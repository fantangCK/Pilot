#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#endif
#include "fx30_scopes.h"
#include "opd_panel.h"
#include "pilot_ui.h"
#include <pthread.h>
#include <time.h>
#include <stdio.h>
#include <string.h>
#if defined(__aarch64__) && defined(__GLIBC__)
__asm__(".symver pthread_create,pthread_create@GLIBC_2.17");
__asm__(".symver dlsym,dlsym@GLIBC_2.17");
__asm__(".symver pthread_mutex_trylock,pthread_mutex_trylock@GLIBC_2.17");
#endif
enum { OPD_SCOPE, OPD_CURVE, OPD_SOURCE, OPD_AA, COUNT };
static const PilotLogApi *meter_log;
static void opd_change(PilotUiOption *,void *);
static const char *const scopes[]={"Off","Luma","RGB Parade","RGB Wave","RGB Hist"};
static const char *const curves[]={"Rec.709","S-Log3"};
static PilotUiOption options[]={
    {.label="OPD Scope",.kind=PILOT_UI_OPT_ENUM,.choices=scopes,.choice_count=5,.on_change=opd_change},
    {.label="OPD Curve",.kind=PILOT_UI_OPT_ENUM,.choices=curves,.choice_count=2,.on_change=opd_change},
    {.label="OPD Source",.kind=PILOT_UI_OPT_ACTION,.action_text="Read",.on_change=opd_change},
    {.label="OPD Anti-Aliasing",.kind=PILOT_UI_OPT_BOOL,.value=1,.on_change=opd_change}
};
_Static_assert(sizeof options/sizeof *options==COUNT,"option mapping");

#include "opd_adapter.inc"

static int scope_ready;
/* Separate options avoid replacing LCDCal's pilot_canvas.so registration. */
__attribute__((visibility("default")))
PilotUiOption *pilot_fx30_scope_options_v1(size_t *count)
{
    if(!count || !scope_ready) return NULL;
    *count=COUNT;
    return options;
}
PilotStatus fx_scope_init(const PilotApi *api)
{
    if(!api || api->abi_version<PILOT_ABI_VERSION || api->struct_size<sizeof *api) return PILOT_STATUS_INVALID_ARGUMENT;
    meter_log=api->log;
    meter_read=(api->feature_flags&PILOT_FEATURE_CP_MEMORY) && api->cp_mem &&
        api->cp_mem->struct_size>=offsetof(PilotCpMemApi,write) ? api->cp_mem->read : NULL;
    /* Keep CP I/O out of the loader. Only Source or a non-Off scope
     * selection may request the first snapshot. */
    scope_ready=1;
    return PILOT_STATUS_OK;
}

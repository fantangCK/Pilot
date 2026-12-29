/* SPDX-License-Identifier: GPL-3.0-only
 * FX30 6.01 thermal port, adapted from fx30-fw-search/pilot (fan and checks).
 * Pilot: https://github.com/Himpq/Pilot — see NOTICE.md and LICENSE.ntc.
 */
#include "../pilot_fx30_thermal.c"
#include <assert.h>

static struct heat_sample msg;
static unsigned half=132;
static int fail;
int osal_valloc_msg_wait(uint32_t route,void **out,unsigned size,int timeout)
{
    assert(route==0x809208d0 && size==16 && timeout==1);
    *out=&msg;return 0;
}
int osal_snd_sync_msg(uint32_t route,void *p)
{
    assert(route==0x809208d0 && p==&msg && msg.id==2 && msg.cmd==0x920111);
    msg.fields[0]=514;msg.fields[1]=half;return fail;
}
int osal_free_msg(uint32_t route,void *p){assert(route==0x809208d0 && p==&msg);return 0;}
int main(void)
{
    PilotUiOption *o=&options[0];
    assert(o->kind==PILOT_UI_OPT_ACTION && !strcmp(o->action_text,"Read"));
    o->on_change(o,NULL); assert(!strcmp(o->action_text,"CMOS 46.0 C"));
    half=133; o->on_change(o,NULL); assert(!strcmp(o->action_text,"CMOS 46.5 C"));
    half=200; o->on_change(o,NULL); assert(!strcmp(o->action_text,"Invalid reading"));
    half=0; o->on_change(o,NULL); assert(!strcmp(o->action_text,"Invalid reading"));
    fail=1; o->on_change(o,NULL); assert(!strcmp(o->action_text,"Unavailable"));
    assert(pilot_module_init(NULL)==PILOT_STATUS_UNSUPPORTED);
    puts("OK: CMOS read, half-degree changes, NTC mismatch and failure");
}

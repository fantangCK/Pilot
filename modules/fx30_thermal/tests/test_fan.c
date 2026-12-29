/* SPDX-License-Identifier: GPL-3.0-only
 * FX30 6.01 thermal port, adapted from fx30-fw-search/pilot (fan and checks).
 * Pilot: https://github.com/Himpq/Pilot — see NOTICE.md and LICENSE.ntc.
 */
#include "../pilot_fx30_thermal.c"
#include <assert.h>
static unsigned char buf[208], reply[64], event[8];
static int mode=2, rec, heat, policy, writes, fail_send, fail_recv, reads, switch_at, queues;
static int dynamic(unsigned op,unsigned group,uintptr_t arg){
    if(op==0x2a){assert(group==0x92);*(uint32_t *)arg=123;queues++;}
    else {assert(op==0x4a && arg==123);queues--;}
    return 0;
}
static int alloc_msg(uint32_t route,void **p,unsigned n,int timeout){
    assert(timeout==1);
    assert((route==0x80920871 && n==208)||(route==0x80920915 && n==8));
    *p=buf;return 0;
}
static int send_msg(uint32_t route,void *p){
    assert(p==buf);
    if(route==0x80920915){if(fail_send)return -1;memcpy(event,p,8);writes++;return 0;}
    assert(buf[32]==0x72 && buf[33]==1 && buf[34]==0x92 && buf[164]==123);
    reads++; if(switch_at==reads)mode=1;
    reply[32]=buf[40];
    switch(buf[40]){case 2: reply[33]=mode;break;case 61: reply[33]=heat;break;
    case 70: reply[33]=rec;break;case 71: reply[33]=policy;break;default:assert(0);}
    return 0;
}
static int receive(uint32_t q,void **p,int t){assert(q==123 && t>0);*p=reply;return fail_recv;}
static int msg_size(void *p){assert(p==reply);return sizeof reply;}
static int release(uint32_t q,void *p){(void)q;(void)p;return 0;}

int main(void){
    PilotUiOption *fan_page=&options[1];
    assert(fan_page->kind==PILOT_UI_OPT_BOOL);
    const struct fan_osal s={dynamic,alloc_msg,send_msg,receive,msg_size,release};
    assert(!strcmp(fan_page[0].label,"Still Fan") && !fan_page[0].value);
    assert(!fan_request(&s,1) && !memcmp(event,"\1\0\0\200\1\3\0\0",8));
    assert(!fan_request(&s,0) && !memcmp(event,"\1\0\0\200\2\0\0\0",8));
    for(policy=1;policy<=3;policy++){
        assert(!fan_request(&s,1) && event[5]==3);
        assert(!fan_request(&s,0) && event[5]==policy);
    }
    assert(fan_request(&s,1));policy=0;
    for(mode=-1;mode<=6;mode++)if(mode!=2)assert(fan_request(&s,1));
    mode=2;rec=1;assert(fan_request(&s,1));rec=0;
    heat=1;assert(fan_request(&s,0));heat=-1;assert(fan_request(&s,1));heat=0;
    fail_recv=1;assert(fan_request(&s,1));fail_recv=0;
    fail_send=1;assert(fan_request(&s,1));fail_send=0;
    switch_at=reads+2;assert(fan_request(&s,1));
    assert(writes==8 && !queues);
    uint32_t controller[60]={0}; fan_state=controller;
    assert(fan_confirmed(0) && !fan_confirmed(1));
    controller[59]=2;controller[1]=7;assert(!fan_confirmed(1));
    controller[0]=7;assert(fan_confirmed(1));
    fan_bus=s;mode=2;fan_page[0].value=1;fan_select(fan_page,NULL);
    assert(fan_requested && fan_page[0].value==1 && writes==9);
    mode=1;fan_page[0].value=0;fan_select(fan_page,NULL);
    assert(fan_requested && fan_page[0].value==1 && writes==9);
    memset(controller,0,sizeof controller);
    mode=2;fan_page[0].value=0;fan_select(fan_page,NULL);
    assert(!fan_requested && !fan_page[0].value && writes==10 && !queues);
    /* Queued != applied: never latch On on a rejected start or Off on a failed stop. */
    fan_page[0].value=1;fan_select(fan_page,NULL);
    assert(!fan_requested && !fan_page[0].value && writes==11);
    controller[59]=2;controller[0]=controller[1]=7;
    fan_page[0].value=1;fan_select(fan_page,NULL);
    fan_page[0].value=0;fan_select(fan_page,NULL);
    assert(fan_requested && fan_page[0].value==1 && writes==13 && !queues);
    puts("OK: single Still Fan switch, UPM GET, fan-only events, mode race and failure gates");
}

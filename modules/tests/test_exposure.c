/* Based on Pilot by Himpq and contributors: https://github.com/Himpq/Pilot */
#define _GNU_SOURCE
#define PILOT_PHOTO_EXPOSURE 1
#include <assert.h>
#include "../precapture/pilot_precapture.c"
#include "photo_fixture.inc"

static unsigned edges,corrupt,busy_field;
static uint64_t press_at,view_at;
static PilotStatus check_log(const char *line)
{
    assert(strstr(line,"S1TEST WATCH ") || (strstr(line,"S1TEST PAIR_RETURNED") && strstr(line,"idle=1")));
    return PILOT_STATUS_OK;
}
static void stock_edge(uintptr_t base,int down)
{
    assert(base==BASE && edges<2 && down==!edges);edges++;
    if(!down) {press_at=0;tact_values[0]=cp_s1=0;}
}
static PilotStatus test_ap(uintptr_t addr,void *out,size_t n)
{
    if(view_at && shot_now()>=view_at) {view_at=0;busy_field=0;values[1]=1;}
    if(press_at && shot_now()>=press_at) tact_values[0]=cp_s1=1;
    for(unsigned i=0;i<sizeof shot_fields/sizeof *shot_fields;i++) {
        if(addr==BASE+shot_fields[i].cell) {
            uint32_t value=(i==0)^(busy_field==i+1);
            assert(n==4);memcpy(out,&value,n);return PILOT_STATUS_OK;
        }
    }
    if(addr-BASE<0x3000000 && n!=20) {
        assert(!fseek(stock,addr-BASE,SEEK_SET) && fread(out,1,n,stock)==n);
        if(addr==BASE+corrupt) ((unsigned char *)out)[0]^=1;
        return PILOT_STATUS_OK;
    }
    return read_ap(addr,out,n);
}
static PilotStatus test_cp(uint64_t addr,void *out,size_t n)
{
    if(addr==0x1547838 && n==24) {memset(out,0,n);return PILOT_STATUS_OK;}
    return read_stage(addr,out,n);
}
static void fake_edge(uintptr_t base,int down)
{
    assert(base==BASE && edges<2 && down==!edges);edges++;
    if(down) {
        /* No condition, including cancellation, may suppress the paired OFF. */
        still_busy=1;values[1]=0;tact_values[1]=1;cp_s2=1;
        pilot_precapture_cancel_v1();
    }
}
int main(void)
{
    ShotWatch w={.begin=100};
    for(unsigned i=0;i<=6000000;i+=100000) assert(shot_step(&w,100+i,FX_PRE_S1)==SHOT_WAIT);
    assert(!w.ready && !w.half);
    assert(shot_step(&w,6100100,0)==SHOT_WAIT);
    assert(shot_step(&w,6200100,FX_PRE_S1)==SHOT_WAIT);
    for(unsigned i=6300100;i<6600100;i+=100000) assert(shot_step(&w,i,0)==SHOT_WAIT);
    assert(shot_step(&w,6600100,0)==SHOT_BASELINE);
    w.ready=w.last;ShotWatch ready=w;
    assert(shot_step(&w,6620100,FX_PRE_S1|FX_PRE_S2)==SHOT_STOP && !strcmp(w.reason,"FULL PRESS"));
    w=ready;assert(shot_step(&w,6620100,FX_PRE_S1)==SHOT_WAIT);
    assert(shot_step(&w,6640100,0)==SHOT_STOP && !strcmp(w.reason,"SHORT HALF"));
    w=ready;assert(shot_step(&w,6600099,FX_PRE_S1)==SHOT_STOP && !strcmp(w.reason,"CLOCK"));
    w=ready;assert(shot_step(&w,6900100,FX_PRE_S1)==SHOT_STOP && !strcmp(w.reason,"POLL GAP"));
    w=ready;assert(shot_step(&w,20000100,FX_PRE_S1)==SHOT_STOP && !strcmp(w.reason,"HALF TIMEOUT"));
    w=(ShotWatch){.begin=100};assert(shot_step(&w,20000100,FX_PRE_S1)==SHOT_STOP && !strcmp(w.reason,"RELEASE TIMEOUT"));
    w=ready;for(unsigned i=6620100;i<6740100;i+=20000) assert(shot_step(&w,i,FX_PRE_S1)==SHOT_WAIT);
    assert(shot_step(&w,6740100,FX_PRE_S1)==SHOT_FIRE);
    assert(shot_step(&w,6760100,FX_PRE_S1)==SHOT_STOP);
    shot_phase=SHOT_FIRING;shot_pulse(BASE,fake_edge);assert(edges==2);
    still_busy=tact_values[1]=cp_s2=0;values[1]=1;
    assert(!pilot_precapture_attach_raw_v1());
    const char *path=getenv("PILOT_PHOTO_STOCK_ELF");
    if(!path || !getenv("PILOT_PHOTO_STOCK_CP")) {puts("S1 state and release OK; stock checks skipped");return 0;}
    stock=fopen(path,"rb");assert(stock);
    static const PilotCpMemApi cp={.struct_size=sizeof cp,.read=test_cp};
    camera=(PilotApi){.struct_size=sizeof camera,.abi_version=PILOT_ABI_VERSION,
        .feature_flags=PILOT_FEATURE_APPFW_MEMORY|PILOT_FEATURE_CP_MEMORY,.memory_read=test_ap,.cp_mem=&cp};
    appfw_base=BASE;burst_values[0]=0;
    FxPhotoLedger l;uint32_t seq[6];
    assert(!shot_check(0,&l,seq));
    assert(shot_check(FX_PRE_S1,&l,seq));
    tact_values[0]=cp_s1=1;assert(!shot_check(FX_PRE_S1,&l,seq));
    burst_values[0]=1;assert(shot_check(FX_PRE_S1,&l,seq));burst_values[0]=0;
    for(busy_field=1;busy_field<=sizeof shot_fields/sizeof *shot_fields;busy_field++) assert(shot_check(FX_PRE_S1,&l,seq));
    busy_field=0;cp_s2=1;assert(shot_check(FX_PRE_S1,&l,seq));cp_s2=0;
    stats[4]=1;assert(shot_check(FX_PRE_S1,&l,seq));stats[4]=0;
    recording=1;assert(shot_check(FX_PRE_S1,&l,seq));recording=0;
    values[3]=1;assert(shot_check(FX_PRE_S1,&l,seq));values[3]=0;
    tact_values[1]=1;assert(shot_check(FX_PRE_S1,&l,seq));tact_values[1]=0;
    corrupt=0x282215c;assert(shot_check(FX_PRE_S1,&l,seq));corrupt=0;
    calls=0;assert(!shot_check(FX_PRE_S1,&l,seq));unsigned reads=calls;
    for(fail_at=1;fail_at<=reads;fail_at++){calls=0;assert(shot_check(FX_PRE_S1,&l,seq));}
    fail_at=0;edges=0;shot_phase=SHOT_WATCH;cp_s1=tact_values[0]=0;
    static const PilotLogApi log_api={.print=check_log};camera.log=&log_api;
    /* Real poll loop using the same saved AP and CP leaves and a stub edge. */
    tact_values[1]=1;assert(!strcmp(shot_run(shot_now(),stock_edge),"FULL PRESS") && !edges);tact_values[1]=0;
    busy_field=1;values[1]=0;view_at=shot_now()+500000;
    press_at=view_at+400000;
    assert(!strcmp(shot_run(shot_now(),stock_edge),"CHECK SD"));
    assert(edges==2 && shot_phase==SHOT_FIRING);
    assert(!strcmp(shot_run(shot_now(),stock_edge),"CANCELLED") && edges==2);
    fclose(stock);puts("S1 state, paired OFF, stock AP / CP checks and interlocks OK");
}

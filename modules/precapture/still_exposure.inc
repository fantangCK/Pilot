/* FX30 6.01 single-shot lab. Based on Pilot by Himpq and contributors
 * https://github.com/Himpq/Pilot — see ../../NOTICE.md and ../../LICENSE.
 * Not a RAW provider. Only the native model owns the sequence and files. */
#include "still_cycle.h"

/* Existing Pre-Capture Status action: confirm twice, never on load or via
 * saved toggle values. Only the UI thread updates action_text. */
static enum { SHOT_OFF,SHOT_WATCH,SHOT_CANCEL,SHOT_FIRING,SHOT_SPENT } shot_phase;
static uint64_t shot_confirm,shot_begin;
static const char *shot_last;
static void shot_cancel_locked(void)
{
    shot_confirm=0;
    if(shot_phase==SHOT_WATCH) shot_phase=SHOT_CANCEL;
}
static uint64_t shot_now(void)
{
    struct timespec ts;
    if(clock_gettime(CLOCK_BOOTTIME,&ts)) return 0;
    return (uint64_t)ts.tv_sec*1000000+ts.tv_nsec/1000;
}
typedef struct {
    uint64_t begin,last,released,ready,half,max_gap;
    const char *reason;
    unsigned keys,waiting_view;
    int done;
} ShotWatch;
enum { SHOT_STOP=-1,SHOT_WAIT,SHOT_FIRE,SHOT_BASELINE };
static int shot_stop(ShotWatch *w,const char *reason)
{
    w->reason=reason;w->done=1;return SHOT_STOP;
}
static int shot_step(ShotWatch *w,uint64_t now,unsigned keys)
{
    if(w->done) return SHOT_STOP;
    w->keys=keys;
    if(!w->begin || now<w->begin || now<=w->last) return shot_stop(w,"CLOCK");
    uint64_t gap=now-(w->last?w->last:w->begin);
    if(gap>w->max_gap) w->max_gap=gap;
    w->last=now;
    if(keys&FX_PRE_S2) return shot_stop(w,"FULL PRESS");
    if(keys && keys!=FX_PRE_S1) return shot_stop(w,"KEYS UNKNOWN");
    if(now-w->begin>=20000000 || (w->ready && now-w->ready>=15000000))
        return shot_stop(w,w->ready?"HALF TIMEOUT":w->waiting_view?"VIEW TIMEOUT":"RELEASE TIMEOUT");
    if(gap>200000) return shot_stop(w,"POLL GAP");
    if(!w->ready) {
        if(keys) {w->released=0;w->waiting_view=0;return SHOT_WAIT;}
        if(!w->released) w->released=now;
        return now-w->released>=300000?SHOT_BASELINE:SHOT_WAIT;
    }
    if(!keys) return w->half?shot_stop(w,"SHORT HALF"):SHOT_WAIT;
    if(!w->half) w->half=now;
    if(now-w->half<120000) return SHOT_WAIT;
    w->done=1;return SHOT_FIRE;
}

/* Live view running, then all idle: timer, bulb timer, interval, bracket,
 * IR delay, mode transition and PC Remote. No global settings are changed. */
static const FxPhotoField shot_fields[]={
    {0x2932470,0x82309cc,{0xd002c760,0x91150000,0x91404000,0x91123000,0xd65f03c0}},
    {0x2930c60,0x822ed90,{0x9002c780,0xd29d0a01,0x91150000,0x8b010000,0xd65f03c0}},
    {0x2930c88,0x822eda0,{0x9002c780,0xd29d0c01,0x91150000,0x8b010000,0xd65f03c0}},
    {0x2930e68,0x822f630,{0x9002c780,0xd29e1e01,0x91150000,0x8b010000,0xd65f03c0}},
    {0x2930f30,0x822f684,{0x9002c780,0xd29e2881,0x91150000,0x8b010000,0xd65f03c0}},
    {0x2947f18,0x8369868,{0xb002c6c0,0x91150000,0x91452400,0x910ca000,0xd65f03c0}},
    {0x2932ec0,0x8230d98,{0xd002c760,0x91150000,0x91404000,0x91216000,0xd65f03c0}},
    {0x2932c40,0x8230cb4,{0xd002c760,0x91150000,0x91404000,0x911dd000,0xd65f03c0}}
};
static int shot_code(void)
{
    /* FNV-1a over complete stock functions and both caller blocks. Build
     * drift guard only; not authentication or permission to use the camera. */
    static const uint32_t spans[][3]={
        {0x27674a0,0x14,0xf6f2f7b7},{0x282215c,0x144,0x2d4c6331},
        {0x2821d24,0x438,0xe7130328},{0x2c36a9c,0xbc,0x1bfcb7be},
        {0x2dcd404,0x138,0x69513c74},{0x1d17a6c,0x24,0xdfdc940e},{0x1d1fb94,0x20,0xc26e54d0}
    };
    unsigned char buf[0x438];
    for(unsigned i=0;i<sizeof spans/sizeof *spans;i++) {
        const uint32_t *s=spans[i];uint32_t hash=2166136261u;
        if(s[1]>sizeof buf || camera.memory_read(appfw_base+s[0],buf,s[1])!=PILOT_STATUS_OK) return 0;
        for(unsigned j=0;j<s[1];j++) hash=(hash^buf[j])*16777619u;
        if(hash!=s[2]) return 0;
    }
    return 1;
}
static int shot_seq(uint32_t out[6])
{
    uint32_t check[6];
    return camera.cp_mem->read(0x1547838,out,sizeof check)==PILOT_STATUS_OK &&
           camera.cp_mem->read(0x1547838,check,sizeof check)==PILOT_STATUS_OK && !memcmp(out,check,sizeof check);
}
static const char *shot_ap(unsigned keys,FxPhotoLedger *ledger)
{
    FxPhotoAp ap;unsigned tact;
    enum { N=sizeof shot_fields/sizeof *shot_fields };
    uint32_t v[N],drive[6],busy[2];
    if(!rec_agrees(0) || !fx_photo_ap_read(&camera,appfw_base,&ap) || !fx_photo_allows(&ap,keys)) return "NOT READY";
    if(!fx_photo_read_fields(&camera,appfw_base,burst_fields,6,drive) || drive[0] || drive[4]!=1 || drive[5]!=2)
        return "USE SINGLE E-SHUTTER";
    static const char *const guard[N]={"LIVE VIEW","TIMER","BULB TIMER","INTERVAL","BRACKET","IR DELAY","MODE CHANGE","PC REMOTE"};
    if(!fx_photo_read_fields(&camera,appfw_base,shot_fields,N,v)) return "GUARD READ";
    for(unsigned i=0;i<N;i++) if(v[i]!=(i==0)) return guard[i];
    if(!fx_photo_read_fields(&camera,appfw_base,stat_fields,2,busy) || busy[0] || busy[1] ||
       !fx_photo_quiet(&camera,appfw_base,ledger)) return "STILL BUSY";
    if(!fx_photo_tact_read(&camera,appfw_base,&tact) || tact!=keys) return "KEY CHANGE";
    return NULL;
}
static const char *shot_check(unsigned keys,FxPhotoLedger *l,uint32_t seq[6])
{
    FxPhotoLedger end;
    const char *why=shot_ap(keys,l);
    if(why) return why;
    if(!shot_code()) return "AP MISMATCH";
    if(!cycle_verified(&camera)) return "CP MISMATCH";
    if(!fx_cp_boundary(&camera,appfw_base,keys)) return keys?"CP HALF VETO":"CP IDLE VETO";
    if(!shot_seq(seq)) return "CP SEQ BUSY";
    why=shot_ap(keys,&end);
    if(why) return why;
    return memcmp(l,&end,sizeof end)?"LEDGER CHANGE":NULL;
}

/* 1d17a6c and 1d1fb94: construct the native one-pointer model handle,
 * execute_cap_seq(bool, CAM_S2_TRIGGER_PC), destroy it. Use the locking
 * wrapper, never issue CP packets, overwrite is_s2_on or synthesize IDs. */
static void shot_edge(uintptr_t base,int down)
{
    typedef void (*Handle)(uintptr_t *);
    typedef void (*Execute)(uintptr_t *,_Bool,uint32_t);
    uintptr_t h=0;
    ((Handle)(base+0x27674a0))(&h);
    ((Execute)(base+0x28221f4))(&h,down!=0,3);
    ((Handle)(base+0x27674b0))(&h);
}
static void shot_pulse(uintptr_t base,void (*edge)(uintptr_t,int))
{
    /* No polling, logging, mutex, or early return between these calls. The
     * queued constructor samples is_s2_on, so immediate OFF can lose ON. */
    edge(base,1);
    const struct timespec hold={0,220000000};
    (void)nanosleep(&hold,NULL);
    edge(base,0);
}
static const char *shot_observe(uint64_t start,const FxPhotoLedger *before,const uint32_t first[6])
{
    /* Post-call observations only; no polling or log I/O can delay OFF. */
    unsigned keys=0,physical=0,unknown=0,pc=0,drained=0,valid=0;
    uint32_t last_seq[6]={0},pair[2]={0};
    uint64_t quiet=0;
    for(unsigned i=0;i<240;i++) {
        uint64_t now=shot_now();
        if(now<start || now-start>7000000) break;
        FxPhotoAp ap;FxPhotoLedger end;
        int contact=fx_photo_tact_read(&camera,appfw_base,&keys);
        if(contact) physical|=!!(keys&FX_PRE_S2);else unknown++;
        int known=fx_photo_ap_read(&camera,appfw_base,&ap);
        if(known) pc|=ap.full && ap.origin==3;
        uint32_t v[2];
        if(fx_photo_read_fields(&camera,appfw_base,stat_fields+2,2,v)) {memcpy(pair,v,sizeof v);valid=1;}
        if(!contact || keys || !known || ap.full || ap.mode!=2 || !rec_agrees(0) ||
           !fx_photo_quiet(&camera,appfw_base,&end)) quiet=0;
        else if(!quiet) quiet=now;
        else if(now-quiet>=600000) {drained=fx_cp_boundary(&camera,appfw_base,0);break;}
        usleep(30000);
    }
    int counts=shot_seq(last_seq);
    char line[320];
    snprintf(line,sizeof line,"S1TEST PAIR_RETURNED start_us=%llu requested_ms=220 post_only=1 cap=%u gaps=%u pc=%u "
             "seq_before=%u/%u/%u seq_valid=%d seq_after=%u/%u/%u raw_before=%u raw_valid=%u raw_after=%u/%u idle=%u",
             (unsigned long long)start,physical,unknown,pc,first[0],first[3],first[5],counts,
             last_seq[0],last_seq[3],last_seq[5],before->alloc,valid,pair[0],pair[1],drained);
    camera.log->print(line);
    return !drained?"CHECK CAMERA":physical||unknown?"CHECK CAP / SD":"CHECK SD";
}
static const char *shot_poll(ShotWatch *w,void (*edge)(uintptr_t,int))
{
    FxPhotoLedger baseline={0};uint32_t first[6]={0};
    for(unsigned i=0;i<1000;i++) {
        usleep(20000);
        pthread_mutex_lock(&lock);
        int watch=shot_phase==SHOT_WATCH;
        pthread_mutex_unlock(&lock);
        if(!watch) return "CANCELLED";
        unsigned keys;
        if(!fx_photo_tact_read(&camera,appfw_base,&keys)) return "KEYS UNKNOWN";
        uint64_t now=shot_now();
        int action=shot_step(w,now,keys);
        if(action==SHOT_STOP) return w->reason;
        if(!rec_agrees(0)) return "NOT STANDBY";
        if(action==SHOT_BASELINE) {
            FxPhotoAp ap;uint32_t live;
            if(!fx_photo_ap_read(&camera,appfw_base,&ap) ||
               !fx_photo_read_fields(&camera,appfw_base,shot_fields,1,&live) || live>1) return "VIEW READ";
            if(ap.mode!=2 || ap.full) return "MODE OR S2";
            w->waiting_view=!live || !ap.allowed;
            if(w->waiting_view) continue;
            const char *why=shot_check(0,&baseline,first);
            if(why) return why;
            w->ready=shot_now();
            if(w->ready<now || w->ready-now>200000) return "STALE PREFLIGHT";
            continue;
        }
        if(action!=SHOT_FIRE) continue;
        FxPhotoLedger current;uint32_t seq[6];
        const char *why=shot_check(FX_PRE_S1,&current,seq);
        if(why) return why;
        if(memcmp(&baseline,&current,sizeof current) || memcmp(first,seq,sizeof first)) return "OTHER SHOT";
        pthread_mutex_lock(&lock);
        uint64_t start=shot_now();
        if(shot_phase!=SHOT_WATCH) why="CANCELLED";
        else if(start<now || start-now>100000) why="STALE CHECK";
        else if(start-w->begin>=20000000 || start-w->ready>=15000000) why="HALF TIMEOUT";
        else shot_phase=SHOT_FIRING;
        pthread_mutex_unlock(&lock);
        if(why) return why;
        shot_pulse(appfw_base,edge);
        return shot_observe(start,&current,seq);
    }
    return "POLL LIMIT";
}
static const char *shot_run(uint64_t begin,void (*edge)(uintptr_t,int))
{
    ShotWatch w={.begin=begin};
    const char *result=shot_poll(&w,edge);
    /* No log I/O in the timing-sensitive watch or between ON and OFF. */
    char line[224];
    snprintf(line,sizeof line,"S1TEST WATCH result=%s elapsed_us=%llu ready_us=%llu half_us=%llu max_gap_us=%llu lock=%u cap=%u",
        result,(unsigned long long)(w.last?w.last-begin:0),
        (unsigned long long)(w.ready>=begin?w.ready-begin:0),
        (unsigned long long)(w.half?w.last-w.half:0),(unsigned long long)w.max_gap,
        !!(w.keys&FX_PRE_S1),!!(w.keys&FX_PRE_S2));
    camera.log->print(line);
    return result;
}
static void *shot_worker(void *arg)
{
    (void)arg;
    const char *why=pthread_setcancelstate(PTHREAD_CANCEL_DISABLE,NULL)?"WORKER ERROR":shot_run(shot_begin,shot_edge);
    char line[100];
    pthread_mutex_lock(&lock);
    int fired=shot_phase==SHOT_FIRING;
    shot_phase=fired?SHOT_SPENT:SHOT_OFF;
    shot_last=why;
    pthread_mutex_unlock(&lock);
    snprintf(line,sizeof line,"S1TEST %s %s",fired?"DONE":"BLOCK",why);
    camera.log->print(line);
    return NULL;
}
static void shot_menu(PilotUiOption *o)
{
    uint64_t now=shot_now();
    const char *text;
    pthread_mutex_lock(&lock);
    if(o==options) o->value=0;
    if(o==options+1) o->value=1;
    if(shot_phase==SHOT_SPENT) text=shot_last;
    else if(shot_phase==SHOT_FIRING) text="WAIT FOR SD";
    else if(shot_phase!=SHOT_OFF) {shot_cancel_locked();text="CANCELLED";}
    else if(o!=options+2 || !now || !appfw_base) {shot_cancel_locked();text="S1 TEST > SD";}
    else if(shot_last) {text=shot_last;shot_last=NULL;}
    else if(!shot_confirm || now<shot_confirm || now-shot_confirm>8000000) {
        shot_confirm=now;text="WRITE SD? OK AGAIN";
    } else if(now-shot_confirm<600000) text="WRITE SD? OK AGAIN";
    else {
        pthread_t tid;
        shot_confirm=0;shot_begin=now;shot_phase=SHOT_WATCH;
        if(pthread_create(&tid,NULL,shot_worker,NULL)) {shot_phase=SHOT_OFF;text="NO WORKER";}
        else {pthread_detach(tid);text="RELEASE & EXIT MENU";}
    }
    options[2].action_text=text;
    pthread_mutex_unlock(&lock);
    if(camera.log && camera.log->print) {
        char line[80];snprintf(line,sizeof line,"S1TEST UI %s",text);camera.log->print(line);
    }
    (void)pilot_ui_show_text(text,1800);
}

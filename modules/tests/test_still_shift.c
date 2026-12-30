#define _GNU_SOURCE
#include <assert.h>
#include <sys/wait.h>
#include "../precapture/pilot_precapture.c"
#include "../precapture/still_shift.c"
#include "../precapture/still_payload.h"

static FxShift q;
static FxRawBatch b;
static FxStillProfile profile={2,1,1,0,1,5,1};
static FxStillPool pool={18,2,4,1};
static uint64_t sid,tick,t;
static FxPreResult sample(unsigned keys)
{
    return pilot_precapture_raw_sample_v1(sid,&profile,&pool,FX_PRE_REQUIRED|keys,++tick,&b);
}
static FxShiftLease lease(unsigned i)
{
    return (FxShiftLease){{15,i,i,900+i},tick,100+i%7,200+i%7};
}
static void arm(void)
{
    assert(sample(0)==FX_PRE_IDLE);
    assert(sample(FX_PRE_S1)==FX_PRE_ARMED);
    t=b.ticket;assert(t && q.ticket==t);
}
static void offer(unsigned i)
{
    assert(sample(FX_PRE_S1)==FX_PRE_ARMED);
    tick+=90909;
    FxShiftLease f=lease(i);
    assert(fx_shift_offer(&q,t,&f,tick,0));
}
static void confirm_transfer(const FxShiftLease *f)
{
    unsigned first=f->frame.exposure%2 ? FX_SHIFT_ENTERED : FX_SHIFT_RETIRED;
    unsigned next=first==FX_SHIFT_ENTERED ? FX_SHIFT_RETIRED : FX_SHIFT_ENTERED;
    unsigned entries=q.entries;
    assert(!fx_shift_ack(&q,t,f,1));
    assert(!fx_shift_confirm(&q,t+1,f,first));
    FxShiftLease wrong=*f;wrong.work++;
    assert(!fx_shift_confirm(&q,t,&wrong,first));
    assert(!fx_shift_confirm(&q,t,f,first|next));
    assert(fx_shift_confirm(&q,t,f,first));
    assert(!fx_shift_confirm(&q,t,f,first));
    assert(!fx_shift_ack(&q,t,f,1) && q.entries==entries);
    assert(!fx_shift_take(&q,t,&wrong));
    assert(fx_shift_confirm(&q,t,f,next));
}
static void consume_shift(unsigned action,unsigned i)
{
    FxShiftLease f;
    assert(fx_shift_take(&q,t,&f)==action);
    assert(f.frame.exposure==i && f.work==100+i%7 && f.raw==200+i%7);
    assert(!fx_shift_take(&q,t,&f)); /* no repeated transfer */
    assert(!fx_shift_ack(&q,t+1,&f,1));
    f.raw++;assert(!fx_shift_ack(&q,t,&f,1));f.raw--;
    if(action==FX_SHIFT_DEVELOP) confirm_transfer(&f);
    else assert(!fx_shift_confirm(&q,t,&f,FX_SHIFT_ENTERED));
    assert(fx_shift_ack(&q,t,&f,1));assert(!fx_shift_ack(&q,t,&f,1));
}
static void copied_window(void)
{
    unsigned char memory[7*64],src[65];
    FxPayloadStore store={0};
    options[1].value=12;change(options+1,NULL);
    arm();assert(b.plan.frames==3);
    assert(!fx_payload_bind(&store,&q,t,memory,sizeof memory-1,64));
    assert(fx_payload_bind(&store,&q,t,memory,sizeof memory,64));
    for(unsigned i=0;i<12;i++) {
        assert(sample(FX_PRE_S1)==FX_PRE_ARMED);tick+=90909;
        FxShiftLease f=lease(i);memset(src,i,sizeof src);
        assert(!fx_payload_stage(&store,&f,tick,src,65));
        if(i==3) { /* cancelled next exposure cannot evict the oldest */
            uint64_t stale=fx_payload_stage(&store,&f,tick,src,64);
            assert(stale && !fx_payload_stage(&store,&f,tick,src,64));
            assert(!fx_payload_confirm(&store,t,stale,&f,tick-1));
            assert(!fx_payload_discard(&store,t+1,stale));
            assert(!fx_payload_confirm(&store,t+1,stale,&f,tick));
            assert(!fx_payload_discard(&store,t,stale+1));
            assert(fx_payload_discard(&store,t,stale));
            assert(q.numbered==3 && q.held==3 && !q.returned);
        }
        uint64_t token=fx_payload_stage(&store,&f,tick,src,64);
        assert(token && !fx_payload_confirm(&store,t,token-1,&f,tick));
        FxShiftLease wrong=f;wrong.frame.capture++;
        assert(!fx_payload_confirm(&store,t,token,&wrong,tick));
        assert(fx_payload_confirm(&store,t,token,&f,tick));
        assert(!fx_payload_confirm(&store,t,token,&f,tick));
        memset(src,0xff,sizeof src);
        if(i>=3) {
            FxPayloadView v;
            assert(fx_payload_take(&store,&v)==FX_SHIFT_RELEASE && !v.data);
            assert(fx_payload_done(&store,&v,1));
        }
    }
    FxShiftLease tail=lease(12);tail.us=++tick;
    uint64_t token=fx_payload_stage(&store,&tail,tick,src,64);
    assert(token && q.numbered==12);
    assert(sample(FX_PRE_S2)==FX_PRE_QUEUED && b.count==3);
    assert(!fx_payload_confirm(&store,t,token,&tail,++tick));
    assert(fx_payload_discard(&store,t,token));
    for(unsigned i=9;i<12;i++) {
        FxPayloadView v;
        assert(fx_payload_take(&store,&v)==FX_SHIFT_DEVELOP && v.size==64);
        for(unsigned j=0;j<64;j++) assert(v.data[j]==i);
        assert(!fx_payload_done(&store,&v,1));
        confirm_transfer(&v.lease);
        assert(fx_payload_done(&store,&v,1) && !fx_payload_done(&store,&v,1));
    }
    assert(sample(0)==FX_PRE_WAIT_RELEASE);
    unsigned n;assert(fx_shift_seal(&q,t,15,12,&n) && n==3);
    pilot_precapture_cancel_v1(); /* no media receipt */
    assert(fx_shift_quiet(&q,t));
    assert(pilot_precapture_raw_drain_v1(sid));
}
/* Full managed path including the AP join; files here are metadata only. */
static void short_window(unsigned choice,unsigned keep)
{
    options[1].value=choice;change(options+1,NULL);
    arm();assert(b.plan.frames==keep && b.plan.requested==keep);
    for(unsigned i=0;i<12;i++) {
        offer(i);
        if(i>=keep) consume_shift(FX_SHIFT_RELEASE,i-keep);
    }
    assert(sample(FX_PRE_S2)==FX_PRE_QUEUED && b.count==keep);
    FxRawRecord record[3];FxRawFile files[6];
    for(unsigned j=0;j<keep;j++) {
        unsigned i=12-keep+j;
        assert(b.frames[j].id==i+1 && b.frames[j].us<b.trigger_us);
        consume_shift(FX_SHIFT_DEVELOP,i);
        record[j]=(FxRawRecord){lease(i).frame,15,900+i,15,900+i,i,1,500+i,1};
        files[j*2]=(FxRawFile){1,500+i,2,1};files[j*2+1]=(FxRawFile){1,500+i,1,1};
    }
    unsigned n;
    assert(sample(0)==FX_PRE_WAIT_RELEASE);
    assert(fx_shift_seal(&q,t,15,12,&n) && n==keep);
    assert(pilot_precapture_native_finish_v1(sid,t,record,keep,files,keep*2,++tick));
    assert(saved==keep && !pilot_precapture_raw_drain_v1(sid));
    assert(fx_shift_quiet(&q,t) && pilot_precapture_raw_drain_v1(sid));
    arm();FxShiftLease a=lease(0),tmp;
    tick+=50;assert(fx_shift_offer(&q,t,&a,tick,1));
    assert(sample(0)==FX_PRE_REJECTED);
    assert(!fx_shift_ready(&q,t,&a,a.us)); /* before acceptance, even when cancelled */
    assert(!fx_shift_take(&q,t,&tmp));
    assert(fx_shift_ready(&q,t,&a,++tick));consume_shift(FX_SHIFT_RELEASE,0);
    assert(fx_shift_quiet(&q,t) && pilot_precapture_raw_drain_v1(sid));
}
static unsigned requests[FX_RAW_END+1];
static int start_rc=1,commit_rc=1,idle_rc=1,end_rc=1;
static int source(void *user,FxRawOp op,const FxRawBatch *batch)
{
    FxShiftLease tmp;
    assert(user==&q && batch->ticket==q.ticket);
    assert(!fx_shift_take(&q,q.ticket,&tmp)); /* no dispatch inside command */
    ++requests[op];
    switch(op) {
    case FX_RAW_BEGIN: assert(!batch->count && batch->plan.frames<q.capacity);return start_rc;
    case FX_RAW_SUBMIT: assert(batch->count && batch->trigger_us);return commit_rc;
    case FX_RAW_END: assert(!q.ended);return end_rc;
    case FX_RAW_ABORT: return 1;
    case FX_RAW_IDLE: return idle_rc;
    default: assert(0);return -1;
    }
}
static void managed(void)
{
    assert(!pilot_precapture_shift_attach_v1(&q,sizeof q,7,NULL,&q));
    assert(!pilot_precapture_shift_attach_v1(&q,sizeof q-1,7,source,&q));
    assert(!pilot_precapture_shift_attach_v1(&q,sizeof q,1,source,&q));
    sid=pilot_precapture_shift_attach_v1(&q,sizeof q,7,source,&q);assert(sid);
    assert(!pilot_precapture_shift_attach_v1(&q,sizeof q,7,source,&q));
    options[0].value=1;change(options,NULL);
    options[1].value=10;change(options+1,NULL); /* exact 10 not available */
    assert(sample(0)==FX_PRE_REJECTED && !requests[FX_RAW_BEGIN]);
    options[1].value=1;change(options+1,NULL);
    pool.pool_units=16; /* fewer than the declared seven usable leases */
    assert(sample(0)==FX_PRE_REJECTED);pool.pool_units=18;
    start_rc=0;assert(sample(0)==FX_PRE_IDLE && sample(FX_PRE_S1)==FX_PRE_REJECTED);
    assert(!q.ticket && !requests[FX_RAW_ABORT]);start_rc=1;
    arm();assert(b.plan.requested==22 && b.plan.frames==6);
    offer(0);assert(requests[FX_RAW_BEGIN]==2);
    assert(sample(0)==FX_PRE_REJECTED && requests[FX_RAW_ABORT]==1);
    consume_shift(FX_SHIFT_RELEASE,0);assert(fx_shift_quiet(&q,t));
    idle_rc=0;assert(!pilot_precapture_raw_drain_v1(sid) && q.ticket==t);
    idle_rc=1;assert(pilot_precapture_raw_drain_v1(sid));
    arm();offer(0);commit_rc=0;
    assert(sample(FX_PRE_S2)==FX_PRE_REJECTED && requests[FX_RAW_ABORT]==2);
    consume_shift(FX_SHIFT_RELEASE,0);assert(fx_shift_quiet(&q,t));
    assert(pilot_precapture_raw_drain_v1(sid));commit_rc=1;
    arm();offer(0);assert(sample(FX_PRE_S2)==FX_PRE_QUEUED);
    FxRawRecord r={lease(0).frame,15,900,15,900,0,1,500,1};
    FxRawFile pair[]={{1,500,2,1},{1,500,1,1}};
    assert(!pilot_precapture_native_finish_v1(sid,t,&r,1,pair,2,++tick) && writing && !saved);
    consume_shift(FX_SHIFT_DEVELOP,0);
    assert(!pilot_precapture_native_finish_v1(sid,t,&r,1,pair,2,++tick) && writing);
    unsigned n;assert(!fx_shift_seal(&q,t,15,1,&n));
    assert(sample(FX_PRE_S2)==FX_PRE_WAIT_RELEASE && !requests[FX_RAW_END]);
    assert(sample(FX_PRE_S1)==FX_PRE_WAIT_RELEASE && requests[FX_RAW_END]==1);
    assert(sample(0)==FX_PRE_WAIT_RELEASE && requests[FX_RAW_END]==1);
    assert(fx_shift_seal(&q,t,15,1,&n) && n==1);
    assert(pilot_precapture_native_finish_v1(sid,t,&r,1,pair,2,++tick) && saved==1);
    assert(fx_shift_quiet(&q,t) && pilot_precapture_raw_drain_v1(sid));
    assert(requests[FX_RAW_SUBMIT]==2 && requests[FX_RAW_ABORT]==2);
    arm();offer(0);assert(sample(FX_PRE_S2)==FX_PRE_QUEUED);
    pilot_precapture_cancel_v1();assert(!pilot_precapture_raw_drain_v1(sid));
    assert(requests[FX_RAW_END]==2 && requests[FX_RAW_ABORT]==2);
    consume_shift(FX_SHIFT_DEVELOP,0);assert(fx_shift_seal(&q,t,15,1,&n));
    assert(fx_shift_quiet(&q,t) && pilot_precapture_raw_drain_v1(sid));
    assert(pilot_precapture_detach_v1(sid));
    q=(FxShift){0};
}
/* Quarantine is intentionally terminal. Isolate each failed ticket instead
 * of clearing live ownership under the controller. */
static void uncertain(FxRawOp fault)
{
    pid_t child=fork();assert(child>=0);
    if(child) {
        int status;assert(waitpid(child,&status,0)==child && WIFEXITED(status) && !WEXITSTATUS(status));
        return;
    }
    sid=pilot_precapture_shift_attach_v1(&q,sizeof q,7,source,&q);assert(sid);
    options[0].value=1;change(options,NULL);
    if(fault==FX_RAW_BEGIN) {
        start_rc=-1;
        assert(sample(0)==FX_PRE_IDLE && sample(FX_PRE_S1)==FX_PRE_REJECTED);
    } else {
        arm();offer(0);
        if(fault==FX_RAW_SUBMIT) {
            commit_rc=-1;assert(sample(FX_PRE_S2)==FX_PRE_REJECTED);
        } else {
            assert(sample(FX_PRE_S2)==FX_PRE_QUEUED);
            end_rc=-1;assert(sample(0)==FX_PRE_REJECTED);
        }
    }
    FxShiftLease f;
    assert(!fx_shift_take(&q,q.ticket,&f) && !fx_shift_quiet(&q,q.ticket));
    assert(!pilot_precapture_raw_drain_v1(sid) && !pilot_precapture_detach_v1(sid));
    assert(sample(0)==FX_PRE_REJECTED && !requests[FX_RAW_ABORT]);
    assert(requests[FX_RAW_BEGIN]==1 && requests[FX_RAW_SUBMIT]==(fault!=FX_RAW_BEGIN));
    assert(requests[FX_RAW_END]==(fault!=FX_RAW_BEGIN));
    _exit(0);
}
int main(void)
{
    uncertain(FX_RAW_BEGIN);uncertain(FX_RAW_SUBMIT);uncertain(FX_RAW_END);
    managed();
    FxRawBatch begin={.ticket=1,.plan={5,5,4}};
    q.capacity=5;assert(!fx_shift_io(&q,FX_RAW_BEGIN,&begin)); /* no eviction headroom */
    q.capacity=7; /* verified usable leases, excluding pipeline reserve */
    sid=pilot_precapture_shift_attach_v1(&q,sizeof q,7,source,&q);assert(sid);
    options[0].value=1;change(options,NULL);
    copied_window();
    short_window(11,1);short_window(12,3);
    options[1].value=9;change(options+1,NULL);
    arm();offer(0);offer(1);
    assert(sample(0)==FX_PRE_REJECTED);
    assert(!pilot_precapture_raw_drain_v1(sid));
    consume_shift(FX_SHIFT_RELEASE,0);consume_shift(FX_SHIFT_RELEASE,1);
    assert(!pilot_precapture_raw_drain_v1(sid)); /* no independent idle proof */
    assert(fx_shift_quiet(&q,t));assert(pilot_precapture_raw_drain_v1(sid));
    arm();
    for(unsigned i=0;i<40;i++) {
        offer(i);
        if(i>=5) consume_shift(FX_SHIFT_RELEASE,i-5);
    }
    FxShiftLease tmp;
    assert(!fx_shift_take(&q,t,&tmp)); /* never emit from S1 */
    assert(sample(FX_PRE_S1)==FX_PRE_ARMED && b.count==5);
    FxRawBatch wrong=b;wrong.trigger_us=tick+1;
    wrong.frames[4].us--; /* stale tail, no partial transfer */
    assert(!fx_shift_io(&q,FX_RAW_SUBMIT,&wrong));
    assert(sample(FX_PRE_S1|FX_PRE_S2)==FX_PRE_QUEUED && b.count==5);
    assert(!fx_shift_io(&q,FX_RAW_SUBMIT,&b));
    uint32_t n=99;
    assert(!fx_shift_seal(&q,t,15,40,&n) && n==0);
    FxShiftLease f=lease(40);
    assert(!fx_shift_follow(&q,t,&f.frame));
    assert(!fx_shift_review(&q,t,15,34,&n));
    for(unsigned i=35;i<40;i++) {
        assert(!fx_shift_review(&q,t,15,i,&n));
        consume_shift(FX_SHIFT_DEVELOP,i);
        assert(fx_shift_review(&q,t,15,i,&n) && n==i-35);
    }
    for(unsigned i=40;i<43;i++) {
        f=lease(i);assert(fx_shift_follow(&q,t,&f.frame));
        assert(!fx_shift_follow(&q,t,&f.frame));
    }
    assert(!fx_shift_quiet(&q,t));
    assert(sample(0)==FX_PRE_WAIT_RELEASE);
    assert(!fx_shift_seal(&q,t,35,43,&n));assert(!fx_shift_seal(&q,t,15,40,&n));
    assert(fx_shift_seal(&q,t,15,43,&n) && n==8);
    printf("shift: 43 numbered = %u returned + %u admitted (5 pre + 3 post)\n",q.returned,n);
    assert(fx_shift_review(&q,t,15,42,&n) && n==7);
    assert(!fx_shift_review(&q,t,35,42,&n));
    assert(!fx_shift_seal(&q,t,15,43,&n));assert(!fx_shift_follow(&q,t,&f.frame));
    pilot_precapture_cancel_v1(); /* submitted; must never return those leases */
    assert(fx_shift_quiet(&q,t));assert(pilot_precapture_raw_drain_v1(sid));
    arm();offer(0);
    tick++;f=lease(1);f.raw=200; /* alias a live RAW */
    assert(!fx_shift_offer(&q,t,&f,tick,0));
    consume_shift(FX_SHIFT_RELEASE,0);assert(fx_shift_quiet(&q,t));
    assert(pilot_precapture_raw_drain_v1(sid));
    arm();offer(0);offer(1);
    assert(pilot_precapture_raw_sample_v1(sid,&profile,&pool,FX_PRE_REQUIRED|FX_PRE_S2,tick,&b)==FX_PRE_QUEUED);
    consume_shift(FX_SHIFT_RELEASE,1);consume_shift(FX_SHIFT_DEVELOP,0);
    f=lease(2);assert(fx_shift_follow(&q,t,&f.frame));
    assert(!fx_shift_review(&q,t,15,1,&n));assert(fx_shift_review(&q,t,15,2,&n) && n==1);
    assert(sample(0)==FX_PRE_WAIT_RELEASE);
    assert(fx_shift_seal(&q,t,15,3,&n) && n==2);
    pilot_precapture_cancel_v1();assert(fx_shift_quiet(&q,t));assert(pilot_precapture_raw_drain_v1(sid));
    /* A slow release cannot be charged against the pipeline reserve, even
     * if the AP's logical retention list already removed three entries. */
    arm();for(unsigned i=0;i<7;i++) offer(i);
    tick++;f=lease(7);f.raw=9000;f.work=9001;
    assert(!fx_shift_offer(&q,t,&f,tick,0));
    for(unsigned i=0;i<7;i++) consume_shift(FX_SHIFT_RELEASE,i);
    assert(fx_shift_quiet(&q,t));assert(pilot_precapture_raw_drain_v1(sid));
    /* Both exposures precede S2. Read completions are allowed to overtake
     * each other, but neither development nor recycling can overtake a read. */
    arm();tick++;FxShiftLease a=lease(0);assert(fx_shift_offer(&q,t,&a,tick,1));
    tick++;FxShiftLease z=lease(1);assert(fx_shift_offer(&q,t,&z,tick,1));
    assert(sample(FX_PRE_S2)==FX_PRE_WAIT_READ);uint64_t edge=tick;
    assert(!fx_shift_accepting(&q,t));
    assert(!fx_shift_take(&q,t,&tmp));
    tmp=z;tmp.frame.capture++;assert(!fx_shift_ready(&q,t,&tmp,++tick));
    tmp=z;tmp.work++;assert(!fx_shift_ready(&q,t,&tmp,++tick));
    assert(!fx_shift_ready(&q,t-1,&z,++tick));
    assert(fx_shift_ready(&q,t,&z,++tick));assert(!fx_shift_ready(&q,t,&z,++tick));
    unsigned ends=requests[FX_RAW_END];
    assert(sample(0)==FX_PRE_WAIT_READ && !fx_shift_take(&q,t,&tmp));
    assert(requests[FX_RAW_END]==ends+1);
    assert(fx_shift_ready(&q,t,&a,++tick));
    assert(sample(0)==FX_PRE_QUEUED && b.count==2 && b.trigger_us==edge);
    assert(requests[FX_RAW_END]==ends+1);
    consume_shift(FX_SHIFT_DEVELOP,0);consume_shift(FX_SHIFT_DEVELOP,1);
    assert(fx_shift_seal(&q,t,15,2,&n) && n==2);pilot_precapture_cancel_v1();
    assert(fx_shift_quiet(&q,t));assert(pilot_precapture_raw_drain_v1(sid));
    /* Cancellation before the read finishes must not return the slot early. */
    arm();tick++;a=lease(0);assert(fx_shift_offer(&q,t,&a,tick,1));
    assert(sample(0)==FX_PRE_REJECTED && !fx_shift_take(&q,t,&tmp));
    assert(!fx_shift_quiet(&q,t));assert(fx_shift_ready(&q,t,&a,++tick));
    consume_shift(FX_SHIFT_RELEASE,0);assert(fx_shift_quiet(&q,t));
    assert(pilot_precapture_raw_drain_v1(sid));
    /* A pending eviction still consumes its slot even after rolling over.
     * Late completion cannot become an extra submitted exposure. */
    arm();tick++;a=lease(0);assert(fx_shift_offer(&q,t,&a,tick,1));
    for(unsigned i=1;i<=5;i++) offer(i);
    assert(!fx_shift_take(&q,t,&tmp));assert(fx_shift_ready(&q,t,&a,++tick));
    consume_shift(FX_SHIFT_RELEASE,0);
    assert(sample(FX_PRE_S2)==FX_PRE_QUEUED && b.count==5 && b.frames[0].id==2);
    for(unsigned i=1;i<=5;i++) consume_shift(FX_SHIFT_DEVELOP,i);
    assert(sample(0)==FX_PRE_WAIT_RELEASE);
    assert(fx_shift_seal(&q,t,15,6,&n) && n==5);pilot_precapture_cancel_v1();
    assert(fx_shift_quiet(&q,t));assert(pilot_precapture_raw_drain_v1(sid));
    /* A late completion after the edge deadline only allows reclamation. */
    arm();tick++;a=lease(0);assert(fx_shift_offer(&q,t,&a,tick,1));
    assert(sample(FX_PRE_S2)==FX_PRE_WAIT_READ);tick+=500001;
    assert(!fx_shift_ready(&q,t,&a,tick));consume_shift(FX_SHIFT_RELEASE,0);
    assert(fx_shift_quiet(&q,t));assert(pilot_precapture_raw_drain_v1(sid));
    arm();offer(0);assert(sample(FX_PRE_S2)==FX_PRE_QUEUED);
    assert(fx_shift_take(&q,t,&f)==FX_SHIFT_DEVELOP);
    assert(fx_shift_confirm(&q,t,&f,FX_SHIFT_ENTERED));
    assert(!fx_shift_ack(&q,t,&f,0));
    assert(!fx_shift_confirm(&q,t,&f,FX_SHIFT_RETIRED)); /* uncertain entry, never retry or recycle */
    assert(!fx_shift_ack(&q,t,&f,1));assert(!fx_shift_take(&q,t,&f));
    assert(!fx_shift_quiet(&q,t));assert(!fx_shift_seal(&q,t,15,1,&n));
    puts("OK: managed shift commands, rollover, transfer and receipt gates (host fixture)");
}

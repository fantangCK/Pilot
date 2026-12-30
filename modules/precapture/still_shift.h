#pragma once
#include "still_raw.h"

/* Local to the owner of the native work, never an AP/CP wire structure.
 * The provider must already own an exclusive Mode 1 main exposure lease.
 * work is a nonzero provider lease token, not a pointer or a refcount.
 * raw is the distinct primary slot handle (-1 invalid). The lease includes
 * all auxiliary ownership needed for development or full cancellation. */
typedef struct {
    FxRawIdentity frame;
    uint64_t us;
    uint32_t work,raw;
} FxShiftLease;

enum { FX_SHIFT_RELEASE=1, FX_SHIFT_DEVELOP=2, FX_SHIFT_SLOTS=33 };
typedef struct {
    unsigned capacity; /* fixed usable slots, excluding pipeline reserve; > plan.frames */
    uint64_t session;
    FxRawIo command;
    void *context;
    unsigned commanding,frozen,sealed,ended;
    FxShiftLease offer; /* private snapshot for synchronous HOLD only */
    unsigned offering,reading;
    uint64_t ticket,last_ticket,last_us,offer_us;
    uint32_t sequence,numbered,returned,entries;
    uint32_t first,selected,post_start; /* original ContID ranges, never rewritten */
    unsigned phase,limit,held,flight,confirmed;
    struct { FxShiftLease lease; uint64_t accepted_us; unsigned state,pending; } slots[FX_SHIFT_SLOTS];
} FxShift;

/* Same-process driver, one zeroed queue per attachment. On BEGIN request
 * real still capture; SUBMIT ends pre-roll and authorizes FIFO handoff, NOT
 * a second submission or shutter release. END stops the logical shutter
 * on physical S2-up, possibly BEFORE SUBMIT while reads finish. ABORT
 * stops an unsubmitted producer (unless already ended); the FIFO
 * returns each acquired lease. IDLE polls independent native quiescence.
 * END must not release work. It is still owed after uncertain SUBMIT, but
 * must not repeat a failed stop. Unknown BEGIN requires driver recovery.
 * No callbacks into the queue during a command. Return codes as FxRawIo.
 * Keep queue, driver and module alive until drain and detach both succeed. */
FX_PUBLIC uint64_t pilot_precapture_shift_attach_v1(FxShift *q,size_t size,unsigned capacity,
                                                     FxRawIo command,void *context);
/* Internal AP binding; not exported by the DSO. */
uint64_t fx_raw_attach_shift(FxShift *q,FxRawIo io);

/* One serialized owner, initially zeroed. No LV or multiple producers.
 * Use the binding below for both completed and in-progress main reads.
 * HOLD=1 takes ownership; refusal leaves the offer with its source. DROP
 * schedules retirement but the slot remains occupied until positive ack.
 * SUBMIT transfers all selected leases to the local FIFO in one operation. */
FX_PUBLIC int fx_shift_accepting(const FxShift *q,uint64_t ticket);
int fx_shift_io(void *user,FxRawOp op,const FxRawBatch *batch);
/* One outstanding job. Ack RELEASE only after reclamation, DEVELOP only
 * after confirmed entry and ownership transfer. Uncertainty quarantines. */
FX_PUBLIC unsigned fx_shift_take(FxShift *q,uint64_t ticket,FxShiftLease *out);
/* Separate positive callbacks, not enqueue results. ACCEPTED by development
 * and RETIRED from the previous stage may arrive in either order. */
enum { FX_SHIFT_ENTERED=1, FX_SHIFT_RETIRED=2 };
FX_PUBLIC int fx_shift_confirm(FxShift *q,uint64_t ticket,const FxShiftLease *lease,unsigned event);
FX_PUBLIC int fx_shift_ack(FxShift *q,uint64_t ticket,const FxShiftLease *lease,int success);
/* Report each subsequent confirmed ordinary entry in order, then the
 * original final count. The result is a grouping target, not a receipt. */
FX_PUBLIC int fx_shift_follow(FxShift *q,uint64_t ticket,const FxRawIdentity *entry);
/* Translate a confirmed entry's original ContID into the dense review group.
 * Only a lookup, not authorization to emit a notification or recycle a frame. */
FX_PUBLIC int fx_shift_review(const FxShift *q,uint64_t ticket,uint32_t sequence,uint32_t cont,uint32_t *index);
FX_PUBLIC int fx_shift_seal(FxShift *q,uint64_t ticket,uint32_t sequence,uint32_t total,uint32_t *target);
/* Call only with independent proof of end-of-capture, no remaining native
 * references and no outstanding media activity. Empty FIFO alone is not it. */
FX_PUBLIC int fx_shift_quiet(FxShift *q,uint64_t ticket);

/* Same-process binding. Unused on a freestanding build. Never send the queue
 * or its handles over the wire. Reinitialize only after drain and detach. */
static inline uint64_t fx_shift_attach(FxShift *q)
{
    if(!q || q->session || !q->capacity || q->capacity>FX_SHIFT_SLOTS) return 0;
    return q->session=pilot_precapture_attach_raw_io_v1(fx_shift_io,q);
}
static inline int fx_shift_same(const FxShiftLease *a,const FxShiftLease *b)
{
    return a->work==b->work && a->raw==b->raw && a->us==b->us &&
           a->frame.sequence==b->frame.sequence && a->frame.exposure==b->frame.exposure &&
           a->frame.cont==b->frame.cont && a->frame.capture==b->frame.capture;
}
/* Return ownership, not selection. Even if cancellation races a successful
 * HOLD, only the queue may return that lease. No speculative exposures. */
static inline int fx_shift_offer(FxShift *q,uint64_t ticket,const FxShiftLease *lease,
                                 uint64_t delivered,unsigned reading)
{
    if(!fx_shift_accepting(q,ticket) || !q->session || !lease || reading>1) return 0;
    uint32_t before=q->numbered;
    q->offer=*lease;q->offer_us=delivered;q->reading=reading;q->offering=1;
    if(reading) pilot_precapture_native_exposed_v1(q->session,ticket,&q->offer.frame,q->offer.us,delivered);
    else pilot_precapture_native_frame_v1(q->session,ticket,&q->offer.frame,q->offer.us,delivered);
    q->offering=0;
    return q->numbered!=before;
}
/* Only after the producer has finished using the exact slot. Completion of
 * an evicted read unlocks reclamation only, never resurrects the exposure. */
static inline int fx_shift_ready(FxShift *q,uint64_t ticket,const FxShiftLease *lease,uint64_t delivered)
{
    if(!q || q->commanding || !q->session || !ticket || ticket!=q->ticket || !lease || delivered<lease->us) return 0;
    for(unsigned i=0;i<q->capacity;i++) {
        if(!q->slots[i].pending || delivered<q->slots[i].accepted_us ||
           !fx_shift_same(&q->slots[i].lease,lease)) continue;
        q->slots[i].pending=0;
        if(q->slots[i].state==FX_SHIFT_RELEASE) return 1;
        return pilot_precapture_native_ready_v1(q->session,ticket,&lease->frame,delivered);
    }
    return 0;
}

static pthread_mutex_t opd_lock=PTHREAD_MUTEX_INITIALIZER;
static struct {
    int bound,mode,curve;
    unsigned cols,rows;
    uint32_t sequence;
} opd;
#include "fx30_meter.inc"

static void opd_log(const char *message)
{
    if(meter_log && meter_log->print) meter_log->print(message);
}

#include "scope_layer.h"
/* Only opd_delivery owns the lease. No direct LCD or legacy menu fallback. */
static const FxScopeLayer *canvas;
static uint64_t opd_layer;
static int scope_aa=1; /* Session preference, protected by opd_delivery. */
static const char *opd_acquire(void)
{
    if(opd_layer) return NULL;
    canvas=fx_scope_layer();
    if(!canvas) return "Canvas unavailable";
    if(canvas->abi!=FX_CANVAS_ABI || !canvas->create || !canvas->blit || !canvas->destroy)
        return "Canvas version mismatch";
    uint64_t next=canvas->create();
    if(next==FX_CANVAS_RENEW) return "Canvas version mismatch";
    opd_layer=next;
    return opd_layer ? NULL : "Canvas busy or LCD unavailable";
}
static const char waiting_lcd[]="OPD waiting for LCD";
static const char *opd_present(int draw)
{
    if(draw) {
        int existing=opd_layer!=0;
        const char *error=opd_acquire();
        if(error) return error;
        int ok=fx_scope_draw(opd_layer,&delivery_scope,opd.mode,opd.curve,scope_aa);
        if(ok==1) return NULL;
        /* A menu switch can race LCD detach or renewal. Keep the old
         * lease so the worker can see RENEW and sample the new host.
         * A zero receipt alone is normal; only defer after a failed blit. */
        if(existing && canvas->tick) {
            uint64_t tick=canvas->tick(opd_layer);
            if(!tick || tick==FX_CANVAS_RENEW) return waiting_lcd;
        }
    }
    if(opd_layer && !canvas->destroy(opd_layer))
        return draw ? "Canvas rejected; clear failed" : "Canvas clear failed";
    opd_layer=0;
    return draw ? "Canvas rejected" : NULL;
}

#include "opd_live.inc"

int fx_scope_bind_opd_v1(int available)
{
    pthread_mutex_lock(&opd_delivery);
    opd_live_stop();
    pthread_mutex_lock(&opd_lock);
    int clear=!opd.bound && opd.mode!=OPD_OFF;
    memset(&opd,0,sizeof opd);
    snapshot.valid=0;
    opd.bound=available==1;
    options[OPD_SCOPE].value=options[OPD_CURVE].value=0;
    options[OPD_SOURCE].action_text="Read";
    pthread_mutex_unlock(&opd_lock);
    if(clear) {
        const char *error=opd_present(0);
        opd_log(error ? error : "OPD panel cleared: source reset");
    }
    pthread_mutex_unlock(&opd_delivery);
    return available==1;
}

int fx_scope_opd_source_v1(void)
{
    pthread_mutex_lock(&opd_lock);
    int received=opd.sequence!=0 || snapshot.valid;
    pthread_mutex_unlock(&opd_lock);
    return received;
}

static void opd_change(PilotUiOption *o,void *unused)
{
    (void)unused;
    pthread_mutex_lock(&opd_delivery);
    if(o==options+OPD_AA) {
        /* Repaint only the last delivery. Never acquire a layer, read CP,
         * reset the curve or restart a parked worker for a display toggle. */
        o->value=scope_aa=!!o->value;
        if(opd_layer && opd.mode!=OPD_OFF && snapshot.valid)
            (void)fx_scope_draw(opd_layer,&delivery_scope,opd.mode,opd.curve,scope_aa);
        pthread_mutex_unlock(&opd_delivery);
        return;
    }
    opd_live_stop();
    pthread_mutex_lock(&opd_lock);
    int scope=o==options+OPD_SCOPE,source=o==options+OPD_SOURCE;
    int invalid=!source && (o->value<0 || (size_t)o->value>=o->choice_count);
    int off=scope && o->value==OPD_OFF;
    int capture=!opd.bound && meter_read && (source || (scope && !invalid && !off && !snapshot.valid));
    if(capture) {
        /* Never expose a buffer the sampler can update to the menu. */
        static char manual[48];
        snprintf(manual,sizeof manual,"%s",meter_capture_into(&snapshot));
        options[OPD_SOURCE].action_text=manual;
    }
    const char *missing=(opd.sequence || snapshot.valid) ? NULL : opd.bound ? "Waiting for OPD" :
        capture ? options[OPD_SOURCE].action_text : meter_read ? "Select OPD Scope" : "No OPD source";
    if(source && !capture) o->action_text=missing ? missing : "OPD received";
    if(invalid || (capture && missing)) {
        options[OPD_SCOPE].value=opd.mode=OPD_OFF;
        options[OPD_CURVE].value=opd.curve=METER_709;
    } else if(!source) {
        if(missing) o->value=0;
        if(scope) opd.mode=o->value;
        else opd.curve=o->value;
    }

    /* Render while holding the snapshot lock; never call the menu or log
     * service under it. opd_delivery fences mode changes and live submissions. */
    int draw=snapshot.valid && opd.mode!=OPD_OFF;
    if(draw && !meter_render_locked(NULL,1)) {
        draw=snapshot.valid=0;
        options[OPD_SCOPE].value=opd.mode=OPD_OFF;
        missing=options[OPD_SOURCE].action_text="OPD render failed";
    }
    int mode=opd.mode;
    char sample[64],details[64],result[128];
    if(capture) snprintf(sample,sizeof sample,"OPD %ssnapshot: %s",scope ? "auto " : "",options[OPD_SOURCE].action_text);
    if(draw) snprintf(details,sizeof details,"%s / %s: %s",scopes[mode],curves[opd.curve],snapshot.status);
    pthread_mutex_unlock(&opd_lock);

    if(capture && draw) opd_log(sample);
    const char *message=NULL;
    int logged=0;
    if(draw) {
        const char *error=opd_present(1);
        snprintf(result,sizeof result,"%s: %s",error ? error : "OPD panel accepted",details);
        if(error==waiting_lcd) {
            if(!opd_live_start()) {
                error=opd_present(0);
                snprintf(result,sizeof result,"%s",error ? error : "OPD worker unavailable");
            }
        } else if(!error) {
            opd_log(result);
            logged=1;
            if(opd_live_start()) snprintf(result,sizeof result,"OPD %s / %s",scopes[mode],curves[opd.curve]);
            else snprintf(result,sizeof result,"OPD Snapshot: %s",details);
        }
        message=result;
    } else if(off || invalid || missing) {
        const char *error=opd_present(0);
        message=off ? "OPD Off" : invalid ? "Invalid OPD selection" : missing;
        if(error && off) {
            snprintf(result,sizeof result,"OPD Off: %s",error);
            message=result;
        } else if(error) opd_log(error);
    } else if(source) message=capture ? sample : "OPD received";
    else if(!mode) message="OPD Off";
    if(message) {
        if(!logged) opd_log(message);
        (void)pilot_ui_show_text(message,2000);
    }
    pthread_mutex_unlock(&opd_delivery);
}

int fx_scope_submit_opd_v1(const FxOpdFrame *f,uint16_t *panel,size_t capacity)
{
    if(!f || !f->grid || !f->sequence || !panel || capacity<PILOT_OPD_PIXELS*sizeof *panel) return 0;
    uintptr_t src=(uintptr_t)f->grid,dst=(uintptr_t)panel;
    if(dst%_Alignof(uint16_t) || capacity>UINTPTR_MAX-dst || f->bytes>UINTPTR_MAX-src ||
       (src<dst ? dst-src<f->bytes : src-dst<capacity)) return 0;
    if(pthread_mutex_trylock(&opd_lock)) return 0;
    int drawn=0;
    uint32_t delta=f->sequence-opd.sequence;
    PilotMeterScope scope;
    if(opd.bound && (!opd.sequence || (delta && delta<=UINT32_MAX/2 &&
       f->cols==opd.cols && f->rows==opd.rows)) &&
       pilot_meter_scope(f->grid,f->bytes,f->cols,f->rows,opd.curve,&scope)) {
        opd.cols=f->cols;
        opd.rows=f->rows;
        opd.sequence=f->sequence;
        if(opd.mode!=OPD_OFF) {
            opd_panel(&scope,opd.mode,panel);
            drawn=1;
        }
    }
    pthread_mutex_unlock(&opd_lock);
    return drawn;
}

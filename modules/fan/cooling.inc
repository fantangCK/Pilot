#include <time.h>
static struct fan_osal fan_bus;
/* libfan 6.01: +0x371c updates the selector, +0x3820 the target,
 * +0x4364 the last level sent downstream. None of these measures RPM. */
static const volatile uint32_t *fan_state;
static int find_fan_controller(struct dl_phdr_info *info, size_t size, void *unused)
{
    (void)size; (void)unused;
    if (!info->dlpi_name || strcmp(info->dlpi_name,"/usr/lib/libfan.so")) return 0;
    uintptr_t b=info->dlpi_addr;
    int code=0,data=0;
    for (unsigned i=0;i<info->dlpi_phnum;i++) {
        const ElfW(Phdr) *h=&info->dlpi_phdr[i];
        if (h->p_type!=PT_LOAD || !(h->p_flags&PF_R)) continue;
        if ((h->p_flags&PF_X) && h->p_vaddr<=0x1e08 && h->p_vaddr+h->p_memsz>=0x4368) code=1;
        if ((h->p_flags&PF_W) && h->p_vaddr<=0x16330 && h->p_vaddr+h->p_memsz>=0x16420) data=1;
    }
    if (code && data && *(const uint32_t *)(b+0x1e08)==0x5280d222 &&
        *(const uint32_t *)(b+0x3770)==0xb9041c40 && *(const uint32_t *)(b+0x3820)==0xb9000660 &&
        *(const uint32_t *)(b+0x4364)==0xb90332d4)
        fan_state=(const volatile uint32_t *)(b+0x16330);
    return 1;
}
static int fan_confirmed(int on)
{
    unsigned level=on ? 7u : 0u;
    return fan_state && fan_state[59]==(on ? 2u : 0u) &&
           fan_state[1]==level && fan_state[0]==level;
}
static const PilotModuleLogApi *fan_log;
#include <pthread.h>
/* Policy concept: t2r05/fx30-fan-control. FX30 local BO61 baseline is 0. */
enum { FAN_NATIVE, FAN_BOOST, FAN_FOLLOW };
static pthread_mutex_t fan_lock=PTHREAD_MUTEX_INITIALIZER;
static int fan_requested, fan_running, fan_last=-1;

/* Negative: read error/unknown, 0: Sony owns the fan, 1: Still standby. */
static int fan_snapshot(const struct fan_osal *s,int *policy)
{
    int mode=fan_bo_get(s,2);
    if (mode!=2) return mode<0 ? -1 : 0;
    *policy=fan_bo_get(s,71);
    if (*policy<0 || *policy>3) return -1;
    int rec=fan_bo_get(s,70),heat=fan_bo_get(s,61);
    if (rec<0 || heat<0) return -1;
    return !rec && !heat;
}

static const char *fan_send(const struct fan_osal *s,int action,int policy)
{
    /* Only UPM_TSK_FAN receives this event. Never write a global BO. */
    const uint32_t route=0x80920915;
    void *msg=NULL;
    if (s->alloc(route,&msg,8,1) || !msg) return "Fan queue unavailable";
    int current;
    if (fan_snapshot(s,&current)!=1 || current!=policy) {
        s->release(route,msg);
        return "Fan conditions changed";
    }
    const uint8_t event[8]={1,0,0,0x80,action==FAN_NATIVE ? 2 : 1,
                            action==FAN_BOOST ? 3 : policy,0,0};
    memcpy(msg,event,sizeof event);
    if (s->send(route,msg)) {
        s->release(route,msg);
        return "Fan request failed";
    }
    return NULL;
}

static const char *fan_request(const struct fan_osal *s,int action)
{
    int policy;
    if (action<FAN_NATIVE || action>FAN_BOOST || fan_snapshot(s,&policy)!=1)
        return "Still standby required";
    return fan_send(s,action,policy);
}

/* Under fan_lock. Remember only queued policy, NOT RPM or curve output.
 * Invalidate on loss of eligibility; never periodically force a level. */
static int fan_tick(void)
{
    int policy;
    int ready=fan_snapshot(&fan_bus,&policy);
    if (ready!=1) { fan_last=-1; return ready; }
    if (policy==fan_last) return 0;
    if (fan_send(&fan_bus,FAN_FOLLOW,policy)) { fan_last=-1; return -1; }
    fan_last=policy;
    return 0;
}

static void *fan_worker(void *unused)
{
    (void)unused;
    struct timespec delay={0,500000000L};
    for (;;) {
        nanosleep(&delay,NULL);
        pthread_mutex_lock(&fan_lock);
        if (fan_requested!=FAN_FOLLOW) {
            fan_running=0;
            pthread_mutex_unlock(&fan_lock);
            return NULL;
        }
        delay=fan_tick()<0 ? (struct timespec){3,0} : (struct timespec){0,500000000L};
        pthread_mutex_unlock(&fan_lock);
    }
}

static const char *fan_start(void)
{
    int policy;
    if (fan_snapshot(&fan_bus,&policy)!=1) return "Still standby required";
    if (!fan_running) {
        pthread_t thread;
        if (pthread_create(&thread,NULL,fan_worker,NULL)) return "Fan worker unavailable";
        pthread_detach(thread);
        fan_running=1;
    }
    const char *error=fan_send(&fan_bus,FAN_FOLLOW,policy);
    if (!error) { fan_requested=FAN_FOLLOW; fan_last=policy; }
    return error;
}

static void fan_select(PilotUiOption *o, void *user)
{
    (void)user;
    if (!o) return;
    pthread_mutex_lock(&fan_lock);
    if (!fan_state) dl_iterate_phdr(find_fan_controller,NULL);
    int wanted=o->value;
    const char *error=NULL;
    if (!fan_state) error="Fan controller unavailable";
    else if (wanted==FAN_FOLLOW) error=fan_start();
    else {
        /* Cancellation must stop polling even if a restore is unsafe. */
        if (fan_requested==FAN_FOLLOW && wanted==FAN_NATIVE) {
            fan_requested=FAN_NATIVE;
            fan_last=-1;
            error=fan_request(&fan_bus,wanted);
            if (error) error="Follow stopped; restore unconfirmed";
        } else error=fan_request(&fan_bus,wanted);
        if (!error) {
            for (int i=0;i<20 && !fan_confirmed(wanted);i++)
                nanosleep(&(struct timespec){0,10000000L},NULL);
            if (fan_bo_get(&fan_bus,2)!=2) error="Still mode not confirmed";
            else if (fan_confirmed(wanted)) fan_requested=wanted;
            else {
                if (fan_requested==FAN_FOLLOW) fan_last=-1;
                else if (fan_confirmed(!wanted)) fan_requested=!wanted;
                error="Fan output unconfirmed";
            }
        }
    }
    int selected=fan_requested;
    o->value=selected;
    pthread_mutex_unlock(&fan_lock);
    const char *result=error ? error : selected==FAN_FOLLOW ? "Follow Sony: queued" :
                       selected ? "Fan controller: 7" : "Fan controller: 0";
    if (fan_log && fan_log->print) {
        char line[144];
        snprintf(line,sizeof line,"Still Fan request=%d selector=%d target=%d sent=%d result=%s",
            wanted,fan_state ? (int)fan_state[59] : -1,fan_state ? (int)fan_state[1] : -1,
            fan_state ? (int)fan_state[0] : -1,result);
        (void)fan_log->print(fan_log,line);
    }
    (void)pilot_ui_show_text(result,2500u);
}
static const char *const fan_choices[]={"Native","Boost","Follow Sony"};
static PilotUiOption fan_page[]={
    {.label="Still Fan",.kind=PILOT_UI_OPT_ENUM,.choices=fan_choices,.choice_count=3,.on_change=fan_select},
};

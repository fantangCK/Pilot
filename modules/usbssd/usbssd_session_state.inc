/* USB SSD session shared state — definitions only, no dependencies.
 * Included early so the menu dispatcher can inspect state before the
 * session implementation (which needs hostup statics) is compiled. */
#ifndef USBSSD_SESSION_STATE_INC
#define USBSSD_SESSION_STATE_INC

typedef enum {
    USBSES_OFF = 0,
    USBSES_STARTING,
    USBSES_ONLINE,
    USBSES_STOPPING,
    USBSES_RECOVERY,
    USBSES_ERROR
} UsbSesState;

typedef struct {
    _Atomic int state;
    _Atomic int stop_request;
    _Atomic uint32_t target_rm_idx;
    _Atomic(const char *) last_error;
    _Atomic long long online_since;
    _Atomic int proxy_installed;
} UsbSes;

/* Default takeover target: physical slot 2 (rm_idx 1). Chosen because
 * slot 1 keeps its native CFexpress identity path untouched in v1;
 * the menu Slot row flips the target while the session is off. */
static UsbSes g_ses = { .target_rm_idx = USBP_RMIDX_SLOT2 };

#endif /* USBSSD_SESSION_STATE_INC */

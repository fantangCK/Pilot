/* USB SSD media proxy runtime installer (FX30 6.01).
 *
 * In-process patching of libInfraMediaCommon.so (same im.elf process,
 * verified on-device via /proc/<pid>/maps). Three interception points:
 *
 *   rm_open   - device-table patch: the driver table entries 72/73/74
 *               (/nondev/rm1/2/3) carry the open function pointer at +24
 *               (mediaproxy-evidence.md §8.2). Entries are repointed to
 *               usbp_rm_open_hook; the stock rm_open stays intact and is
 *               called directly for forwarding. No trampoline needed.
 *   rm_mount  - prologue hook: first 16 bytes are position-independent
 *               (stp/mov/stp/mov), classic copy-and-jump trampoline.
 *   rm_reject - same.
 *
 * Everything is verification-first: every byte compared against the
 * statically-verified FX30 6.01 expectations before any write; any
 * mismatch refuses the whole install. Uninstall restores originals.
 */
#ifndef USBSSD_PROXY_INSTALL_INC
#define USBSSD_PROXY_INSTALL_INC

/* Statically verified FX30 6.01 VAs (libInfraMediaCommon.so,
 * sha256 1ddec7e4d903eaca7cdc7901936b99a9bf97bc52f67259cd3ebb3ee60620b40b) */
#define USBPVA_TABLE        0x6e838UL   /* real device table base (75 x 32) */
#define USBPVA_ENT_STRIDE   32UL
#define USBPVA_ENT_OPEN     24UL
#define USBPVA_ENT_RM1      72UL
#define USBPVA_ENT_RM2      73UL
#define USBPVA_ENT_RM3      74UL
#define USBPVA_RM_OPEN      0x3ba2cUL
#define USBPVA_RM_MOUNT     0x3be00UL
#define USBPVA_RM_REJECT    0x3bcc4UL
#define USBPVA_DRV_REJECT   0x194c0UL   /* mcmn_drv_reject: public reject API
                                         * called by InfraMediaDetectThreadRM::
                                         * Update (0xfc88) — the path that
                                         * produced the real-device detach. */
#define USBPVA_SETPGTYPE_DFLT 0x25d60UL /* default setpgtype impl installed by
                                         * mcmn_drv_dummy_open at dev+0x7f8 */
#define USBPVA_NAME_RM1     0x4f698UL
#define USBPVA_NAME_RM2     0x4f6a4UL
#define USBPVA_NAME_RM3     0x4f6b0UL

/* prologue bytes, statically extracted from the 6.01 ELF */
static const uint32_t USBP_PROLOG_MOUNT[4]  = { 0xa9ba7bfd, 0x910003fd, 0xa90153f3, 0xaa0003f4 };
static const uint32_t USBP_PROLOG_REJECT[4] = { 0xa9bb7bfd, 0x910003fd, 0xa90153f3, 0xaa0003f4 };
static const uint32_t USBP_PROLOG_DRV_REJECT[4] = { 0xa9ba7bfd, 0xaa0003e2, 0xd2800006, 0xd2800005 };

/* usbp_stock is defined in usbssd_proxy_impl.inc */

typedef enum {
    USBP_INST_NONE = 0,
    USBP_INST_OK,
    USBP_INST_REFUSED,
    USBP_INST_FAILED
} usbp_install_state_t;

typedef struct {
    volatile uint32_t state;
    uintptr_t base;              /* libInfraMediaCommon load bias */
    uintptr_t text_end;
    char     refuse_reason[96];
    /* saved originals for uninstall */
    uint32_t saved_mount[4];
    uint32_t saved_reject[4];
    uint32_t saved_drv_reject[4];
    void    *saved_open[3];
    uint32_t patched;
} usbp_install_t;

extern usbp_install_t g_usbp_install;

/* ---- platform glue (fixture-injectable) ---- */
#ifndef USBP_INST_PLATFORM
#define USBP_INST_PLATFORM 1
typedef struct {
    void *(*dlopen_noload)(const char *name);
    void *(*dlsym)(void *handle, const char *sym);
    int   (*mprotect_rw)(void *addr, size_t len);
    int   (*data_rw)(void *addr, size_t len);
    int   (*data_ro)(void *addr, size_t len);
    int   (*mprotect_rx)(void *addr, size_t len);
    void  (*clear_cache)(void *beg, void *end);
    void *(*alloc_rx_rw)(size_t len);      /* executable+writable scratch for trampolines */
    void (*discard_scratch)(void *addr, size_t len);
    uintptr_t (*find_base)(const char *soname, uintptr_t *text_end);
} usbp_inst_plat_t;
extern const usbp_inst_plat_t *usbp_inst_plat;
#endif

/* AArch64 hook sequence: ldr x16, +8; br x16; .quad target  (16 bytes) */
static inline void usbp_emit_jump(uint32_t *out, uint64_t target)
{
    out[0] = 0x58000050u;   /* ldr x16, pc+8  */
    out[1] = 0xd61f0200u;   /* br x16         */
    out[2] = (uint32_t)(target & 0xffffffffu);
    out[3] = (uint32_t)(target >> 32);
}

/* Build a trampoline in scratch: 16 copied bytes + jump back to orig+16. */
static inline void usbp_build_trampoline(uint32_t *scratch, const uint32_t prolog[4], uint64_t orig_plus16)
{
    scratch[0] = prolog[0];
    scratch[1] = prolog[1];
    scratch[2] = prolog[2];
    scratch[3] = prolog[3];
    usbp_emit_jump(scratch + 4, orig_plus16);
}

#endif /* USBSSD_PROXY_INSTALL_INC */

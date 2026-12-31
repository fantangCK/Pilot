/* Host fixture tests for the USB SSD media proxy (usbssd_proxy*.inc).
 * Exercises the hook logic against synthetic devctrl/rootdevctrl memory
 * images and stock release callbacks. No camera,
 * no real libInfraMediaCommon. */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <assert.h>

/* ---- fixture platform: fd table + memory images ---- */
static int fake_fd_next = 100;
static int fake_open_fail = 0;
static int fx_fsync_calls = 0;
static int fx_fsync_fail = 0;
static char last_open_path[64];
static int last_open_flags = 0;

static int fx_open64(const char *path, int flags, int mode)
{
    (void)mode;
    if (fake_open_fail) return -1;
    snprintf(last_open_path, sizeof last_open_path, "%s", path);
    last_open_flags = flags;
    return fake_fd_next++;
}
static int fx_close(int fd) { (void)fd; return 0; }
static int fx_fsync(int fd) { (void)fd; fx_fsync_calls++; return fx_fsync_fail ? -1 : 0; }
static void *fx_memset0(void *p, size_t n) { return memset(p, 0, n); }

/* ---- stock implementation fakes ---- */
static int      fx_setup_async_fail = 0;
static uint32_t fx_getsizero_rc = 0;
static uint64_t fx_sec_sz = 512, fx_sec_cnt = 2000409264ULL;
static uint32_t fx_is_ro = 0;
static int      fx_setup_async_calls = 0;
static int      fx_cleanup_async_calls = 0;
static int      fx_orig_open_calls = 0;
static int      fx_orig_mount_calls = 0;
static int      fx_orig_reject_calls = 0;

static uint32_t fx_setup_async(void *d) { (void)d; fx_setup_async_calls++; return fx_setup_async_fail ? 1u : 0u; }
static void     fx_cleanup_async(void *d) { (void)d; fx_cleanup_async_calls++; }
static uint32_t fx_getsizero(void *d, uint64_t *ss, uint64_t *sc, uint32_t *ro)
{ (void)d; *ss = fx_sec_sz; *sc = fx_sec_cnt; *ro = fx_is_ro; return fx_getsizero_rc; }
static void     fx_updateinfo(void *d) { (void)d; }
static uint32_t fx_rm_getrmindex(const char *name)
{
    if (!memcmp(name, "/nondev/rm", 10) && name[10] >= '1' && name[10] <= '3' && !name[11])
        return (uint32_t)(name[10] - '1');
    return 3u;
}
static uint32_t fx_orig_open(void *d) { (void)d; fx_orig_open_calls++; return 0; }
static uint32_t fx_orig_mount(void *r, uint32_t f) { (void)r; (void)f; fx_orig_mount_calls++; return 0; }
static uint32_t fx_orig_reject(const char *n, uint8_t f) { (void)n; (void)f; fx_orig_reject_calls++; return 0; }
static void ses_log(const char *stage, const char *detail) { (void)stage; (void)detail; }

#include "../usbssd/usbssd_proxy.inc"
static usbp_plat_t fx_plat = { fx_open64, fx_close, fx_fsync, fx_memset0 };
static const usbp_plat_t *fx_plat_ptr = &fx_plat;
#define usbp_plat fx_plat_ptr
#include "../usbssd/usbssd_proxy_impl.inc"

static uint32_t fx_release(void *d)
{
    *(int32_t *)((uint8_t *)d + USBP_DEV_FD) = -1;
    return 0;
}

static void stock_reset(void)
{
    memset(&usbp_stock, 0, sizeof usbp_stock);
    usbp_stock.default_release = (void *)fx_release;
    usbp_stock.setup_async = fx_setup_async;
    usbp_stock.cleanup_async = fx_cleanup_async;
    usbp_stock.getsizero = fx_getsizero;
    usbp_stock.updateinfo_supportasync = fx_updateinfo;
    usbp_stock.rm_getrmindex = fx_rm_getrmindex;
    usbp_stock.orig_rm_open = fx_orig_open;
    usbp_stock.orig_rm_mount = fx_orig_mount;
    usbp_stock.orig_rm_reject = fx_orig_reject;
    fx_setup_async_fail = 0;
    fx_getsizero_rc = 0;
    fx_sec_sz = 512; fx_sec_cnt = 2000409264ULL; fx_is_ro = 0;
    fx_setup_async_calls = fx_cleanup_async_calls = 0;
    fx_orig_open_calls = fx_orig_mount_calls = fx_orig_reject_calls = 0;
    fx_fsync_calls = 0; fx_fsync_fail = 0;
    fake_open_fail = 0;
    memset(last_open_path, 0, sizeof last_open_path);
}

/* synthetic memory images: devctrl 0x900 bytes, rdevinfo/rootdevctrl 0x300 */
static uint8_t dev[0x900];
static uint8_t root[0x300];
static uint8_t rdevinfo[0x40];
static char     rm3_name[] = "/nondev/rm3";

/* wire a stock-looking tree for rm index 2 (physical slot 1) */
static void tree_reset(void)
{
    memset(dev, 0, sizeof dev);
    memset(root, 0, sizeof root);
    memset(rdevinfo, 0, sizeof rdevinfo);
    *(uint8_t **)(root + USBP_ROOT_DEVINFO) = rdevinfo;
    *(const char **)(rdevinfo + 0x08) = rm3_name;
    *(uint8_t **)(dev + USBP_DEV_ROOT) = root;
    *(uint32_t *)(root + USBP_ROOT_RMIDX) = 2u;
    *(void **)(dev + USBP_DEV_ASYNCTAG) = (void *)0xfeed; /* generic preinstall */
    memset(&g_usbp, 0, sizeof g_usbp);
    *(void **)(dev + USBP_DEV_RELEASE) = (void *)fx_release;
    strcpy(g_usbp.dev_path, "/dev/sda");
    *(const char **)(root + USBP_ROOT_DEVPATH) = g_usbp.dev_path;
    stock_reset();
    g_usbp.sectors=fx_sec_cnt;
}

static int fails = 0;
#define CHECK(cond, msg) do { \
    if (!(cond)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, msg); fails++; } \
} while (0)

/* ---- open hook cases ---- */
static void test_open_disabled_forwards(void)
{
    tree_reset();
    g_usbp.enable = 0;
    g_usbp.media_online = 1;
    g_usbp.target_rm_idx = 2;
    uint32_t rc = usbp_rm_open_hook(dev);
    CHECK(rc == 0 && fx_orig_open_calls == 1, "disabled must forward to orig");
    CHECK(*(int32_t *)(dev + USBP_DEV_FD) == 0, "no fd written on forward");
}

static void test_open_offline_forwards(void)
{
    tree_reset();
    g_usbp.enable = 1;
    g_usbp.media_online = 0; /* SSD not ready */
    g_usbp.target_rm_idx = 2;
    uint32_t rc = usbp_rm_open_hook(dev);
    CHECK(rc == 0 && fx_orig_open_calls == 1, "offline must forward");
}

static void test_open_owned_full_flow(void)
{
    tree_reset();
#if PILOT_USBSSD_EVENT_RO
    g_usbp.root=root;
    g_usbp.mounted[2]=1;
#endif
    g_usbp.enable = 1;
    g_usbp.media_online = 1;
    g_usbp.target_rm_idx = 2;
    uint32_t rc = usbp_rm_open_hook(dev);
    CHECK(rc == 0, "owned open ok");
    CHECK(fx_orig_open_calls == 0, "owned open must not forward");
    CHECK(!strcmp(last_open_path, "/dev/sda"), "opens ssd path");
    CHECK((last_open_flags & USBP_O_RDWR) && (last_open_flags & USBP_O_DIRECT),
          "direct rdwr flags");
    CHECK(*(uint32_t *)(dev+USBP_DEV_INFO+4)==1u, "report writable");
    CHECK(*(int32_t *)(dev + USBP_DEV_FD) >= 100, "fd stored at +0x98");
    CHECK(!strcmp(*(const char **)(dev + USBP_DEV_PATHP), "/dev/sda"), "dev path +0x70");
    CHECK(*(uint32_t *)(dev + USBP_DEV_MAXIO) == 0x1000000u, "maxio 16MiB");
    CHECK(*(uint32_t *)(dev + USBP_DEV_PGMODE) == 0u, "pgmode untouched");
    CHECK(*(void **)(dev + USBP_DEV_PGCTL_PRIV) == (void *)usbp_pg_ctl_impl, "pgctl impl installed");
    /* identity block: CFexpress Type A for idx2 */
    const uint8_t *info = dev + USBP_DEV_INFO;
    CHECK(*(uint32_t *)(info + 0x00) == 0x60u, "info ver");
    CHECK(*(uint64_t *)(info + 0x10) == 512u, "sec size");
    CHECK(*(uint64_t *)(info + 0x18) == 2000409264ULL, "sec count");
    CHECK(*(uint32_t *)(info + 0x4c) == 0x8701u, "cfe type");
    CHECK(*(uint32_t *)(info + 0x94) == 0x09u, "cfe devtype");
    CHECK(g_usbp.mounted[2] == 1u, "mounted flag");
    CHECK(g_usbp.open_cnt[2] == 1u && g_usbp.active_open_count == 1u, "counters");
}

static void test_open_slot2_identity(void)
{
    tree_reset();
#if PILOT_USBSSD_EVENT_RO
    g_usbp.root=root;
    g_usbp.mounted[1]=1;
#endif
    *(uint32_t *)(root + USBP_ROOT_RMIDX) = 1u; /* rm2 = physical slot 2 */
    g_usbp.enable = 1;
    g_usbp.media_online = 1;
    g_usbp.target_rm_idx = 1;
    uint32_t rc = usbp_rm_open_hook(dev);
    CHECK(rc == 0, "slot2 open ok");
    const uint8_t *info = dev + USBP_DEV_INFO;
    CHECK(*(uint32_t *)(info + 0x4c) == 0x8202u, "sdxc type");
    CHECK(*(uint32_t *)(info + 0x94) == 0x07u, "sdxc devtype");
    CHECK(*(uint64_t *)(info + 0x28) == 0x400000ULL / 512u, "sdxc speed cap");
}

static void test_open_wrong_slot_forwards(void)
{
    tree_reset();
    g_usbp.enable = 1;
    g_usbp.media_online = 1;
    g_usbp.target_rm_idx = 1; /* owns slot2, but this devctrl is rm3/idx2 */
    uint32_t rc = usbp_rm_open_hook(dev);
    CHECK(!g_usbp.attempts && !g_usbp.failures, "ignore stock open");
    CHECK(rc == 0 && fx_orig_open_calls == 1, "non-target slot forwards");
}

static void test_open_openfail(void)
{
    tree_reset();
#if PILOT_USBSSD_EVENT_RO
    g_usbp.root=root;
    g_usbp.mounted[2]=1;
#endif
    g_usbp.enable = 1;
    g_usbp.media_online = 1;
    g_usbp.target_rm_idx = 2;
    fake_open_fail = 1;
    uint32_t rc = usbp_rm_open_hook(dev);
    CHECK(g_usbp.failures==1 && !strcmp(usbp_label(),"Proxy: open failed"), "retain open failure");
    CHECK(rc == USBP_ERR_IO, "open failure returns io error");
    CHECK(g_usbp.open_cnt[2] == 0u, "no counter on failure");
}

static void test_open_getsize_fail_closes(void)
{
    tree_reset();
#if PILOT_USBSSD_EVENT_RO
    g_usbp.root=root;
    g_usbp.mounted[2]=1;
#endif
    g_usbp.enable = 1;
    g_usbp.media_online = 1;
    g_usbp.target_rm_idx = 2;
    fx_getsizero_rc = 0x80000004u;
    uint32_t rc = usbp_rm_open_hook(dev);
    CHECK(rc == 0x80000004u, "getsizero rc propagated");
    CHECK(*(int32_t *)(dev + USBP_DEV_FD) == -1, "fd invalidated");
    CHECK(fx_cleanup_async_calls == 1, "async cleaned up");
}

/* ---- mount hook cases ---- */
static void test_mount_owned_intercepts(void)
{
    tree_reset();
    g_usbp.enable = 1;
    g_usbp.media_online = 1;
    g_usbp.target_rm_idx = 2;
    uint32_t rc = usbp_rm_mount_hook(root, 0);
    CHECK(rc == 0, "mount ok");
    CHECK(fx_orig_mount_calls == 0, "owned mount must not reach hardware");
    CHECK(!strcmp(*(const char **)(root + USBP_ROOT_DEVPATH), "/dev/sda"), "root path swapped");
    CHECK(*(void **)(root + USBP_ROOT_UNMOUNT) == (void *)&usbp_unmount, "unmount hook");
    CHECK(*(void **)(root + USBP_ROOT_SETPOWER) == (void *)&usbp_setmediapower, "setpower hook");
    CHECK(*(void **)(root + USBP_ROOT_CHECKEXIST) == (void *)&usbp_checkmediaexist, "checkexist hook");
    CHECK(g_usbp.mounted[2] == 1u, "mount flag");
    CHECK(!usbp_rm_mount_hook(root,0), "duplicate mount");
    CHECK(g_usbp.requests==2 && !strcmp(usbp_label(),"Proxy: root only"), "root is not native mount");
    CHECK(!usbp_rm_open_hook(dev), "real mount to open");
    CHECK(usbp_unmount(root)!=0, "busy root not detached");
    uint32_t (*release)(void *)=*(void **)(dev+USBP_DEV_RELEASE);
    CHECK(!release(dev), "real release");
    CHECK(!usbp_unmount(root) && !g_usbp.mounted[2], "unmount");
    CHECK(g_usbp.attempts==1 && g_usbp.releases==1 && g_usbp.detaches==1, "session history");
    usbp_reset_stats();
    CHECK(!strcmp(usbp_label(),"Proxy: no request"), "new session");
    CHECK(!*(void **)(root+USBP_ROOT_UNMOUNT) && !*(void **)(root+USBP_ROOT_CHECKEXIST), "restore root");
}

static void test_mount_disabled_forwards(void)
{
    tree_reset();
    g_usbp.enable = 0;
    *(const char **)(root + USBP_ROOT_DEVPATH) = NULL;
    uint32_t rc = usbp_rm_mount_hook(root, 0);
    CHECK(rc == 0 && fx_orig_mount_calls == 1, "disabled mount forwards");
    CHECK(*(const char **)(root + USBP_ROOT_DEVPATH) == NULL, "root path untouched");
}

/* ---- reject hook cases ---- */
static void test_reject_physical_passthrough(void)
{
    tree_reset();
    /* nothing mounted/open: a physical card reject must reach stock */
    uint32_t rc = usbp_rm_reject_hook("/nondev/rm3", 0);
    CHECK(rc == 0 && fx_orig_reject_calls == 1, "physical reject forwarded");
}

static void test_reject_owned_swallowed(void)
{
    tree_reset();
    g_usbp.enable = 1;
    g_usbp.media_online = 1;
    g_usbp.target_rm_idx = 2;
    g_usbp.mounted[2] = 1u;
    uint32_t rc = usbp_rm_reject_hook("/nondev/rm3", 0);
    CHECK(rc == 0 && fx_orig_reject_calls == 0, "owned reject swallowed");
    CHECK(g_usbp.mounted[2] == 0u, "mount flag cleared");
}

/* ---- rootdevctrl virtual helpers ---- */
static void test_checkmediaexist(void)
{
    tree_reset();
    g_usbp.enable = 1;
    g_usbp.media_online = 1;
    CHECK(usbp_checkmediaexist(root) == USBP_OK, "online exists");
    g_usbp.hw_disconnected = 1;
    CHECK(usbp_checkmediaexist(root) == USBP_ERR_MEDIA_REMOVED, "yanked reports removed");
    g_usbp.hw_disconnected = 0;
    g_usbp.media_online = 0;
    CHECK(usbp_checkmediaexist(root) == USBP_ERR_MEDIA_REMOVED, "offline reports removed");
}

static void test_release_cycle(void)
{
    tree_reset();
#if PILOT_USBSSD_EVENT_RO
    g_usbp.root=root;
    g_usbp.mounted[2]=1;
#endif
    g_usbp.enable = g_usbp.media_online = 1;
    g_usbp.target_rm_idx = 2;
    for (int i=0;i<2;i++) {
        CHECK(!usbp_rm_open_hook(dev), "open for release");
        uint32_t (*release)(void *)=*(void **)(dev + USBP_DEV_RELEASE);
        CHECK(release && !release(dev), "release ok");
        CHECK(!g_usbp.active_open_count && !g_usbp.open_cnt[2], "release balanced");
        CHECK(*(void **)(dev + USBP_DEV_RELEASE)==(void *)fx_release, "stock release restored");
    }
}

static void test_refuse_wrong_media(void)
{
    tree_reset();
#if PILOT_USBSSD_EVENT_RO
    g_usbp.root=root;
    g_usbp.mounted[2]=1;
#endif
    g_usbp.enable = g_usbp.media_online = 1;
    CHECK(!usbp_owns(0), "rm1 is not a physical slot");
    g_usbp.target_rm_idx = 2;
    *(const char **)(root + USBP_ROOT_DEVPATH) = "/dev/other";
    CHECK(usbp_rm_open_hook(dev)!=0 && !last_open_path[0], "never open a foreign path");
    tree_reset();
#if PILOT_USBSSD_EVENT_RO
    g_usbp.root=root;
    g_usbp.mounted[2]=1;
#endif
    g_usbp.enable = g_usbp.media_online = 1;
    g_usbp.target_rm_idx = 2;
    fx_is_ro=1;
    CHECK(usbp_rm_open_hook(dev)!=0 && !g_usbp.active_open_count, "reject read-only media");
}

/* Inert byte arrays only: never execute or protect host code. */
#include "../usbssd/usbssd_proxy_install.inc"
static _Alignas(4096) uint8_t image[0x72000], original[sizeof image];
static uint32_t scratch[24];
static int protect_calls, fail_at;
static void *fx_lib(const char *name) { (void)name; return image; }
static void *fx_sym(void *h,const char *name) { (void)name; return h; }
static uintptr_t fx_base(const char *name,uintptr_t *end)
{
    (void)name;
    *end=(uintptr_t)image+0x58d04;
    return (uintptr_t)image;
}
static int fx_protect(void *p,size_t n) { (void)p; (void)n; return ++protect_calls==fail_at?-1:0; }
static void *fx_alloc(size_t n) { return n==sizeof scratch?scratch:NULL; }
static void fx_clear(void *a,void *b) { (void)a; (void)b; }
static void fx_discard(void *p,size_t n) { (void)p; (void)n; }
static const usbp_inst_plat_t fake_inst={fx_lib,fx_sym,fx_protect,fx_protect,fx_protect,
    fx_protect,fx_clear,fx_alloc,fx_discard,fx_base};
const usbp_inst_plat_t *usbp_inst_plat=&fake_inst;
#include "../usbssd/usbssd_proxy_install_impl.inc"
static void test_installer(void)
{
    tree_reset();
    memcpy(image+USBPVA_RM_MOUNT,USBP_PROLOG_MOUNT,16);
    memcpy(image+USBPVA_RM_REJECT,USBP_PROLOG_REJECT,16);
    memcpy(image+USBPVA_DRV_REJECT,USBP_PROLOG_DRV_REJECT,16);
    for (unsigned i=0;i<3;i++) {
        unsigned char *ent=image+USBPVA_TABLE+(USBPVA_ENT_RM1+i)*USBPVA_ENT_STRIDE;
        char *name=(char *)image+USBPVA_NAME_RM1+12*i;
        snprintf(name,12,"/nondev/rm%u",i+1);
        *(void **)ent=name;
        *(void **)(ent+USBPVA_ENT_OPEN)=image+USBPVA_RM_OPEN;
    }
    memcpy(original,image,sizeof image);
    for (int step=1;step<=4;step++) {
        protect_calls=0; fail_at=step;
        CHECK(!usbp_install_run(),"permission failure refused");
        CHECK(!memcmp(original,image,sizeof image),"no partial install");
        memcpy(image,original,sizeof image);
    }
    fail_at=0;
    image[USBPVA_RM_MOUNT]^=1;
    CHECK(!usbp_install_run() && g_usbp_install.state==USBP_INST_REFUSED,"reject foreign prologue");
    memcpy(image,original,sizeof image);
    CHECK(usbp_install_run()==6 && !usbp_install_run(),"install once");
    g_usbp.active_open_count=1;
    usbp_uninstall();
    CHECK(usbp_patch_matches(),"no uninstall while busy");
    g_usbp.active_open_count=0;
    image[USBPVA_RM_REJECT]^=1;
    usbp_uninstall();
    CHECK(g_usbp_install.patched==6 && !usbp_patch_matches(),"foreign change preserved");
    image[USBPVA_RM_REJECT]^=1;
    usbp_uninstall();
    CHECK(!memcmp(original,image,sizeof image),"full uninstall");
}

/* ---- pg_ctl impl (dev+0x770 driver-private slot) ---- */
static void test_pg_ctl(void)
{
    tree_reset();
    uint32_t pg=0xdeadbeef;
    /* invalid: null dev / cmd>10 / cmd8+6 without arg */
    CHECK(usbp_pg_ctl_impl(NULL,4,NULL)==USBP_ERR_INVALID_PARAM,"null dev");
    CHECK(usbp_pg_ctl_impl(dev,11,NULL)==USBP_ERR_INVALID_PARAM,"cmd>10");
    CHECK(usbp_pg_ctl_impl(dev,8,NULL)==USBP_ERR_INVALID_PARAM,"getstate no arg");
    CHECK(usbp_pg_ctl_impl(dev,6,NULL)==USBP_ERR_INVALID_PARAM,"resume no arg");
    /* enter/exit state machine on verified pgMode field */
    CHECK(usbp_pg_ctl_impl(dev,4,NULL)==USBP_OK,"pgenter ok");
    CHECK(*(uint32_t *)(dev+USBP_DEV_PGMODE)==1u,"pgmode set");
    CHECK(usbp_pg_ctl_impl(dev,8,&pg)==USBP_OK && pg==1u,"getstate=1");
    CHECK(usbp_pg_ctl_impl(dev,5,NULL)==USBP_OK,"pgexit ok");
    CHECK(*(uint32_t *)(dev+USBP_DEV_PGMODE)==0u,"pgmode cleared");
    CHECK(usbp_pg_ctl_impl(dev,8,&pg)==USBP_OK && pg==0u,"getstate=0");
    /* fsync only when writable fd present and flag set */
    *(int32_t *)(dev+USBP_DEV_FD)=42;
    g_usbp.ssd_writable=1;
    CHECK(usbp_pg_ctl_impl(dev,7,NULL)==USBP_OK && fx_fsync_calls==1,"pgexit7 fsyncs");
    fx_fsync_fail=1;
    CHECK(usbp_pg_ctl_impl(dev,9,NULL)==USBP_ERR_FLUSH,"fsync fail -> FLUSH");
    fx_fsync_fail=0; fx_fsync_calls=0;
    g_usbp.ssd_writable=0; /* EVENT_RO style: never fsync */
    CHECK(usbp_pg_ctl_impl(dev,5,NULL)==USBP_OK && fx_fsync_calls==0,"ro skips fsync");
    g_usbp.hw_disconnected=1;
    g_usbp.ssd_writable=1;
    CHECK(usbp_pg_ctl_impl(dev,5,NULL)==USBP_OK && fx_fsync_calls==0,"yank skips fsync");
    g_usbp.hw_disconnected=0; g_usbp.ssd_writable=0;
    *(int32_t *)(dev+USBP_DEV_FD)=-1;
    /* documented gaps */
    CHECK(usbp_pg_ctl_impl(dev,2,NULL)==USBP_ERR_BUSY,"allocwrite BUSY (gap)");
    CHECK(usbp_pg_ctl_impl(dev,10,NULL)==USBP_ERR_UNSUPPORTED,"getpgc unsupported");
    uint32_t rbuf[8]; memset(rbuf,0xAA,sizeof rbuf);
    CHECK(usbp_pg_ctl_impl(dev,6,rbuf)==USBP_OK,"resume ok");
    CHECK(rbuf[0]==0u && rbuf[1]==0u,"resume header zeroed");
    CHECK(usbp_pg_ctl_impl(dev,0,NULL)==USBP_OK &&
          usbp_pg_ctl_impl(dev,1,NULL)==USBP_OK &&
          usbp_pg_ctl_impl(dev,3,NULL)==USBP_OK,"cmd 0/1/3 ok");
}

int main(void)
{
    CHECK(!strcmp(g_usbp.dev_path,"/dev/sda"), "production disk path");
    test_installer();
    test_release_cycle();
    test_refuse_wrong_media();
    test_open_disabled_forwards();
    test_open_offline_forwards();
    test_open_owned_full_flow();
    test_open_slot2_identity();
    test_open_wrong_slot_forwards();
    test_open_openfail();
    test_open_getsize_fail_closes();
    test_mount_owned_intercepts();
    test_mount_disabled_forwards();
    test_reject_physical_passthrough();
    test_reject_owned_swallowed();
    test_checkmediaexist();
    test_pg_ctl();
    if (fails) { printf("usb proxy: %d FAILURE(S)\n", fails); return 1; }
    printf("usb proxy: open/mount/reject/identity checks passed\n");
    return 0;
}

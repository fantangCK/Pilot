/* Real-platform glue for the proxy installer (im.elf process, camera).
 * Compiled into the module build only; fixtures inject their own. */
#ifndef USBSSD_PROXY_PLAT_INC
#define USBSSD_PROXY_PLAT_INC

#include <dlfcn.h>
#include <link.h>
#include <sys/mman.h>
#include <sys/types.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <sys/syscall.h>

static void *usbp_dlopen_noload(const char *name)
{
    return dlopen(name, RTLD_NOW | RTLD_NOLOAD);
}

static void *usbp_dlsym(void *h, const char *sym)
{
    return dlsym(h, sym);
}

/* mprotect wants page-aligned ranges; the caller passes byte-exact
 * regions inside a single page. Align outward. */
static int usbp_mprotect_mode(void *addr, size_t len, int prot)
{
    uintptr_t a = (uintptr_t)addr;
    uintptr_t page = a & ~(uintptr_t)0xfff;
    size_t total = (size_t)((a - page) + len + 0xfff) & ~(size_t)0xfff;
    return mprotect((void *)page, total, prot);
}

static int usbp_mprotect_rw(void *addr, size_t len)
{
    return usbp_mprotect_mode(addr, len, PROT_READ | PROT_WRITE | PROT_EXEC);
}

static int usbp_data_rw(void *addr,size_t len)
{
    return usbp_mprotect_mode(addr,len,PROT_READ|PROT_WRITE);
}
static int usbp_data_ro(void *addr,size_t len)
{
    return usbp_mprotect_mode(addr,len,PROT_READ);
}
static void usbp_discard_scratch(void *addr,size_t len) { (void)munmap(addr,len); }

static int usbp_mprotect_rx(void *addr, size_t len)
{
    return usbp_mprotect_mode(addr, len, PROT_READ | PROT_EXEC);
}

static void usbp_clear_cache_impl(void *beg, void *end)
{
    __builtin___clear_cache((char *)beg, (char *)end);
}

/* Private scratch is sealed RX before publication. */
static void *usbp_alloc_rx_rw(size_t len)
{
    void *p = mmap(NULL, len, PROT_READ | PROT_WRITE,
                   MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    return p == MAP_FAILED ? NULL : p;
}

struct usbp_find_ctx {
    const char *soname;
    uintptr_t base;
    uintptr_t text_end;
};

static int usbp_find_cb(struct dl_phdr_info *info, size_t size, void *data)
{
    (void)size;
    struct usbp_find_ctx *ctx = (struct usbp_find_ctx *)data;
    if (!info->dlpi_name) return 0;
    const char *sl = info->dlpi_name;
    size_t n = 0;
    while (sl[n]) n++;
    size_t want = 0;
    while (ctx->soname[want]) want++;
    if (n < want || (n > want && sl[n-want-1]!='/')) return 0;
    /* match basename suffix */
    const char *tail = sl + (n - want);
    int eq = 1;
    for (size_t i = 0; i < want; i++) if (tail[i] != ctx->soname[i]) eq = 0;
    if (!eq) return 0;
    /* first executable PT_LOAD end */
    uintptr_t end = 0;
    for (int i = 0; i < info->dlpi_phnum; i++) {
        const ElfW(Phdr) *ph = &info->dlpi_phdr[i];
        if (ph->p_type == PT_LOAD && (ph->p_flags & PF_X))
            end = info->dlpi_addr + ph->p_vaddr + ph->p_memsz;
    }
    ctx->base = info->dlpi_addr;
    ctx->text_end = end;
    return 1;
}

static uintptr_t usbp_find_base_impl(const char *soname, uintptr_t *text_end)
{
    struct usbp_find_ctx ctx = { soname, 0, 0 };
    if (!dl_iterate_phdr(usbp_find_cb, &ctx)) return 0;
    if (text_end) *text_end = ctx.text_end;
    return ctx.base;
}

/* libc-backed fd operations for the open hook */
static int usbp_open64_impl(const char *path, int flags, int mode)
{
    if (!g_usbp.block_ino || sysfs_inode("/sys/class/block/sda") != g_usbp.block_ino) return -1;
    int fd = open64(path, flags | O_NOFOLLOW, mode);
    if (fd < 0) return -1;
    struct stat st;
    if (syscall(SYS_fstat,fd,&st) || !S_ISBLK(st.st_mode) || st.st_rdev != 0x800 ||
        sysfs_inode("/sys/class/block/sda") != g_usbp.block_ino) {
        close(fd);
        return -1;
    }
    return fd;
}

static int usbp_close_impl(int fd)
{
    return close(fd);
}

static int usbp_fsync_impl(int fd)
{
    return fsync(fd);
}

static void *usbp_memset0_impl(void *p, size_t n)
{
    return memset(p, 0, n);
}

static const usbp_plat_t usbp_plat_real = {
    usbp_open64_impl, usbp_close_impl, usbp_fsync_impl, usbp_memset0_impl
};
static const usbp_plat_t *usbp_plat_real_ptr = &usbp_plat_real;
#define usbp_plat usbp_plat_real_ptr

static const usbp_inst_plat_t usbp_inst_plat_real = {
    usbp_dlopen_noload, usbp_dlsym, usbp_mprotect_rw, usbp_data_rw, usbp_data_ro, usbp_mprotect_rx,
    usbp_clear_cache_impl, usbp_alloc_rx_rw, usbp_discard_scratch, usbp_find_base_impl
};
static const usbp_inst_plat_t *usbp_inst_plat_real_ptr = &usbp_inst_plat_real;
#define usbp_inst_plat usbp_inst_plat_real_ptr

#endif /* USBSSD_PROXY_PLAT_INC */

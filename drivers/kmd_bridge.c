#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>

/* Include IPO_OS kernel headers for exact uts_* and struct layouts */
#include <uts/uts_types.h>
#include <driver/pci.h>
#include <kernel/driver.h>
#include <kernel/device.h>
#include <kernel/input_ext.h>
#include <kernel/smp.h>

extern void *(*g_kmd_resolve_sym)(const char *name);

static void *kmd_sym(const char *name) {
    return g_kmd_resolve_sym ? g_kmd_resolve_sym(name) : NULL;
}

static inline uint32_t kmd_u32(const uts_uint_t *u) {
    uint32_t v = 0u;
    (void)uts_uint_fits_u32(u, &v);
    return v;
}

static inline uint64_t kmd_u64(const uts_uint_t *u) {
    uint64_t v = 0ULL;
    (void)uts_uint_extract_u64(u, &v);
    return v;
}

static inline int32_t kmd_i32(const uts_int_t *i) {
    int32_t v = 0;
    (void)uts_int_fits_i32(i, &v);
    return v;
}

/* Mirror of kmd_pci_device_t from kmd_api.h */
typedef struct {
    uint8_t  bus;
    uint8_t  slot;
    uint8_t  func;
    uint16_t vendor_id;
    uint16_t device_id;
    uint16_t subsys_vendor_id;
    uint16_t subsys_id;
    uint8_t  revision_id;
    uint32_t bar0;
    uint8_t  irq;
    uint8_t  class_code;
    uint8_t  subclass;
    uint8_t  prog_if;
    uint8_t  header_type;
    uint32_t *bar;
    size_t   bar_count;
    size_t   bar_cap;
    char    *vendor_name;
    char    *device_name;
} kmd_pci_device_compat_t;

/* Mirror of kmd_driver_t (matching kernel driver_t) */
typedef struct {
    char name[32];
    void (*init)(void);
    void (*shutdown)(void);
    int  (*ioctl)(uint32_t cmd, void *arg);
} kmd_driver_compat_t;

int kmd_driver_register(void *drv) {
    typedef void (*fn_t)(void *, uts_int_t *);
    fn_t fn = (fn_t)kmd_sym("driver_register");
    if (!fn) return -1;
    uts_int_t rc = UTS_INT_INIT;
    fn(drv, &rc);
    int32_t r = kmd_i32(&rc);
    uts_int_free(&rc);
    return (int)r;
}

int kmd_driver_unregister(const char *name) {
    typedef void (*fn_t)(const char *, uts_int_t *);
    fn_t fn = (fn_t)kmd_sym("driver_unregister");
    if (!fn) return -1;
    uts_int_t rc = UTS_INT_INIT;
    fn(name, &rc);
    int32_t r = kmd_i32(&rc);
    uts_int_free(&rc);
    return (int)r;
}

int kmd_driver_unregister_force(const char *name) {
    typedef void (*fn_t)(const char *, uts_int_t *);
    fn_t fn = (fn_t)kmd_sym("driver_unregister_force");
    if (!fn) return -1;
    uts_int_t rc = UTS_INT_INIT;
    fn(name, &rc);
    int32_t r = kmd_i32(&rc);
    uts_int_free(&rc);
    return (int)r;
}

uint32_t kmd_timer_millis(void) {
    typedef void (*fn_t)(uts_uint_t *);
    static fn_t fn = NULL;
    if (!fn) fn = (fn_t)kmd_sym("timer_millis");
    if (!fn) return 0u;
    uts_uint_t u = UTS_UINT_INIT;
    fn(&u);
    uint32_t r = kmd_u32(&u);
    uts_uint_free(&u);
    return r;
}

void kmd_rtc_get_seconds_parts(uint64_t *out_sec, uint32_t *out_ms) {
    typedef void (*fn_t)(uts_uint_t *, uts_uint_t *);
    static fn_t fn = NULL;
    if (!fn) fn = (fn_t)kmd_sym("rtc_get_seconds_parts");
    if (!fn) {
        if (out_sec) *out_sec = 0ULL;
        if (out_ms) *out_ms = 0u;
        return;
    }
    uts_uint_t s_u = UTS_UINT_INIT, ms_u = UTS_UINT_INIT;
    fn(&s_u, &ms_u);
    if (out_sec) *out_sec = kmd_u64(&s_u);
    if (out_ms) *out_ms = kmd_u32(&ms_u);
    uts_uint_free(&s_u);
    uts_uint_free(&ms_u);
}

int kmd_binfmt_register(const char *name, const uint8_t *magic, uint32_t magic_len,
                        uint32_t offset, const char *runner_path) {
    typedef void (*fn_t)(const char *, const uint8_t *, const uts_uint_t *, const uts_uint_t *, const char *, uts_int_t *);
    fn_t fn = (fn_t)kmd_sym("binfmt_register");
    if (!fn) return -1;
    uts_uint_t len_u = UTS_UINT_VAL((uint64_t)magic_len);
    uts_uint_t off_u = UTS_UINT_VAL((uint64_t)offset);
    uts_int_t rc_u = UTS_INT_INIT;
    fn(name, magic, &len_u, &off_u, runner_path, &rc_u);
    int32_t r = kmd_i32(&rc_u);
    uts_uint_free(&len_u);
    uts_uint_free(&off_u);
    uts_int_free(&rc_u);
    return (int)r;
}

int kmd_ipo_fs_open(const char *path) {
    typedef void (*fn_t)(const char *, uts_int_t *);
    static fn_t fn = NULL;
    if (!fn) fn = (fn_t)kmd_sym("ipo_fs_open");
    if (!fn) return -1;
    uts_int_t out_i = UTS_INT_INIT;
    fn(path, &out_i);
    int32_t r = kmd_i32(&out_i);
    uts_int_free(&out_i);
    return (int)r;
}

int kmd_ipo_fs_close(int fd) {
    typedef void (*fn_t)(const uts_int_t *, uts_int_t *);
    static fn_t fn = NULL;
    if (!fn) fn = (fn_t)kmd_sym("ipo_fs_close");
    if (!fn) return -1;
    uts_int_t fd_i = UTS_INT_VAL((int64_t)fd);
    uts_int_t rc_i = UTS_INT_INIT;
    fn(&fd_i, &rc_i);
    int32_t r = kmd_i32(&rc_i);
    uts_int_free(&fd_i); uts_int_free(&rc_i);
    return (int)r;
}

int kmd_ipo_fs_create(const char *path, uint32_t type) {
    typedef void (*fn_t)(const char *, const uts_uint_t *, uts_int_t *);
    static fn_t fn = NULL;
    if (!fn) fn = (fn_t)kmd_sym("ipo_fs_create");
    if (!fn) return -1;
    uts_uint_t t_u = UTS_UINT_VAL((uint64_t)type);
    uts_int_t out_i = UTS_INT_INIT;
    fn(path, &t_u, &out_i);
    int32_t r = kmd_i32(&out_i);
    uts_uint_free(&t_u); uts_int_free(&out_i);
    return (int)r;
}

bool kmd_ipo_fs_ftruncate(int fd, uint64_t new_size) {
    typedef void (*fn_t)(const uts_int_t *, const uts_uint_t *, uts_bool_t *);
    static fn_t fn = NULL;
    if (!fn) fn = (fn_t)kmd_sym("ipo_fs_ftruncate");
    if (!fn) return false;
    uts_int_t fd_i = UTS_INT_VAL((int64_t)fd);
    uts_uint_t sz_u = UTS_UINT_VAL(new_size);
    uts_bool_t ok_b = UTS_BOOL_INIT;
    fn(&fd_i, &sz_u, &ok_b);
    bool r = uts_bool_get(&ok_b);
    uts_int_free(&fd_i); uts_uint_free(&sz_u); uts_bool_free(&ok_b);
    return r;
}

bool kmd_ipo_fs_mkdir(const char *path) {
    typedef void (*fn_t)(const char *, uts_bool_t *);
    static fn_t fn = NULL;
    if (!fn) fn = (fn_t)kmd_sym("ipo_fs_mkdir");
    if (!fn) return false;
    uts_bool_t ok_b = UTS_BOOL_INIT;
    fn(path, &ok_b);
    bool r = uts_bool_get(&ok_b);
    uts_bool_free(&ok_b);
    return r;
}

bool kmd_ipo_fs_rmdir(const char *path) {
    typedef void (*fn_t)(const char *, uts_bool_t *);
    static fn_t fn = NULL;
    if (!fn) fn = (fn_t)kmd_sym("ipo_fs_rmdir");
    if (!fn) return false;
    uts_bool_t ok_b = UTS_BOOL_INIT;
    fn(path, &ok_b);
    bool r = uts_bool_get(&ok_b);
    uts_bool_free(&ok_b);
    return r;
}

bool kmd_ipo_fs_delete(const char *path) {
    typedef void (*fn_t)(const char *, uts_bool_t *);
    static fn_t fn = NULL;
    if (!fn) fn = (fn_t)kmd_sym("ipo_fs_delete");
    if (!fn) return false;
    uts_bool_t ok_b = UTS_BOOL_INIT;
    fn(path, &ok_b);
    bool r = uts_bool_get(&ok_b);
    uts_bool_free(&ok_b);
    return r;
}

bool kmd_ipo_fs_stat(const char *path, void *out) {
    typedef void (*fn_t)(const char *, void *, uts_bool_t *);
    static fn_t fn = NULL;
    if (!fn) fn = (fn_t)kmd_sym("ipo_fs_stat");
    if (!fn) return false;
    uts_bool_t ok_b = UTS_BOOL_INIT;
    fn(path, out, &ok_b);
    bool r = uts_bool_get(&ok_b);
    uts_bool_free(&ok_b);
    return r;
}

bool kmd_ipo_fs_rename(const char *oldpath, const char *newpath) {
    typedef void (*fn_t)(const char *, const char *, uts_bool_t *);
    static fn_t fn = NULL;
    if (!fn) fn = (fn_t)kmd_sym("ipo_fs_rename");
    if (!fn) return false;
    uts_bool_t ok_b = UTS_BOOL_INIT;
    fn(oldpath, newpath, &ok_b);
    bool r = uts_bool_get(&ok_b);
    uts_bool_free(&ok_b);
    return r;
}

int kmd_ipo_fs_list_dir(const char *path, char *out, uint32_t out_size) {
    typedef void (*fn_t)(const char *, char *, const uts_uint_t *, uts_int_t *);
    static fn_t fn = NULL;
    if (!fn) fn = (fn_t)kmd_sym("ipo_fs_list_dir");
    if (!fn) return -1;
    uts_uint_t sz_u = UTS_UINT_VAL((uint64_t)out_size);
    uts_int_t len_i = UTS_INT_INIT;
    fn(path, out, &sz_u, &len_i);
    int32_t r = kmd_i32(&len_i);
    uts_uint_free(&sz_u); uts_int_free(&len_i);
    return (int)r;
}

int kmd_ipo_fs_read(int fd, void *buffer, uint32_t size, uint64_t offset) {
    typedef void (*fn_t)(const uts_int_t *, void *, const uts_uint_t *, const uts_uint_t *, uts_int_t *);
    static fn_t fn = NULL;
    if (!fn) fn = (fn_t)kmd_sym("ipo_fs_read");
    if (!fn) return -1;
    uts_int_t fd_i = UTS_INT_VAL((int64_t)fd);
    uts_uint_t sz_u = UTS_UINT_VAL((uint64_t)size);
    uts_uint_t off_u = UTS_UINT_VAL(offset);
    uts_int_t out_i = UTS_INT_INIT;
    fn(&fd_i, buffer, &sz_u, &off_u, &out_i);
    int32_t r = kmd_i32(&out_i);
    uts_int_free(&fd_i); uts_uint_free(&sz_u); uts_uint_free(&off_u); uts_int_free(&out_i);
    return (int)r;
}

int kmd_ipo_fs_write(int fd, const void *buffer, uint32_t size, uint64_t offset) {
    typedef void (*fn_t)(const uts_int_t *, const void *, const uts_uint_t *, const uts_uint_t *, uts_int_t *);
    static fn_t fn = NULL;
    if (!fn) fn = (fn_t)kmd_sym("ipo_fs_write");
    if (!fn) return -1;
    uts_int_t fd_i = UTS_INT_VAL((int64_t)fd);
    uts_uint_t sz_u = UTS_UINT_VAL((uint64_t)size);
    uts_uint_t off_u = UTS_UINT_VAL(offset);
    uts_int_t out_i = UTS_INT_INIT;
    fn(&fd_i, buffer, &sz_u, &off_u, &out_i);
    int32_t r = kmd_i32(&out_i);
    uts_int_free(&fd_i); uts_uint_free(&sz_u); uts_uint_free(&off_u); uts_int_free(&out_i);
    return (int)r;
}

bool kmd_ipo_fs_truncate(const char *path, uint64_t new_size) {
    typedef void (*fn_t)(const char *, const uts_uint_t *, uts_bool_t *);
    static fn_t fn = NULL;
    if (!fn) fn = (fn_t)kmd_sym("ipo_fs_truncate");
    if (!fn) return false;
    uts_uint_t sz_u = UTS_UINT_VAL(new_size);
    uts_bool_t ok_b = UTS_BOOL_INIT;
    fn(path, &sz_u, &ok_b);
    bool r = uts_bool_get(&ok_b);
    uts_uint_free(&sz_u); uts_bool_free(&ok_b);
    return r;
}

uint32_t kmd_process_mmap(void *proc, uint32_t hint, uint32_t len, uint32_t prot, uint32_t flags) {
    typedef void (*fn_t)(void *, const uts_uint_t *, const uts_uint_t *, const uts_uint_t *, const uts_uint_t *, uts_uint_t *);
    static fn_t fn = NULL;
    if (!fn) fn = (fn_t)kmd_sym("process_mmap");
    if (!fn) return 0u;
    uts_uint_t h_u = UTS_UINT_VAL((uint64_t)hint);
    uts_uint_t l_u = UTS_UINT_VAL((uint64_t)len);
    uts_uint_t p_u = UTS_UINT_VAL((uint64_t)prot);
    uts_uint_t f_u = UTS_UINT_VAL((uint64_t)flags);
    uts_uint_t out_u = UTS_UINT_INIT;
    fn(proc, &h_u, &l_u, &p_u, &f_u, &out_u);
    uint32_t r = kmd_u32(&out_u);
    uts_uint_free(&h_u); uts_uint_free(&l_u); uts_uint_free(&p_u); uts_uint_free(&f_u); uts_uint_free(&out_u);
    return r;
}

int kmd_process_munmap(void *proc, uint32_t addr, uint32_t len) {
    typedef void (*fn_t)(void *, const uts_uint_t *, const uts_uint_t *, uts_int_t *);
    static fn_t fn = NULL;
    if (!fn) fn = (fn_t)kmd_sym("process_munmap");
    if (!fn) return -1;
    uts_uint_t a_u = UTS_UINT_VAL((uint64_t)addr);
    uts_uint_t l_u = UTS_UINT_VAL((uint64_t)len);
    uts_int_t rc_i = UTS_INT_INIT;
    fn(proc, &a_u, &l_u, &rc_i);
    int32_t r = kmd_i32(&rc_i);
    uts_uint_free(&a_u); uts_uint_free(&l_u); uts_int_free(&rc_i);
    return (int)r;
}

int kmd_process_mprotect(void *proc, uint32_t addr, uint32_t len, uint32_t prot) {
    typedef void (*fn_t)(void *, const uts_uint_t *, const uts_uint_t *, const uts_uint_t *, uts_int_t *);
    static fn_t fn = NULL;
    if (!fn) fn = (fn_t)kmd_sym("process_mprotect");
    if (!fn) return -1;
    uts_uint_t a_u = UTS_UINT_VAL((uint64_t)addr);
    uts_uint_t l_u = UTS_UINT_VAL((uint64_t)len);
    uts_uint_t p_u = UTS_UINT_VAL((uint64_t)prot);
    uts_int_t rc_i = UTS_INT_INIT;
    fn(proc, &a_u, &l_u, &p_u, &rc_i);
    int32_t r = kmd_i32(&rc_i);
    uts_uint_free(&a_u); uts_uint_free(&l_u); uts_uint_free(&p_u); uts_int_free(&rc_i);
    return (int)r;
}

bool kmd_address_space_set_identity_range(void *space, uint32_t vaddr, uint32_t len, bool mapped) {
    typedef void (*fn_t)(void *, const uts_uint_t *, const uts_uint_t *, const uts_bool_t *, uts_bool_t *);
    static fn_t fn = NULL;
    if (!fn) fn = (fn_t)kmd_sym("address_space_set_identity_range");
    if (!fn) return false;
    uts_uint_t v_u = UTS_UINT_VAL((uint64_t)vaddr);
    uts_uint_t l_u = UTS_UINT_VAL((uint64_t)len);
    uts_bool_t m_b = UTS_BOOL_VAL(mapped);
    uts_bool_t ok_b = UTS_BOOL_INIT;
    fn(space, &v_u, &l_u, &m_b, &ok_b);
    bool r = uts_bool_get(&ok_b);
    uts_uint_free(&v_u); uts_uint_free(&l_u); uts_bool_free(&m_b); uts_bool_free(&ok_b);
    return r;
}

int kmd_smp_submit_task(uint32_t target_cpu, smp_work_fn_t work_fn, uint32_t arg, uint32_t flags, uint32_t *out_task_id) {
    typedef void (*fn_t)(const uts_uint_t *, smp_work_fn_t, const uts_uint_t *, const uts_uint_t *, uts_uint_t *, uts_int_t *);
    fn_t fn = (fn_t)kmd_sym("smp_submit_task");
    if (!fn) return -1;
    uts_uint_t cpu_u = UTS_UINT_VAL((uint64_t)target_cpu);
    uts_uint_t arg_u = UTS_UINT_VAL((uint64_t)arg);
    uts_uint_t flg_u = UTS_UINT_VAL((uint64_t)flags);
    uts_uint_t tid_u = UTS_UINT_INIT;
    uts_int_t rc_i = UTS_INT_INIT;
    fn(&cpu_u, work_fn, &arg_u, &flg_u, &tid_u, &rc_i);
    if (out_task_id) *out_task_id = kmd_u32(&tid_u);
    int32_t r = kmd_i32(&rc_i);
    uts_uint_free(&cpu_u); uts_uint_free(&arg_u); uts_uint_free(&flg_u); uts_uint_free(&tid_u); uts_int_free(&rc_i);
    return (int)r;
}

int kmd_smp_wait_task(uint32_t task_id, uint32_t timeout_ms, void *out_res) {
    typedef void (*fn_t)(const uts_uint_t *, const uts_uint_t *, void *, uts_int_t *);
    fn_t fn = (fn_t)kmd_sym("smp_wait_task");
    if (!fn) return -1;
    uts_uint_t tid_u = UTS_UINT_VAL((uint64_t)task_id);
    uts_uint_t to_u = UTS_UINT_VAL((uint64_t)timeout_ms);
    uts_int_t rc_i = UTS_INT_INIT;
    fn(&tid_u, &to_u, out_res, &rc_i);
    int32_t r = kmd_i32(&rc_i);
    uts_uint_free(&tid_u); uts_uint_free(&to_u); uts_int_free(&rc_i);
    return (int)r;
}

uint32_t kmd_irq_register_handler(uint8_t irq, void (*handler)(uint8_t, void *), void *ctx, uint32_t owner_pid) {
    typedef void (*fn_t)(const uts_uint_t *, void (*)(uint8_t, void *), void *, const uts_uint_t *, uts_uint_t *);
    fn_t fn = (fn_t)kmd_sym("irq_register_handler");
    if (!fn) return 0u;
    uts_uint_t irq_u = UTS_UINT_VAL((uint64_t)irq);
    uts_uint_t pid_u = UTS_UINT_VAL((uint64_t)owner_pid);
    uts_uint_t h_u = UTS_UINT_INIT;
    fn(&irq_u, handler, ctx, &pid_u, &h_u);
    uint32_t r = kmd_u32(&h_u);
    uts_uint_free(&irq_u); uts_uint_free(&pid_u); uts_uint_free(&h_u);
    return r;
}

int kmd_irq_unregister_handler(uint32_t handle, uint32_t caller_pid) {
    typedef void (*fn_t)(const uts_uint_t *, const uts_uint_t *, uts_int_t *);
    fn_t fn = (fn_t)kmd_sym("irq_unregister_handler");
    if (!fn) return -1;
    uts_uint_t h_u = UTS_UINT_VAL((uint64_t)handle);
    uts_uint_t pid_u = UTS_UINT_VAL((uint64_t)caller_pid);
    uts_int_t rc_i = UTS_INT_INIT;
    fn(&h_u, &pid_u, &rc_i);
    int32_t r = kmd_i32(&rc_i);
    uts_uint_free(&h_u); uts_uint_free(&pid_u); uts_int_free(&rc_i);
    return (int)r;
}

bool kmd_irq_enable(uint8_t irq) {
    typedef void (*fn_t)(const uts_uint_t *, uts_bool_t *);
    fn_t fn = (fn_t)kmd_sym("irq_enable");
    if (!fn) return false;
    uts_uint_t irq_u = UTS_UINT_VAL((uint64_t)irq);
    uts_bool_t ok_b = UTS_BOOL_INIT;
    fn(&irq_u, &ok_b);
    bool r = uts_bool_get(&ok_b);
    uts_uint_free(&irq_u); uts_bool_free(&ok_b);
    return r;
}

int kmd_async_start_task(const char *name, uint32_t interval_ms, void (*task_fn)(void)) {
    typedef void (*fn_t)(const char *, const uts_uint_t *, void (*)(void), uts_int_t *);
    fn_t fn = (fn_t)kmd_sym("async_start_task");
    if (!fn) return -1;
    uts_uint_t ms_u = UTS_UINT_VAL((uint64_t)interval_ms);
    uts_int_t rc_i = UTS_INT_INIT;
    fn(name, &ms_u, task_fn, &rc_i);
    int32_t r = kmd_i32(&rc_i);
    uts_uint_free(&ms_u); uts_int_free(&rc_i);
    return (int)r;
}

int kmd_async_stop_task(const char *name) {
    typedef void (*fn_t)(const char *, uts_int_t *);
    fn_t fn = (fn_t)kmd_sym("async_stop_task");
    if (!fn) return -1;
    uts_int_t rc_i = UTS_INT_INIT;
    fn(name, &rc_i);
    int32_t r = kmd_i32(&rc_i);
    uts_int_free(&rc_i);
    return (int)r;
}

/* ---- PCI Bridge ---- */
static void kmd_pci_fill_compat(const pci_device_t *src, kmd_pci_device_compat_t *dst) {
    dst->bus              = (uint8_t)kmd_u32(&src->bus);
    dst->slot             = (uint8_t)kmd_u32(&src->slot);
    dst->func             = (uint8_t)kmd_u32(&src->func);
    dst->vendor_id        = (uint16_t)kmd_u32(&src->vendor_id);
    dst->device_id        = (uint16_t)kmd_u32(&src->device_id);
    dst->subsys_vendor_id = (uint16_t)kmd_u32(&src->subsys_vendor_id);
    dst->subsys_id        = (uint16_t)kmd_u32(&src->subsys_id);
    dst->revision_id      = (uint8_t)kmd_u32(&src->revision_id);
    dst->bar0             = kmd_u32(&src->bar0);
    dst->irq              = (uint8_t)kmd_u32(&src->irq);
    dst->class_code       = (uint8_t)kmd_u32(&src->class_code);
    dst->subclass         = (uint8_t)kmd_u32(&src->subclass);
    dst->prog_if          = (uint8_t)kmd_u32(&src->prog_if);
    dst->header_type      = (uint8_t)kmd_u32(&src->header_type);
    dst->bar              = NULL;
    dst->bar_count        = (size_t)kmd_u32(&src->bar_count);
    dst->bar_cap          = 0u;
    dst->vendor_name      = NULL;
    dst->device_name      = NULL;
}

uint32_t kmd_pci_get_count(void) {
    typedef void (*fn_t)(uts_uint_t *);
    fn_t fn = (fn_t)kmd_sym("pci_get_count");
    if (!fn) return 0u;
    uts_uint_t cnt = UTS_UINT_INIT;
    fn(&cnt);
    uint32_t r = kmd_u32(&cnt);
    uts_uint_free(&cnt);
    return r;
}

static const pci_device_t *kmd_pci_get_kern_dev(uint32_t index) {
    typedef const pci_device_t *(*fn_t)(const uts_uint_t *);
    fn_t fn = (fn_t)kmd_sym("pci_get_device");
    if (!fn) return NULL;
    uts_uint_t idx_u = UTS_UINT_VAL((uint64_t)index);
    const pci_device_t *d = fn(&idx_u);
    uts_uint_free(&idx_u);
    return d;
}

const kmd_pci_device_compat_t *kmd_pci_get_device(uint32_t index) {
    static kmd_pci_device_compat_t s_compat;
    const pci_device_t *d = kmd_pci_get_kern_dev(index);
    if (!d) return NULL;
    kmd_pci_fill_compat(d, &s_compat);
    return &s_compat;
}

bool kmd_pci_find_device(uint16_t vendor_id, uint16_t device_id, kmd_pci_device_compat_t *out_dev) {
    typedef const pci_device_t *(*fn_t)(const uts_uint_t *, const uts_uint_t *);
    fn_t fn = (fn_t)kmd_sym("pci_find_device");
    if (!fn) return false;
    uts_uint_t v_u = UTS_UINT_VAL((uint64_t)vendor_id);
    uts_uint_t d_u = UTS_UINT_VAL((uint64_t)device_id);
    const pci_device_t *res = fn(&v_u, &d_u);
    uts_uint_free(&v_u); uts_uint_free(&d_u);
    if (!res) return false;
    if (out_dev) kmd_pci_fill_compat(res, out_dev);
    return true;
}

bool kmd_pci_find_class(uint8_t class_code, uint8_t subclass, kmd_pci_device_compat_t *out_dev) {
    typedef const pci_device_t *(*fn_t)(const uts_uint_t *, const uts_uint_t *);
    fn_t fn = (fn_t)kmd_sym("pci_find_class");
    if (!fn) return false;
    uts_uint_t c_u = UTS_UINT_VAL((uint64_t)class_code);
    uts_uint_t s_u = UTS_UINT_VAL((uint64_t)subclass);
    const pci_device_t *res = fn(&c_u, &s_u);
    uts_uint_free(&c_u); uts_uint_free(&s_u);
    if (!res) return false;
    if (out_dev) kmd_pci_fill_compat(res, out_dev);
    return true;
}

static const pci_device_t *kmd_pci_find_kern_by_bdf(const kmd_pci_device_compat_t *dev) {
    if (!dev) return NULL;
    uint32_t n = kmd_pci_get_count();
    for (uint32_t i = 0u; i < n; i++) {
        const pci_device_t *kd = kmd_pci_get_kern_dev(i);
        if (!kd) continue;
        if ((uint8_t)kmd_u32(&kd->bus) == dev->bus &&
            (uint8_t)kmd_u32(&kd->slot) == dev->slot &&
            (uint8_t)kmd_u32(&kd->func) == dev->func) {
            return kd;
        }
    }
    return NULL;
}

void kmd_pci_enable_bus_mastering(const kmd_pci_device_compat_t *dev) {
    if (!dev) return;
    typedef void (*fn_t)(const uts_uint_t *, const uts_uint_t *, const uts_uint_t *);
    fn_t fn = (fn_t)kmd_sym("pci_enable_bus_mastering_bdf");
    if (!fn) return;
    uts_uint_t b_u = UTS_UINT_VAL((uint64_t)dev->bus);
    uts_uint_t s_u = UTS_UINT_VAL((uint64_t)dev->slot);
    uts_uint_t f_u = UTS_UINT_VAL((uint64_t)dev->func);
    fn(&b_u, &s_u, &f_u);
    uts_uint_free(&b_u); uts_uint_free(&s_u); uts_uint_free(&f_u);
}

uint32_t kmd_pci_read_dword(uint8_t bus, uint8_t slot, uint8_t func, uint8_t offset) {
    typedef void (*fn_t)(const uts_uint_t *, const uts_uint_t *, const uts_uint_t *, const uts_uint_t *, uts_uint_t *);
    static fn_t fn = NULL;
    if (!fn) fn = (fn_t)kmd_sym("pci_read_dword");
    if (!fn) return 0xFFFFFFFFu;
    uts_uint_t b = UTS_UINT_VAL((uint64_t)bus), s = UTS_UINT_VAL((uint64_t)slot);
    uts_uint_t f = UTS_UINT_VAL((uint64_t)func), o = UTS_UINT_VAL((uint64_t)offset);
    uts_uint_t v = UTS_UINT_INIT;
    fn(&b, &s, &f, &o, &v);
    uint32_t r = kmd_u32(&v);
    uts_uint_free(&b); uts_uint_free(&s); uts_uint_free(&f); uts_uint_free(&o); uts_uint_free(&v);
    return r;
}

uint16_t kmd_pci_read_word(uint8_t bus, uint8_t slot, uint8_t func, uint8_t offset) {
    typedef void (*fn_t)(const uts_uint_t *, const uts_uint_t *, const uts_uint_t *, const uts_uint_t *, uts_uint_t *);
    static fn_t fn = NULL;
    if (!fn) fn = (fn_t)kmd_sym("pci_read_word");
    if (!fn) return 0xFFFFu;
    uts_uint_t b = UTS_UINT_VAL((uint64_t)bus), s = UTS_UINT_VAL((uint64_t)slot);
    uts_uint_t f = UTS_UINT_VAL((uint64_t)func), o = UTS_UINT_VAL((uint64_t)offset);
    uts_uint_t v = UTS_UINT_INIT;
    fn(&b, &s, &f, &o, &v);
    uint16_t r = (uint16_t)kmd_u32(&v);
    uts_uint_free(&b); uts_uint_free(&s); uts_uint_free(&f); uts_uint_free(&o); uts_uint_free(&v);
    return r;
}

uint8_t kmd_pci_read_byte(uint8_t bus, uint8_t slot, uint8_t func, uint8_t offset) {
    typedef void (*fn_t)(const uts_uint_t *, const uts_uint_t *, const uts_uint_t *, const uts_uint_t *, uts_uint_t *);
    static fn_t fn = NULL;
    if (!fn) fn = (fn_t)kmd_sym("pci_read_byte");
    if (!fn) return 0xFFu;
    uts_uint_t b = UTS_UINT_VAL((uint64_t)bus), s = UTS_UINT_VAL((uint64_t)slot);
    uts_uint_t f = UTS_UINT_VAL((uint64_t)func), o = UTS_UINT_VAL((uint64_t)offset);
    uts_uint_t v = UTS_UINT_INIT;
    fn(&b, &s, &f, &o, &v);
    uint8_t r = (uint8_t)kmd_u32(&v);
    uts_uint_free(&b); uts_uint_free(&s); uts_uint_free(&f); uts_uint_free(&o); uts_uint_free(&v);
    return r;
}

void kmd_pci_write_dword(uint8_t bus, uint8_t slot, uint8_t func, uint8_t offset, uint32_t val) {
    typedef void (*fn_t)(const uts_uint_t *, const uts_uint_t *, const uts_uint_t *, const uts_uint_t *, const uts_uint_t *);
    static fn_t fn = NULL;
    if (!fn) fn = (fn_t)kmd_sym("pci_write_dword");
    if (!fn) return;
    uts_uint_t b = UTS_UINT_VAL((uint64_t)bus), s = UTS_UINT_VAL((uint64_t)slot);
    uts_uint_t f = UTS_UINT_VAL((uint64_t)func), o = UTS_UINT_VAL((uint64_t)offset);
    uts_uint_t v = UTS_UINT_VAL((uint64_t)val);
    fn(&b, &s, &f, &o, &v);
    uts_uint_free(&b); uts_uint_free(&s); uts_uint_free(&f); uts_uint_free(&o); uts_uint_free(&v);
}

void kmd_pci_write_word(uint8_t bus, uint8_t slot, uint8_t func, uint8_t offset, uint16_t val) {
    typedef void (*fn_t)(const uts_uint_t *, const uts_uint_t *, const uts_uint_t *, const uts_uint_t *, const uts_uint_t *);
    static fn_t fn = NULL;
    if (!fn) fn = (fn_t)kmd_sym("pci_write_word");
    if (!fn) return;
    uts_uint_t b = UTS_UINT_VAL((uint64_t)bus), s = UTS_UINT_VAL((uint64_t)slot);
    uts_uint_t f = UTS_UINT_VAL((uint64_t)func), o = UTS_UINT_VAL((uint64_t)offset);
    uts_uint_t v = UTS_UINT_VAL((uint64_t)val);
    fn(&b, &s, &f, &o, &v);
    uts_uint_free(&b); uts_uint_free(&s); uts_uint_free(&f); uts_uint_free(&o); uts_uint_free(&v);
}

bool kmd_pci_bar_is_io(const kmd_pci_device_compat_t *dev, uint8_t bar_idx) {
    const pci_device_t *kd = kmd_pci_find_kern_by_bdf(dev);
    if (!kd) return false;
    typedef void (*fn_t)(const pci_device_t *, const uts_uint_t *, uts_bool_t *);
    fn_t fn = (fn_t)kmd_sym("pci_bar_is_io");
    if (!fn) return false;
    uts_uint_t idx_u = UTS_UINT_VAL((uint64_t)bar_idx);
    uts_bool_t out_b = UTS_BOOL_INIT;
    fn(kd, &idx_u, &out_b);
    bool r = uts_bool_get(&out_b);
    uts_uint_free(&idx_u); uts_bool_free(&out_b);
    return r;
}

bool kmd_pci_bar_is_64bit(const kmd_pci_device_compat_t *dev, uint8_t bar_idx) {
    const pci_device_t *kd = kmd_pci_find_kern_by_bdf(dev);
    if (!kd) return false;
    typedef void (*fn_t)(const pci_device_t *, const uts_uint_t *, uts_bool_t *);
    fn_t fn = (fn_t)kmd_sym("pci_bar_is_64bit");
    if (!fn) return false;
    uts_uint_t idx_u = UTS_UINT_VAL((uint64_t)bar_idx);
    uts_bool_t out_b = UTS_BOOL_INIT;
    fn(kd, &idx_u, &out_b);
    bool r = uts_bool_get(&out_b);
    uts_uint_free(&idx_u); uts_bool_free(&out_b);
    return r;
}

uint64_t kmd_pci_get_bar_addr(const kmd_pci_device_compat_t *dev, uint8_t bar_idx) {
    const pci_device_t *kd = kmd_pci_find_kern_by_bdf(dev);
    if (!kd) return 0ULL;
    typedef void (*fn_t)(const pci_device_t *, const uts_uint_t *, uts_uint_t *);
    fn_t fn = (fn_t)kmd_sym("pci_get_bar_addr");
    if (!fn) return 0ULL;
    uts_uint_t idx_u = UTS_UINT_VAL((uint64_t)bar_idx);
    uts_uint_t out_u = UTS_UINT_INIT;
    fn(kd, &idx_u, &out_u);
    uint64_t r = kmd_u64(&out_u);
    uts_uint_free(&idx_u); uts_uint_free(&out_u);
    return r;
}

void *kmd_pci_map_bar(uint64_t phys_addr, size_t size) {
    typedef void *(*fn_t)(const uts_uint_t *, const uts_uint_t *);
    fn_t fn = (fn_t)kmd_sym("pci_map_bar");
    if (!fn) return NULL;
    uts_uint_t p_u = UTS_UINT_VAL(phys_addr);
    uts_uint_t s_u = UTS_UINT_VAL((uint64_t)size);
    void *r = fn(&p_u, &s_u);
    uts_uint_free(&p_u); uts_uint_free(&s_u);
    return r;
}

/* ---- Input / PS2 / HW Bridge ---- */
uint32_t kmd_ipo_input_dev_register(const ipo_input_dev_desc_t *desc, uint32_t owner_pid) {
    typedef void (*fn_t)(const ipo_input_dev_desc_t *, const uts_uint_t *, uts_uint_t *);
    fn_t fn = (fn_t)kmd_sym("ipo_input_dev_register");
    if (!fn) return 0u;
    uts_uint_t pid_u = UTS_UINT_VAL((uint64_t)owner_pid);
    uts_uint_t id_u = UTS_UINT_INIT;
    fn(desc, &pid_u, &id_u);
    uint32_t r = kmd_u32(&id_u);
    uts_uint_free(&pid_u); uts_uint_free(&id_u);
    return r;
}

int kmd_ipo_input_dev_unregister(uint32_t dev_id, uint32_t caller_pid) {
    typedef void (*fn_t)(const uts_uint_t *, const uts_uint_t *, uts_int_t *);
    fn_t fn = (fn_t)kmd_sym("ipo_input_dev_unregister");
    if (!fn) return -1;
    uts_uint_t d_u = UTS_UINT_VAL((uint64_t)dev_id);
    uts_uint_t p_u = UTS_UINT_VAL((uint64_t)caller_pid);
    uts_int_t rc_i = UTS_INT_INIT;
    fn(&d_u, &p_u, &rc_i);
    int32_t r = kmd_i32(&rc_i);
    uts_uint_free(&d_u); uts_uint_free(&p_u); uts_int_free(&rc_i);
    return (int)r;
}

int kmd_ipo_input_dev_emit(uint32_t dev_id, const ipo_input_event_t *ev, uint32_t caller_pid) {
    typedef void (*fn_t)(const uts_uint_t *, const ipo_input_event_t *, const uts_uint_t *, uts_int_t *);
    static fn_t fn = NULL;
    if (!fn) fn = (fn_t)kmd_sym("ipo_input_dev_emit");
    if (!fn) return -1;
    uts_uint_t d_u = UTS_UINT_VAL((uint64_t)dev_id);
    uts_uint_t p_u = UTS_UINT_VAL((uint64_t)caller_pid);
    uts_int_t rc_i = UTS_INT_INIT;
    fn(&d_u, ev, &p_u, &rc_i);
    int32_t r = kmd_i32(&rc_i);
    uts_uint_free(&d_u); uts_uint_free(&p_u); uts_int_free(&rc_i);
    return (int)r;
}

uint32_t kmd_ipo_ps2_hook_register(uint32_t chan_mask, uint32_t flags, uint32_t owner_pid) {
    typedef void (*fn_t)(const uts_uint_t *, const uts_uint_t *, const uts_uint_t *, uts_uint_t *);
    fn_t fn = (fn_t)kmd_sym("ipo_ps2_hook_register");
    if (!fn) return 0u;
    uts_uint_t c_u = UTS_UINT_VAL((uint64_t)chan_mask);
    uts_uint_t f_u = UTS_UINT_VAL((uint64_t)flags);
    uts_uint_t p_u = UTS_UINT_VAL((uint64_t)owner_pid);
    uts_uint_t h_u = UTS_UINT_INIT;
    fn(&c_u, &f_u, &p_u, &h_u);
    uint32_t r = kmd_u32(&h_u);
    uts_uint_free(&c_u); uts_uint_free(&f_u); uts_uint_free(&p_u); uts_uint_free(&h_u);
    return r;
}

int kmd_ipo_ps2_hook_unregister(uint32_t handle, uint32_t caller_pid) {
    typedef void (*fn_t)(const uts_uint_t *, const uts_uint_t *, uts_int_t *);
    fn_t fn = (fn_t)kmd_sym("ipo_ps2_hook_unregister");
    if (!fn) return -1;
    uts_uint_t h_u = UTS_UINT_VAL((uint64_t)handle);
    uts_uint_t p_u = UTS_UINT_VAL((uint64_t)caller_pid);
    uts_int_t rc_i = UTS_INT_INIT;
    fn(&h_u, &p_u, &rc_i);
    int32_t r = kmd_i32(&rc_i);
    uts_uint_free(&h_u); uts_uint_free(&p_u); uts_int_free(&rc_i);
    return (int)r;
}

uint32_t kmd_ipo_ps2_hook_poll(uint32_t handle, uint32_t caller_pid,
                               ipo_ps2_byte_event_t *out_events, uint32_t max_count) {
    typedef void (*fn_t)(const uts_uint_t *, const uts_uint_t *, ipo_ps2_byte_event_t *, const uts_uint_t *, uts_uint_t *);
    static fn_t fn = NULL;
    if (!fn) fn = (fn_t)kmd_sym("ipo_ps2_hook_poll");
    if (!fn) return 0u;
    uts_uint_t h_u = UTS_UINT_VAL((uint64_t)handle);
    uts_uint_t p_u = UTS_UINT_VAL((uint64_t)caller_pid);
    uts_uint_t m_u = UTS_UINT_VAL((uint64_t)max_count);
    uts_uint_t c_u = UTS_UINT_INIT;
    fn(&h_u, &p_u, out_events, &m_u, &c_u);
    uint32_t r = kmd_u32(&c_u);
    uts_uint_free(&h_u); uts_uint_free(&p_u); uts_uint_free(&m_u); uts_uint_free(&c_u);
    return r;
}

int kmd_ipo_ps2_transact(const ipo_ps2_transact_req_t *req) {
    typedef void (*fn_t)(const ipo_ps2_transact_req_t *, uts_int_t *);
    fn_t fn = (fn_t)kmd_sym("ipo_ps2_transact");
    if (!fn) return -1;
    uts_int_t rc_i = UTS_INT_INIT;
    fn(req, &rc_i);
    int32_t r = kmd_i32(&rc_i);
    uts_int_free(&rc_i);
    return (int)r;
}

void *kmd_ipo_hw_map_mmio(uint64_t phys_addr, uint32_t size, uint32_t flags, uint32_t owner_pid) {
    typedef void *(*fn_t)(const uts_uint_t *, const uts_uint_t *, const uts_uint_t *, const uts_uint_t *);
    fn_t fn = (fn_t)kmd_sym("ipo_hw_map_mmio");
    if (!fn) return NULL;
    uts_uint_t a_u = UTS_UINT_VAL(phys_addr);
    uts_uint_t s_u = UTS_UINT_VAL((uint64_t)size);
    uts_uint_t f_u = UTS_UINT_VAL((uint64_t)flags);
    uts_uint_t p_u = UTS_UINT_VAL((uint64_t)owner_pid);
    void *r = fn(&a_u, &s_u, &f_u, &p_u);
    uts_uint_free(&a_u); uts_uint_free(&s_u); uts_uint_free(&f_u); uts_uint_free(&p_u);
    return r;
}

int kmd_ipo_hw_unmap_mmio(void *virt_addr, uint32_t size, uint32_t caller_pid) {
    typedef void (*fn_t)(void *, const uts_uint_t *, const uts_uint_t *, uts_int_t *);
    fn_t fn = (fn_t)kmd_sym("ipo_hw_unmap_mmio");
    if (!fn) return -1;
    uts_uint_t s_u = UTS_UINT_VAL((uint64_t)size);
    uts_uint_t p_u = UTS_UINT_VAL((uint64_t)caller_pid);
    uts_int_t rc_i = UTS_INT_INIT;
    fn(virt_addr, &s_u, &p_u, &rc_i);
    int32_t r = kmd_i32(&rc_i);
    uts_uint_free(&s_u); uts_uint_free(&p_u); uts_int_free(&rc_i);
    return (int)r;
}

void *kmd_ipo_hw_alloc_dma(uint32_t size, uint32_t alignment, uint64_t *out_phys, uint32_t owner_pid) {
    typedef void *(*fn_t)(const uts_uint_t *, const uts_uint_t *, uts_uint_t *, const uts_uint_t *);
    fn_t fn = (fn_t)kmd_sym("ipo_hw_alloc_dma");
    if (!fn) return NULL;
    uts_uint_t s_u = UTS_UINT_VAL((uint64_t)size);
    uts_uint_t a_u = UTS_UINT_VAL((uint64_t)alignment);
    uts_uint_t ph_u = UTS_UINT_INIT;
    uts_uint_t p_u = UTS_UINT_VAL((uint64_t)owner_pid);
    void *r = fn(&s_u, &a_u, &ph_u, &p_u);
    if (out_phys) *out_phys = kmd_u64(&ph_u);
    uts_uint_free(&s_u); uts_uint_free(&a_u); uts_uint_free(&ph_u); uts_uint_free(&p_u);
    return r;
}

int kmd_ipo_hw_free_dma(void *virt_addr, uint32_t caller_pid) {
    typedef void (*fn_t)(void *, const uts_uint_t *, uts_int_t *);
    fn_t fn = (fn_t)kmd_sym("ipo_hw_free_dma");
    if (!fn) return -1;
    uts_uint_t p_u = UTS_UINT_VAL((uint64_t)caller_pid);
    uts_int_t rc_i = UTS_INT_INIT;
    fn(virt_addr, &p_u, &rc_i);
    int32_t r = kmd_i32(&rc_i);
    uts_uint_free(&p_u); uts_int_free(&rc_i);
    return (int)r;
}

uint64_t kmd_ipo_hw_virt_to_phys(const void *virt_addr, uint32_t caller_pid) {
    typedef void (*fn_t)(const void *, const uts_uint_t *, uts_uint_t *);
    static fn_t fn = NULL;
    if (!fn) fn = (fn_t)kmd_sym("ipo_hw_virt_to_phys");
    if (!fn) return 0ULL;
    uts_uint_t p_u = UTS_UINT_VAL((uint64_t)caller_pid);
    uts_uint_t ph_u = UTS_UINT_INIT;
    fn(virt_addr, &p_u, &ph_u);
    uint64_t r = kmd_u64(&ph_u);
    uts_uint_free(&p_u); uts_uint_free(&ph_u);
    return r;
}

uint32_t kmd_ipo_ext_register(const void *desc, uint32_t owner_pid) {
    typedef void (*fn_t)(const void *, const uts_uint_t *, uts_uint_t *);
    fn_t fn = (fn_t)kmd_sym("ipo_ext_register");
    if (!fn) return 0u;
    uts_uint_t p_u = UTS_UINT_VAL((uint64_t)owner_pid);
    uts_uint_t id_u = UTS_UINT_INIT;
    fn(desc, &p_u, &id_u);
    uint32_t r = kmd_u32(&id_u);
    uts_uint_free(&p_u); uts_uint_free(&id_u);
    return r;
}

int kmd_ipo_ext_unregister(uint32_t ext_id, uint32_t caller_pid) {
    typedef void (*fn_t)(const uts_uint_t *, const uts_uint_t *, uts_int_t *);
    fn_t fn = (fn_t)kmd_sym("ipo_ext_unregister");
    if (!fn) return -1;
    uts_uint_t id_u = UTS_UINT_VAL((uint64_t)ext_id);
    uts_uint_t p_u = UTS_UINT_VAL((uint64_t)caller_pid);
    uts_int_t rc_i = UTS_INT_INIT;
    fn(&id_u, &p_u, &rc_i);
    int32_t r = kmd_i32(&rc_i);
    uts_uint_free(&id_u); uts_uint_free(&p_u); uts_int_free(&rc_i);
    return (int)r;
}

uint32_t kmd_ipo_chan_register(const void *desc, uint32_t owner_pid) {
    typedef void (*fn_t)(const void *, const uts_uint_t *, uts_uint_t *);
    fn_t fn = (fn_t)kmd_sym("ipo_chan_register");
    if (!fn) return 0u;
    uts_uint_t p_u = UTS_UINT_VAL((uint64_t)owner_pid);
    uts_uint_t id_u = UTS_UINT_INIT;
    fn(desc, &p_u, &id_u);
    uint32_t r = kmd_u32(&id_u);
    uts_uint_free(&p_u); uts_uint_free(&id_u);
    return r;
}

int kmd_ipo_chan_unregister(uint32_t chan_id, uint32_t caller_pid) {
    typedef void (*fn_t)(const uts_uint_t *, const uts_uint_t *, uts_int_t *);
    fn_t fn = (fn_t)kmd_sym("ipo_chan_unregister");
    if (!fn) return -1;
    uts_uint_t id_u = UTS_UINT_VAL((uint64_t)chan_id);
    uts_uint_t p_u = UTS_UINT_VAL((uint64_t)caller_pid);
    uts_int_t rc_i = UTS_INT_INIT;
    fn(&id_u, &p_u, &rc_i);
    int32_t r = kmd_i32(&rc_i);
    uts_uint_free(&id_u); uts_uint_free(&p_u); uts_int_free(&rc_i);
    return (int)r;
}

void kmd_bind_pci_network_device(uint16_t target_vid, uint16_t target_did,
                                 uint8_t target_bus, uint8_t target_slot, uint8_t target_func,
                                 const char *driver_name, void *driver_ptr, bool attached) {
    typedef const device_node_t *(*get_list_t)(void);
    typedef void (*set_drv_t)(const uts_uint_t *, const char *, void *, uts_int_t *);
    typedef void (*set_st_t)(const uts_uint_t *, const uts_uint_t *, uts_int_t *);
    get_list_t get_list = (get_list_t)kmd_sym("device_get_list");
    set_drv_t set_drv = (set_drv_t)kmd_sym("device_set_driver");
    set_st_t set_st = (set_st_t)kmd_sym("device_set_state");
    if (!get_list || !set_drv || !set_st) return;

    const device_node_t *curr = get_list();
    while (curr) {
        if (kmd_u32(&curr->type) == DEVICE_TYPE_NETWORK &&
            (uint16_t)kmd_u32(&curr->res.vendor_id) == target_vid &&
            (uint16_t)kmd_u32(&curr->res.device_id) == target_did &&
            (uint8_t)kmd_u32(&curr->res.pci_bus) == target_bus &&
            (uint8_t)kmd_u32(&curr->res.pci_slot) == target_slot &&
            (uint8_t)kmd_u32(&curr->res.pci_func) == target_func) {
            uts_uint_t st_u = UTS_UINT_VAL((uint64_t)(attached ? DEVICE_STATE_ACTIVE : DEVICE_STATE_DISCOVERED));
            uts_int_t rc_i = UTS_INT_INIT;
            set_drv(&curr->id, attached ? driver_name : "", attached ? driver_ptr : NULL, &rc_i);
            set_st(&curr->id, &st_u, &rc_i);
            uts_uint_free(&st_u);
            uts_int_free(&rc_i);
            break;
        }
        curr = curr->next;
    }
}

static bool kmd_call_bool_out(const char *sym_name) {
    typedef void (*fn_t)(uts_bool_t *);
    fn_t fn = (fn_t)kmd_sym(sym_name);
    if (!fn) return false;
    uts_bool_t b = UTS_BOOL_INIT;
    fn(&b);
    bool r = uts_bool_get(&b);
    uts_bool_free(&b);
    return r;
}

bool kmd_wm_session_active(void) { return kmd_call_bool_out("wm_session_active"); }
bool kmd_vga_is_graphics_mode(void) { return kmd_call_bool_out("vga_is_graphics_mode"); }
bool kmd_system_is_interrupted(void) { return kmd_call_bool_out("system_is_interrupted"); }
bool kmd_keyboard_is_ctrl_pressed(void) { return kmd_call_bool_out("keyboard_is_ctrl_pressed"); }
bool kmd_keyboard_is_app_input_mode(void) { return kmd_call_bool_out("keyboard_is_app_input_mode"); }

uint8_t kmd_keyboard_get_scancode(void) {
    typedef void (*fn_t)(uts_uint_t *);
    static fn_t fn = NULL;
    if (!fn) fn = (fn_t)kmd_sym("keyboard_get_scancode");
    if (!fn) return 0u;
    uts_uint_t sc_u = UTS_UINT_INIT;
    fn(&sc_u);
    uint8_t r = (uint8_t)kmd_u32(&sc_u);
    uts_uint_free(&sc_u);
    return r;
}

uint64_t kmd_read_tsc(void) {
    typedef void (*fn_t)(uts_uint_t *);
    static fn_t fn = NULL;
    if (!fn) fn = (fn_t)kmd_sym("read_tsc");
    if (!fn) return 0ULL;
    uts_uint_t t_u = UTS_UINT_INIT;
    fn(&t_u);
    uint64_t r = kmd_u64(&t_u);
    uts_uint_free(&t_u);
    return r;
}

int kmd_ipo_chan_get_info(uint32_t chan_id, void *out_info) {
    typedef void (*fn_t)(const uts_uint_t *, void *, uts_int_t *);
    fn_t fn = (fn_t)kmd_sym("ipo_chan_get_info");
    if (!fn) return -1;
    uts_uint_t id_u = UTS_UINT_VAL((uint64_t)chan_id);
    uts_int_t rc_i = UTS_INT_INIT;
    fn(&id_u, out_info, &rc_i);
    int32_t r = kmd_i32(&rc_i);
    uts_uint_free(&id_u); uts_int_free(&rc_i);
    return (int)r;
}

void kmd_ipo_chan_deliver_rx(uint32_t chan_id, const void *frame, uint32_t len) {
    typedef void (*fn_t)(const uts_uint_t *, const void *, const uts_uint_t *);
    static fn_t fn = NULL;
    if (!fn) fn = (fn_t)kmd_sym("ipo_chan_deliver_rx");
    if (!fn) return;
    uts_uint_t id_u = UTS_UINT_VAL((uint64_t)chan_id);
    uts_uint_t len_u = UTS_UINT_VAL((uint64_t)len);
    fn(&id_u, frame, &len_u);
    uts_uint_free(&id_u); uts_uint_free(&len_u);
}

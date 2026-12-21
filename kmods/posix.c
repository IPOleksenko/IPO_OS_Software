#include "kmd_api.h"
#include "../include/kernel/process.h"
#include "../include/kernel/smp.h"
#include "../include/syscall.h"
#include "../include/file_system/ipo_fs.h"

/* External kernel symbols resolved by kmd_crt.s */
extern int printf(const char *fmt, ...);
extern int snprintf(char *str, size_t size, const char *fmt, ...);
extern int ipo_fs_open(const char *path);
extern int ipo_fs_close(int fd);
extern int ipo_fs_create(const char *path, uint8_t type);
extern bool ipo_fs_ftruncate(int fd, uint64_t new_size);
extern bool ipo_fs_mkdir(const char *path);
extern bool ipo_fs_rmdir(const char *path);
extern bool ipo_fs_delete(const char *path);
extern bool ipo_fs_stat(const char *path, struct ipo_inode *out);
extern bool ipo_fs_rename(const char *oldpath, const char *newpath);
extern int ipo_fs_list_dir(const char *path, char *out, int out_size);
extern int ipo_fs_read(int fd, void *buffer, uint32_t size, uint64_t offset);
extern int ipo_fs_write(int fd, const void *buffer, uint32_t size, uint64_t offset);
extern bool ipo_fs_truncate(const char *path, uint64_t new_size);
extern void ipo_register_syscall(uint32_t num, void *handler);
extern void ipo_unregister_syscall(uint32_t num);
extern void *ipo_get_syscall_handler(uint32_t num);
extern process_t *process_get_current(void);
extern void process_set_return_format(process_t *proc, const char *fmt);
extern bool process_has_explicit_return(const process_t *proc);
extern void process_set_proc_exit_code(process_t *proc, int code);
extern void process_thread_main_exit(process_t *proc);
extern bool process_is_running(const process_t *proc);
extern void process_yield(void);
extern uint32_t process_mmap(process_t *proc, uint32_t hint, uint32_t len, uint32_t prot, uint32_t flags);
extern int process_munmap(process_t *proc, uint32_t addr, uint32_t len);
extern int process_mprotect(process_t *proc, uint32_t addr, uint32_t len, uint32_t prot);
extern void *memory_page_alloc(void);
extern void memory_page_free(void *page);
extern bool address_space_activate_kernel(void);
extern uint64_t arch_mmu_get_root(void);
extern void arch_mmu_set_root(uint64_t root_paddr);
extern void smp_tlb_shootdown(uint64_t root_paddr, uint32_t vaddr, bool flush_all);
extern void smp_preempt_disable(void);
extern void smp_preempt_enable(void);

static inline void p_lock(spinlock_t *sl) {
    smp_preempt_disable();
    spin_lock(sl);
}

static inline void p_unlock(spinlock_t *sl) {
    spin_unlock(sl);
    smp_preempt_enable();
}

#define spin_lock(sl)   p_lock(sl)
#define spin_unlock(sl) p_unlock(sl)
extern void syscall_update_exception_page_directory(void);
extern bool address_space_set_identity_range(void *space, uint32_t vaddr, uint32_t len, bool mapped);
typedef struct posix_addr_space {
    uint64_t root_paddr;
    uint8_t  paging_levels;
    uint8_t  _pad[3];
    void   **owned_pages;
    uint32_t owned_count;
    uint32_t owned_cap;
    struct posix_addr_space *next;
} posix_addr_space_t;
extern posix_addr_space_t *s_space_list;
extern int binfmt_register(const char *name, const uint8_t *magic, uint32_t magic_len, uint32_t offset, const char *runner_path);
extern int smp_submit_task(uint32_t target_cpu, uint32_t (*work_fn)(uint32_t, uintptr_t), uint32_t arg, uint32_t flags, uint32_t *out_task_id);
extern int smp_wait_task(uint32_t task_id, uint32_t timeout_ms, smp_task_result_t *out_res);
extern void timer_update(void);
extern void rtc_get_seconds_parts(uint64_t *out_sec, uint32_t *out_ms);
static void posix_realtime_now(int64_t *out_sec, uint32_t *out_nsec) {
    uint64_t raw_sec = 0ULL;
    uint32_t ms = 0u;
    rtc_get_seconds_parts(&raw_sec, &ms);
    /* IPO_OS RTC counts seconds from proleptic year 0000-01-01; subtract 1970-01-01 offset. */
    const uint64_t UNIX_EPOCH_OFFSET = 62167219200ULL;
    if (out_sec) *out_sec = (raw_sec >= UNIX_EPOCH_OFFSET) ? (int64_t)(raw_sec - UNIX_EPOCH_OFFSET) : 0LL;
    if (out_nsec) *out_nsec = (ms % 1000u) * 1000000u;
}
extern uint32_t arch_cpu_read_timestamp(void);

/* Kernel IDT64 tables */
typedef struct __attribute__((packed)) {
    uint16_t offset_lo;
    uint16_t selector;
    uint8_t  ist;
    uint8_t  type_attr;
    uint16_t offset_mid;
    uint32_t offset_hi;
    uint32_t zero;
} idt64_entry_t;

extern idt64_entry_t *ipo_idt_table64;
extern uint32_t cpu_exception_table_count;
typedef struct {
    uint64_t *gdt;
    void *idt32;
    idt64_entry_t *idt64;
} cpu_exc_tbl_head_t;
extern uint8_t *cpu_exception_tables; /* opaque array, stride checked or read via sidt */

/* Assembly routines in posix_asm.asm */
extern void posix_syscall64_entry(void);
extern int posix_enter_longmode64(uint32_t entry_rip, uint32_t user_rsp, uint32_t fs_base, uint32_t *out_esp32);
extern void posix_exit_longmode64(uint32_t saved_esp32, int exit_code) __attribute__((noreturn));
extern void *posix_thread_trampoline(void *boot_info);
void posix_ensure_cpu_init(void);
extern bool ipo_fs_mkdir(const char *path);
extern bool ipo_fs_rmdir(const char *path);
extern bool ipo_fs_ftruncate(int fd, uint64_t new_size);
extern uint32_t posix_irq64_stub_table[17];
extern uint64_t posix_orig_irq_handlers[17];
extern void     posix_ud64_stub(void);
extern uint64_t posix_orig_ud_handler;
extern void     posix_pf64_stub(void);
extern uint64_t posix_orig_pf_handler;
extern uint64_t posix_pf_diag_buf[8];
extern void     posix_gp64_stub(void);
extern uint64_t posix_orig_gp_handler;
extern uint64_t posix_gp_diag_buf[14];
extern uint64_t posix_read_msr(uint32_t msr);
extern void posix_write_msr(uint32_t msr, uint64_t val);
extern uint32_t posix_read_idtr_base(void);
extern uint32_t posix_read_gdtr_base(void);
extern uint32_t posix_read_tr(void);
extern void posix_call_with_stack32(uint32_t new_esp, void (*fn)(void *), void *arg);

/* MSRs */
#define MSR_EFER        0xC0000080u
#define MSR_STAR        0xC0000081u
#define MSR_LSTAR       0xC0000082u
#define MSR_FMASK       0xC0000084u
#define MSR_FS_BASE     0xC0000100u

/* Custom IPO_OS syscalls exposed by posix.kmd */
#define IPO_SYSCALL_POSIX_ENTER64 0x2100u

/* Linux x86_64 syscall numbers */
#define LINUX_SYS_read              0
#define LINUX_SYS_write             1
#define LINUX_SYS_open              2
#define LINUX_SYS_close             3
#define LINUX_SYS_stat              4
#define LINUX_SYS_fstat             5
#define LINUX_SYS_lstat             6
#define LINUX_SYS_poll              7
#define LINUX_SYS_lseek             8
#define LINUX_SYS_mmap              9
#define LINUX_SYS_mprotect          10
#define LINUX_SYS_munmap            11
#define LINUX_SYS_brk               12
#define LINUX_SYS_rt_sigaction      13
#define LINUX_SYS_rt_sigprocmask    14
#define LINUX_SYS_ioctl             16
#define LINUX_SYS_pread64           17
#define LINUX_SYS_pwrite64          18
#define LINUX_SYS_readv             19
#define LINUX_SYS_writev            20
#define LINUX_SYS_access            21
#define LINUX_SYS_pipe              22
#define LINUX_SYS_select            23
#define LINUX_SYS_sched_yield       24
#define LINUX_SYS_mremap            25
#define LINUX_SYS_madvise           28
#define LINUX_SYS_dup               32
#define LINUX_SYS_dup2              33
#define LINUX_SYS_nanosleep         35
#define LINUX_SYS_getpid            39
#define LINUX_SYS_socket            41
#define LINUX_SYS_connect           42
#define LINUX_SYS_accept            43
#define LINUX_SYS_sendto            44
#define LINUX_SYS_recvfrom          45
#define LINUX_SYS_sendmsg           46
#define LINUX_SYS_recvmsg           47
#define LINUX_SYS_shutdown          48
#define LINUX_SYS_bind              49
#define LINUX_SYS_listen            50
#define LINUX_SYS_getsockname       51
#define LINUX_SYS_getpeername       52
#define LINUX_SYS_socketpair        53
#define LINUX_SYS_setsockopt        54
#define LINUX_SYS_getsockopt        55
#define LINUX_SYS_clone             56
#define LINUX_SYS_exit              60
#define LINUX_SYS_kill              62
#define LINUX_SYS_uname             63
#define LINUX_SYS_fcntl             72
#define LINUX_SYS_flock             73
#define LINUX_SYS_fsync             74
#define LINUX_SYS_fdatasync         75
#define LINUX_SYS_truncate          76
#define LINUX_SYS_ftruncate         77
#define LINUX_SYS_getcwd            79
#define LINUX_SYS_chdir             80
#define LINUX_SYS_rename            82
#define LINUX_SYS_mkdir             83
#define LINUX_SYS_rmdir             84
#define LINUX_SYS_link              86
#define LINUX_SYS_unlink            87
#define LINUX_SYS_symlink           88
#define LINUX_SYS_readlink          89
#define LINUX_SYS_symlinkat         266
#define LINUX_SYS_umask             95
#define LINUX_SYS_gettimeofday      96
#define LINUX_SYS_getrlimit         97
#define LINUX_SYS_getrusage         98
#define LINUX_SYS_sysinfo           99
#define LINUX_SYS_getuid            102
#define LINUX_SYS_getgid            104
#define LINUX_SYS_setuid            105
#define LINUX_SYS_setgid            106
#define LINUX_SYS_geteuid           107
#define LINUX_SYS_getegid           108
#define LINUX_SYS_getppid           110
#define LINUX_SYS_setresuid         117
#define LINUX_SYS_getresuid         118
#define LINUX_SYS_setresgid         119
#define LINUX_SYS_getresgid         120
#define LINUX_SYS_statfs            137
#define LINUX_SYS_fstatfs           138
#define LINUX_SYS_prctl             157
#define LINUX_SYS_arch_prctl        158
#define LINUX_SYS_gettid            186
#define LINUX_SYS_tkill             200
#define LINUX_SYS_futex             202
#define LINUX_SYS_sched_setaffinity 203
#define LINUX_SYS_sched_getaffinity 204
#define LINUX_SYS_readahead         187
#define LINUX_SYS_epoll_create      213
#define LINUX_SYS_getdents64        217
#define LINUX_SYS_set_tid_address   218
#define LINUX_SYS_clock_gettime     228
#define LINUX_SYS_clock_getres      229
#define LINUX_SYS_clock_nanosleep   230
#define LINUX_SYS_exit_group        231
#define LINUX_SYS_epoll_wait        232
#define LINUX_SYS_epoll_ctl         233
#define LINUX_SYS_tgkill            234
#define LINUX_SYS_openat            257
#define LINUX_SYS_mkdirat           258
#define LINUX_SYS_newfstatat        262
#define LINUX_SYS_unlinkat          263
#define LINUX_SYS_renameat          264
#define LINUX_SYS_readlinkat        267
#define LINUX_SYS_faccessat         269
#define LINUX_SYS_pselect6          270
#define LINUX_SYS_ppoll             271
#define LINUX_SYS_set_robust_list   273
#define LINUX_SYS_epoll_pwait       281
#define LINUX_SYS_eventfd           284
#define LINUX_SYS_accept4           288
#define LINUX_SYS_eventfd2          290
#define LINUX_SYS_epoll_create1     291
#define LINUX_SYS_dup3              292
#define LINUX_SYS_pipe2             293
#define LINUX_SYS_preadv            295
#define LINUX_SYS_pwritev           296
#define LINUX_SYS_prlimit64         302
#define LINUX_SYS_getrandom         318
#define LINUX_SYS_memfd_create      319
#define LINUX_SYS_statx             332
#define LINUX_SYS_ipo_syscall       500

/* Linux errnos (negated on return) */
#define L_EPERM   1
#define L_ENOENT  2
#define L_ESRCH   3
#define L_EINTR   4
#define L_EIO     5
#define L_EBADF   9
#define L_EAGAIN  11
#define L_ENOMEM  12
#define L_EACCES  13
#define L_EFAULT  14
#define L_EEXIST  17
#define L_ENOTDIR 20
#define L_EISDIR  21
#define L_EINVAL  22
#define L_EMFILE  24
#define L_ENOTTY  25
#define L_ENOSPC  28
#define L_ESPIPE  29
#define L_ERANGE  34
#define L_ENOSYS  38
#define L_ENOTSOCK 88
#define L_EAFNOSUPPORT 97
#define L_ECONNREFUSED 111
#define L_EALREADY     114
#define L_EINPROGRESS  115

#define ARCH_SET_GS 0x1001u
#define ARCH_SET_FS 0x1002u
#define ARCH_GET_FS 0x1003u
#define ARCH_GET_GS 0x1004u

/* Registers frame pushed by posix_syscall64_entry */
typedef struct __attribute__((packed)) {
    uint64_t fs_base;
    uint64_t r15, r14, r13, r12, r11, r10, r9, r8;
    uint64_t rbp, rdi, rsi, rdx, rcx, rbx, rax;
    uint64_t rip, cs, rflags, rsp, ss;
} posix_regs64_t;

typedef struct __attribute__((packed)) {
    uint64_t iov_base;
    uint64_t iov_len;
} linux_iovec64_t;

typedef struct __attribute__((packed)) {
    uint64_t st_dev;
    uint64_t st_ino;
    uint64_t st_nlink;
    uint32_t st_mode;
    uint32_t st_uid;
    uint32_t st_gid;
    uint32_t __pad0;
    uint64_t st_rdev;
    int64_t  st_size;
    int64_t  st_blksize;
    int64_t  st_blocks;
    uint64_t st_atime_sec;
    uint64_t st_atime_nsec;
    uint64_t st_mtime_sec;
    uint64_t st_mtime_nsec;
    uint64_t st_ctime_sec;
    uint64_t st_ctime_nsec;
    int64_t  __unused[3];
} linux_stat64_t;

typedef struct __attribute__((packed)) {
    uint64_t d_ino;
    int64_t  d_off;
    uint16_t d_reclen;
    uint8_t  d_type;
    char     d_name[1];
} linux_dirent64_t;

typedef struct __attribute__((packed)) {
    char sysname[65];
    char nodename[65];
    char release[65];
    char version[65];
    char machine[65];
    char domainname[65];
} linux_utsname_t;

typedef struct __attribute__((packed)) {
    int64_t tv_sec;
    int64_t tv_nsec;
} linux_timespec64_t;

typedef struct __attribute__((packed)) {
    int32_t  fd;
    int16_t  events;
    int16_t  revents;
} linux_pollfd_t;

/* FD types */
#define FD_NONE     0
#define FD_CONSOLE  1
#define FD_FILE     2
#define FD_DEVNULL  3
#define FD_DEVZERO  4
#define FD_DEVRAND  5
#define FD_PIPE_RD  6
#define FD_PIPE_WR  7
#define FD_SOCKET   8
#define FD_EVENTFD  9
#define FD_EPOLL    10
#define FD_DIR      11
#define FD_MEMFD    12
#define FD_UNIX_SOCK 13
#define FD_UNIX_LISTENER 14
#define FD_UDP_DNS  15
#define FD_RESERVED 255

#define POSIX_MAX_FDS   256
#define POSIX_MAX_PROCS 64

typedef struct {
    uint8_t *buf;
    uint32_t cap;
    uint32_t head;
    uint32_t tail;
    uint32_t len;
    int      readers;
    int      writers;
    spinlock_t lock;
} posix_pipe_t;

typedef struct {
    uint64_t counter;
    int      flags;
    spinlock_t lock;
} posix_eventfd_t;

typedef struct {
    int      fd;
    uint32_t events;
    uint64_t data;
} posix_epoll_item_t;

#define EPOLL_MAX_ITEMS 64
typedef struct {
    posix_epoll_item_t items[EPOLL_MAX_ITEMS];
    int count;
} posix_epoll_t;

#define POSIX_MEMFD_MAX 512
#define POSIX_MEMFD_MAP_MAX 1024

typedef struct {
    uint32_t  *pages;
    uint32_t   page_cap;
    uint32_t   page_cnt;
    uint32_t   size;
    uint32_t   cap;
    int        refs;
    bool       registered;
    uint32_t   pid;
    spinlock_t lock;
} posix_memfd_t;

typedef struct {
    bool           used;
    bool           uses_vres;
    uint32_t       pid;
    uint64_t       va;
    uint64_t       len;
    uint32_t       first_pg;
    posix_memfd_t *mfd;
} posix_memfd_map_t;

static posix_memfd_t *s_memfds[POSIX_MEMFD_MAX];
static spinlock_t s_memfds_lock;
static posix_memfd_map_t s_memfd_maps[POSIX_MEMFD_MAP_MAX];
static spinlock_t s_memfd_maps_lock = {0};
static spinlock_t s_unix_close_lock = {0};

#define POSIX_HI_KSTACK_SLOTS 256
#define POSIX_HI_KSTACK_SIZE  16384u

typedef struct __attribute__((packed)) {
    uint64_t fs_base;
    uint32_t kstack_top;
    uint32_t kstack_base;
    uint32_t pid;
    uint32_t exited;
    uint64_t cr3;
} posix_hi_kstack_slot_t;

posix_hi_kstack_slot_t posix_hi_kstacks[POSIX_HI_KSTACK_SLOTS];
static spinlock_t s_hi_kstacks_lock = {0};

static bool posix_hi_kstack_ensure(uint32_t pid, uint64_t fs_base, uint64_t cr3) {
    if (fs_base == 0ULL || cr3 == 0ULL) return false;
    uint64_t cr3_root = cr3 & ~0xFFFULL;
    spin_lock(&s_hi_kstacks_lock);
    int free_idx = -1;
    int reuse_idx = -1;
    for (int i = 0; i < POSIX_HI_KSTACK_SLOTS; i++) {
        posix_hi_kstack_slot_t *s = &posix_hi_kstacks[i];
        if (s->cr3 == cr3_root && s->fs_base == fs_base) {
            spin_unlock(&s_hi_kstacks_lock);
            return true;
        }
        if (s->kstack_base == 0u && free_idx < 0) {
            free_idx = i;
        } else if (s->exited && s->cr3 == 0ULL && s->kstack_base != 0u && reuse_idx < 0) {
            reuse_idx = i;
        }
    }
    int idx = (free_idx >= 0) ? free_idx : reuse_idx;
    if (idx < 0) {
        spin_unlock(&s_hi_kstacks_lock);
        return false;
    }
    posix_hi_kstack_slot_t *s = &posix_hi_kstacks[idx];
    if (s->kstack_base == 0u) {
        void *mem = kmalloc(POSIX_HI_KSTACK_SIZE + 16u);
        if (!mem || (uintptr_t)mem + POSIX_HI_KSTACK_SIZE + 16u >= 0x08000000u) {
            if (mem) kfree(mem);
            spin_unlock(&s_hi_kstacks_lock);
            return false;
        }
        uint32_t top = ((uint32_t)(uintptr_t)mem + POSIX_HI_KSTACK_SIZE) & ~15u;
        s->kstack_base = (uint32_t)(uintptr_t)mem;
        s->kstack_top = top;
    }
    s->fs_base = fs_base;
    s->pid = pid;
    s->exited = 0u;
    __atomic_store_n(&s->cr3, cr3_root, __ATOMIC_RELEASE);
    spin_unlock(&s_hi_kstacks_lock);
    return true;
}

static void posix_hi_kstack_mark_exit(uint32_t pid, uint64_t fs_base, uint64_t cr3) {
    if (fs_base == 0ULL || cr3 == 0ULL) return;
    uint64_t cr3_root = cr3 & ~0xFFFULL;
    spin_lock(&s_hi_kstacks_lock);
    for (int i = 0; i < POSIX_HI_KSTACK_SLOTS; i++) {
        posix_hi_kstack_slot_t *s = &posix_hi_kstacks[i];
        if (s->pid == pid && s->cr3 == cr3_root && s->fs_base == fs_base) {
            __atomic_store_n(&s->cr3, 0ULL, __ATOMIC_RELEASE);
            s->fs_base = 0ULL;
            s->exited = 1u;
            break;
        }
    }
    spin_unlock(&s_hi_kstacks_lock);
}

static void posix_hi_kstack_cleanup_pid(uint32_t pid) {
    spin_lock(&s_hi_kstacks_lock);
    for (int i = 0; i < POSIX_HI_KSTACK_SLOTS; i++) {
        posix_hi_kstack_slot_t *s = &posix_hi_kstacks[i];
        if (s->pid == pid && s->kstack_base != 0u) {
            __atomic_store_n(&s->cr3, 0ULL, __ATOMIC_RELEASE);
            void *mem = (void *)(uintptr_t)s->kstack_base;
            memset(s, 0, sizeof(*s));
            kfree(mem);
        }
    }
    spin_unlock(&s_hi_kstacks_lock);
}

static uint8_t s_kmm_stack[16384] __attribute__((aligned(16)));
static volatile uint8_t s_kmm_lock = 0u;

typedef struct {
    int op; /* 0..9, 10=copy_from_va64, 11=read_cstr_va64, 12=copy_to_va64, 13=atomic_load32, 14=atomic_store32, 15=read_cstr_inline, 19=alloc_zero_pages, 20=map_phys_pages, 21=memfd_kbuf_xfer, 22=unmap_no_free */
    process_t *proc;
    uint32_t addr, len, prot, flags;
    uint64_t va64, len64;
    void *buf;
    void *buf_out;
    const void *src;
    uint32_t *pages;
    uint32_t  page_cnt;
    uint32_t  memfd_off;
    uint32_t ret_u32;
    uint32_t u32_val;
    int ret_int;
    uint8_t inline_buf[256];
} posix_kmm_req_t;

#define POSIX_VRES_MAX 16384
typedef struct {
    bool     used;
    uint32_t pid;
    uint64_t base;
    uint64_t len;
} posix_vres_t;
static posix_vres_t s_vres[POSIX_VRES_MAX];
static uint64_t s_vres_next = 0x200000000ULL; /* 8 GiB virtual reservation base */
static spinlock_t s_vres_lock = {0};

static uint64_t *pml4_walk_pt(uint64_t cr3_root, uint64_t p, bool alloc_missing) {
    uint64_t *pml4 = (uint64_t *)(uintptr_t)(uint32_t)(cr3_root & ~0xFFFULL);
    if (!pml4) return NULL;
    uint32_t i4 = (uint32_t)((p >> 39) & 0x1FFu);
    uint32_t i3 = (uint32_t)((p >> 30) & 0x1FFu);
    uint32_t i2 = (uint32_t)((p >> 21) & 0x1FFu);
    if (!(pml4[i4] & 1ULL)) {
        if (!alloc_missing) return NULL;
        void *t = memory_page_alloc();
        if (!t) return NULL;
        memset(t, 0, 4096);
        pml4[i4] = (uint64_t)(uint32_t)(uintptr_t)t | 0x07ULL;
    }
    uint64_t *pdpt = (uint64_t *)(uintptr_t)(uint32_t)(pml4[i4] & 0x000FFFFFFFFFF000ULL);
    if (!(pdpt[i3] & 1ULL)) {
        if (!alloc_missing) return NULL;
        void *t = memory_page_alloc();
        if (!t) return NULL;
        memset(t, 0, 4096);
        pdpt[i3] = (uint64_t)(uint32_t)(uintptr_t)t | 0x07ULL;
    }
    if (pdpt[i3] & 0x80ULL) return NULL;
    uint64_t *pd = (uint64_t *)(uintptr_t)(uint32_t)(pdpt[i3] & 0x000FFFFFFFFFF000ULL);
    if (!(pd[i2] & 1ULL)) {
        if (!alloc_missing) return NULL;
        void *t = memory_page_alloc();
        if (!t) return NULL;
        memset(t, 0, 4096);
        pd[i2] = (uint64_t)(uint32_t)(uintptr_t)t | 0x07ULL;
    }
    if (pd[i2] & 0x80ULL) return NULL;
    return (uint64_t *)(uintptr_t)(uint32_t)(pd[i2] & 0x000FFFFFFFFFF000ULL);
}

static int pml4_commit_range(uint64_t cr3_root, uint64_t va, uint64_t len, uint32_t ipo_prot, bool zero_existing, bool demand_zero) {
    uint64_t *pml4 = (uint64_t *)(uintptr_t)(uint32_t)(cr3_root & ~0xFFFULL);
    if (!pml4 || len == 0ULL) return -1;
    uint64_t start = va & ~0xFFFULL;
    uint64_t end = (va + len + 0xFFFULL) & ~0xFFFULL;
    uint64_t leaf_flags = 0x05ULL; /* PRESENT | USER */
    if (ipo_prot & PROT_WRITE) leaf_flags |= 0x02ULL;
    uint64_t reserve_flags = 0x200ULL | ((ipo_prot & PROT_WRITE) ? 0x02ULL : 0ULL);
    for (uint64_t p = start; p < end; p += 4096ULL) {
        uint64_t *pt = pml4_walk_pt(cr3_root, p, true);
        if (!pt) return -1;
        uint32_t i1 = (uint32_t)((p >> 12) & 0x1FFu);
        if (pt[i1] & 1ULL) {
            uint64_t phys = pt[i1] & 0x000FFFFFFFFFF000ULL;
            if (zero_existing && phys) {
                memset((void *)(uintptr_t)(uint32_t)phys, 0, 4096);
            }
            pt[i1] = phys | leaf_flags;
        } else if (demand_zero) {
            pt[i1] = reserve_flags;
        } else {
            void *frame = memory_page_alloc();
            if (!frame) return -1;
            memset(frame, 0, 4096);
            pt[i1] = (uint64_t)(uint32_t)(uintptr_t)frame | leaf_flags;
        }
    }
    return 0;
}

static int pml4_map_phys_pages(uint64_t cr3_root, uint64_t va, const uint32_t *pages, uint32_t page_cnt, uint32_t ipo_prot) {
    if (!cr3_root || !pages || page_cnt == 0u) return -1;
    uint64_t start = va & ~0xFFFULL;
    uint64_t leaf_flags = 0x05ULL | ((ipo_prot & PROT_WRITE) ? 0x02ULL : 0ULL);
    for (uint32_t idx = 0u; idx < page_cnt; idx++) {
        uint64_t p = start + ((uint64_t)idx << 12);
        uint64_t *pt = pml4_walk_pt(cr3_root, p, true);
        if (!pt) return -1;
        uint32_t i1 = (uint32_t)((p >> 12) & 0x1FFu);
        pt[i1] = ((uint64_t)pages[idx] & 0x000FFFFFFFFFF000ULL) | leaf_flags;
    }
    return 0;
}

/* mode: 0 = mark PROT_NONE (keep phys), 1 = unmap + free_frames, 2 = unmap without freeing frames */
static void pml4_unmap_range(uint64_t cr3_root, uint64_t va, uint64_t len, int mode) {
    uint64_t *pml4 = (uint64_t *)(uintptr_t)(uint32_t)(cr3_root & ~0xFFFULL);
    if (!pml4 || len == 0ULL) return;
    uint64_t start = va & ~0xFFFULL;
    uint64_t end = (va + len + 0xFFFULL) & ~0xFFFULL;
    for (uint64_t p = start; p < end; p += 4096ULL) {
        uint32_t i4 = (uint32_t)((p >> 39) & 0x1FFu);
        if (!(pml4[i4] & 1ULL)) { p = ((p >> 39) + 1ULL) << 39; p -= 4096ULL; continue; }
        uint64_t *pdpt = (uint64_t *)(uintptr_t)(uint32_t)(pml4[i4] & 0x000FFFFFFFFFF000ULL);
        uint32_t i3 = (uint32_t)((p >> 30) & 0x1FFu);
        if (!(pdpt[i3] & 1ULL)) { p = ((p >> 30) + 1ULL) << 30; p -= 4096ULL; continue; }
        uint64_t *pd = (uint64_t *)(uintptr_t)(uint32_t)(pdpt[i3] & 0x000FFFFFFFFFF000ULL);
        uint32_t i2 = (uint32_t)((p >> 21) & 0x1FFu);
        if (!(pd[i2] & 1ULL) || (pd[i2] & 0x80ULL)) { p = ((p >> 21) + 1ULL) << 21; p -= 4096ULL; continue; }
        uint64_t *pt = (uint64_t *)(uintptr_t)(uint32_t)(pd[i2] & 0x000FFFFFFFFFF000ULL);
        uint32_t i1 = (uint32_t)((p >> 12) & 0x1FFu);
        if (pt[i1] & 1ULL) {
            if (mode == 1) {
                memory_page_free((void *)(uintptr_t)(uint32_t)(pt[i1] & 0x000FFFFFFFFFF000ULL));
                pt[i1] = 0ULL;
            } else if (mode == 2) {
                pt[i1] = 0ULL;
            } else {
                pt[i1] = (pt[i1] & 0x000FFFFFFFFFF000ULL) | 1ULL;
            }
        } else if ((pt[i1] & 0x200ULL) && mode != 0) {
            pt[i1] = 0ULL;
        }
    }
}

static void pml4_dontneed_range(uint64_t cr3_root, uint64_t va, uint64_t len) {
    uint64_t *pml4 = (uint64_t *)(uintptr_t)(uint32_t)(cr3_root & ~0xFFFULL);
    if (!pml4 || len == 0ULL) return;
    uint64_t start = va & ~0xFFFULL;
    uint64_t end = (va + len + 0xFFFULL) & ~0xFFFULL;
    for (uint64_t p = start; p < end; p += 4096ULL) {
        uint32_t i4 = (uint32_t)((p >> 39) & 0x1FFu);
        if (!(pml4[i4] & 1ULL)) { p = ((p >> 39) + 1ULL) << 39; p -= 4096ULL; continue; }
        uint64_t *pdpt = (uint64_t *)(uintptr_t)(uint32_t)(pml4[i4] & 0x000FFFFFFFFFF000ULL);
        uint32_t i3 = (uint32_t)((p >> 30) & 0x1FFu);
        if (!(pdpt[i3] & 1ULL)) { p = ((p >> 30) + 1ULL) << 30; p -= 4096ULL; continue; }
        uint64_t *pd = (uint64_t *)(uintptr_t)(uint32_t)(pdpt[i3] & 0x000FFFFFFFFFF000ULL);
        uint32_t i2 = (uint32_t)((p >> 21) & 0x1FFu);
        if (!(pd[i2] & 1ULL) || (pd[i2] & 0x80ULL)) { p = ((p >> 21) + 1ULL) << 21; p -= 4096ULL; continue; }
        uint64_t *pt = (uint64_t *)(uintptr_t)(uint32_t)(pd[i2] & 0x000FFFFFFFFFF000ULL);
        uint32_t i1 = (uint32_t)((p >> 12) & 0x1FFu);
        uint64_t cur = pt[i1];
        if ((cur & 0x05ULL) == 0x05ULL) {
            uint64_t phys = cur & 0x000FFFFFFFFFF000ULL;
            pt[i1] = 0x200ULL | (cur & 0x02ULL);
            if (phys) memory_page_free((void *)(uintptr_t)(uint32_t)phys);
        }
    }
}

static void pml4_zero_range(uint64_t cr3_root, uint64_t va, uint64_t len) {
    uint64_t *pml4 = (uint64_t *)(uintptr_t)(uint32_t)(cr3_root & ~0xFFFULL);
    if (!pml4 || len == 0ULL) return;
    uint64_t start = va & ~0xFFFULL;
    uint64_t end = (va + len + 0xFFFULL) & ~0xFFFULL;
    for (uint64_t p = start; p < end; p += 4096ULL) {
        uint32_t i4 = (uint32_t)((p >> 39) & 0x1FFu);
        if (!(pml4[i4] & 1ULL)) { p = ((p >> 39) + 1ULL) << 39; p -= 4096ULL; continue; }
        uint64_t *pdpt = (uint64_t *)(uintptr_t)(uint32_t)(pml4[i4] & 0x000FFFFFFFFFF000ULL);
        uint32_t i3 = (uint32_t)((p >> 30) & 0x1FFu);
        if (!(pdpt[i3] & 1ULL)) { p = ((p >> 30) + 1ULL) << 30; p -= 4096ULL; continue; }
        uint64_t *pd = (uint64_t *)(uintptr_t)(uint32_t)(pdpt[i3] & 0x000FFFFFFFFFF000ULL);
        uint32_t i2 = (uint32_t)((p >> 21) & 0x1FFu);
        if (!(pd[i2] & 1ULL) || (pd[i2] & 0x80ULL)) { p = ((p >> 21) + 1ULL) << 21; p -= 4096ULL; continue; }
        uint64_t *pt = (uint64_t *)(uintptr_t)(uint32_t)(pd[i2] & 0x000FFFFFFFFFF000ULL);
        uint32_t i1 = (uint32_t)((p >> 12) & 0x1FFu);
        if ((pt[i1] & 1ULL) && ((start >= 0x200000000ULL) || ((pt[i1] & 0x07ULL) != 0x05ULL))) {
            uint32_t phys = (uint32_t)(pt[i1] & 0x000FFFFFFFFFF000ULL);
            if (phys) memset((void *)(uintptr_t)phys, 0, 4096);
        }
    }
}

static bool pml4_va64_to_phys_ex(uint64_t cr3_root, uint64_t va, bool need_write, uint32_t *out_phys, uint32_t *out_page_rem) {
    if (va < 0x1000ULL) return false;
    uint64_t *pml4 = (uint64_t *)(uintptr_t)(uint32_t)(cr3_root & ~0xFFFULL);
    if (!pml4) return false;
    uint32_t i4 = (uint32_t)((va >> 39) & 0x1FFu);
    if ((pml4[i4] & 0x05ULL) != 0x05ULL) return false;
    uint64_t *pdpt = (uint64_t *)(uintptr_t)(uint32_t)(pml4[i4] & 0x000FFFFFFFFFF000ULL);
    uint32_t i3 = (uint32_t)((va >> 30) & 0x1FFu);
    if ((pdpt[i3] & 0x05ULL) != 0x05ULL) return false;
    uint64_t leaf_req = need_write ? 0x07ULL : 0x05ULL;
    if (pdpt[i3] & 0x80ULL) {
        if ((pdpt[i3] & leaf_req) != leaf_req) return false;
        uint64_t phys64 = (pdpt[i3] & 0x000FFFFFC0000000ULL) + (va & 0x3FFFFFFFULL);
        if (phys64 > 0xFFFFFFFFULL) return false;
        *out_phys = (uint32_t)phys64;
        *out_page_rem = 0x40000000u - (uint32_t)(va & 0x3FFFFFFFULL);
        return true;
    }
    uint64_t *pd = (uint64_t *)(uintptr_t)(uint32_t)(pdpt[i3] & 0x000FFFFFFFFFF000ULL);
    uint32_t i2 = (uint32_t)((va >> 21) & 0x1FFu);
    if ((pd[i2] & 0x05ULL) != 0x05ULL) return false;
    if (pd[i2] & 0x80ULL) {
        if ((pd[i2] & leaf_req) != leaf_req) return false;
        uint64_t phys64 = (pd[i2] & 0x000FFFFFFFE00000ULL) + (va & 0x1FFFFFULL);
        if (phys64 > 0xFFFFFFFFULL) return false;
        *out_phys = (uint32_t)phys64;
        *out_page_rem = 0x200000u - (uint32_t)(va & 0x1FFFFFULL);
        return true;
    }
    uint64_t *pt = (uint64_t *)(uintptr_t)(uint32_t)(pd[i2] & 0x000FFFFFFFFFF000ULL);
    uint32_t i1 = (uint32_t)((va >> 12) & 0x1FFu);
    if ((pt[i1] & 1ULL) == 0ULL) {
        uint64_t cur_pte = pt[i1];
        if ((cur_pte & 0x200ULL) == 0ULL || (need_write && (cur_pte & 0x02ULL) == 0ULL)) {
            return false;
        }
        void *frame = memory_page_alloc();
        if (!frame) return false;
        memset(frame, 0, 4096);
        uint64_t new_pte = ((uint64_t)(uint32_t)(uintptr_t)frame & 0x000FFFFFFFFFF000ULL) | 0x05ULL | (cur_pte & 0x02ULL);
        if (!__atomic_compare_exchange_n(&pt[i1], &cur_pte, new_pte, false, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) {
            memory_page_free(frame);
        }
    }
    if ((pt[i1] & leaf_req) != leaf_req) return false;
    uint64_t phys64 = (pt[i1] & 0x000FFFFFFFFFF000ULL) + (va & 0xFFFULL);
    if (phys64 > 0xFFFFFFFFULL) return false;
    *out_phys = (uint32_t)phys64;
    *out_page_rem = 4096u - (uint32_t)(va & 0xFFFULL);
    return true;
}

static bool pml4_va64_to_phys(uint64_t cr3_root, uint64_t va, uint32_t *out_phys, uint32_t *out_page_rem) {
    return pml4_va64_to_phys_ex(cr3_root, va, false, out_phys, out_page_rem);
}

static int pml4_xfer_va64(uint64_t cr3_root, uint64_t va, void *buf, size_t len, bool to_user) {
    uint8_t *p = (uint8_t *)buf;
    size_t done = 0u;
    while (done < len) {
        uint32_t phys = 0u, rem = 0u;
        if (va > UINT64_MAX - done || !pml4_va64_to_phys_ex(cr3_root, va + done, to_user, &phys, &rem)) {
            return -1;
        }
        size_t chunk = (len - done < (size_t)rem) ? (len - done) : (size_t)rem;
        if (to_user) memcpy((void *)(uintptr_t)phys, p + done, chunk);
        else memcpy(p + done, (const void *)(uintptr_t)phys, chunk);
        done += chunk;
    }
    return 0;
}

static int pml4_copy_from_va64(uint64_t cr3_root, uint64_t va, void *dst, size_t len) {
    return pml4_xfer_va64(cr3_root, va, dst, len, false);
}

static int pml4_read_cstr_inline_va64(uint64_t cr3_root, uint64_t va, char *dst, size_t cap) {
    if (!dst || cap == 0u) return -1;
    size_t len = 0u;
    while (len + 1u < cap) {
        uint32_t phys = 0u, rem = 0u;
        if (va > UINT64_MAX - len || !pml4_va64_to_phys_ex(cr3_root, va + len, false, &phys, &rem)) {
            return -1;
        }
        const uint8_t *p = (const uint8_t *)(uintptr_t)phys;
        size_t chunk = ((cap - 1u - len) < (size_t)rem) ? (cap - 1u - len) : (size_t)rem;
        for (size_t i = 0u; i < chunk; i++) {
            dst[len + i] = (char)p[i];
            if (p[i] == '\0') return 0;
        }
        len += chunk;
    }
    dst[cap - 1u] = '\0';
    return 0;
}

static int pml4_read_cstr_va64(uint64_t cr3_root, uint64_t va, size_t max_len, void **out_buf, size_t *out_len) {
    size_t len = 0u;
    while (len < max_len) {
        uint32_t phys = 0u, rem = 0u;
        if (va > UINT64_MAX - len || !pml4_va64_to_phys(cr3_root, va + len, &phys, &rem)) {
            return -1;
        }
        const uint8_t *p = (const uint8_t *)(uintptr_t)phys;
        size_t chunk = (max_len - len < (size_t)rem) ? (max_len - len) : (size_t)rem;
        for (size_t i = 0u; i < chunk; i++) {
            uint8_t c = p[i];
            if (c == '\0') {
                size_t tot = len + i;
                char *buf = (char *)kmalloc(tot + 1u);
                if (!buf) return -1;
                if (tot > 0u && pml4_copy_from_va64(cr3_root, va, buf, tot) != 0) {
                    kfree(buf);
                    return -1;
                }
                buf[tot] = '\0';
                *out_buf = buf;
                if (out_len) *out_len = tot;
                return 0;
            }
            if (!((c >= 0x20u && c <= 0x7Eu) || c == '\n' || c == '\r' || c == '\t' || c >= 0x80u)) {
                return -1;
            }
        }
        len += chunk;
    }
    return -1;
}

static posix_kmm_req_t s_kmm_req;

static uint32_t call_ipo_syscall(uint32_t num, uint32_t argc, uint32_t *argv);

static void kmm_tramp_fn(void *arg) {
    posix_kmm_req_t *q = (posix_kmm_req_t *)arg;
    uint64_t saved_root = arch_mmu_get_root();
    address_space_activate_kernel();
    if (q->op == 0) q->ret_u32 = process_mmap(q->proc, q->addr, q->len, q->prot, q->flags);
    else if (q->op == 1) q->ret_int = process_munmap(q->proc, q->addr, q->len);
    else if (q->op == 2) q->ret_int = process_mprotect(q->proc, q->addr, q->len, q->prot);
    else if (q->op == 4) {
        posix_addr_space_t *found = NULL;
        uint64_t cr3 = saved_root & ~0xFFFULL;
        for (posix_addr_space_t *s = s_space_list; s; s = s->next) {
            if ((s->root_paddr & ~0xFFFULL) == cr3) { found = s; break; }
        }
        q->ret_int = found ? (address_space_set_identity_range(found, q->addr, q->len, true) ? 1 : 0) : 0;
    } else if (q->op == 5) {
        q->ret_int = pml4_commit_range(saved_root, q->va64, q->len64, q->prot, false, false);
    } else if (q->op == 9) {
        q->ret_int = pml4_commit_range(saved_root, q->va64, q->len64, q->prot, true, false);
    } else if (q->op == 17) {
        q->ret_int = pml4_commit_range(saved_root, q->va64, q->len64, q->prot, false, true);
    } else if (q->op == 18) {
        q->ret_int = pml4_commit_range(saved_root, q->va64, q->len64, q->prot, true, true);
    } else if (q->op == 6) {
        pml4_unmap_range(saved_root, q->va64, q->len64, 1);
        q->ret_int = 0;
    } else if (q->op == 7) {
        pml4_unmap_range(saved_root, q->va64, q->len64, 0);
        q->ret_int = 0;
    } else if (q->op == 22) {
        pml4_unmap_range(saved_root, q->va64, q->len64, 2);
        q->ret_int = 0;
    } else if (q->op == 19) {
        uint32_t allocated = 0u;
        int rc = (q->pages && q->page_cnt > 0u) ? 0 : -1;
        while (rc == 0 && allocated < q->page_cnt) {
            void *frame = memory_page_alloc();
            if (!frame) {
                rc = -1;
                break;
            }
            memset(frame, 0, 4096u);
            q->pages[allocated++] = (uint32_t)(uintptr_t)frame;
        }
        if (rc != 0) {
            for (uint32_t i = 0u; i < allocated; i++) {
                memory_page_free((void *)(uintptr_t)q->pages[i]);
                q->pages[i] = 0u;
            }
        }
        q->ret_int = rc;
    } else if (q->op == 20) {
        q->ret_int = pml4_map_phys_pages(saved_root, q->va64, q->pages, q->page_cnt, q->prot);
    } else if (q->op == 21) {
        int rc = (q->pages && q->page_cnt > 0u) ? 0 : -1;
        uint32_t done = 0u;
        while (rc == 0 && done < q->len) {
            uint32_t pos = q->memfd_off + done;
            uint32_t pg = pos >> 12;
            uint32_t pgoff = pos & 4095u;
            if (pg >= q->page_cnt) { rc = -1; break; }
            uint32_t step = 4096u - pgoff;
            if (step > q->len - done) step = q->len - done;
            uint8_t *mptr = (uint8_t *)(uintptr_t)(q->pages[pg] + pgoff);
            if (q->flags == 2u) {
                memset(mptr, 0, step);
            } else if (q->flags == 0u) {
                memcpy((uint8_t *)q->buf + done, mptr, step);
            } else {
                memcpy(mptr, (const uint8_t *)q->src + done, step);
            }
            done += step;
        }
        q->ret_int = rc;
    } else if (q->op == 8) {
        pml4_zero_range(saved_root, q->va64, q->len64);
        q->ret_int = 0;
    } else if (q->op == 10) {
        size_t n = (size_t)q->len64;
        if (n <= sizeof(q->inline_buf)) {
            q->buf_out = NULL;
            q->ret_int = (n == 0u) ? 0 : pml4_xfer_va64(saved_root, q->va64, q->inline_buf, n, false);
        } else {
            /* Copy via kernel-heap staging buffer because dst may live on 64-bit user stack (unmapped in kernel CR3) */
            void *tmp = kmalloc(n);
            if (!tmp) {
                q->buf_out = NULL;
                q->ret_int = -1;
            } else if (pml4_copy_from_va64(saved_root, q->va64, tmp, n) != 0) {
                kfree(tmp);
                q->buf_out = NULL;
                q->ret_int = -1;
            } else {
                q->buf_out = tmp;
                q->ret_int = 0;
            }
        }
    } else if (q->op == 11) {
        size_t slen = 0u;
        q->buf_out = NULL;
        q->ret_int = pml4_read_cstr_va64(saved_root, q->va64, (size_t)q->len64, &q->buf_out, &slen);
        q->ret_u32 = (uint32_t)slen;
    } else if (q->op == 12) {
        size_t n = (size_t)q->len64;
        void *src = (n <= sizeof(q->inline_buf)) ? (void *)q->inline_buf : (void *)(uintptr_t)q->src;
        q->ret_int = (n == 0u) ? 0 : (src ? pml4_xfer_va64(saved_root, q->va64, src, n, true) : -1);
    } else if (q->op == 13) {
        uint32_t phys = 0u, rem = 0u;
        if (!pml4_va64_to_phys_ex(saved_root, q->va64, false, &phys, &rem) || rem < 4u || (phys & 3u)) {
            q->ret_int = -1;
        } else {
            q->ret_u32 = __atomic_load_n((volatile uint32_t *)(uintptr_t)phys, __ATOMIC_SEQ_CST);
            q->ret_int = 0;
        }
    } else if (q->op == 14) {
        uint32_t phys = 0u, rem = 0u;
        if (!pml4_va64_to_phys_ex(saved_root, q->va64, true, &phys, &rem) || rem < 4u || (phys & 3u)) {
            q->ret_int = -1;
        } else {
            __atomic_store_n((volatile uint32_t *)(uintptr_t)phys, q->u32_val, __ATOMIC_SEQ_CST);
            q->ret_int = 0;
        }
    } else if (q->op == 15) {
        size_t cap = (size_t)q->len64;
        if (cap > sizeof(q->inline_buf)) cap = sizeof(q->inline_buf);
        q->ret_int = pml4_read_cstr_inline_va64(saved_root, q->va64, (char *)q->inline_buf, cap);
    } else if (q->op == 16) {
        pml4_dontneed_range(saved_root, q->va64, q->len64);
        q->ret_int = 0;
    }
    arch_mmu_set_root(saved_root);
    syscall_update_exception_page_directory();
}

static void kmm_exec(posix_kmm_req_t *q) {
    uint32_t eflags = 0u;
    __asm__ volatile("pushfl; popl %0" : "=r"(eflags) :: "memory");
    smp_preempt_disable();
    while (__atomic_test_and_set(&s_kmm_lock, __ATOMIC_ACQUIRE)) {
        __asm__ volatile("pause" ::: "memory");
    }
    bool need_tlb_shoot = ((q->op >= 5 && q->op <= 9) || q->op == 16 || q->op == 17 ||
                           q->op == 18 || q->op == 20 || q->op == 22);
    uint64_t cur_root = need_tlb_shoot ? arch_mmu_get_root() : 0ULL;
    s_kmm_req = *q;
    posix_call_with_stack32((uint32_t)(uintptr_t)(s_kmm_stack + sizeof(s_kmm_stack)), kmm_tramp_fn, &s_kmm_req);
    *q = s_kmm_req;
    __atomic_clear(&s_kmm_lock, __ATOMIC_RELEASE);
    smp_preempt_enable();
    if (need_tlb_shoot && (eflags & 0x200u) && smp_get_active_cpu_count() > 1u && cur_root != 0ULL) {
        smp_tlb_shootdown(cur_root & ~0xFFFULL, 0u, true);
    }
}

static uint32_t k_process_mmap(process_t *proc, uint32_t hint, uint32_t len, uint32_t prot, uint32_t flags) {
    posix_kmm_req_t q = { .op = 0, .proc = proc, .addr = hint, .len = len, .prot = prot, .flags = flags, .ret_u32 = 0xFFFFFFFFu };
    kmm_exec(&q);
    return q.ret_u32;
}

static int k_process_munmap(process_t *proc, uint32_t addr, uint32_t len) {
    posix_kmm_req_t q = { .op = 1, .proc = proc, .addr = addr, .len = len, .ret_int = -1 };
    kmm_exec(&q);
    return q.ret_int;
}

static int k_process_mprotect(process_t *proc, uint32_t addr, uint32_t len, uint32_t prot) {
    posix_kmm_req_t q = { .op = 2, .proc = proc, .addr = addr, .len = len, .prot = prot, .ret_int = -1 };
    kmm_exec(&q);
    return q.ret_int;
}

static int k_enable_identity_window(uint32_t vaddr, uint32_t len) {
    posix_kmm_req_t q = { .op = 4, .addr = vaddr, .len = len, .ret_int = 0 };
    kmm_exec(&q);
    return q.ret_int;
}

static int k_pml4_op(int op, uint64_t va, uint64_t len, uint32_t prot) {
    posix_kmm_req_t q = { .op = op, .va64 = va, .len64 = len, .prot = prot, .ret_int = -1 };
    kmm_exec(&q);
    return q.ret_int;
}

static int k_copy_from_va64(uint64_t va, void *dst, size_t len) {
    if (!dst && len > 0u) return -1;
    if (len == 0u) return 0;
    posix_kmm_req_t q = { .op = 10, .va64 = va, .len64 = (uint64_t)len, .buf = NULL, .buf_out = NULL, .ret_int = -1 };
    kmm_exec(&q);
    if (q.ret_int == 0) {
        if (len <= sizeof(q.inline_buf)) {
            memcpy(dst, q.inline_buf, len);
        } else if (q.buf_out) {
            memcpy(dst, q.buf_out, len);
            kfree(q.buf_out);
        }
    }
    return q.ret_int;
}

static int k_copy_to_va64(uint64_t va, const void *src, size_t len) {
    if (!src && len > 0u) return -1;
    if (len == 0u) return 0;
    posix_kmm_req_t q = { .op = 12, .va64 = va, .len64 = (uint64_t)len, .src = NULL, .ret_int = -1 };
    void *stage = NULL;
    if (len <= sizeof(q.inline_buf)) {
        memcpy(q.inline_buf, src, len);
    } else {
        stage = kmalloc(len);
        if (!stage) return -1;
        memcpy(stage, src, len);
        q.src = stage;
    }
    kmm_exec(&q);
    if (stage) kfree(stage);
    return q.ret_int;
}

static char *k_read_cstr_va64(uint64_t va, size_t max_len, size_t *out_len) {
    posix_kmm_req_t q = { .op = 11, .va64 = va, .len64 = (uint64_t)max_len, .buf_out = NULL, .ret_u32 = 0u, .ret_int = -1 };
    kmm_exec(&q);
    if (q.ret_int != 0) return NULL;
    if (out_len) *out_len = (size_t)q.ret_u32;
    return (char *)q.buf_out;
}

static inline bool u_va_is_lo32(uint64_t va, size_t len) {
    return va >= 0x1000ULL && va <= 0xFFFFFFFFULL && len <= (size_t)(0x100000000ULL - va);
}

static int u_copy_in(void *dst, uint64_t uva, size_t len) {
    if (len == 0u) return 0;
    if (uva < 0x1000ULL) return -1;
    if (u_va_is_lo32(uva, len)) {
        memcpy(dst, (const void *)(uintptr_t)uva, len);
        return 0;
    }
    return k_copy_from_va64(uva, dst, len);
}

static int u_copy_out(uint64_t uva, const void *src, size_t len) {
    if (len == 0u) return 0;
    if (uva < 0x1000ULL) return -1;
    if (u_va_is_lo32(uva, len)) {
        memcpy((void *)(uintptr_t)uva, src, len);
        return 0;
    }
    return k_copy_to_va64(uva, src, len);
}

static int u_copy_va_to_va(uint64_t dst, uint64_t src, size_t len) {
    if (len == 0u) return 0;
    if (dst < 0x1000ULL || src < 0x1000ULL) return -1;
    if (u_va_is_lo32(dst, len) && u_va_is_lo32(src, len)) {
        memcpy((void *)(uintptr_t)dst, (const void *)(uintptr_t)src, len);
        return 0;
    }
    size_t chunk = (len > 65536u) ? 65536u : len;
    void *kbuf = kmalloc(chunk);
    uint8_t sbuf[512];
    if (!kbuf) {
        kbuf = sbuf;
        chunk = sizeof(sbuf);
    }
    size_t off = 0u;
    int rc = 0;
    while (off < len) {
        size_t step = ((len - off) > chunk) ? chunk : (len - off);
        if (u_copy_in(kbuf, src + off, step) < 0 || u_copy_out(dst + off, kbuf, step) < 0) {
            rc = -1;
            break;
        }
        off += step;
    }
    if (kbuf != sbuf) kfree(kbuf);
    return rc;
}

static int u_zero_va(uint64_t dst, size_t len) {
    if (len == 0u) return 0;
    if (dst < 0x1000ULL) return -1;
    if (u_va_is_lo32(dst, len)) {
        memset((void *)(uintptr_t)dst, 0, len);
        return 0;
    }
    static uint8_t s_zero_4k[4096];
    size_t off = 0u;
    while (off < len) {
        size_t step = ((len - off) > sizeof(s_zero_4k)) ? sizeof(s_zero_4k) : (len - off);
        if (u_copy_out(dst + off, s_zero_4k, step) < 0) return -1;
        off += step;
    }
    return 0;
}

static int u_atomic_load32(uint64_t uva, uint32_t *out) {
    if (!out || uva < 0x1000ULL || (uva & 3ULL)) return -1;
    if (u_va_is_lo32(uva, 4u)) {
        *out = __atomic_load_n((volatile uint32_t *)(uintptr_t)uva, __ATOMIC_SEQ_CST);
        return 0;
    }
    posix_kmm_req_t q = { .op = 13, .va64 = uva, .ret_u32 = 0u, .ret_int = -1 };
    kmm_exec(&q);
    if (q.ret_int == 0) *out = q.ret_u32;
    return q.ret_int;
}

static int u_atomic_store32(uint64_t uva, uint32_t val) {
    if (uva < 0x1000ULL || (uva & 3ULL)) return -1;
    if (u_va_is_lo32(uva, 4u)) {
        __atomic_store_n((volatile uint32_t *)(uintptr_t)uva, val, __ATOMIC_SEQ_CST);
        return 0;
    }
    posix_kmm_req_t q = { .op = 14, .va64 = uva, .u32_val = val, .ret_int = -1 };
    kmm_exec(&q);
    return q.ret_int;
}

static void k_strcpy_s(char *dst, size_t cap, const char *src);

static int u_read_cstr(uint64_t uva, char *dst, size_t cap) {
    if (!dst || cap == 0u) return -1;
    if (uva == 0ULL) { dst[0] = '\0'; return 0; }
    if (uva < 0x1000ULL) return -1;
    if (uva < 0x100000000ULL) {
        k_strcpy_s(dst, cap, (const char *)(uintptr_t)uva);
        return 0;
    }
    if (cap <= sizeof(((posix_kmm_req_t *)0)->inline_buf)) {
        posix_kmm_req_t q = { .op = 15, .va64 = uva, .len64 = (uint64_t)cap, .ret_int = -1 };
        kmm_exec(&q);
        if (q.ret_int != 0) return -1;
        k_strcpy_s(dst, cap, (const char *)q.inline_buf);
        return 0;
    }
    size_t slen = 0u;
    char *s = k_read_cstr_va64(uva, cap - 1u, &slen);
    if (!s) return -1;
    k_strcpy_s(dst, cap, s);
    kfree(s);
    return 0;
}

static int posix_apply_udt_or_exit64(uint64_t val64, bool allow_raw_str) {
    extern int ipo_kernel_apply_exit_val(const void *kbuf, size_t klen, uint64_t scalar_val, bool has_kbuf, bool allow_raw_str);
    if (val64 >= 0x1000ULL) {
        uint8_t hdr[24];
        if (k_copy_from_va64(val64, hdr, 24u) == 0) {
            uint32_t magic = 0u, flags32 = 0u;
            uint64_t cc64 = 0ULL;
            memcpy(&magic, hdr + 0u, 4u);
            memcpy(&flags32, hdr + 8u, 4u);
            memcpy(&cc64, hdr + 16u, 8u);
            uint8_t cb = (uint8_t)(flags32 & 0xFFu);
            if (magic == 0x31544455u && cc64 > 0ULL && cb > 0u &&
                cc64 <= (uint64_t)((0x1000000u - 24u) / (uint32_t)cb)) {
                size_t total = 24u + (size_t)cc64 * (size_t)cb;
                uint8_t *kbuf = (uint8_t *)kmalloc(total);
                if (kbuf) {
                    if (k_copy_from_va64(val64, kbuf, total) == 0) {
                        int rc = ipo_kernel_apply_exit_val(kbuf, total, val64, true, false);
                        kfree(kbuf);
                        return rc;
                    }
                    kfree(kbuf);
                }
            }
        }
        size_t slen = 0u;
        char *sbuf = k_read_cstr_va64(val64, 1024u * 1024u, &slen);
        if (sbuf) {
            if (slen > 0u) {
                int rc = ipo_kernel_apply_exit_val(sbuf, slen, val64, true, allow_raw_str);
                kfree(sbuf);
                return rc;
            }
            kfree(sbuf);
        }
    }
    return ipo_kernel_apply_exit_val(NULL, 0u, val64, false, false);
}

static uint64_t vres_alloc(uint32_t pid, uint64_t len) {
    uint64_t alen = (len + 0xFFFULL) & ~0xFFFULL;
    spin_lock(&s_vres_lock);
    for (int i = 0; i < POSIX_VRES_MAX; i++) {
        if (!s_vres[i].used) {
            uint64_t base = (s_vres_next + 0x1FFFFFULL) & ~0x1FFFFFULL;
            s_vres_next = base + ((alen + 0x1FFFFFULL) & ~0x1FFFFFULL);
            s_vres[i].used = true;
            s_vres[i].pid = pid;
            s_vres[i].base = base;
            s_vres[i].len = alen;
            spin_unlock(&s_vres_lock);
            return base;
        }
    }
    spin_unlock(&s_vres_lock);
    return 0ULL;
}

static void vres_free_range(uint32_t pid, uint64_t base, uint64_t len) {
    if (len == 0ULL) return;
    uint64_t alen = (len + 0xFFFULL) & ~0xFFFULL;
    uint64_t ustart = base & ~0xFFFULL;
    uint64_t uend = (alen > UINT64_MAX - ustart) ? UINT64_MAX : (ustart + alen);
    spin_lock(&s_vres_lock);
    for (int i = 0; i < POSIX_VRES_MAX; i++) {
        if (!s_vres[i].used || (pid && s_vres[i].pid != pid)) continue;
        uint64_t r0 = s_vres[i].base;
        uint64_t r1 = r0 + s_vres[i].len;
        if (uend <= r0 || ustart >= r1) continue;
        if (ustart <= r0 && uend >= r1) {
            s_vres[i].used = false;
        } else if (ustart <= r0) {
            s_vres[i].base = uend;
            s_vres[i].len = r1 - uend;
        } else if (uend >= r1) {
            s_vres[i].len = ustart - r0;
        } else {
            s_vres[i].len = ustart - r0;
            for (int j = 0; j < POSIX_VRES_MAX; j++) {
                if (!s_vres[j].used) {
                    s_vres[j].used = true;
                    s_vres[j].pid = s_vres[i].pid;
                    s_vres[j].base = uend;
                    s_vres[j].len = r1 - uend;
                    break;
                }
            }
        }
    }
    spin_unlock(&s_vres_lock);
}

static void memfd_free_backing(posix_memfd_t *m) {
    if (!m) return;
    if (m->pages) {
        for (uint32_t i = 0u; i < m->page_cnt; i++) {
            if (m->pages[i] != 0u) {
                memory_page_free((void *)(uintptr_t)m->pages[i]);
            }
        }
        kfree(m->pages);
        m->pages = NULL;
    }
    m->page_cnt = 0u;
    m->page_cap = 0u;
    m->cap = 0u;
}

static int k_memfd_alloc_pages(uint32_t *dst_pages, uint32_t count) {
    if (!dst_pages || count == 0u) return 0;
    posix_kmm_req_t q = { .op = 19, .pages = dst_pages, .page_cnt = count, .ret_int = -1 };
    kmm_exec(&q);
    return q.ret_int;
}

static int k_memfd_map_pages(uint64_t va, uint32_t *pages, uint32_t page_cnt, uint32_t prot) {
    if (!va || !pages || page_cnt == 0u) return -1;
    posix_kmm_req_t q = { .op = 20, .va64 = va, .pages = pages, .page_cnt = page_cnt, .prot = prot, .ret_int = -1 };
    kmm_exec(&q);
    return q.ret_int;
}

static int k_memfd_xfer(posix_memfd_t *m, uint32_t memfd_off, void *buf, const void *src, uint32_t len, uint32_t mode) {
    if (len == 0u) return 0;
    if (!m || !m->pages || memfd_off > m->cap || len > m->cap - memfd_off) return -1;
    posix_kmm_req_t q = {
        .op = 21, .pages = m->pages, .page_cnt = m->page_cnt,
        .memfd_off = memfd_off, .buf = buf, .src = src, .len = len, .flags = mode, .ret_int = -1
    };
    kmm_exec(&q);
    return q.ret_int;
}

static posix_memfd_t *memfd_alloc(void) {
    posix_memfd_t *m = (posix_memfd_t *)kmalloc(sizeof(posix_memfd_t));
    if (!m) return NULL;
    memset(m, 0, sizeof(*m));
    m->refs = 1;
    process_t *cur = process_get_current();
    m->pid = cur ? cur->pid : 0u;
    spinlock_init(&m->lock);
    spin_lock(&s_memfds_lock);
    for (int i = 0; i < POSIX_MEMFD_MAX; i++) {
        if (!s_memfds[i]) {
            s_memfds[i] = m;
            m->registered = true;
            break;
        }
    }
    spin_unlock(&s_memfds_lock);
    return m;
}

static void memfd_retain(posix_memfd_t *m) {
    if (!m) return;
    spin_lock(&m->lock);
    m->refs++;
    spin_unlock(&m->lock);
}

static void memfd_release_ref(posix_memfd_t *m) {
    if (!m) return;
    spin_lock(&m->lock);
    int rem = --m->refs;
    spin_unlock(&m->lock);
    if (rem <= 0) {
        spin_lock(&s_memfds_lock);
        for (int i = 0; i < POSIX_MEMFD_MAX; i++) {
            if (s_memfds[i] == m) { s_memfds[i] = NULL; break; }
        }
        spin_unlock(&s_memfds_lock);
        memfd_free_backing(m);
        kfree(m);
    }
}

static int memfd_ensure_cap_locked(posix_memfd_t *m, uint32_t nsz) {
    if (!m) return -L_EBADF;
    if (nsz > m->cap) {
        uint32_t need_pages = (nsz + 4095u) >> 12;
        if (need_pages > m->page_cap) {
            uint32_t ncap_pg = (m->page_cap == 0u) ? 16u : m->page_cap;
            while (ncap_pg < need_pages) {
                if (ncap_pg > (UINT32_MAX / 2u)) { ncap_pg = need_pages; break; }
                ncap_pg *= 2u;
            }
            uint32_t *np = (uint32_t *)kmalloc((size_t)ncap_pg * sizeof(uint32_t));
            if (!np) return -L_ENOMEM;
            memset(np, 0, (size_t)ncap_pg * sizeof(uint32_t));
            if (m->pages && m->page_cnt > 0u) {
                memcpy(np, m->pages, (size_t)m->page_cnt * sizeof(uint32_t));
            }
            uint32_t *old = m->pages;
            m->pages = np;
            m->page_cap = ncap_pg;
            if (old) kfree(old);
        }
        uint32_t add_cnt = need_pages - m->page_cnt;
        if (k_memfd_alloc_pages(m->pages + m->page_cnt, add_cnt) < 0) {
            return -L_ENOMEM;
        }
        m->page_cnt = need_pages;
        m->cap = need_pages << 12;
    }
    return 0;
}

static int memfd_ensure_cap(posix_memfd_t *m, uint32_t nsz) {
    if (!m) return -L_EBADF;
    spin_lock(&m->lock);
    int rc = memfd_ensure_cap_locked(m, nsz);
    spin_unlock(&m->lock);
    return rc;
}

static int memfd_set_size(posix_memfd_t *m, uint32_t nsz, bool allow_shrink) {
    if (!m) return -L_EBADF;
    spin_lock(&m->lock);
    int rc = memfd_ensure_cap_locked(m, nsz);
    if (rc < 0) {
        spin_unlock(&m->lock);
        return rc;
    }
    if (allow_shrink && nsz < m->size) {
        k_memfd_xfer(m, nsz, NULL, NULL, m->size - nsz, 2u);
        m->size = nsz;
    } else if (nsz > m->size) {
        m->size = nsz;
    }
    spin_unlock(&m->lock);
    return 0;
}

static bool memfd_map_find(uint32_t pid, uint64_t addr, posix_memfd_map_t *out) {
    if (addr == 0ULL) return false;
    spin_lock(&s_memfd_maps_lock);
    for (int i = 0; i < POSIX_MEMFD_MAP_MAX; i++) {
        posix_memfd_map_t *mp = &s_memfd_maps[i];
        if (!mp->used || mp->pid != pid) continue;
        if (addr >= mp->va && addr < mp->va + mp->len) {
            if (out) {
                *out = *mp;
                memfd_retain(out->mfd);
            }
            spin_unlock(&s_memfd_maps_lock);
            return true;
        }
    }
    spin_unlock(&s_memfd_maps_lock);
    return false;
}

static bool memfd_maps_unmap_range(uint32_t pid, uint64_t addr, uint64_t len, bool unmap_cur_cr3) {
    if (len == 0ULL) return false;
    uint64_t ustart = addr & ~0xFFFULL;
    uint64_t alen = (len + (addr - ustart) + 0xFFFULL) & ~0xFFFULL;
    uint64_t uend = (alen > UINT64_MAX - ustart) ? UINT64_MAX : (ustart + alen);
    bool any = false;
    typedef struct {
        uint64_t va;
        uint64_t len;
        bool uses_vres;
        posix_memfd_t *drop_mfd;
    } unmap_drop_t;
    unmap_drop_t drops[64];
    int drop_cnt = 0;

    for (;;) {
        drop_cnt = 0;
        spin_lock(&s_memfd_maps_lock);
        for (int i = 0; i < POSIX_MEMFD_MAP_MAX && drop_cnt < 64; i++) {
            posix_memfd_map_t *mp = &s_memfd_maps[i];
            if (!mp->used || mp->pid != pid) continue;
            uint64_t r0 = mp->va;
            uint64_t r1 = r0 + mp->len;
            if (uend <= r0 || ustart >= r1) continue;
            uint64_t ov0 = (ustart > r0) ? ustart : r0;
            uint64_t ov1 = (uend < r1) ? uend : r1;
            any = true;

            unmap_drop_t d = { .va = ov0, .len = ov1 - ov0, .uses_vres = mp->uses_vres, .drop_mfd = NULL };
            if (ov0 <= r0 && ov1 >= r1) {
                d.drop_mfd = mp->mfd;
                mp->used = false;
                mp->mfd = NULL;
            } else if (ov0 <= r0) {
                mp->first_pg += (uint32_t)((ov1 - r0) >> 12);
                mp->va = ov1;
                mp->len = r1 - ov1;
            } else if (ov1 >= r1) {
                mp->len = ov0 - r0;
            } else {
                int free_slot = -1;
                for (int j = 0; j < POSIX_MEMFD_MAP_MAX; j++) {
                    if (!s_memfd_maps[j].used) { free_slot = j; break; }
                }
                mp->len = ov0 - r0;
                if (free_slot >= 0) {
                    s_memfd_maps[free_slot] = *mp;
                    s_memfd_maps[free_slot].va = ov1;
                    s_memfd_maps[free_slot].len = r1 - ov1;
                    s_memfd_maps[free_slot].first_pg = mp->first_pg + (uint32_t)((ov1 - r0) >> 12);
                    memfd_retain(mp->mfd);
                }
            }
            drops[drop_cnt++] = d;
        }
        spin_unlock(&s_memfd_maps_lock);
        for (int i = 0; i < drop_cnt; i++) {
            if (unmap_cur_cr3) {
                k_pml4_op(22, drops[i].va, drops[i].len, 0u);
            }
            if (drops[i].uses_vres) {
                vres_free_range(pid, drops[i].va, drops[i].len);
            }
            if (drops[i].drop_mfd) {
                memfd_release_ref(drops[i].drop_mfd);
            }
        }
        if (drop_cnt < 64) break;
    }
    return any;
}

static void memfd_maps_cleanup_pid(uint32_t pid, bool unmap_cur_cr3) {
    (void)memfd_maps_unmap_range(pid, 0ULL, 0xFFFFFFFFFFFFF000ULL, unmap_cur_cr3);
}

static int memfd_map_into_proc(uint32_t pid, posix_memfd_t *m, uint64_t va, bool uses_vres,
                               uint32_t first_pg, uint32_t pg_cnt, uint32_t ipo_prot) {
    if (!m || !va || pg_cnt == 0u) return -L_EINVAL;
    int slot = -1;
    spin_lock(&s_memfd_maps_lock);
    for (int i = 0; i < POSIX_MEMFD_MAP_MAX; i++) {
        if (!s_memfd_maps[i].used) {
            s_memfd_maps[i].used = true;
            s_memfd_maps[i].uses_vres = uses_vres;
            s_memfd_maps[i].pid = pid;
            s_memfd_maps[i].va = va;
            s_memfd_maps[i].len = (uint64_t)pg_cnt << 12;
            s_memfd_maps[i].first_pg = first_pg;
            s_memfd_maps[i].mfd = m;
            slot = i;
            break;
        }
    }
    spin_unlock(&s_memfd_maps_lock);
    if (slot < 0) return -L_ENOMEM;

    spin_lock(&m->lock);
    int mrc = -L_EINVAL;
    if ((uint64_t)first_pg + (uint64_t)pg_cnt <= (uint64_t)m->page_cnt && m->pages) {
        mrc = (k_memfd_map_pages(va, m->pages + first_pg, pg_cnt, ipo_prot) == 0) ? 0 : -L_ENOMEM;
    }
    if (mrc == 0) m->refs++;
    spin_unlock(&m->lock);

    if (mrc != 0) {
        spin_lock(&s_memfd_maps_lock);
        s_memfd_maps[slot].used = false;
        s_memfd_maps[slot].mfd = NULL;
        spin_unlock(&s_memfd_maps_lock);
        return mrc;
    }
    return 0;
}

#define UNIX_SOCK_BUF_CAP 65536u
#define UNIX_SCM_MAX_FDS  16
#define UNIX_ACCEPT_MAX   8
#define UNIX_MAX_LISTENERS 16

typedef struct posix_unix_sock {
    posix_pipe_t *rx;
    posix_pipe_t *tx;
    struct posix_unix_sock *peer;
    int      scm_fds[UNIX_SCM_MAX_FDS];
    int      scm_count;
    bool     closed;
    int      refs;
    spinlock_t lock;
} posix_unix_sock_t;

typedef struct {
    bool     used;
    char     path[128];
    posix_unix_sock_t *queue[UNIX_ACCEPT_MAX];
    int      q_count;
    spinlock_t lock;
} posix_unix_listener_t;

typedef struct {
    int      type;
    int      flags;
    int      ipo_fd;      /* ipo_fs fd or net socket fd */
    uint64_t offset;
    uint32_t size;
    bool     is_dir;
    char     path[256];
    posix_pipe_t *pipe;
    posix_eventfd_t *efd;
    posix_epoll_t *ep;
    posix_memfd_t *mfd;
    posix_unix_sock_t *usock;
    posix_unix_listener_t *ulist;
    char    *dir_buf;
    int      dir_len;
    int      dir_pos;
    uint32_t net_peer_ip;    /* network byte order */
    uint16_t net_peer_port;  /* network byte order */
    int      sock_err;
    bool     sock_connecting;
    void    *dns_q;
} posix_fd_t;

#define POSIX_NET_IO_SLOTS 16
#define POSIX_NET_IO_CHUNK 16384u

typedef struct {
    uint32_t pid;
    bool     used;
    volatile bool exiting;
    volatile int  exit_code;
    uint32_t exit_esp32;
    uint32_t brk_base;
    uint32_t brk_cur;
    uint32_t brk_limit;
    uint32_t tls_fs_base;
    uint32_t net_probe_uaddr;
    uint32_t net_io_uaddrs[POSIX_NET_IO_SLOTS];
    uint8_t  net_io_busy[POSIX_NET_IO_SLOTS];
    char     cwd[256];
    char     exec_path[256];
    posix_fd_t *fds;
    spinlock_t lock;
} posix_proc_t;

static posix_proc_t s_procs[POSIX_MAX_PROCS];
static spinlock_t s_procs_lock;
static bool s_idt_patched = false;
static volatile uint32_t s_futex_gen = 0u;
static posix_unix_listener_t s_unix_listeners[UNIX_MAX_LISTENERS];
static spinlock_t s_unix_listeners_lock;
static spinlock_t s_fmap_lock = {0};
static spinlock_t s_ctids_lock = {0};

static inline bool posix_is_exiting(const posix_proc_t *pp) {
    process_t *cur = process_get_current();
    return (pp && __atomic_load_n(&pp->exiting, __ATOMIC_ACQUIRE)) ||
           (cur && !process_is_running(cur));
}

static bool posix_fd_snapshot(posix_proc_t *pp, int fd, posix_fd_t *out) {
    if (!pp || !out || fd < 0 || fd >= POSIX_MAX_FDS) return false;
    spin_lock(&pp->lock);
    if (!pp->fds || __atomic_load_n(&pp->exiting, __ATOMIC_ACQUIRE) ||
        pp->fds[fd].type == FD_NONE || pp->fds[fd].type == FD_RESERVED) {
        spin_unlock(&pp->lock);
        return false;
    }
    *out = pp->fds[fd];
    spin_unlock(&pp->lock);
    return true;
}

static bool posix_fd_get_memfd(posix_proc_t *pp, int fd, posix_fd_t *out) {
    if (!pp || !out || fd < 0 || fd >= POSIX_MAX_FDS) return false;
    spin_lock(&pp->lock);
    if (!pp->fds || __atomic_load_n(&pp->exiting, __ATOMIC_ACQUIRE) ||
        pp->fds[fd].type != FD_MEMFD || !pp->fds[fd].mfd) {
        spin_unlock(&pp->lock);
        return false;
    }
    *out = pp->fds[fd];
    memfd_retain(out->mfd);
    spin_unlock(&pp->lock);
    return true;
}

static void posix_fd_publish(posix_proc_t *pp, int fd, const posix_fd_t *val) {
    if (!pp || !val || fd < 0 || fd >= POSIX_MAX_FDS) return;
    spin_lock(&pp->lock);
    if (pp->fds) {
        posix_fd_t tmp = *val;
        int pub_type = tmp.type;
        tmp.type = FD_RESERVED;
        pp->fds[fd] = tmp;
        __atomic_store_n(&pp->fds[fd].type, pub_type, __ATOMIC_RELEASE);
    }
    spin_unlock(&pp->lock);
}

static posix_pipe_t *alloc_ring_pipe(uint32_t cap) {
    posix_pipe_t *p = (posix_pipe_t *)kmalloc(sizeof(posix_pipe_t));
    uint8_t *buf = (uint8_t *)kmalloc(cap);
    if (!p || !buf) { if (p) kfree(p); if (buf) kfree(buf); return NULL; }
    memset(p, 0, sizeof(*p));
    p->buf = buf; p->cap = cap; p->readers = 1; p->writers = 1;
    spinlock_init(&p->lock);
    return p;
}

static void free_ring_pipe(posix_pipe_t *p) {
    if (p) { if (p->buf) kfree(p->buf); kfree(p); }
}

static posix_unix_sock_t *alloc_unix_sock(posix_pipe_t *rx, posix_pipe_t *tx) {
    posix_unix_sock_t *s = (posix_unix_sock_t *)kmalloc(sizeof(posix_unix_sock_t));
    if (!s) return NULL;
    memset(s, 0, sizeof(*s));
    s->rx = rx; s->tx = tx; s->refs = 1;
    spinlock_init(&s->lock);
    return s;
}

static int64_t pipe_read_nb(posix_proc_t *pp, posix_pipe_t *p, void *buf, uint64_t count, bool nonblock, bool *peer_closed) {
    while (1) {
        if (posix_is_exiting(pp)) return -L_EINTR;
        spin_lock(&p->lock);
        if (p->len > 0) {
            uint32_t n = (count < p->len) ? (uint32_t)count : p->len;
            uint8_t *dst = (uint8_t *)buf;
            for (uint32_t i = 0; i < n; i++) {
                dst[i] = p->buf[p->head];
                p->head = (p->head + 1u) % p->cap;
            }
            p->len -= n;
            spin_unlock(&p->lock);
            return (int64_t)n;
        }
        if ((peer_closed && *peer_closed) || p->writers == 0) {
            spin_unlock(&p->lock);
            return 0;
        }
        spin_unlock(&p->lock);
        if (nonblock) return -L_EAGAIN;
        process_yield();
    }
}

static int64_t pipe_write_nb(posix_pipe_t *p, const void *buf, uint64_t count) {
    spin_lock(&p->lock);
    uint32_t space = p->cap - p->len;
    uint32_t n = (count < space) ? (uint32_t)count : space;
    const uint8_t *src = (const uint8_t *)buf;
    for (uint32_t i = 0; i < n; i++) {
        p->buf[p->tail] = src[i];
        p->tail = (p->tail + 1u) % p->cap;
    }
    p->len += n;
    spin_unlock(&p->lock);
    return (n > 0) ? (int64_t)n : -L_EAGAIN;
}

#define POSIX_MAX_DEF_UNMAPS 32
static struct {
    process_t *proc;
    uint32_t pid;
    uint64_t addr;
    uint64_t len;
} s_def_unmaps[POSIX_MAX_DEF_UNMAPS];
static spinlock_t s_def_unmap_lock = {0};

static void flush_deferred_unmaps(process_t *cur) {
    if (!cur) return;
    for (int i = 0; i < POSIX_MAX_DEF_UNMAPS; i++) {
        uint64_t a = 0ULL, l = 0ULL;
        uint32_t pid = 0u;
        spin_lock(&s_def_unmap_lock);
        if (s_def_unmaps[i].proc == cur && s_def_unmaps[i].len > 0ULL) {
            pid = s_def_unmaps[i].pid;
            a = s_def_unmaps[i].addr;
            l = s_def_unmaps[i].len;
            s_def_unmaps[i].proc = NULL;
            s_def_unmaps[i].pid = 0u;
            s_def_unmaps[i].addr = 0ULL;
            s_def_unmaps[i].len = 0ULL;
        }
        spin_unlock(&s_def_unmap_lock);
        if (l > 0ULL) {
            if (a >= 0x200000000ULL) {
                k_pml4_op(6, a, l, 0u);
                vres_free_range(pid, a, l);
            } else {
                k_process_munmap(cur, (uint32_t)a, (uint32_t)l);
            }
        }
    }
}

static void defer_self_unmap(process_t *cur, uint32_t pid, uint64_t addr, uint64_t len) {
    if (!cur || len == 0ULL) return;
    spin_lock(&s_def_unmap_lock);
    for (int i = 0; i < POSIX_MAX_DEF_UNMAPS; i++) {
        if (s_def_unmaps[i].len == 0ULL) {
            s_def_unmaps[i].proc = cur;
            s_def_unmaps[i].pid = pid;
            s_def_unmaps[i].addr = addr;
            s_def_unmaps[i].len = len;
            spin_unlock(&s_def_unmap_lock);
            return;
        }
    }
    spin_unlock(&s_def_unmap_lock);
}

#define POSIX_MAX_CTIDS 256
static struct {
    uint32_t pid;
    uint32_t tid;
    uint64_t ctid;
} s_ctids[POSIX_MAX_CTIDS];

static void set_clear_tid(uint32_t pid, uint32_t tid, uint64_t ctid) {
    spin_lock(&s_ctids_lock);
    for (int i = 0; i < POSIX_MAX_CTIDS; i++) {
        if (s_ctids[i].pid == pid && s_ctids[i].tid == tid) {
            s_ctids[i].ctid = ctid;
            spin_unlock(&s_ctids_lock);
            return;
        }
    }
    for (int i = 0; i < POSIX_MAX_CTIDS; i++) {
        if (s_ctids[i].ctid == 0ULL) {
            s_ctids[i].pid = pid;
            s_ctids[i].tid = tid;
            s_ctids[i].ctid = ctid;
            spin_unlock(&s_ctids_lock);
            return;
        }
    }
    spin_unlock(&s_ctids_lock);
}

static void fire_clear_tid(uint32_t pid, uint32_t tid) {
    uint64_t ctid = 0ULL;
    spin_lock(&s_ctids_lock);
    for (int i = 0; i < POSIX_MAX_CTIDS; i++) {
        if (s_ctids[i].pid == pid && s_ctids[i].tid == tid && s_ctids[i].ctid != 0ULL) {
            ctid = s_ctids[i].ctid;
            s_ctids[i].ctid = 0ULL;
            s_ctids[i].pid = 0;
            s_ctids[i].tid = 0;
            break;
        }
    }
    spin_unlock(&s_ctids_lock);
    if (ctid != 0ULL) {
        (void)u_atomic_store32(ctid, 0u);
        __atomic_add_fetch(&s_futex_gen, 1u, __ATOMIC_RELEASE);
    }
}

static void clear_ctids_for_pid(uint32_t pid) {
    spin_lock(&s_ctids_lock);
    for (int i = 0; i < POSIX_MAX_CTIDS; i++) {
        if (s_ctids[i].pid == pid) {
            s_ctids[i].ctid = 0ULL;
            s_ctids[i].pid = 0;
            s_ctids[i].tid = 0;
        }
    }
    spin_unlock(&s_ctids_lock);
}

typedef struct __attribute__((packed)) {
    uint64_t rip;
    uint64_t rsp;
    uint64_t fs_base;
    uint64_t rbx;
    uint64_t rbp;
    uint64_t r12;
    uint64_t r13;
    uint64_t r14;
    uint64_t r15;
    uint64_t rflags;
    uint64_t r8;
    uint64_t r9;
    uint64_t r10;
    uint64_t rdx;
    uint64_t rsi;
    uint64_t rdi;
} posix_thread_boot_t;

static int k_strcmp(const char *a, const char *b) {
    while (*a && (*a == *b)) { a++; b++; }
    return (unsigned char)*a - (unsigned char)*b;
}

static size_t k_strlen(const char *s) {
    size_t n = 0;
    while (s && s[n]) n++;
    return n;
}

static void k_strcpy_s(char *dst, size_t cap, const char *src) {
    if (!dst || cap == 0) return;
    if (!src) { dst[0] = '\0'; return; }
    size_t i = 0;
    while (i + 1 < cap && src[i]) { dst[i] = src[i]; i++; }
    dst[i] = '\0';
}

/* k_starts_with removed if unused */

static uint32_t call_ipo_syscall(uint32_t num, uint32_t argc, uint32_t *argv) {
    typedef uint32_t (*sys_fn_t)(uint32_t, uint32_t, uint32_t *);
    sys_fn_t fn = (sys_fn_t)ipo_get_syscall_handler(num);
    if (!fn) return 0xFFFFFFFFu;
    return fn(num, argc, argv);
}

static void posix_free_proc_resources_detached(posix_proc_t *pp);

static posix_proc_t *get_posix_proc(void) {
    process_t *p = process_get_current();
    uint32_t pid = p ? p->pid : 0u;

    posix_proc_t stale_copy;
    bool have_stale = false;
    spin_lock(&s_procs_lock);
    posix_proc_t *free_slot = NULL;
    for (int i = 0; i < POSIX_MAX_PROCS; i++) {
        if (s_procs[i].used && s_procs[i].pid == pid) {
            spin_unlock(&s_procs_lock);
            return &s_procs[i];
        }
        if (s_procs[i].used && s_procs[i].pid != 0u && s_procs[i].pid != pid &&
            !process_find_by_pid(s_procs[i].pid)) {
            if (!have_stale) {
                stale_copy = s_procs[i];
                s_procs[i].fds = NULL;
                s_procs[i].pid = 0u;
                s_procs[i].used = false;
                have_stale = true;
                if (!free_slot) free_slot = &s_procs[i];
            }
            continue;
        }
        if (!s_procs[i].used && !free_slot) free_slot = &s_procs[i];
    }
    if (have_stale && free_slot && !free_slot->used) {
        /* Safe to clean detached stale resources before allocating. */
        spin_unlock(&s_procs_lock);
        posix_free_proc_resources_detached(&stale_copy);
        return get_posix_proc();
    }
    if (!free_slot) {
        spin_unlock(&s_procs_lock);
        return NULL;
    }
    memset(free_slot, 0, sizeof(*free_slot));
    free_slot->fds = (posix_fd_t *)kmalloc(POSIX_MAX_FDS * sizeof(posix_fd_t));
    if (!free_slot->fds) {
        spin_unlock(&s_procs_lock);
        return NULL;
    }
    memset(free_slot->fds, 0, POSIX_MAX_FDS * sizeof(posix_fd_t));
    free_slot->used = true;
    free_slot->pid = pid;
    spinlock_init(&free_slot->lock);
    k_strcpy_s(free_slot->cwd, sizeof(free_slot->cwd), "/");
    free_slot->fds[0].type = FD_CONSOLE;
    free_slot->fds[1].type = FD_CONSOLE;
    free_slot->fds[2].type = FD_CONSOLE;
    spin_unlock(&s_procs_lock);
    return free_slot;
}

static int alloc_fd(posix_proc_t *pp, int min_fd) {
    spin_lock(&pp->lock);
    for (int i = min_fd; i < POSIX_MAX_FDS; i++) {
        if (pp->fds[i].type == FD_NONE) {
            pp->fds[i].type = FD_RESERVED;
            spin_unlock(&pp->lock);
            return i;
        }
    }
    spin_unlock(&pp->lock);
    return -L_EMFILE;
}

static void release_fd(posix_proc_t *pp, int fd) {
    if (pp && fd >= 0 && fd < POSIX_MAX_FDS) {
        spin_lock(&pp->lock);
        pp->fds[fd].type = FD_NONE;
        spin_unlock(&pp->lock);
    }
}

static void resolve_path(posix_proc_t *pp, int dirfd, const char *in_path, char *out, size_t out_cap) {
    if (!in_path || !in_path[0]) {
        spin_lock(&pp->lock);
        k_strcpy_s(out, out_cap, pp->cwd);
        spin_unlock(&pp->lock);
        return;
    }
    if (in_path[0] == '/') {
        k_strcpy_s(out, out_cap, in_path);
        return;
    }
    char base[256];
    spin_lock(&pp->lock);
    k_strcpy_s(base, sizeof(base), pp->cwd);
    if (pp->fds && dirfd >= 0 && dirfd < POSIX_MAX_FDS &&
        pp->fds[dirfd].type != FD_NONE && pp->fds[dirfd].type != FD_RESERVED &&
        pp->fds[dirfd].path[0]) {
        k_strcpy_s(base, sizeof(base), pp->fds[dirfd].path);
    }
    spin_unlock(&pp->lock);
    if (k_strcmp(base, "/") == 0) {
        snprintf(out, out_cap, "/%s", in_path);
    } else {
        snprintf(out, out_cap, "%s/%s", base, in_path);
    }
}

static int resolve_path_u64(posix_proc_t *pp, int dirfd, uint64_t in_path_va, char *out, size_t out_cap) {
    char tmp[256];
    if (in_path_va != 0ULL && u_read_cstr(in_path_va, tmp, sizeof(tmp)) < 0) return -L_EFAULT;
    resolve_path(pp, dirfd, (in_path_va != 0ULL) ? tmp : NULL, out, out_cap);
    return 0;
}

static uint64_t rdrand64(void) {
    uint32_t lo = arch_cpu_read_timestamp();
    uint32_t hi = timer_millis();
    return ((uint64_t)hi << 32) | (uint64_t)(lo ^ 0x9E3779B9u);
}

static uint64_t hash_path64(const char *s) {
    uint64_t h = 14695981039346656037ULL;
    while (s && *s) {
        h ^= (uint8_t)*s++;
        h *= 1099511628211ULL;
    }
    return h ? h : 2ULL;
}

static void fill_stat_from_inode(linux_stat64_t *st, const struct ipo_inode *ino, const char *path) {
    memset(st, 0, sizeof(*st));
    st->st_dev = 1;
    st->st_ino = hash_path64(path);
    st->st_nlink = 1;
    st->st_mode = (ino->mode == 0x1u) ? (0040000u | 0755u) : (0100000u | 0755u);
    st->st_size = (int64_t)ino->size;
    st->st_blksize = 4096;
    st->st_blocks = ((int64_t)ino->size + 511) / 512;
}

#define TMP_MAX_FILES 512
typedef struct {
    bool used;
    bool is_dir;
    bool is_symlink;
    char path[256];
    char link_target[256];
    posix_memfd_t *mfd;
} posix_tmp_entry_t;

static posix_tmp_entry_t s_tmp_files[TMP_MAX_FILES];
static spinlock_t s_tmp_lock = {0};

static bool k_prefix(const char *s, const char *p) {
    if (!s || !p) return false;
    while (*p) { if (*s++ != *p++) return false; }
    return true;
}

static bool is_tmp_file_path(const char *path) {
    if (!path) return false;
    if (k_prefix(path, "/tmp/") && path[5] != '\0') return true;
    if (k_prefix(path, "/dev/shm/") && path[9] != '\0') return true;
    if (k_prefix(path, "/var/tmp/") && path[9] != '\0') return true;
    if (k_prefix(path, "/run/") && path[5] != '\0') return true;
    return false;
}

static bool is_tmp_dir_path(const char *path) {
    if (!path) return false;
    return (k_strcmp(path, "/tmp") == 0 || k_strcmp(path, "/dev/shm") == 0 ||
            k_strcmp(path, "/var/tmp") == 0 || k_strcmp(path, "/var") == 0 ||
            k_strcmp(path, "/run") == 0 || k_strcmp(path, "/dev") == 0);
}

static int64_t memfd_pread_va64(posix_memfd_t *m, uint64_t dst_va, uint64_t cnt, uint64_t off);
static int64_t memfd_pwrite_va64(posix_memfd_t *m, uint64_t src_va, uint64_t cnt, uint64_t off);
static int posix_net_bounce_get(posix_proc_t *pp, uint32_t *out_uaddr);
static void posix_net_bounce_put(posix_proc_t *pp, int slot);

static int32_t posix_net_connect_u32(posix_proc_t *pp, int ipo_fd, uint16_t port_be, uint32_t addr_be) {
    struct { uint16_t fam; uint16_t port_be; uint32_t addr_be; uint8_t zero[8]; } __attribute__((packed)) ksa;
    memset(&ksa, 0, sizeof(ksa));
    ksa.fam = 2u;
    ksa.port_be = port_be;
    ksa.addr_be = addr_be;
    uint32_t bu = 0u;
    int slot = posix_net_bounce_get(pp, &bu);
    if (slot < 0) return -L_ENOMEM;
    memcpy((void *)(uintptr_t)bu, &ksa, sizeof(ksa));
    uint32_t cargs[3] = { (uint32_t)ipo_fd, bu, 16u };
    int32_t rc = (int32_t)call_ipo_syscall(IPO_SYSCALL_NET_CONNECT, 3u, cargs);
    posix_net_bounce_put(pp, slot);
    return rc;
}

static void posix_sock_refresh_connect(posix_fd_t *tf) {
    if (!tf || tf->type != FD_SOCKET || !tf->sock_connecting || tf->ipo_fd < 0) return;
    int32_t rc = posix_net_connect_u32(get_posix_proc(), tf->ipo_fd, tf->net_peer_port, tf->net_peer_ip);
    if (rc == 0) {
        tf->sock_connecting = false;
        tf->sock_err = 0;
    } else if (rc != -L_EINPROGRESS && rc != -L_EALREADY) {
        tf->sock_connecting = false;
        tf->sock_err = (rc == -1) ? L_ECONNREFUSED : (int)(-rc);
    }
}

typedef struct {
    uint8_t  data[8][512];
    uint16_t len[8];
    uint8_t  head;
    uint8_t  tail;
    uint8_t  count;
} posix_dns_queue_t;

typedef struct {
    bool     used;
    char     host[128];
    uint32_t ip4;
    uint32_t ts_ms;
} posix_dns_cache_t;
static posix_dns_cache_t s_dns_cache[32];

static uint32_t posix_net_probe_uaddr(posix_proc_t *pp) {
    if (!pp) return 0u;
    spin_lock(&pp->lock);
    uint32_t res = pp->net_probe_uaddr;
    spin_unlock(&pp->lock);
    if (res) return res;
    uint32_t u = k_process_mmap(process_get_current(), 0u, 4096u, PROT_READ | PROT_WRITE, 0x22u);
    if (u == 0u || u == 0xFFFFFFFFu) return 0u;
    memset((void *)(uintptr_t)u, 0, 4096u);
    spin_lock(&pp->lock);
    if (!pp->net_probe_uaddr) pp->net_probe_uaddr = u;
    res = pp->net_probe_uaddr;
    spin_unlock(&pp->lock);
    return res;
}

static int posix_net_bounce_get(posix_proc_t *pp, uint32_t *out_uaddr) {
    if (!pp || !out_uaddr) return -1;
    int slot = -1;
    uint32_t u = 0u;
    for (int retry = 0; retry < 64; retry++) {
        if (posix_is_exiting(pp)) return -1;
        spin_lock(&pp->lock);
        for (int i = 0; i < POSIX_NET_IO_SLOTS; i++) {
            if (!pp->net_io_busy[i]) {
                pp->net_io_busy[i] = 1u;
                slot = i;
                u = pp->net_io_uaddrs[i];
                break;
            }
        }
        spin_unlock(&pp->lock);
        if (slot >= 0) break;
        process_yield();
    }
    if (slot < 0) return -1;
    if (u == 0u) {
        u = k_process_mmap(process_get_current(), 0u, POSIX_NET_IO_CHUNK, PROT_READ | PROT_WRITE, 0x22u);
        if (u == 0u || u == 0xFFFFFFFFu) {
            spin_lock(&pp->lock);
            pp->net_io_busy[slot] = 0u;
            spin_unlock(&pp->lock);
            return -1;
        }
        memset((void *)(uintptr_t)u, 0, POSIX_NET_IO_CHUNK);
        spin_lock(&pp->lock);
        pp->net_io_uaddrs[slot] = u;
        spin_unlock(&pp->lock);
    }
    *out_uaddr = u;
    return slot;
}

static void posix_net_bounce_put(posix_proc_t *pp, int slot) {
    if (!pp || slot < 0 || slot >= POSIX_NET_IO_SLOTS) return;
    spin_lock(&pp->lock);
    pp->net_io_busy[slot] = 0u;
    spin_unlock(&pp->lock);
}

static uint32_t posix_fd_poll_mask(posix_fd_t *tf) {
    if (!tf) return 0u;
    uint32_t rev = 0u;
    if (tf->type == FD_PIPE_RD && (tf->pipe->len > 0 || tf->pipe->writers == 0)) rev |= 1u;
    else if (tf->type == FD_PIPE_WR && tf->pipe->len < tf->pipe->cap) rev |= 4u;
    else if (tf->type == FD_EVENTFD && tf->efd->counter > 0) rev |= 1u;
    else if (tf->type == FD_UNIX_SOCK && tf->usock) {
        if (tf->usock->rx->len > 0 || (tf->usock->peer && tf->usock->peer->closed)) rev |= 1u;
        if (tf->usock->tx->len < tf->usock->tx->cap) rev |= 4u;
    } else if (tf->type == FD_UNIX_LISTENER && tf->ulist && tf->ulist->q_count > 0) rev |= 1u;
    else if (tf->type == FD_UDP_DNS) {
        if (tf->sock_err != 0) rev |= 8u | 4u;
        posix_dns_queue_t *dq = (posix_dns_queue_t *)tf->dns_q;
        if (dq && dq->count > 0) rev |= 1u;
        rev |= 4u;
    } else if (tf->type == FD_SOCKET) {
        posix_sock_refresh_connect(tf);
        if (tf->sock_err != 0) rev |= 8u | 4u;
        if (!tf->sock_connecting) {
            rev |= 4u;
            uint32_t probe_u = posix_net_probe_uaddr(get_posix_proc());
            if (probe_u != 0u) {
                uint32_t rargs[4] = { (uint32_t)tf->ipo_fd, probe_u, 1u, 0x42u /* MSG_DONTWAIT|MSG_PEEK */ };
                int32_t rr = (int32_t)call_ipo_syscall(IPO_SYSCALL_NET_RECV, 4u, rargs);
                if (rr > 0) rev |= 1u;
                else if (rr == 0) rev |= 1u | 16u; /* EOF -> POLLIN | POLLHUP */
            }
        }
    } else if (tf->type == FD_FILE || tf->type == FD_MEMFD) {
        rev |= 1u | 4u;
    }
    return rev;
}

static bool posix_dns_lookup_cached(const char *host, uint32_t *out_ip) {
    uint32_t now = timer_millis();
    for (int i = 0; i < 32; i++) {
        if (s_dns_cache[i].used && (uint32_t)(now - s_dns_cache[i].ts_ms) < 60000u &&
            k_strcmp(s_dns_cache[i].host, host) == 0) {
            *out_ip = s_dns_cache[i].ip4;
            return true;
        }
    }
    uint32_t ip4 = 0u;
    posix_proc_t *pp = get_posix_proc();
    uint32_t bu = 0u;
    int bslot = posix_net_bounce_get(pp, &bu);
    uint32_t dns_ok = 0u;
    if (bslot >= 0) {
        size_t hlen = strlen(host);
        if (hlen >= 256u) hlen = 255u;
        memcpy((void *)(uintptr_t)bu, host, hlen);
        ((char *)(uintptr_t)bu)[hlen] = '\0';
        *(uint32_t *)(uintptr_t)(bu + 256u) = 0u;
        uint32_t dargs[3] = { bu, bu + 256u, 2500u };
        dns_ok = call_ipo_syscall(IPO_SYSCALL_NET_DNS_RESOLVE, 3u, dargs);
        if (dns_ok == 1u) ip4 = *(uint32_t *)(uintptr_t)(bu + 256u);
        posix_net_bounce_put(pp, bslot);
    }
    if (dns_ok == 1u) {
        int slot = 0;
        uint32_t oldest = 0;
        for (int i = 0; i < 32; i++) {
            if (!s_dns_cache[i].used) { slot = i; break; }
            uint32_t age = now - s_dns_cache[i].ts_ms;
            if (age >= oldest) { oldest = age; slot = i; }
        }
        s_dns_cache[slot].used = true;
        k_strcpy_s(s_dns_cache[slot].host, sizeof(s_dns_cache[slot].host), host);
        s_dns_cache[slot].ip4 = ip4;
        s_dns_cache[slot].ts_ms = now;
        *out_ip = ip4;
        return true;
    }
    return false;
}

static int64_t udp_dns_process(posix_fd_t *f, const uint8_t *pkt, size_t len) {
    posix_dns_queue_t *dq = f ? (posix_dns_queue_t *)f->dns_q : NULL;
    if (!dq || !pkt || len < 12) return -L_EINVAL;
    if (f->net_peer_port != 0u && f->net_peer_port != 0x3500u /* htons(53) */) {
        f->sock_err = L_ECONNREFUSED;
        return -L_ECONNREFUSED;
    }
    char host[256];
    size_t hpos = 0, pos = 12;
    while (pos < len) {
        uint8_t lbl = pkt[pos++];
        if (lbl == 0) break;
        if (lbl >= 64 || pos + lbl > len || hpos + lbl + 2 >= sizeof(host)) { hpos = 0; break; }
        if (hpos > 0) host[hpos++] = '.';
        for (uint8_t i = 0; i < lbl; i++) host[hpos++] = (char)pkt[pos++];
    }
    host[hpos] = '\0';
    if (pos + 4 > len) return (int64_t)len;
    uint16_t qtype = (uint16_t)(((uint16_t)pkt[pos] << 8) | pkt[pos + 1]);
    size_t qend = pos + 4;
    if (qend > 490) qend = 490;

    uint32_t ip4 = 0u;
    bool resolved = false;
    if (hpos > 0 && qtype == 1u /* A */) {
        if (k_strcmp(host, "localhost") == 0) {
            ip4 = 0x7F000001u;
            resolved = true;
        } else {
            resolved = posix_dns_lookup_cached(host, &ip4);
        }
    }

    if (dq->count >= 8) {
        dq->head = (uint8_t)((dq->head + 1u) & 7u);
        dq->count--;
    }
    uint8_t *out = dq->data[dq->tail];
    memcpy(out, pkt, qend);
    out[2] = 0x81; out[3] = 0x80; /* QR=1, RD=1, RA=1, NOERROR */
    out[4] = 0x00; out[5] = 0x01; /* QDCOUNT=1 */
    out[6] = 0x00; out[7] = resolved ? 0x01 : 0x00; /* ANCOUNT */
    out[8] = 0x00; out[9] = 0x00;
    out[10] = 0x00; out[11] = 0x00;
    size_t rlen = qend;
    if (resolved && rlen + 16 <= 512) {
        out[rlen++] = 0xC0; out[rlen++] = 0x0C; /* Pointer to QNAME */
        out[rlen++] = 0x00; out[rlen++] = 0x01; /* TYPE A */
        out[rlen++] = 0x00; out[rlen++] = 0x01; /* CLASS IN */
        out[rlen++] = 0x00; out[rlen++] = 0x00; out[rlen++] = 0x00; out[rlen++] = 0x3C; /* TTL 60 */
        out[rlen++] = 0x00; out[rlen++] = 0x04; /* RDLENGTH 4 */
        out[rlen++] = (uint8_t)((ip4 >> 24) & 0xFFu);
        out[rlen++] = (uint8_t)((ip4 >> 16) & 0xFFu);
        out[rlen++] = (uint8_t)((ip4 >> 8) & 0xFFu);
        out[rlen++] = (uint8_t)(ip4 & 0xFFu);
    }
    dq->len[dq->tail] = (uint16_t)rlen;
    dq->tail = (uint8_t)((dq->tail + 1u) & 7u);
    dq->count++;
    return (int64_t)len;
}

static posix_tmp_entry_t *tmp_find_locked(const char *path) {
    for (int i = 0; i < TMP_MAX_FILES; i++) {
        if (s_tmp_files[i].used && k_strcmp(s_tmp_files[i].path, path) == 0) return &s_tmp_files[i];
    }
    return NULL;
}

static char *tmp_build_dir_buf(const char *dir_path, int *out_len) {
    char *dbuf = (char *)kmalloc(8192);
    if (!dbuf) return NULL;
    int pos = 0;
    size_t dlen = k_strlen(dir_path);
    while (dlen > 1 && dir_path[dlen - 1] == '/') dlen--;
    spin_lock(&s_tmp_lock);
    for (int i = 0; i < TMP_MAX_FILES; i++) {
        if (!s_tmp_files[i].used) continue;
        const char *ep = s_tmp_files[i].path;
        if (k_strlen(ep) <= dlen + 1) continue;
        bool match = true;
        for (size_t k = 0; k < dlen; k++) {
            if (ep[k] != dir_path[k]) { match = false; break; }
        }
        if (!match || ep[dlen] != '/') continue;
        const char *name = ep + dlen + 1;
        bool has_slash = false;
        size_t nlen = 0;
        while (name[nlen]) {
            if (name[nlen] == '/') { has_slash = true; break; }
            nlen++;
        }
        if (has_slash || nlen == 0) continue;
        if (pos + (int)nlen + 2 >= 8192) break;
        memcpy(dbuf + pos, name, nlen);
        pos += (int)nlen;
        dbuf[pos++] = '\n';
    }
    spin_unlock(&s_tmp_lock);
    *out_len = pos;
    return dbuf;
}

static void tmp_fill_stat(linux_stat64_t *st, const posix_tmp_entry_t *te, const char *path) {
    memset(st, 0, sizeof(*st));
    st->st_dev = 1;
    st->st_blksize = 4096;
    if (te->is_dir) {
        st->st_ino = hash_path64(path);
        st->st_nlink = 2;
        st->st_mode = 0041777;
    } else if (te->is_symlink) {
        st->st_ino = hash_path64(path);
        st->st_nlink = 1;
        st->st_mode = 0120777;
        st->st_size = (int64_t)k_strlen(te->link_target);
    } else {
        st->st_ino = (uint64_t)(uintptr_t)te->mfd;
        st->st_nlink = 1;
        st->st_mode = 0100666;
        st->st_size = te->mfd ? (int64_t)te->mfd->size : 0;
    }
}

static int64_t sys_open_impl(posix_proc_t *pp, int dirfd, const char *raw_path, int flags) {
    char path[256];
    resolve_path(pp, dirfd, raw_path, path, sizeof(path));

    int fd = alloc_fd(pp, 0);
    if (fd < 0) return fd;

    posix_fd_t nfd;
    memset(&nfd, 0, sizeof(nfd));

    if (is_tmp_dir_path(path)) {
        int dlen = 0;
        char *dbuf = tmp_build_dir_buf(path, &dlen);
        if (!dbuf) { release_fd(pp, fd); return -L_ENOMEM; }
        nfd.type = FD_DIR;
        nfd.is_dir = true;
        nfd.dir_buf = dbuf;
        nfd.dir_len = dlen;
        nfd.dir_pos = 0;
        nfd.flags = flags;
        k_strcpy_s(nfd.path, sizeof(nfd.path), path);
        posix_fd_publish(pp, fd, &nfd);
        return fd;
    }

    if (is_tmp_file_path(path)) {
        spin_lock(&s_tmp_lock);
        posix_tmp_entry_t *te = tmp_find_locked(path);
        if (te && te->is_dir) {
            spin_unlock(&s_tmp_lock);
            if ((flags & 03) != 0 && !(flags & 0200000 /* O_DIRECTORY */)) {
                release_fd(pp, fd);
                return -L_EISDIR;
            }
            int dlen = 0;
            char *dbuf = tmp_build_dir_buf(path, &dlen);
            if (!dbuf) { release_fd(pp, fd); return -L_ENOMEM; }
            nfd.type = FD_DIR;
            nfd.is_dir = true;
            nfd.dir_buf = dbuf;
            nfd.dir_len = dlen;
            nfd.dir_pos = 0;
            nfd.flags = flags;
            k_strcpy_s(nfd.path, sizeof(nfd.path), path);
            posix_fd_publish(pp, fd, &nfd);
            return fd;
        }
        if (te && (flags & 0100 /* O_CREAT */) && (flags & 0200 /* O_EXCL */)) {
            spin_unlock(&s_tmp_lock);
            release_fd(pp, fd);
            return -L_EEXIST;
        }
        if (!te && (flags & 0100 /* O_CREAT */)) {
            for (int i = 0; i < TMP_MAX_FILES; i++) {
                if (!s_tmp_files[i].used) { te = &s_tmp_files[i]; break; }
            }
            if (!te) { spin_unlock(&s_tmp_lock); release_fd(pp, fd); return -L_ENOMEM; }
            posix_memfd_t *m = memfd_alloc();
            if (!m) { spin_unlock(&s_tmp_lock); release_fd(pp, fd); return -L_ENOMEM; }
            te->used = true;
            te->is_dir = false;
            te->is_symlink = false;
            te->link_target[0] = '\0';
            k_strcpy_s(te->path, sizeof(te->path), path);
            te->mfd = m;
        }
        if (te && te->mfd) {
            bool do_trunc = (flags & 01000 /* O_TRUNC */) != 0;
            spin_lock(&te->mfd->lock);
            te->mfd->refs++;
            uint32_t msz = do_trunc ? 0u : te->mfd->size;
            spin_unlock(&te->mfd->lock);
            nfd.type = FD_MEMFD;
            nfd.mfd = te->mfd;
            nfd.offset = (flags & 02000 /* O_APPEND */) ? msz : 0;
            nfd.flags = flags;
            k_strcpy_s(nfd.path, sizeof(nfd.path), path);
            spin_unlock(&s_tmp_lock);
            if (do_trunc) {
                (void)memfd_set_size(nfd.mfd, 0u, true);
            }
            posix_fd_publish(pp, fd, &nfd);
            return fd;
        }
        spin_unlock(&s_tmp_lock);
        release_fd(pp, fd);
        return -L_ENOENT;
    }

    if (k_prefix(path, "/proc/self/fd/")) {
        int qfd = 0;
        const char *dp = path + 14;
        if (*dp >= '0' && *dp <= '9') {
            while (*dp >= '0' && *dp <= '9') { qfd = qfd * 10 + (*dp - '0'); dp++; }
            posix_fd_t qsnap;
            if (*dp == '\0' && posix_fd_snapshot(pp, qfd, &qsnap) && qsnap.type == FD_MEMFD && qsnap.mfd) {
                posix_memfd_t *m = qsnap.mfd;
                spin_lock(&m->lock);
                m->refs++;
                spin_unlock(&m->lock);
                nfd.type = FD_MEMFD;
                nfd.mfd = m;
                nfd.offset = 0;
                nfd.flags = flags;
                k_strcpy_s(nfd.path, sizeof(nfd.path), qsnap.path);
                posix_fd_publish(pp, fd, &nfd);
                return fd;
            }
        }
        release_fd(pp, fd);
        return -L_ENOENT;
    }

    if (k_strcmp(path, "/dev/null") == 0) {
        nfd.type = FD_DEVNULL;
        nfd.flags = flags;
        k_strcpy_s(nfd.path, sizeof(nfd.path), path);
        posix_fd_publish(pp, fd, &nfd);
        return fd;
    }
    if (k_strcmp(path, "/dev/zero") == 0) {
        nfd.type = FD_DEVZERO;
        nfd.flags = flags;
        k_strcpy_s(nfd.path, sizeof(nfd.path), path);
        posix_fd_publish(pp, fd, &nfd);
        return fd;
    }
    if (k_strcmp(path, "/dev/urandom") == 0 || k_strcmp(path, "/dev/random") == 0) {
        nfd.type = FD_DEVRAND;
        nfd.flags = flags;
        k_strcpy_s(nfd.path, sizeof(nfd.path), path);
        posix_fd_publish(pp, fd, &nfd);
        return fd;
    }

    struct ipo_inode st;
    bool exists = ipo_fs_stat(path, &st);
    if (exists && st.mode == 0x1u) {
        /* Directory */
        char *dbuf = (char *)kmalloc(8192);
        if (!dbuf) { release_fd(pp, fd); return -L_ENOMEM; }
        int dlen = ipo_fs_list_dir(path, dbuf, 8192);
        if (dlen < 0) { kfree(dbuf); release_fd(pp, fd); return -L_ENOENT; }
        nfd.type = FD_DIR;
        nfd.is_dir = true;
        nfd.dir_buf = dbuf;
        nfd.dir_len = dlen;
        nfd.dir_pos = 0;
        nfd.flags = flags;
        k_strcpy_s(nfd.path, sizeof(nfd.path), path);
        posix_fd_publish(pp, fd, &nfd);
        return fd;
    }

    if (!exists && (flags & 0100 /* O_CREAT */)) {
        if (ipo_fs_create(path, 0x2u) < 0) { release_fd(pp, fd); return -L_EIO; }
        exists = ipo_fs_stat(path, &st);
    }
    if (!exists) { release_fd(pp, fd); return -L_ENOENT; }

    if ((flags & 01000 /* O_TRUNC */) && st.size > 0) {
        ipo_fs_truncate(path, 0);
        st.size = 0;
    }

    int kfd = ipo_fs_open(path);
    if (kfd < 0) { serial_printf("[posix] open fail %s\n", path); release_fd(pp, fd); return -L_ENOENT; }

    nfd.type = FD_FILE;
    nfd.ipo_fd = kfd;
    nfd.offset = (flags & 02000 /* O_APPEND */) ? st.size : 0;
    nfd.size = st.size;
    nfd.flags = flags;
    k_strcpy_s(nfd.path, sizeof(nfd.path), path);
    posix_fd_publish(pp, fd, &nfd);
    return fd;
}

static int64_t sys_read_impl(posix_proc_t *pp, int fd, void *buf, uint64_t count) {
    posix_fd_t snap;
    if (!posix_fd_snapshot(pp, fd, &snap)) return -L_EBADF;
    posix_fd_t *f = &snap;
    if (count == 0) return 0;

    switch (f->type) {
    case FD_CONSOLE: {
        uint8_t *dst = (uint8_t *)buf;
        uint32_t n = (uint32_t)(count > 256 ? 256 : count);
        if ((uintptr_t)dst < 0x10000000u) {
            uint32_t bu = 0u;
            int bslot = posix_net_bounce_get(pp, &bu);
            if (bslot < 0) return -L_ENOMEM;
            uint32_t args[2] = { bu, n };
            uint32_t r = call_ipo_syscall(IPO_SYSCALL_READ, 2u, args);
            if (r != 0xFFFFFFFFu && r > 0u) memcpy(dst, (const void *)(uintptr_t)bu, r);
            posix_net_bounce_put(pp, bslot);
            return (r == 0xFFFFFFFFu) ? 0 : (int64_t)r;
        }
        uint32_t args[2] = { (uint32_t)(uintptr_t)dst, n };
        uint32_t r = call_ipo_syscall(IPO_SYSCALL_READ, 2u, args);
        return (r == 0xFFFFFFFFu) ? 0 : (int64_t)r;
    }
    case FD_DEVNULL:
        return 0;
    case FD_DEVZERO:
        memset(buf, 0, (size_t)count);
        return (int64_t)count;
    case FD_DEVRAND: {
        uint8_t *p = (uint8_t *)buf;
        for (uint64_t i = 0; i < count; i++) {
            p[i] = (uint8_t)(rdrand64() >> ((i & 7) * 8));
        }
        return (int64_t)count;
    }
    case FD_FILE: {
        if (f->offset >= f->size) return 0;
        uint64_t avail = f->size - f->offset;
        uint32_t to_read = (count > avail) ? (uint32_t)avail : (uint32_t)count;
        int r = ipo_fs_read(f->ipo_fd, buf, to_read, f->offset);
        if (r < 0) return -L_EIO;
        spin_lock(&pp->lock);
        if (pp->fds && pp->fds[fd].type == FD_FILE && pp->fds[fd].ipo_fd == f->ipo_fd) {
            pp->fds[fd].offset = f->offset + (uint64_t)r;
        }
        spin_unlock(&pp->lock);
        return (int64_t)r;
    }
    case FD_PIPE_RD: {
        posix_pipe_t *p = f->pipe;
        while (1) {
            if (posix_is_exiting(pp)) return -L_EINTR;
            spin_lock(&p->lock);
            if (p->len > 0) {
                uint32_t n = (count < p->len) ? (uint32_t)count : p->len;
                uint8_t *dst = (uint8_t *)buf;
                for (uint32_t i = 0; i < n; i++) {
                    dst[i] = p->buf[p->head];
                    p->head = (p->head + 1u) % p->cap;
                }
                p->len -= n;
                spin_unlock(&p->lock);
                return (int64_t)n;
            }
            if (p->writers == 0) {
                spin_unlock(&p->lock);
                return 0;
            }
            spin_unlock(&p->lock);
            if (f->flags & 04000 /* O_NONBLOCK */) return -L_EAGAIN;
            process_yield();
        }
    }
    case FD_SOCKET: {
        if (count == 0u) return 0;
        uint32_t nflags = (f->flags & 04000) ? 0x40u : 0u;
        uint32_t chunk = (count > POSIX_NET_IO_CHUNK) ? POSIX_NET_IO_CHUNK : (uint32_t)count;
        uint32_t bu = 0u;
        int slot = posix_net_bounce_get(pp, &bu);
        if (slot < 0) return -L_ENOMEM;
        uint32_t args[4] = { (uint32_t)f->ipo_fd, bu, chunk, nflags };
        int32_t r = (int32_t)call_ipo_syscall(IPO_SYSCALL_NET_RECV, 4u, args);
        if (r > 0) memcpy(buf, (const void *)(uintptr_t)bu, (size_t)r);
        posix_net_bounce_put(pp, slot);
        if (r < 0) return -L_EAGAIN;
        return (int64_t)r;
    }
    case FD_UDP_DNS: {
        posix_dns_queue_t *dq = (posix_dns_queue_t *)f->dns_q;
        if (!dq || dq->count == 0) {
            return (f->flags & 04000) ? -L_EAGAIN : 0;
        }
        uint16_t avail = dq->len[dq->head];
        uint16_t n = (count < avail) ? (uint16_t)count : avail;
        memcpy(buf, dq->data[dq->head], n);
        dq->head = (uint8_t)((dq->head + 1u) & 7u);
        dq->count--;
        return (int64_t)n;
    }
    case FD_EVENTFD: {
        if (count < 8) return -L_EINVAL;
        posix_eventfd_t *e = f->efd;
        while (1) {
            if (posix_is_exiting(pp)) return -L_EINTR;
            spin_lock(&e->lock);
            if (e->counter > 0) {
                uint64_t v = e->counter;
                e->counter = 0;
                spin_unlock(&e->lock);
                *(uint64_t *)buf = v;
                return 8;
            }
            spin_unlock(&e->lock);
            if (f->flags & 04000) return -L_EAGAIN;
            process_yield();
        }
    }
    case FD_MEMFD: {
        posix_fd_t ms;
        if (!posix_fd_get_memfd(pp, fd, &ms)) return 0;
        int64_t n = memfd_pread_va64(ms.mfd, (uint64_t)(uintptr_t)buf, count, f->offset);
        if (n > 0) {
            spin_lock(&pp->lock);
            if (pp->fds && pp->fds[fd].type == FD_MEMFD && pp->fds[fd].mfd == ms.mfd) {
                pp->fds[fd].offset = f->offset + (uint64_t)n;
            }
            spin_unlock(&pp->lock);
        }
        memfd_release_ref(ms.mfd);
        return n;
    }
    case FD_UNIX_SOCK: {
        posix_unix_sock_t *us = f->usock;
        if (!us || !us->rx) return -L_EINVAL;
        bool pclosed = us->peer ? us->peer->closed : true;
        return pipe_read_nb(pp, us->rx, buf, count, (f->flags & 04000) != 0, &pclosed);
    }
    default:
        return -L_EBADF;
    }
}

static int64_t sys_write_impl(posix_proc_t *pp, int fd, const void *buf, uint64_t count) {
    posix_fd_t snap;
    if (!posix_fd_snapshot(pp, fd, &snap)) return -L_EBADF;
    posix_fd_t *f = &snap;
    if (count == 0) return 0;

    switch (f->type) {
    case FD_CONSOLE: {
        const char *cb = (const char *)buf;
        for (uint64_t ci = 0; ci < count; ci++) serial_printf("%c", cb[ci]);
        if ((uintptr_t)buf < 0x10000000u) {
            uint32_t chunk = (count > POSIX_NET_IO_CHUNK) ? POSIX_NET_IO_CHUNK : (uint32_t)count;
            uint32_t bu = 0u;
            int bslot = posix_net_bounce_get(pp, &bu);
            if (bslot >= 0) {
                memcpy((void *)(uintptr_t)bu, buf, chunk);
                uint32_t args[2] = { bu, chunk };
                uint32_t r = call_ipo_syscall(IPO_SYSCALL_WRITE, 2u, args);
                posix_net_bounce_put(pp, bslot);
                return (r == 0xFFFFFFFFu) ? (int64_t)chunk : (int64_t)r;
            }
            return (int64_t)chunk;
        }
        uint32_t args[2] = { (uint32_t)(uintptr_t)buf, (uint32_t)count };
        uint32_t r = call_ipo_syscall(IPO_SYSCALL_WRITE, 2u, args);
        return (r == 0xFFFFFFFFu) ? (int64_t)count : (int64_t)r;
    }
    case FD_DEVNULL:
    case FD_DEVZERO:
    case FD_DEVRAND:
        return (int64_t)count;
    case FD_FILE: {
        int w = ipo_fs_write(f->ipo_fd, buf, (uint32_t)count, f->offset);
        if (w < 0) return -L_EIO;
        spin_lock(&pp->lock);
        if (pp->fds && pp->fds[fd].type == FD_FILE && pp->fds[fd].ipo_fd == f->ipo_fd) {
            pp->fds[fd].offset = f->offset + (uint64_t)w;
            if (pp->fds[fd].offset > pp->fds[fd].size) {
                pp->fds[fd].size = (uint32_t)pp->fds[fd].offset;
            }
        }
        spin_unlock(&pp->lock);
        return (int64_t)w;
    }
    case FD_PIPE_WR: {
        posix_pipe_t *p = f->pipe;
        spin_lock(&p->lock);
        uint32_t space = p->cap - p->len;
        uint32_t n = (count < space) ? (uint32_t)count : space;
        const uint8_t *src = (const uint8_t *)buf;
        for (uint32_t i = 0; i < n; i++) {
            p->buf[p->tail] = src[i];
            p->tail = (p->tail + 1u) % p->cap;
        }
        p->len += n;
        spin_unlock(&p->lock);
        return (n > 0) ? (int64_t)n : -L_EAGAIN;
    }
    case FD_SOCKET: {
        if (count == 0u) return 0;
        uint32_t nflags = (f->flags & 04000) ? 0x40u : 0u;
        uint32_t chunk = (count > POSIX_NET_IO_CHUNK) ? POSIX_NET_IO_CHUNK : (uint32_t)count;
        uint32_t bu = 0u;
        int slot = posix_net_bounce_get(pp, &bu);
        if (slot < 0) return -L_ENOMEM;
        memcpy((void *)(uintptr_t)bu, buf, chunk);
        uint32_t args[4] = { (uint32_t)f->ipo_fd, bu, chunk, nflags };
        int32_t r = (int32_t)call_ipo_syscall(IPO_SYSCALL_NET_SEND, 4u, args);
        posix_net_bounce_put(pp, slot);
        if (r < 0) return -L_EAGAIN;
        return (int64_t)r;
    }
    case FD_UDP_DNS: {
        int64_t wr = udp_dns_process(f, (const uint8_t *)buf, (size_t)count);
        if (f->sock_err != 0) {
            spin_lock(&pp->lock);
            if (pp->fds && pp->fds[fd].type == FD_UDP_DNS) {
                pp->fds[fd].sock_err = f->sock_err;
            }
            spin_unlock(&pp->lock);
        }
        return wr;
    }
    case FD_EVENTFD: {
        if (count < 8) return -L_EINVAL;
        uint64_t val = *(const uint64_t *)buf;
        spin_lock(&f->efd->lock);
        f->efd->counter += val;
        spin_unlock(&f->efd->lock);
        return 8;
    }
    case FD_MEMFD: {
        posix_fd_t ms;
        if (!posix_fd_get_memfd(pp, fd, &ms)) return -L_EBADF;
        int64_t n = memfd_pwrite_va64(ms.mfd, (uint64_t)(uintptr_t)buf, count, f->offset);
        if (n > 0) {
            spin_lock(&pp->lock);
            if (pp->fds && pp->fds[fd].type == FD_MEMFD && pp->fds[fd].mfd == ms.mfd) {
                pp->fds[fd].offset = f->offset + (uint64_t)n;
            }
            spin_unlock(&pp->lock);
        }
        memfd_release_ref(ms.mfd);
        return n;
    }
    case FD_UNIX_SOCK: {
        posix_unix_sock_t *us = f->usock;
        if (!us || !us->tx) return -L_EINVAL;
        return pipe_write_nb(us->tx, buf, count);
    }
    default:
        return -L_EBADF;
    }
}

static int64_t sys_open_u64(posix_proc_t *pp, int dirfd, uint64_t raw_path_va, int flags) {
    char tmp[256];
    if (raw_path_va != 0ULL && u_read_cstr(raw_path_va, tmp, sizeof(tmp)) < 0) return -L_EFAULT;
    return sys_open_impl(pp, dirfd, (raw_path_va != 0ULL) ? tmp : NULL, flags);
}

static int64_t sys_read_u64(posix_proc_t *pp, int fd, uint64_t buf_va, uint64_t count) {
    if (count == 0ULL) return sys_read_impl(pp, fd, NULL, 0ULL);
    posix_fd_t ms;
    if (posix_fd_get_memfd(pp, fd, &ms)) {
        int64_t n = memfd_pread_va64(ms.mfd, buf_va, count, ms.offset);
        if (n > 0) {
            spin_lock(&pp->lock);
            if (pp->fds && pp->fds[fd].type == FD_MEMFD && pp->fds[fd].mfd == ms.mfd) {
                pp->fds[fd].offset = ms.offset + (uint64_t)n;
            }
            spin_unlock(&pp->lock);
        }
        memfd_release_ref(ms.mfd);
        return n;
    }
    if (u_va_is_lo32(buf_va, (count > 0xFFFFFFFFULL) ? 0xFFFFFFFFu : (size_t)count)) {
        return sys_read_impl(pp, fd, (void *)(uintptr_t)buf_va, count);
    }
    if (buf_va < 0x1000ULL) return -L_EFAULT;
    size_t chunk = (count > 65536ULL) ? 65536u : (size_t)count;
    void *kbuf = kmalloc(chunk);
    if (!kbuf) return -L_ENOMEM;
    int64_t r = sys_read_impl(pp, fd, kbuf, (uint64_t)chunk);
    if (r > 0 && u_copy_out(buf_va, kbuf, (size_t)r) < 0) {
        kfree(kbuf);
        return -L_EFAULT;
    }
    kfree(kbuf);
    return r;
}

static int64_t sys_write_u64(posix_proc_t *pp, int fd, uint64_t buf_va, uint64_t count) {
    if (count == 0ULL) return sys_write_impl(pp, fd, NULL, 0ULL);
    posix_fd_t ms;
    if (posix_fd_get_memfd(pp, fd, &ms)) {
        int64_t n = memfd_pwrite_va64(ms.mfd, buf_va, count, ms.offset);
        if (n > 0) {
            spin_lock(&pp->lock);
            if (pp->fds && pp->fds[fd].type == FD_MEMFD && pp->fds[fd].mfd == ms.mfd) {
                pp->fds[fd].offset = ms.offset + (uint64_t)n;
            }
            spin_unlock(&pp->lock);
        }
        memfd_release_ref(ms.mfd);
        return n;
    }
    if (u_va_is_lo32(buf_va, (count > 0xFFFFFFFFULL) ? 0xFFFFFFFFu : (size_t)count)) {
        return sys_write_impl(pp, fd, (const void *)(uintptr_t)buf_va, count);
    }
    if (buf_va < 0x1000ULL) return -L_EFAULT;
    size_t chunk = (count > 65536ULL) ? 65536u : (size_t)count;
    void *kbuf = kmalloc(chunk);
    if (!kbuf) return -L_ENOMEM;
    if (u_copy_in(kbuf, buf_va, chunk) < 0) {
        kfree(kbuf);
        return -L_EFAULT;
    }
    int64_t r = sys_write_impl(pp, fd, kbuf, (uint64_t)chunk);
    kfree(kbuf);
    return r;
}

static void posix_fd_retain(posix_fd_t *f) {
    if (!f) return;
    if (f->type == FD_PIPE_RD && f->pipe) {
        spin_lock(&f->pipe->lock);
        f->pipe->readers++;
        spin_unlock(&f->pipe->lock);
    } else if (f->type == FD_PIPE_WR && f->pipe) {
        spin_lock(&f->pipe->lock);
        f->pipe->writers++;
        spin_unlock(&f->pipe->lock);
    } else if (f->type == FD_UNIX_SOCK && f->usock) {
        spin_lock(&f->usock->lock);
        f->usock->refs++;
        spin_unlock(&f->usock->lock);
    } else if (f->type == FD_MEMFD && f->mfd) {
        spin_lock(&f->mfd->lock);
        f->mfd->refs++;
        spin_unlock(&f->mfd->lock);
    }
}

static bool posix_ipo_fd_is_shared(const posix_proc_t *pp, int skip_fd, int type, int ipo_fd) {
    for (int i = 0; i < POSIX_MAX_FDS; i++) {
        if (i != skip_fd && pp->fds[i].type == type && pp->fds[i].ipo_fd == ipo_fd) {
            return true;
        }
    }
    return false;
}

static int64_t sys_close_impl(posix_proc_t *pp, int fd) {
    if (!pp || fd < 0 || fd >= POSIX_MAX_FDS) return -L_EBADF;
    spin_lock(&pp->lock);
    if (!pp->fds || pp->fds[fd].type == FD_NONE || pp->fds[fd].type == FD_RESERVED) {
        spin_unlock(&pp->lock);
        return -L_EBADF;
    }
    posix_fd_t saved = pp->fds[fd];
    memset(&pp->fds[fd], 0, sizeof(pp->fds[fd]));
    bool close_ipo_shared = false;
    if (saved.type == FD_FILE || saved.type == FD_SOCKET) {
        close_ipo_shared = !posix_ipo_fd_is_shared(pp, fd, saved.type, saved.ipo_fd);
    }
    spin_unlock(&pp->lock);

    posix_fd_t *f = &saved;
    if (f->type == FD_FILE) {
        if (close_ipo_shared) {
            ipo_fs_close(f->ipo_fd);
        }
    } else if (f->type == FD_DIR && f->dir_buf) {
        kfree(f->dir_buf);
    } else if (f->type == FD_SOCKET) {
        if (close_ipo_shared) {
            uint32_t args[1] = { (uint32_t)f->ipo_fd };
            call_ipo_syscall(IPO_SYSCALL_NET_CLOSE, 1u, args);
        }
    } else if (f->type == FD_UDP_DNS && f->dns_q) {
        kfree(f->dns_q);
    } else if (f->type == FD_PIPE_RD && f->pipe) {
        spin_lock(&f->pipe->lock);
        f->pipe->readers--;
        bool free_p = (f->pipe->readers <= 0 && f->pipe->writers <= 0);
        spin_unlock(&f->pipe->lock);
        if (free_p) { kfree(f->pipe->buf); kfree(f->pipe); }
    } else if (f->type == FD_PIPE_WR && f->pipe) {
        spin_lock(&f->pipe->lock);
        f->pipe->writers--;
        bool free_p = (f->pipe->readers <= 0 && f->pipe->writers <= 0);
        spin_unlock(&f->pipe->lock);
        if (free_p) { kfree(f->pipe->buf); kfree(f->pipe); }
    } else if (f->type == FD_EPOLL && f->ep) {
        kfree(f->ep);
    } else if (f->type == FD_EVENTFD && f->efd) {
        kfree(f->efd);
    } else if (f->type == FD_MEMFD && f->mfd) {
        memfd_release_ref(f->mfd);
    } else if (f->type == FD_UNIX_SOCK && f->usock) {
        posix_unix_sock_t *us = f->usock;
        posix_unix_sock_t *peer_to_free = NULL;
        posix_unix_sock_t *self_to_free = NULL;
        posix_pipe_t *rx_to_free = NULL, *tx_to_free = NULL;
        spin_lock(&s_unix_close_lock);
        spin_lock(&us->lock);
        int rem = --us->refs;
        if (rem <= 0) us->closed = true;
        spin_unlock(&us->lock);
        if (rem <= 0) {
            if (us->rx) { spin_lock(&us->rx->lock); us->rx->readers--; spin_unlock(&us->rx->lock); }
            if (us->tx) { spin_lock(&us->tx->lock); us->tx->writers--; spin_unlock(&us->tx->lock); }
            if (us->peer && us->peer->closed) {
                rx_to_free = us->rx;
                tx_to_free = us->tx;
                peer_to_free = us->peer;
                self_to_free = us;
                us->peer->peer = NULL;
                us->peer = NULL;
            }
        }
        spin_unlock(&s_unix_close_lock);
        if (self_to_free) {
            free_ring_pipe(rx_to_free);
            free_ring_pipe(tx_to_free);
            kfree(peer_to_free);
            kfree(self_to_free);
        }
    } else if (f->type == FD_UNIX_LISTENER && f->ulist) {
        f->ulist->used = false;
    }
    return 0;
}

#define POSIX_FMAP_CACHE_MAX 16
typedef struct {
    bool     used;
    uint32_t pid;
    uint32_t vaddr;
    uint32_t len;
    uint64_t off;
    char     path[128];
} posix_fmap_cache_t;
static posix_fmap_cache_t s_fmap_cache[POSIX_FMAP_CACHE_MAX];
static int s_fmap_next = 0;

static void fmap_cache_invalidate(uint32_t pid, uint32_t addr, uint32_t len) {
    if (len == 0u) return;
    uint64_t a0 = addr, a1 = (uint64_t)addr + len;
    spin_lock(&s_fmap_lock);
    for (int i = 0; i < POSIX_FMAP_CACHE_MAX; i++) {
        if (!s_fmap_cache[i].used || s_fmap_cache[i].pid != pid) continue;
        uint64_t c0 = s_fmap_cache[i].vaddr;
        uint64_t c1 = c0 + s_fmap_cache[i].len;
        if (a0 < c1 && a1 > c0) s_fmap_cache[i].used = false;
    }
    spin_unlock(&s_fmap_lock);
}

static void fmap_cache_invalidate_pid(uint32_t pid) {
    spin_lock(&s_fmap_lock);
    for (int i = 0; i < POSIX_FMAP_CACHE_MAX; i++) {
        if (s_fmap_cache[i].used && s_fmap_cache[i].pid == pid) {
            s_fmap_cache[i].used = false;
        }
    }
    spin_unlock(&s_fmap_lock);
}

static int64_t sys_mmap_impl(posix_proc_t *pp, uint64_t addr, uint64_t len, uint64_t prot, uint64_t flags, int64_t fd, uint64_t off) {
    if (len == 0) return -L_EINVAL;
    if (len > 0x400000000ULL) {
        return -L_ENOMEM;
    }
    uint32_t ipo_prot_early = 0;
    if (prot & 1u) ipo_prot_early |= PROT_READ;
    if (prot & 2u) ipo_prot_early |= PROT_WRITE;
    if (prot & 4u) ipo_prot_early |= PROT_EXEC;
    if ((flags & 0x10u /* MAP_FIXED */) && (flags & 0x20u /* MAP_ANONYMOUS */) && addr >= 0x200000000ULL) {
        if (ipo_prot_early == 0u) {
            k_pml4_op(6, addr, len, 0u);
        } else {
            if (k_pml4_op(18, addr, len, ipo_prot_early) < 0) {
                return -L_ENOMEM;
            }
        }
        return (int64_t)addr;
    }
    if (!(flags & 0x10u /* MAP_FIXED */) && (flags & 0x20u /* MAP_ANONYMOUS */) &&
        !(flags & 0x40u /* MAP_32BIT */) && (ipo_prot_early == 0u || len >= 0x80000ULL)) {
        process_t *p_cur = process_get_current();
        flush_deferred_unmaps(p_cur);
        uint64_t vbase = vres_alloc(pp->pid, len);
        if (!vbase) {
            return -L_ENOMEM;
        }
        if (ipo_prot_early != 0u && k_pml4_op(17, vbase, len, ipo_prot_early) < 0) {
            vres_free_range(pp->pid, vbase, len);
            return -L_ENOMEM;
        }
        return (int64_t)vbase;
    }
    if (len > 0x20000000ULL) return -L_ENOMEM;
    posix_fd_t map_f;
    bool has_map_fd = false;
    if (!(flags & 0x20u /* MAP_ANONYMOUS */)) {
        if (posix_fd_get_memfd(pp, (int)fd, &map_f)) {
            has_map_fd = true;
        } else {
            has_map_fd = posix_fd_snapshot(pp, (int)fd, &map_f);
        }
    }
    if (has_map_fd && map_f.type == FD_MEMFD) {
        posix_memfd_t *m = map_f.mfd;
        if (off & 0xFFFULL) {
            memfd_release_ref(m);
            return -L_EINVAL;
        }
        uint64_t aligned_len = (len + 0xFFFULL) & ~0xFFFULL;
        if (aligned_len == 0ULL || off > 0x20000000ULL || aligned_len > 0x20000000ULL - off) {
            memfd_release_ref(m);
            return -L_ENOMEM;
        }
        if (flags & 0x02u /* MAP_PRIVATE */) {
            process_t *cur = process_get_current();
            flush_deferred_unmaps(cur);
            bool used_vres = false;
            uint64_t priv = 0ULL;
            if ((flags & 0x10u /* MAP_FIXED */) && addr >= 0x10000ULL) {
                if (addr >= 0x200000000ULL) {
                    (void)memfd_maps_unmap_range(pp->pid, addr, aligned_len, true);
                    if (k_pml4_op(5, addr, aligned_len, PROT_READ | PROT_WRITE) < 0) {
                        memfd_release_ref(m);
                        return -L_ENOMEM;
                    }
                    priv = addr;
                } else {
                    (void)memfd_maps_unmap_range(pp->pid, addr, aligned_len, true);
                    priv = (uint64_t)k_process_mmap(cur, (uint32_t)addr, (uint32_t)aligned_len, PROT_READ | PROT_WRITE, 0x32u);
                    if (priv == 0ULL || priv == 0xFFFFFFFFULL) {
                        memfd_release_ref(m);
                        return -L_ENOMEM;
                    }
                }
            } else {
                priv = (uint64_t)k_process_mmap(cur, 0u, (uint32_t)aligned_len, PROT_READ | PROT_WRITE, 0x22u);
                if (aligned_len >= 0x80000ULL && priv != 0ULL && priv != 0xFFFFFFFFULL && priv >= 0xA8000000ULL) {
                    k_process_munmap(cur, (uint32_t)priv, (uint32_t)aligned_len);
                    priv = 0ULL;
                }
                if (priv == 0ULL || priv == 0xFFFFFFFFULL) {
                    priv = vres_alloc(pp->pid, aligned_len);
                    if (!priv || k_pml4_op(5, priv, aligned_len, PROT_READ | PROT_WRITE) < 0) {
                        if (priv) vres_free_range(pp->pid, priv, aligned_len);
                        memfd_release_ref(m);
                        return -L_ENOMEM;
                    }
                    used_vres = true;
                }
            }
            spin_lock(&m->lock);
            uint32_t msz = m->size;
            spin_unlock(&m->lock);
            if (off < (uint64_t)msz) {
                uint64_t avail = (uint64_t)msz - off;
                uint64_t copy = (len < avail) ? len : avail;
                if (copy > 0ULL && memfd_pread_va64(m, priv, copy, off) < 0) {
                    if (priv >= 0x200000000ULL) {
                        k_pml4_op(6, priv, aligned_len, 0u);
                        if (used_vres) vres_free_range(pp->pid, priv, aligned_len);
                    } else {
                        k_process_munmap(cur, (uint32_t)priv, (uint32_t)aligned_len);
                    }
                    memfd_release_ref(m);
                    return -L_ENOMEM;
                }
            }
            memfd_release_ref(m);
            return (int64_t)priv;
        }
        uint32_t need = (uint32_t)(off + aligned_len);
        int rc = memfd_ensure_cap(m, need);
        if (rc < 0) {
            memfd_release_ref(m);
            return rc;
        }
        process_t *cur = process_get_current();
        flush_deferred_unmaps(cur);
        uint32_t mprot = 0u;
        if (prot & 1u) mprot |= PROT_READ;
        if (prot & 2u) mprot |= PROT_WRITE;
        if (prot & 4u) mprot |= PROT_EXEC;
        if (mprot == 0u) mprot = PROT_READ;
        uint32_t first_pg = (uint32_t)(off >> 12);
        uint32_t pg_cnt = (uint32_t)(aligned_len >> 12);
        uint64_t mapped_va = 0ULL;
        bool uses_vres = false;
        if ((flags & 0x10u /* MAP_FIXED */) && addr >= 0x10000ULL) {
            (void)memfd_maps_unmap_range(pp->pid, addr, aligned_len, true);
            if (addr >= 0x200000000ULL) {
                k_pml4_op(6, addr, aligned_len, 0u);
            } else {
                k_process_munmap(cur, (uint32_t)addr, (uint32_t)aligned_len);
            }
            mapped_va = addr;
        } else {
            mapped_va = vres_alloc(pp->pid, aligned_len);
            if (!mapped_va) {
                memfd_release_ref(m);
                return -L_ENOMEM;
            }
            uses_vres = true;
        }
        rc = memfd_map_into_proc(pp->pid, m, mapped_va, uses_vres, first_pg, pg_cnt, mprot);
        memfd_release_ref(m);
        if (rc < 0) {
            if (uses_vres) vres_free_range(pp->pid, mapped_va, aligned_len);
            return rc;
        }
        return (int64_t)mapped_va;
    }
    process_t *p = process_get_current();
    flush_deferred_unmaps(p);
    uint32_t ipo_prot = 0;
    if (prot & 1u) ipo_prot |= PROT_READ;
    if (prot & 2u) ipo_prot |= PROT_WRITE;
    if (prot & 4u) ipo_prot |= PROT_EXEC;

    /* Fast path: MAP_FIXED file segment overlapping an existing MAP_PRIVATE read of the same file */
    if ((flags & 0x10u /* MAP_FIXED */) && has_map_fd && map_f.type == FD_FILE &&
        addr >= 0x40000000ULL && addr + len <= 0xBF000000ULL) {
        uint32_t hint32 = (uint32_t)addr;
        bool cache_hit = false;
        spin_lock(&s_fmap_lock);
        for (int i = 0; i < POSIX_FMAP_CACHE_MAX; i++) {
            posix_fmap_cache_t *c = &s_fmap_cache[i];
            if (!c->used || c->pid != pp->pid) continue;
            if (hint32 >= c->vaddr && (uint64_t)hint32 + len <= (uint64_t)c->vaddr + c->len &&
                off == c->off + (uint64_t)(hint32 - c->vaddr) &&
                k_strcmp(c->path, map_f.path) == 0) {
                cache_hit = true;
                break;
            }
        }
        spin_unlock(&s_fmap_lock);
        if (cache_hit) {
            k_process_mprotect(p, hint32, (uint32_t)len, ipo_prot ? ipo_prot : PROT_READ);
            return (int64_t)(uint64_t)hint32;
        }
    }

    /* Map via IPO_OS process_mmap (virtual addresses in [0x40000000, 0xBF000000)) */
    uint32_t ipo_flags = 0x22u; /* MAP_PRIVATE | MAP_ANONYMOUS */
    uint32_t hint = (uint32_t)addr;
    if (flags & 0x10u /* MAP_FIXED */) {
        ipo_flags |= 0x10u;
        fmap_cache_invalidate(pp->pid, hint, (uint32_t)len);
    } else if (addr < 0x40000000ULL || addr >= 0xBF000000ULL) {
        hint = 0u;
    }
    if (!(flags & 0x20u /* MAP_ANONYMOUS */)) ipo_prot |= PROT_WRITE; /* writable for file load */

    uint32_t mmap_prot = (flags & 0x20u /* MAP_ANONYMOUS */) ? ipo_prot : (ipo_prot ? ipo_prot : (PROT_READ | PROT_WRITE));
    uint32_t res = k_process_mmap(p, hint, (uint32_t)len, mmap_prot, ipo_flags);
    if (!(flags & 0x10u /* MAP_FIXED */) && (flags & 0x20u /* MAP_ANONYMOUS */) &&
        !(flags & 0x40u /* MAP_32BIT */) &&
        len >= 0x80000ULL && res != 0u && res != 0xFFFFFFFFu && res >= 0xA8000000u) {
        /* Reserve [0xA8000000..0xBF000000) for <512 KiB 32-bit-reachable allocations (e.g. thread stacks). */
        k_process_munmap(p, res, (uint32_t)len);
        res = 0xFFFFFFFFu;
    }
    if (res != 0u && res != 0xFFFFFFFFu && (flags & 0x10u /* MAP_FIXED */) && (flags & 0x20u /* MAP_ANONYMOUS */) && mmap_prot != 0u) {
        k_pml4_op(8, (uint64_t)res, (uint64_t)(uint32_t)len, 0u);
    }
    if (res == 0xFFFFFFFFu || res == 0u) {
        if (!(flags & 0x10u /* MAP_FIXED */) && (flags & 0x20u /* MAP_ANONYMOUS */) &&
            !(flags & 0x40u /* MAP_32BIT */)) {
            uint64_t vbase = vres_alloc(pp->pid, len);
            if (!vbase) {
                return -L_ENOMEM;
            }
            if (ipo_prot != 0u && k_pml4_op(17, vbase, len, ipo_prot) < 0) {
                vres_free_range(pp->pid, vbase, len);
                return -L_ENOMEM;
            }
            return (int64_t)vbase;
        }
        return -L_ENOMEM;
    }

    if (has_map_fd && map_f.type == FD_FILE) {
        uint32_t to_read = (uint32_t)len;
        if (off < map_f.size) {
            uint64_t avail = map_f.size - off;
            if (to_read > avail) to_read = (uint32_t)avail;
            int rr = ipo_fs_read(map_f.ipo_fd, (void *)(uintptr_t)res, to_read, off);
            if (rr >= 0 && (flags & 0x02u /* MAP_PRIVATE */) && !(flags & 0x10u) && len >= 0x10000u) {
                spin_lock(&s_fmap_lock);
                posix_fmap_cache_t *c = &s_fmap_cache[s_fmap_next];
                s_fmap_next = (s_fmap_next + 1) % POSIX_FMAP_CACHE_MAX;
                c->used = true;
                c->pid = pp->pid;
                c->vaddr = res;
                c->len = (uint32_t)((len + 4095ULL) & ~4095ULL);
                c->off = off;
                k_strcpy_s(c->path, sizeof(c->path), map_f.path);
                spin_unlock(&s_fmap_lock);
            }
        }
    }
    return (int64_t)(uint64_t)res;
}

static int64_t memfd_pread_va64(posix_memfd_t *m, uint64_t dst_va, uint64_t cnt, uint64_t off) {
    if (!m || cnt == 0ULL) return 0;
    if (dst_va < 0x1000ULL) return -L_EFAULT;
    spin_lock(&m->lock);
    uint32_t msz = m->size;
    spin_unlock(&m->lock);
    if (off >= (uint64_t)msz) return 0;
    uint64_t avail = (uint64_t)msz - off;
    uint32_t n = (cnt > avail) ? (uint32_t)avail : (uint32_t)cnt;
    if (n == 0u) return 0;
    size_t chunk = (n > 65536u) ? 65536u : (size_t)n;
    void *kbuf = kmalloc(chunk);
    uint8_t sbuf[1024];
    if (!kbuf) {
        kbuf = sbuf;
        chunk = sizeof(sbuf);
    }
    uint32_t done = 0u;
    int err = 0;
    while (done < n) {
        uint32_t step = ((n - done) > chunk) ? (uint32_t)chunk : (n - done);
        spin_lock(&m->lock);
        uint32_t cur_avail = (off + done < (uint64_t)m->size) ? (m->size - (uint32_t)(off + done)) : 0u;
        if (step > cur_avail) step = cur_avail;
        int xrc = (step > 0u) ? k_memfd_xfer(m, (uint32_t)(off + done), kbuf, NULL, step, 0u) : 0;
        spin_unlock(&m->lock);
        if (xrc < 0) { err = -L_EFAULT; break; }
        if (step == 0u) break;
        if (u_copy_out(dst_va + done, kbuf, step) < 0) { err = -L_EFAULT; break; }
        done += step;
    }
    if (kbuf != sbuf) kfree(kbuf);
    return (done > 0u) ? (int64_t)done : (int64_t)err;
}

static int64_t memfd_pwrite_va64(posix_memfd_t *m, uint64_t src_va, uint64_t cnt, uint64_t off) {
    if (!m) return -L_EBADF;
    if (cnt == 0ULL) return 0;
    if (off > 0x20000000ULL || cnt > 0x20000000ULL - off) return -L_ENOMEM;
    if (src_va < 0x1000ULL) return -L_EFAULT;
    uint32_t end = (uint32_t)(off + cnt);
    int rc = memfd_ensure_cap(m, end);
    if (rc < 0) return rc;
    spin_lock(&m->lock);
    if (off > (uint64_t)m->size) {
        uint32_t zlen = (uint32_t)(off - (uint64_t)m->size);
        if (k_memfd_xfer(m, m->size, NULL, NULL, zlen, 2u) < 0) {
            spin_unlock(&m->lock);
            return -L_EFAULT;
        }
        m->size = (uint32_t)off;
    }
    spin_unlock(&m->lock);

    size_t chunk = (cnt > 65536ULL) ? 65536u : (size_t)cnt;
    void *kbuf = kmalloc(chunk);
    uint8_t sbuf[1024];
    if (!kbuf) {
        kbuf = sbuf;
        chunk = sizeof(sbuf);
    }
    uint32_t done = 0u;
    int err = 0;
    while (done < (uint32_t)cnt) {
        uint32_t step = ((uint32_t)cnt - done > (uint32_t)chunk) ? (uint32_t)chunk : ((uint32_t)cnt - done);
        if (u_copy_in(kbuf, src_va + done, step) < 0) { err = -L_EFAULT; break; }
        spin_lock(&m->lock);
        int xrc = k_memfd_xfer(m, (uint32_t)(off + done), NULL, kbuf, step, 1u);
        if (xrc == 0 && (uint32_t)(off + done + step) > m->size) {
            m->size = (uint32_t)(off + done + step);
        }
        spin_unlock(&m->lock);
        if (xrc < 0) { err = -L_EFAULT; break; }
        done += step;
    }
    if (kbuf != sbuf) kfree(kbuf);
    return (done > 0u) ? (int64_t)done : (int64_t)err;
}

static int64_t sys_pread_u64(posix_proc_t *pp, int fd, uint64_t buf_va, uint64_t count, uint64_t off) {
    posix_fd_t snap;
    if (posix_fd_get_memfd(pp, fd, &snap)) {
        int64_t r = (count == 0ULL) ? 0 : memfd_pread_va64(snap.mfd, buf_va, count, off);
        memfd_release_ref(snap.mfd);
        return r;
    }
    if (!posix_fd_snapshot(pp, fd, &snap) || snap.type != FD_FILE) return -L_EBADF;
    if (count == 0ULL) return 0;
    if (u_va_is_lo32(buf_va, (count > 0xFFFFFFFFULL) ? 0xFFFFFFFFu : (size_t)count)) {
        int n = ipo_fs_read(snap.ipo_fd, (void *)(uintptr_t)buf_va, (uint32_t)count, off);
        return (n < 0) ? -L_EIO : (int64_t)n;
    }
    if (buf_va < 0x1000ULL) return -L_EFAULT;
    size_t chunk = (count > 65536ULL) ? 65536u : (size_t)count;
    void *kbuf = kmalloc(chunk);
    if (!kbuf) return -L_ENOMEM;
    uint64_t total = 0ULL;
    while (total < count) {
        uint32_t step = ((count - total) > chunk) ? (uint32_t)chunk : (uint32_t)(count - total);
        int64_t n = (int64_t)ipo_fs_read(snap.ipo_fd, kbuf, step, off + total);
        if (n < 0) { kfree(kbuf); return (total > 0ULL) ? (int64_t)total : -L_EIO; }
        if (n == 0) break;
        if (u_copy_out(buf_va + total, kbuf, (size_t)n) < 0) { kfree(kbuf); return (total > 0ULL) ? (int64_t)total : -L_EFAULT; }
        total += (uint64_t)n;
        if ((uint32_t)n < step) break;
    }
    kfree(kbuf);
    return (int64_t)total;
}

static int64_t sys_pwrite_u64(posix_proc_t *pp, int fd, uint64_t buf_va, uint64_t count, uint64_t off) {
    posix_fd_t snap;
    if (posix_fd_get_memfd(pp, fd, &snap)) {
        int64_t r = (count == 0ULL) ? 0 : memfd_pwrite_va64(snap.mfd, buf_va, count, off);
        memfd_release_ref(snap.mfd);
        return r;
    }
    if (!posix_fd_snapshot(pp, fd, &snap) || snap.type != FD_FILE) return -L_EBADF;
    if (count == 0ULL) return 0;
    if (u_va_is_lo32(buf_va, (count > 0xFFFFFFFFULL) ? 0xFFFFFFFFu : (size_t)count)) {
        int n = ipo_fs_write(snap.ipo_fd, (const void *)(uintptr_t)buf_va, (uint32_t)count, off);
        return (n < 0) ? -L_EIO : (int64_t)n;
    }
    if (buf_va < 0x1000ULL) return -L_EFAULT;
    size_t chunk = (count > 65536ULL) ? 65536u : (size_t)count;
    void *kbuf = kmalloc(chunk);
    if (!kbuf) return -L_ENOMEM;
    uint64_t total = 0ULL;
    while (total < count) {
        uint32_t step = ((count - total) > chunk) ? (uint32_t)chunk : (uint32_t)(count - total);
        if (u_copy_in(kbuf, buf_va + total, step) < 0) { kfree(kbuf); return (total > 0ULL) ? (int64_t)total : -L_EFAULT; }
        int64_t n = (int64_t)ipo_fs_write(snap.ipo_fd, kbuf, step, off + total);
        if (n < 0) { kfree(kbuf); return (total > 0ULL) ? (int64_t)total : -L_EIO; }
        total += (uint64_t)n;
        if ((uint32_t)n < step) break;
    }
    kfree(kbuf);
    return (int64_t)total;
}

/* Tear down all POSIX process resources from the main thread and terminate 64-bit mode. */
static void posix_free_proc_resources_detached(posix_proc_t *pp) {
    if (!pp) return;
    uint32_t ppid = pp->pid;
    process_t *cp = process_get_current();
    bool same_cr3 = (cp && cp->pid == ppid);
    spinlock_init(&pp->lock);
    if (pp->fds) {
        for (int i = 3; i < POSIX_MAX_FDS; i++) {
            (void)sys_close_impl(pp, i);
        }
    }
    /* Unmap shared memfds BEFORE s_vres teardown so shared frames are never freed as private anonymous pages. */
    memfd_maps_cleanup_pid(ppid, same_cr3);
    for (;;) {
        uint64_t ubase = 0ULL, ulen = 0ULL;
        spin_lock(&s_vres_lock);
        for (int i = 0; i < POSIX_VRES_MAX; i++) {
            if (s_vres[i].used && s_vres[i].pid == ppid) {
                ubase = s_vres[i].base;
                ulen = s_vres[i].len;
                s_vres[i].used = false;
                break;
            }
        }
        spin_unlock(&s_vres_lock);
        if (ulen == 0ULL) break;
        k_pml4_op(6, ubase, ulen, 0u);
    }
    fmap_cache_invalidate_pid(ppid);
    clear_ctids_for_pid(ppid);
    posix_hi_kstack_cleanup_pid(ppid);
    if (pp->fds) {
        kfree(pp->fds);
        pp->fds = NULL;
    }
}

static void __attribute__((noreturn)) posix_exit_group_leader(posix_proc_t *pp, process_t *p, int code) {
    uint32_t esp32 = pp->exit_esp32;
    __atomic_store_n(&pp->exit_code, code, __ATOMIC_RELEASE);
    __atomic_store_n(&pp->exiting, true, __ATOMIC_RELEASE);
    __atomic_add_fetch(&s_futex_gen, 1u, __ATOMIC_RELEASE);
    /* Quiesce all sibling threads before closing FDs or unmapping 64-bit stacks. */
    if (p) {
        process_thread_main_exit(p);
    }
    posix_proc_t detached;
    spin_lock(&s_procs_lock);
    detached = *pp;
    pp->fds = NULL;
    pp->pid = 0u;
    pp->used = false;
    spin_unlock(&s_procs_lock);
    posix_free_proc_resources_detached(&detached);
    if (p) process_set_proc_exit_code(p, code);
    process_set_last_exit_code(code);
    if (esp32 != 0u) {
        posix_exit_longmode64(esp32, code);
    }
    process_cleanup(p);
    for (;;) process_yield();
}

/* Main 64-bit Linux ABI syscall dispatcher */
void posix_syscall_dispatch(posix_regs64_t *r) {
    posix_proc_t *pp = get_posix_proc();
    if (!pp) { r->rax = (uint64_t)-L_ENOMEM; return; }

    uint64_t nr = r->rax;
    uint64_t a0 = r->rdi, a1 = r->rsi, a2 = r->rdx, a3 = r->r10, a4 = r->r8, a5 = r->r9;
    int64_t ret = -L_ENOSYS;

    switch (nr) {
    case 0x1029u: { /* IPO_SYSCALL_SET_RETURN_VALUE (full 64-bit VA safe) */
        process_return_type_t rtype = (process_return_type_t)(uint32_t)a0;
        if (rtype == PROC_RET_INT) {
            posix_apply_udt_or_exit64(a1, false);
            ret = 0;
        } else if (rtype == PROC_RET_CHAR) {
            process_set_current_return_value(PROC_RET_CHAR, "char", NULL, (int32_t)(char)a1, NULL, 0u);
            ret = 0;
        } else if (rtype == PROC_RET_STRING) {
            char *sval = (a1 != 0ULL) ? k_read_cstr_va64(a1, 1024u * 1024u, NULL) : NULL;
            char *tname = (a2 != 0ULL) ? k_read_cstr_va64(a2, 256u, NULL) : NULL;
            if (a1 != 0ULL && !sval) { ret = -1; break; }
            process_set_current_return_value(PROC_RET_STRING, tname ? tname : "char*", sval ? sval : "", 0, NULL, 0u);
            if (sval) kfree(sval);
            if (tname) kfree(tname);
            ret = 0;
        } else if (rtype == PROC_RET_STRUCT) {
            uint32_t sz = (uint32_t)a2;
            uint8_t *sdata = NULL;
            if (sz > 0u) {
                if (sz > 1024u * 1024u) { ret = -1; break; }
                sdata = (uint8_t *)kmalloc(sz);
                if (!sdata || k_copy_from_va64(a1, sdata, sz) != 0) {
                    if (sdata) kfree(sdata);
                    ret = -1; break;
                }
            }
            char *tname = (a3 != 0ULL) ? k_read_cstr_va64(a3, 4096u, NULL) : NULL;
            process_set_current_return_value(PROC_RET_STRUCT, tname ? tname : "struct", NULL, 0, sdata, sz);
            if (sdata) kfree(sdata);
            if (tname) kfree(tname);
            ret = 0;
        } else if (rtype == PROC_RET_POINTER) {
            char pbuf[24];
            snprintf(pbuf, sizeof(pbuf), "0x%llx", (unsigned long long)a1);
            process_set_current_return_value(PROC_RET_STRING, "ptr64", pbuf, 0, NULL, 0u);
            ret = 0;
        } else if ((uint32_t)rtype == 99u) {
            char *fmt = (a1 != 0ULL) ? k_read_cstr_va64(a1, 4096u, NULL) : NULL;
            if (fmt) {
                process_set_return_format(process_get_current(), fmt);
                kfree(fmt);
            }
            ret = 0;
        } else {
            ret = -1;
        }
        break;
    }
    case LINUX_SYS_read:
        ret = sys_read_u64(pp, (int)a0, a1, a2);
        break;
    case LINUX_SYS_write:
        ret = sys_write_u64(pp, (int)a0, a1, a2);
        break;
    case LINUX_SYS_readv: {
        int64_t total = 0;
        for (uint64_t i = 0; i < a2; i++) {
            linux_iovec64_t iov_i;
            if (u_copy_in(&iov_i, a1 + i * sizeof(linux_iovec64_t), sizeof(iov_i)) < 0) {
                if (total == 0) total = -L_EFAULT;
                break;
            }
            int64_t n = sys_read_u64(pp, (int)a0, iov_i.iov_base, iov_i.iov_len);
            if (n < 0) { if (total == 0) total = n; break; }
            total += n;
            if ((uint64_t)n < iov_i.iov_len) break;
        }
        ret = total;
        break;
    }
    case LINUX_SYS_writev: {
        int64_t total = 0;
        for (uint64_t i = 0; i < a2; i++) {
            linux_iovec64_t iov_i;
            if (u_copy_in(&iov_i, a1 + i * sizeof(linux_iovec64_t), sizeof(iov_i)) < 0) {
                if (total == 0) total = -L_EFAULT;
                break;
            }
            int64_t n = sys_write_u64(pp, (int)a0, iov_i.iov_base, iov_i.iov_len);
            if (n < 0) { if (total == 0) total = n; break; }
            total += n;
        }
        ret = total;
        break;
    }
    case LINUX_SYS_open:
        ret = sys_open_u64(pp, -100, a0, (int)a1);
        break;
    case LINUX_SYS_openat:
        ret = sys_open_u64(pp, (int)a0, a1, (int)a2);
        break;
    case LINUX_SYS_close:
        ret = sys_close_impl(pp, (int)a0);
        break;
    case LINUX_SYS_lseek: {
        int fd = (int)a0;
        int64_t off = (int64_t)a1;
        int whence = (int)a2;
        if (fd < 0 || fd >= POSIX_MAX_FDS) { ret = -L_ESPIPE; break; }
        spin_lock(&pp->lock);
        if (!pp->fds || pp->fds[fd].type == FD_NONE || pp->fds[fd].type == FD_RESERVED) {
            spin_unlock(&pp->lock);
            ret = -L_EBADF;
            break;
        }
        if (pp->fds[fd].type == FD_MEMFD && pp->fds[fd].mfd) {
            int64_t base = (whence == 0) ? 0 : (whence == 1) ? (int64_t)pp->fds[fd].offset : (int64_t)pp->fds[fd].mfd->size;
            int64_t np = base + off;
            if (np < 0) { spin_unlock(&pp->lock); ret = -L_EINVAL; break; }
            pp->fds[fd].offset = (uint64_t)np;
            spin_unlock(&pp->lock);
            ret = np;
            break;
        }
        if (pp->fds[fd].type != FD_FILE) { spin_unlock(&pp->lock); ret = -L_ESPIPE; break; }
        int64_t base = (whence == 0) ? 0 : (whence == 1) ? (int64_t)pp->fds[fd].offset : (int64_t)pp->fds[fd].size;
        int64_t np = base + off;
        if (np < 0) { spin_unlock(&pp->lock); ret = -L_EINVAL; break; }
        pp->fds[fd].offset = (uint64_t)np;
        spin_unlock(&pp->lock);
        ret = np;
        break;
    }
    case LINUX_SYS_pread64:
        ret = sys_pread_u64(pp, (int)a0, a1, a2, a3);
        break;
    case LINUX_SYS_pwrite64:
        ret = sys_pwrite_u64(pp, (int)a0, a1, a2, a3);
        break;
    case LINUX_SYS_preadv: {
        int fd = (int)a0;
        if (fd < 0 || fd >= POSIX_MAX_FDS || (pp->fds[fd].type != FD_FILE && pp->fds[fd].type != FD_MEMFD)) { ret = -L_EBADF; break; }
        uint64_t off = a3;
        int64_t total = 0;
        for (uint64_t i = 0; i < a2; i++) {
            linux_iovec64_t iov_i;
            if (u_copy_in(&iov_i, a1 + i * sizeof(linux_iovec64_t), sizeof(iov_i)) < 0) {
                if (total == 0) total = -L_EFAULT;
                break;
            }
            int64_t n = sys_pread_u64(pp, fd, iov_i.iov_base, iov_i.iov_len, off);
            if (n < 0) { if (total == 0) total = n; break; }
            total += n; off += (uint64_t)n;
            if ((uint64_t)n < iov_i.iov_len) break;
        }
        ret = total;
        break;
    }
    case LINUX_SYS_pwritev: {
        int fd = (int)a0;
        if (fd < 0 || fd >= POSIX_MAX_FDS || (pp->fds[fd].type != FD_FILE && pp->fds[fd].type != FD_MEMFD)) { ret = -L_EBADF; break; }
        uint64_t off = a3;
        int64_t total = 0;
        for (uint64_t i = 0; i < a2; i++) {
            linux_iovec64_t iov_i;
            if (u_copy_in(&iov_i, a1 + i * sizeof(linux_iovec64_t), sizeof(iov_i)) < 0) {
                if (total == 0) total = -L_EFAULT;
                break;
            }
            int64_t n = sys_pwrite_u64(pp, fd, iov_i.iov_base, iov_i.iov_len, off);
            if (n < 0) { if (total == 0) total = n; break; }
            total += n; off += (uint64_t)n;
        }
        ret = total;
        break;
    }
    case LINUX_SYS_stat:
    case LINUX_SYS_lstat: {
        char path[256];
        if (resolve_path_u64(pp, -100, a0, path, sizeof(path)) < 0) { ret = -L_EFAULT; break; }
        linux_stat64_t st;
        memset(&st, 0, sizeof(st));
        if (is_tmp_dir_path(path)) {
            st.st_dev = 1; st.st_ino = hash_path64(path); st.st_nlink = 2;
            st.st_mode = 0041777; st.st_blksize = 4096;
        } else if (is_tmp_file_path(path)) {
            spin_lock(&s_tmp_lock);
            posix_tmp_entry_t *te = tmp_find_locked(path);
            if (!te) { spin_unlock(&s_tmp_lock); ret = -L_ENOENT; break; }
            tmp_fill_stat(&st, te, path);
            spin_unlock(&s_tmp_lock);
        } else {
            struct ipo_inode ino;
            if (!ipo_fs_stat(path, &ino)) { ret = -L_ENOENT; break; }
            fill_stat_from_inode(&st, &ino, path);
        }
        ret = (u_copy_out(a1, &st, sizeof(st)) < 0) ? -L_EFAULT : 0;
        break;
    }
    case LINUX_SYS_fstat: {
        int fd = (int)a0;
        posix_fd_t snap;
        if (!posix_fd_snapshot(pp, fd, &snap)) { ret = -L_EBADF; break; }
        linux_stat64_t st;
        memset(&st, 0, sizeof(st));
        if (snap.type == FD_FILE || snap.type == FD_DIR) {
            struct ipo_inode ino;
            if (ipo_fs_stat(snap.path, &ino)) fill_stat_from_inode(&st, &ino, snap.path);
            else if (snap.type == FD_DIR) { st.st_dev = 1; st.st_ino = hash_path64(snap.path); st.st_nlink = 2; st.st_mode = 0041777; st.st_blksize = 4096; }
            else { st.st_dev = 1; st.st_ino = hash_path64(snap.path); st.st_mode = 0100755; st.st_size = snap.size; }
        } else if (snap.type == FD_MEMFD && snap.mfd) {
            st.st_dev = 1;
            st.st_ino = (uint64_t)(uintptr_t)snap.mfd;
            st.st_mode = 0100666;
            st.st_size = snap.mfd->size;
        } else {
            st.st_mode = (snap.type == FD_SOCKET || snap.type == FD_UDP_DNS || snap.type == FD_UNIX_SOCK || snap.type == FD_UNIX_LISTENER) ? 0140777 : 0020666;
        }
        ret = (u_copy_out(a1, &st, sizeof(st)) < 0) ? -L_EFAULT : 0;
        break;
    }
    case LINUX_SYS_newfstatat: {
        char path[256];
        if (resolve_path_u64(pp, (int)a0, a1, path, sizeof(path)) < 0) { ret = -L_EFAULT; break; }
        linux_stat64_t st;
        memset(&st, 0, sizeof(st));
        if (is_tmp_dir_path(path)) {
            st.st_dev = 1; st.st_ino = hash_path64(path); st.st_nlink = 2;
            st.st_mode = 0041777; st.st_blksize = 4096;
        } else if (is_tmp_file_path(path)) {
            spin_lock(&s_tmp_lock);
            posix_tmp_entry_t *te = tmp_find_locked(path);
            if (!te) { spin_unlock(&s_tmp_lock); ret = -L_ENOENT; break; }
            tmp_fill_stat(&st, te, path);
            spin_unlock(&s_tmp_lock);
        } else {
            struct ipo_inode ino;
            if (!ipo_fs_stat(path, &ino)) { ret = -L_ENOENT; break; }
            fill_stat_from_inode(&st, &ino, path);
        }
        ret = (u_copy_out(a2, &st, sizeof(st)) < 0) ? -L_EFAULT : 0;
        break;
    }
    case LINUX_SYS_access:
    case LINUX_SYS_faccessat:
    case 439 /* LINUX_SYS_faccessat2 */: {
        uint64_t pva = (nr == LINUX_SYS_access) ? a0 : a1;
        int dfd = (nr == LINUX_SYS_access) ? -100 : (int)a0;
        char path[256];
        if (resolve_path_u64(pp, dfd, pva, path, sizeof(path)) < 0) { ret = -L_EFAULT; break; }
        if (is_tmp_dir_path(path)) { ret = 0; break; }
        if (is_tmp_file_path(path)) {
            spin_lock(&s_tmp_lock);
            posix_tmp_entry_t *te = tmp_find_locked(path);
            spin_unlock(&s_tmp_lock);
            if (!te) {
                for (int ui = 0; ui < UNIX_MAX_LISTENERS; ui++) {
                    if (s_unix_listeners[ui].used && k_strcmp(s_unix_listeners[ui].path, path) == 0) {
                        te = (posix_tmp_entry_t *)1;
                        break;
                    }
                }
            }
            ret = te ? 0 : -L_ENOENT;
            break;
        }
        struct ipo_inode ino;
        ret = ipo_fs_stat(path, &ino) ? 0 : -L_ENOENT;
        break;
    }
    case LINUX_SYS_mmap:
        ret = sys_mmap_impl(pp, a0, a1, a2, a3, (int64_t)a4, a5);
        break;
    case LINUX_SYS_munmap: {
        process_t *cur = process_get_current();
        flush_deferred_unmaps(cur);
        if (a1 > 0ULL && r->rsp >= a0 && r->rsp < a0 + a1) {
            defer_self_unmap(cur, pp->pid, a0, a1);
            ret = 0;
            break;
        }
        bool had_memfd = memfd_maps_unmap_range(pp->pid, a0, a1, true);
        if (a0 >= 0x200000000ULL) {
            k_pml4_op(6, a0, a1, 0u);
            vres_free_range(pp->pid, a0, a1);
            ret = 0;
            break;
        }
        if (had_memfd) {
            ret = 0;
            break;
        }
        fmap_cache_invalidate(pp->pid, (uint32_t)a0, (uint32_t)a1);
        ret = (k_process_munmap(cur, (uint32_t)a0, (uint32_t)a1) < 0) ? -L_EINVAL : 0;
        break;
    }
    case LINUX_SYS_mprotect:
        if (a0 >= 0x200000000ULL) {
            uint32_t mp = 0u;
            if (a2 & 1u) mp |= PROT_READ;
            if (a2 & 2u) mp |= PROT_WRITE;
            if (a2 & 4u) mp |= PROT_EXEC;
            if (mp == 0u) k_pml4_op(7, a0, a1, 0u);
            else if (k_pml4_op(17, a0, a1, mp) < 0) { ret = -L_ENOMEM; break; }
            ret = 0;
            break;
        }
        ret = (k_process_mprotect(process_get_current(), (uint32_t)a0, (uint32_t)a1, (uint32_t)a2) < 0) ? -L_EINVAL : 0;
        break;
    case LINUX_SYS_madvise:
        if (a2 == 4u /* MADV_DONTNEED */ && a1 > 0ULL && a1 <= 0x10000000ULL) {
            if (a0 >= 0x200000000ULL) k_pml4_op(16, a0, a1, 0u);
            else k_pml4_op(8, a0, a1, 0u);
        }
        ret = 0;
        break;
    case LINUX_SYS_brk: {
        if (pp->brk_base == 0u) {
            uint32_t b = k_process_mmap(process_get_current(), 0u, 1u * 1024u * 1024u, PROT_READ | PROT_WRITE, 0x22u);
            if (b != 0u && b != 0xFFFFFFFFu) {
                pp->brk_base = b;
                pp->brk_cur = b;
                pp->brk_limit = b + 1u * 1024u * 1024u;
            }
        }
        uint32_t req = (uint32_t)a0;
        if (req >= pp->brk_base && req <= pp->brk_limit) pp->brk_cur = req;
        ret = (int64_t)(uint64_t)pp->brk_cur;
        break;
    }
    case LINUX_SYS_arch_prctl:
        if (a0 == ARCH_SET_FS) {
            r->fs_base = a1;
            posix_write_msr(MSR_FS_BASE, a1);
            pp->tls_fs_base = (uint32_t)a1;
            if (r->rsp >= 0x100000000ULL) {
                posix_hi_kstack_ensure(pp->pid, a1, arch_mmu_get_root());
            }
            ret = 0;
        } else if (a0 == ARCH_GET_FS) {
            ret = (u_copy_out(a1, &r->fs_base, sizeof(uint64_t)) < 0) ? -L_EFAULT : 0;
        } else {
            ret = -L_EINVAL;
        }
        break;
    case LINUX_SYS_set_tid_address: {
        uint32_t tid = process_kernel_thread_self();
        if (tid == 0u || tid == 0xFFFFFFFFu) tid = 1u;
        set_clear_tid(pp->pid, tid, a0);
        ret = (int64_t)tid;
        break;
    }
    case LINUX_SYS_set_robust_list:
        ret = 0;
        break;
    case LINUX_SYS_getpid:
        ret = (int64_t)(pp->pid ? pp->pid : 1u);
        break;
    case LINUX_SYS_gettid: {
        uint32_t tid = process_kernel_thread_self();
        if (tid == 0xFFFFFFFFu || tid == 0u) tid = (pp->pid ? pp->pid : 1u);
        ret = (int64_t)tid;
        break;
    }
    case LINUX_SYS_getppid:
        ret = 1;
        break;
    case LINUX_SYS_getuid:
    case LINUX_SYS_geteuid:
    case LINUX_SYS_getgid:
    case LINUX_SYS_getegid:
    case LINUX_SYS_setuid:
    case LINUX_SYS_setgid:
    case LINUX_SYS_setresuid:
    case LINUX_SYS_setresgid:
    case LINUX_SYS_prctl:
        ret = 0;
        break;
    case LINUX_SYS_getresuid:
    case LINUX_SYS_getresgid: {
        if (a0 && u_atomic_store32(a0, 0u) < 0) { ret = -L_EFAULT; break; }
        if (a1 && u_atomic_store32(a1, 0u) < 0) { ret = -L_EFAULT; break; }
        if (a2 && u_atomic_store32(a2, 0u) < 0) { ret = -L_EFAULT; break; }
        ret = 0;
        break;
    }
    case LINUX_SYS_uname: {
        linux_utsname_t u;
        memset(&u, 0, sizeof(u));
        k_strcpy_s(u.sysname, 65, "Linux");
        k_strcpy_s(u.nodename, 65, "ipo-os");
        k_strcpy_s(u.release, 65, "6.1.0-ipo");
        k_strcpy_s(u.version, 65, "#1 SMP IPO_OS POSIX");
        k_strcpy_s(u.machine, 65, "x86_64");
        ret = (u_copy_out(a0, &u, sizeof(u)) < 0) ? -L_EFAULT : 0;
        break;
    }
    case LINUX_SYS_getcwd: {
        size_t len = k_strlen(pp->cwd) + 1;
        if (a1 < len) { ret = -L_ERANGE; break; }
        ret = (u_copy_out(a0, pp->cwd, len) < 0) ? -L_EFAULT : (int64_t)len;
        break;
    }
    case LINUX_SYS_chdir: {
        char path[256];
        if (resolve_path_u64(pp, -100, a0, path, sizeof(path)) < 0) { ret = -L_EFAULT; break; }
        struct ipo_inode ino;
        if (!ipo_fs_stat(path, &ino) || ino.mode != 0x1u) { ret = -L_ENOTDIR; break; }
        k_strcpy_s(pp->cwd, sizeof(pp->cwd), path);
        ret = 0;
        break;
    }
    case LINUX_SYS_readlink:
    case LINUX_SYS_readlinkat: {
        int dfd = (nr == LINUX_SYS_readlink) ? -100 : (int)a0;
        uint64_t pva = (nr == LINUX_SYS_readlink) ? a0 : a1;
        uint64_t buf_va = (nr == LINUX_SYS_readlink) ? a1 : a2;
        uint64_t bsz = (nr == LINUX_SYS_readlink) ? a2 : a3;
        char pstr[256];
        if (u_read_cstr(pva, pstr, sizeof(pstr)) < 0) { ret = -L_EFAULT; break; }
        if (k_strcmp(pstr, "/proc/self/exe") == 0) {
            size_t len = k_strlen(pp->exec_path);
            if (len > bsz) len = (size_t)bsz;
            ret = (u_copy_out(buf_va, pp->exec_path, len) < 0) ? -L_EFAULT : (int64_t)len;
        } else if (k_prefix(pstr, "/proc/self/fd/")) {
            int qfd = 0;
            const char *dp = pstr + 14;
            while (*dp >= '0' && *dp <= '9') { qfd = qfd * 10 + (*dp - '0'); dp++; }
            if (qfd >= 0 && qfd < POSIX_MAX_FDS && pp->fds[qfd].type != FD_NONE && pp->fds[qfd].path[0]) {
                size_t len = k_strlen(pp->fds[qfd].path);
                if (len > bsz) len = (size_t)bsz;
                ret = (u_copy_out(buf_va, pp->fds[qfd].path, len) < 0) ? -L_EFAULT : (int64_t)len;
            } else {
                ret = -L_ENOENT;
            }
        } else {
            char path[256];
            resolve_path(pp, dfd, pstr, path, sizeof(path));
            if (is_tmp_file_path(path)) {
                spin_lock(&s_tmp_lock);
                posix_tmp_entry_t *te = tmp_find_locked(path);
                if (te && te->is_symlink) {
                    size_t len = k_strlen(te->link_target);
                    if (len > bsz) len = (size_t)bsz;
                    char tbuf[256];
                    memcpy(tbuf, te->link_target, len);
                    spin_unlock(&s_tmp_lock);
                    ret = (u_copy_out(buf_va, tbuf, len) < 0) ? -L_EFAULT : (int64_t)len;
                    break;
                }
                spin_unlock(&s_tmp_lock);
                ret = te ? -L_EINVAL : -L_ENOENT;
            } else {
                ret = -L_EINVAL;
            }
        }
        break;
    }
    case LINUX_SYS_ioctl: {
        int fd = (int)a0;
        uint32_t req = (uint32_t)a1;
        posix_fd_t snap;
        if (!posix_fd_snapshot(pp, fd, &snap)) { ret = -L_EBADF; break; }
        if (req == 0x5421u /* FIONBIO */ && a2) {
            int val = 0;
            if (u_copy_in(&val, a2, sizeof(val)) < 0) { ret = -L_EFAULT; break; }
            spin_lock(&pp->lock);
            if (pp->fds && pp->fds[fd].type != FD_NONE) {
                if (val) pp->fds[fd].flags |= 04000;
                else pp->fds[fd].flags &= ~04000;
            }
            spin_unlock(&pp->lock);
            ret = 0;
        } else if (req == 0x541Bu /* FIONREAD */ && a2) {
            int avail = 0;
            posix_fd_t *f = &snap;
            if (f->type == FD_UNIX_SOCK && f->usock && f->usock->rx) {
                spin_lock(&f->usock->rx->lock);
                avail = (int)f->usock->rx->len;
                spin_unlock(&f->usock->rx->lock);
            } else if (f->type == FD_PIPE_RD && f->pipe) {
                spin_lock(&f->pipe->lock);
                avail = (int)f->pipe->len;
                spin_unlock(&f->pipe->lock);
            } else if (f->type == FD_FILE) {
                avail = (f->size > f->offset) ? (int)(f->size - f->offset) : 0;
            } else if (f->type == FD_UDP_DNS) {
                posix_dns_queue_t *dq = (posix_dns_queue_t *)f->dns_q;
                avail = (dq && dq->count > 0) ? (int)dq->len[dq->head] : 0;
            } else if (f->type == FD_SOCKET && f->ipo_fd >= 0) {
                uint32_t bu = 0u;
                int slot = posix_net_bounce_get(pp, &bu);
                if (slot >= 0) {
                    uint32_t rargs[4] = { (uint32_t)f->ipo_fd, bu, POSIX_NET_IO_CHUNK, 0x42u };
                    int32_t rr = (int32_t)call_ipo_syscall(IPO_SYSCALL_NET_RECV, 4u, rargs);
                    posix_net_bounce_put(pp, slot);
                    avail = (rr > 0) ? rr : 0;
                }
            }
            ret = (u_copy_out(a2, &avail, sizeof(avail)) < 0) ? -L_EFAULT : 0;
        } else {
            ret = -L_ENOTTY;
        }
        break;
    }
    case LINUX_SYS_fcntl: {
        int fd = (int)a0;
        int cmd = (int)a1;
        posix_fd_t snap;
        if (!posix_fd_snapshot(pp, fd, &snap)) { ret = -L_EBADF; break; }
        if (cmd == 0 /* F_DUPFD */ || cmd == 1030 /* F_DUPFD_CLOEXEC */) {
            int nfd = alloc_fd(pp, (int)a2);
            if (nfd < 0) { ret = nfd; break; }
            posix_fd_retain(&snap);
            posix_fd_publish(pp, nfd, &snap);
            ret = nfd;
        } else if (cmd == 1 /* F_GETFD */ || cmd == 2 /* F_SETFD */) {
            ret = 0;
        } else if (cmd == 3 /* F_GETFL */) {
            ret = snap.flags;
        } else if (cmd == 4 /* F_SETFL */) {
            spin_lock(&pp->lock);
            if (pp->fds && pp->fds[fd].type != FD_NONE) {
                pp->fds[fd].flags = (int)a2;
            }
            spin_unlock(&pp->lock);
            ret = 0;
        } else if (cmd == 5 /* F_GETLK */) {
            int16_t ulk = 2; /* F_UNLCK */
            if (a2) (void)u_copy_out(a2, &ulk, sizeof(ulk));
            ret = 0;
        } else {
            ret = 0;
        }
        break;
    }
    case LINUX_SYS_getdents64: {
        int fd = (int)a0;
        uint64_t buf_va = a1;
        uint64_t bsz = a2;
        if (fd < 0 || fd >= POSIX_MAX_FDS || pp->fds[fd].type != FD_DIR) { ret = -L_ENOTDIR; break; }
        posix_fd_t *f = &pp->fds[fd];
        uint64_t written = 0;
        while (f->dir_pos < f->dir_len) {
            int start = f->dir_pos;
            while (f->dir_pos < f->dir_len && f->dir_buf[f->dir_pos] != '\n' && f->dir_buf[f->dir_pos] != '\0') f->dir_pos++;
            int nlen = f->dir_pos - start;
            if (f->dir_pos < f->dir_len) f->dir_pos++;
            if (nlen <= 0) continue;
            if (nlen > 255) nlen = 255;
            uint16_t reclen = (uint16_t)((19 + nlen + 1 + 7) & ~7);
            if (written + reclen > bsz) { f->dir_pos = start; break; }
            uint8_t dbuf[288];
            memset(dbuf, 0, reclen);
            linux_dirent64_t *de = (linux_dirent64_t *)dbuf;
            de->d_ino = (uint64_t)(start + 2);
            de->d_off = (int64_t)f->dir_pos;
            de->d_reclen = reclen;
            de->d_type = 0;
            memcpy(de->d_name, &f->dir_buf[start], (size_t)nlen);
            de->d_name[nlen] = '\0';
            if (u_copy_out(buf_va + written, dbuf, reclen) < 0) {
                f->dir_pos = start;
                if (written == 0) written = (uint64_t)-L_EFAULT;
                break;
            }
            written += reclen;
        }
        ret = (int64_t)written;
        break;
    }
    case LINUX_SYS_mkdir:
    case LINUX_SYS_mkdirat: {
        uint64_t pva = (nr == LINUX_SYS_mkdir) ? a0 : a1;
        int dfd = (nr == LINUX_SYS_mkdir) ? -100 : (int)a0;
        char path[256];
        if (resolve_path_u64(pp, dfd, pva, path, sizeof(path)) < 0) { ret = -L_EFAULT; break; }
        if (is_tmp_dir_path(path)) {
            ret = -L_EEXIST;
        } else if (is_tmp_file_path(path)) {
            spin_lock(&s_tmp_lock);
            posix_tmp_entry_t *te = tmp_find_locked(path);
            if (te) {
                spin_unlock(&s_tmp_lock);
                ret = -L_EEXIST;
            } else {
                for (int i = 0; i < TMP_MAX_FILES; i++) {
                    if (!s_tmp_files[i].used) { te = &s_tmp_files[i]; break; }
                }
                if (!te) {
                    spin_unlock(&s_tmp_lock);
                    ret = -L_ENOSPC;
                } else {
                    te->used = true;
                    te->is_dir = true;
                    te->is_symlink = false;
                    te->link_target[0] = '\0';
                    te->mfd = NULL;
                    k_strcpy_s(te->path, sizeof(te->path), path);
                    spin_unlock(&s_tmp_lock);
                    ret = 0;
                }
            }
        } else {
            if (ipo_fs_mkdir(path)) {
                ret = 0;
            } else {
                struct ipo_inode ino;
                ret = ipo_fs_stat(path, &ino) ? -L_EEXIST : -L_ENOENT;
            }
        }
        break;
    }
    case LINUX_SYS_rmdir: {
        char path[256];
        if (resolve_path_u64(pp, -100, a0, path, sizeof(path)) < 0) { ret = -L_EFAULT; break; }
        if (is_tmp_file_path(path)) {
            spin_lock(&s_tmp_lock);
            posix_tmp_entry_t *te = tmp_find_locked(path);
            if (te && te->is_dir) {
                te->used = false;
                te->is_dir = false;
                spin_unlock(&s_tmp_lock);
                ret = 0;
            } else {
                spin_unlock(&s_tmp_lock);
                ret = te ? -L_ENOTDIR : -L_ENOENT;
            }
            break;
        }
        ret = ipo_fs_rmdir(path) ? 0 : -L_ENOENT;
        break;
    }
    case LINUX_SYS_symlink:
    case LINUX_SYS_symlinkat: {
        char target[256];
        if (a0 && u_read_cstr(a0, target, sizeof(target)) < 0) { ret = -L_EFAULT; break; }
        if (!a0) target[0] = '\0';
        int dfd = (nr == LINUX_SYS_symlink) ? -100 : (int)a1;
        uint64_t lva = (nr == LINUX_SYS_symlink) ? a1 : a2;
        char path[256];
        if (resolve_path_u64(pp, dfd, lva, path, sizeof(path)) < 0) { ret = -L_EFAULT; break; }
        if (is_tmp_file_path(path)) {
            spin_lock(&s_tmp_lock);
            posix_tmp_entry_t *te = tmp_find_locked(path);
            if (te) {
                spin_unlock(&s_tmp_lock);
                ret = -L_EEXIST;
            } else {
                for (int i = 0; i < TMP_MAX_FILES; i++) {
                    if (!s_tmp_files[i].used) { te = &s_tmp_files[i]; break; }
                }
                if (!te) {
                    spin_unlock(&s_tmp_lock);
                    ret = -L_ENOSPC;
                } else {
                    te->used = true;
                    te->is_dir = false;
                    te->is_symlink = true;
                    te->mfd = NULL;
                    k_strcpy_s(te->path, sizeof(te->path), path);
                    k_strcpy_s(te->link_target, sizeof(te->link_target), target);
                    spin_unlock(&s_tmp_lock);
                    ret = 0;
                }
            }
        } else {
            ret = -L_EACCES;
        }
        break;
    }
    case LINUX_SYS_link: {
        char op[256], np[256];
        if (resolve_path_u64(pp, -100, a0, op, sizeof(op)) < 0 ||
            resolve_path_u64(pp, -100, a1, np, sizeof(np)) < 0) { ret = -L_EFAULT; break; }
        if (is_tmp_file_path(op) && is_tmp_file_path(np)) {
            spin_lock(&s_tmp_lock);
            posix_tmp_entry_t *src = tmp_find_locked(op);
            posix_tmp_entry_t *dst = tmp_find_locked(np);
            if (!src) { spin_unlock(&s_tmp_lock); ret = -L_ENOENT; break; }
            if (dst) { spin_unlock(&s_tmp_lock); ret = -L_EEXIST; break; }
            posix_tmp_entry_t *slot = NULL;
            for (int i = 0; i < TMP_MAX_FILES; i++) {
                if (!s_tmp_files[i].used) { slot = &s_tmp_files[i]; break; }
            }
            if (!slot) { spin_unlock(&s_tmp_lock); ret = -L_ENOSPC; break; }
            slot->used = true;
            slot->is_dir = src->is_dir;
            slot->is_symlink = src->is_symlink;
            k_strcpy_s(slot->path, sizeof(slot->path), np);
            k_strcpy_s(slot->link_target, sizeof(slot->link_target), src->link_target);
            slot->mfd = src->mfd;
            if (slot->mfd) {
                spin_lock(&slot->mfd->lock);
                slot->mfd->refs++;
                spin_unlock(&slot->mfd->lock);
            }
            spin_unlock(&s_tmp_lock);
            ret = 0;
        } else {
            ret = -L_EACCES;
        }
        break;
    }
    case LINUX_SYS_unlink:
    case LINUX_SYS_unlinkat: {
        uint64_t pva = (nr == LINUX_SYS_unlink) ? a0 : a1;
        int dfd = (nr == LINUX_SYS_unlink) ? -100 : (int)a0;
        char path[256];
        if (resolve_path_u64(pp, dfd, pva, path, sizeof(path)) < 0) { ret = -L_EFAULT; break; }
        if (is_tmp_file_path(path)) {
            spin_lock(&s_tmp_lock);
            posix_tmp_entry_t *te = tmp_find_locked(path);
            if (te) {
                if (te->is_dir && !(nr == LINUX_SYS_unlinkat && (a2 & 0x200u))) {
                    spin_unlock(&s_tmp_lock);
                    ret = -L_EISDIR;
                    break;
                }
                posix_memfd_t *m = te->mfd;
                te->used = false;
                te->is_dir = false;
                te->is_symlink = false;
                te->mfd = NULL;
                spin_unlock(&s_tmp_lock);
                if (m) memfd_release_ref(m);
                ret = 0;
                break;
            }
            spin_unlock(&s_tmp_lock);
            spin_lock(&s_unix_listeners_lock);
            for (int ui = 0; ui < UNIX_MAX_LISTENERS; ui++) {
                if (s_unix_listeners[ui].used && k_strcmp(s_unix_listeners[ui].path, path) == 0) {
                    s_unix_listeners[ui].used = false;
                    spin_unlock(&s_unix_listeners_lock);
                    ret = 0;
                    goto unlink_done;
                }
            }
            spin_unlock(&s_unix_listeners_lock);
            ret = -L_ENOENT;
        unlink_done:
            break;
        }
        ret = ipo_fs_delete(path) ? 0 : -L_ENOENT;
        break;
    }
    case LINUX_SYS_rename:
    case LINUX_SYS_renameat: {
        uint64_t oldva = (nr == LINUX_SYS_rename) ? a0 : a1;
        uint64_t newva = (nr == LINUX_SYS_rename) ? a1 : a3;
        int odfd = (nr == LINUX_SYS_rename) ? -100 : (int)a0;
        int ndfd = (nr == LINUX_SYS_rename) ? -100 : (int)a2;
        char op[256], np[256];
        if (resolve_path_u64(pp, odfd, oldva, op, sizeof(op)) < 0 ||
            resolve_path_u64(pp, ndfd, newva, np, sizeof(np)) < 0) { ret = -L_EFAULT; break; }
        if (is_tmp_file_path(op) && is_tmp_file_path(np)) {
            spin_lock(&s_tmp_lock);
            posix_tmp_entry_t *src = tmp_find_locked(op);
            if (!src) { spin_unlock(&s_tmp_lock); ret = -L_ENOENT; break; }
            posix_tmp_entry_t *dst = tmp_find_locked(np);
            posix_memfd_t *drop_mfd = NULL;
            if (dst && dst != src) {
                drop_mfd = dst->mfd;
                dst->used = false;
                dst->is_dir = false;
                dst->is_symlink = false;
                dst->mfd = NULL;
            }
            k_strcpy_s(src->path, sizeof(src->path), np);
            spin_unlock(&s_tmp_lock);
            if (drop_mfd) memfd_release_ref(drop_mfd);
            ret = 0;
            break;
        }
        ret = ipo_fs_rename(op, np) ? 0 : -L_ENOENT;
        break;
    }
    case LINUX_SYS_truncate: {
        char path[256];
        if (resolve_path_u64(pp, -100, a0, path, sizeof(path)) < 0) { ret = -L_EFAULT; break; }
        if (is_tmp_file_path(path)) {
            if (a1 > 0x20000000ULL) { ret = -L_ENOMEM; break; }
            spin_lock(&s_tmp_lock);
            posix_tmp_entry_t *te = tmp_find_locked(path);
            posix_memfd_t *tm = (te && te->mfd) ? te->mfd : NULL;
            if (tm) memfd_retain(tm);
            spin_unlock(&s_tmp_lock);
            if (!tm) { ret = -L_ENOENT; break; }
            int rc = memfd_set_size(tm, (uint32_t)a1, true);
            memfd_release_ref(tm);
            ret = rc;
            break;
        }
        ret = ipo_fs_truncate(path, (uint64_t)a1) ? 0 : -L_ENOENT;
        break;
    }
    case LINUX_SYS_ftruncate:
    case 285 /* LINUX_SYS_fallocate */: {
        int fd = (int)a0;
        uint64_t end = (nr == LINUX_SYS_ftruncate) ? a1 : (a2 + a3);
        posix_fd_t ms;
        if (posix_fd_get_memfd(pp, fd, &ms)) {
            if (end > 0x20000000ULL) {
                memfd_release_ref(ms.mfd);
                ret = -L_ENOMEM;
                break;
            }
            ret = memfd_set_size(ms.mfd, (uint32_t)end, nr == LINUX_SYS_ftruncate);
            memfd_release_ref(ms.mfd);
            break;
        }
        posix_fd_t fsnap;
        if (!posix_fd_snapshot(pp, fd, &fsnap) || fsnap.type != FD_FILE) { ret = -L_EBADF; break; }
        if (nr == 285 && (uint32_t)end <= fsnap.size) { ret = 0; break; }
        ret = ipo_fs_ftruncate(fsnap.ipo_fd, (uint64_t)end) ? 0 : -L_EIO;
        if (ret == 0) {
            spin_lock(&pp->lock);
            if (pp->fds && pp->fds[fd].type == FD_FILE && pp->fds[fd].ipo_fd == fsnap.ipo_fd) {
                pp->fds[fd].size = (uint32_t)end;
            }
            spin_unlock(&pp->lock);
        }
        break;
    }
    case LINUX_SYS_mremap: {
        uint64_t old_va = a0;
        uint64_t old_sz64 = a1;
        uint64_t new_sz64 = a2;
        uint32_t mflags = (uint32_t)a3;
        if (old_sz64 > 0ULL && r->rsp >= old_va && r->rsp < old_va + old_sz64) {
            ret = -L_EINVAL;
            break;
        }
        posix_memfd_map_t smap;
        if (memfd_map_find(pp->pid, old_va, &smap)) {
            if (old_va != smap.va || new_sz64 == 0ULL || new_sz64 > 0x20000000ULL) {
                memfd_release_ref(smap.mfd);
                ret = -L_EINVAL;
                break;
            }
            uint64_t aligned_new = (new_sz64 + 0xFFFULL) & ~0xFFFULL;
            if (((uint64_t)smap.first_pg << 12) + aligned_new > 0x20000000ULL) {
                memfd_release_ref(smap.mfd);
                ret = -L_ENOMEM;
                break;
            }
            uint32_t new_pgs = (uint32_t)(aligned_new >> 12);
            uint32_t need = (smap.first_pg + new_pgs) << 12;
            int rc = memfd_ensure_cap(smap.mfd, need);
            if (rc < 0) {
                memfd_release_ref(smap.mfd);
                ret = rc;
                break;
            }
            spin_lock(&smap.mfd->lock);
            if (need > smap.mfd->size) smap.mfd->size = need;
            spin_unlock(&smap.mfd->lock);
            if (aligned_new <= smap.len) {
                if (aligned_new < smap.len) {
                    (void)memfd_maps_unmap_range(pp->pid, smap.va + aligned_new, smap.len - aligned_new, true);
                }
                memfd_release_ref(smap.mfd);
                ret = (int64_t)smap.va;
                break;
            }
            if (!(mflags & 1u /* MREMAP_MAYMOVE */)) {
                memfd_release_ref(smap.mfd);
                ret = -L_ENOMEM;
                break;
            }
            uint64_t nva = vres_alloc(pp->pid, aligned_new);
            if (!nva) {
                memfd_release_ref(smap.mfd);
                ret = -L_ENOMEM;
                break;
            }
            rc = memfd_map_into_proc(pp->pid, smap.mfd, nva, true, smap.first_pg, new_pgs, PROT_READ | PROT_WRITE);
            if (rc < 0) {
                vres_free_range(pp->pid, nva, aligned_new);
                memfd_release_ref(smap.mfd);
                ret = rc;
                break;
            }
            (void)memfd_maps_unmap_range(pp->pid, smap.va, smap.len, true);
            memfd_release_ref(smap.mfd);
            ret = (int64_t)nva;
            break;
        }
        if (old_va >= 0x200000000ULL) {
            if (!(mflags & 1u /* MREMAP_MAYMOVE */)) {
                ret = -L_ENOMEM;
                break;
            }
            uint64_t nva = vres_alloc(pp->pid, new_sz64);
            if (!nva || k_pml4_op(17, nva, new_sz64, PROT_READ | PROT_WRITE) < 0) {
                if (nva) vres_free_range(pp->pid, nva, new_sz64);
                ret = -L_ENOMEM;
                break;
            }
            uint64_t csz = (old_sz64 < new_sz64) ? old_sz64 : new_sz64;
            if (csz > 0ULL) {
                size_t chunk = (csz > 65536ULL) ? 65536u : (size_t)csz;
                void *kbuf = kmalloc(chunk);
                if (kbuf) {
                    for (uint64_t off = 0ULL; off < csz; ) {
                        size_t step = ((csz - off) > chunk) ? chunk : (size_t)(csz - off);
                        if (k_copy_from_va64(old_va + off, kbuf, step) == 0) {
                            (void)k_copy_to_va64(nva + off, kbuf, step);
                        }
                        off += step;
                    }
                    kfree(kbuf);
                }
            }
            k_pml4_op(6, old_va, old_sz64, 0u);
            vres_free_range(pp->pid, old_va, old_sz64);
            ret = (int64_t)nva;
            break;
        }
        uint32_t old_addr = (uint32_t)old_va;
        uint32_t old_sz = (uint32_t)old_sz64;
        uint32_t new_sz = (uint32_t)new_sz64;
        if (!(mflags & 1u /* MREMAP_MAYMOVE */)) {
            ret = -L_ENOMEM;
            break;
        }
        uint32_t nb = k_process_mmap(process_get_current(), 0u, new_sz, PROT_READ | PROT_WRITE, 0x22u);
        if (nb == 0u || nb == 0xFFFFFFFFu) { ret = -L_ENOMEM; break; }
        uint32_t copy_sz = (old_sz < new_sz) ? old_sz : new_sz;
        if (old_addr && copy_sz > 0u) memcpy((void *)(uintptr_t)nb, (const void *)(uintptr_t)old_addr, copy_sz);
        if (old_addr && old_sz > 0u) k_process_munmap(process_get_current(), old_addr, old_sz);
        ret = (int64_t)(uint64_t)nb;
        break;
    }
    case LINUX_SYS_eventfd:
    case LINUX_SYS_eventfd2: {
        int fd = alloc_fd(pp, 0);
        if (fd < 0) { ret = fd; break; }
        posix_eventfd_t *e = (posix_eventfd_t *)kmalloc(sizeof(posix_eventfd_t));
        if (!e) { release_fd(pp, fd); ret = -L_ENOMEM; break; }
        e->counter = a0;
        e->flags = (nr == LINUX_SYS_eventfd2) ? (int)a1 : 0;
        spinlock_init(&e->lock);
        pp->fds[fd].type = FD_EVENTFD;
        pp->fds[fd].efd = e;
        pp->fds[fd].flags = (e->flags & 04000);
        ret = fd;
        break;
    }
    case LINUX_SYS_epoll_create:
    case LINUX_SYS_epoll_create1: {
        int fd = alloc_fd(pp, 0);
        if (fd < 0) { ret = fd; break; }
        posix_epoll_t *ep = (posix_epoll_t *)kmalloc(sizeof(posix_epoll_t));
        if (!ep) { release_fd(pp, fd); ret = -L_ENOMEM; break; }
        memset(ep, 0, sizeof(*ep));
        posix_fd_t nfd;
        memset(&nfd, 0, sizeof(nfd));
        nfd.type = FD_EPOLL;
        nfd.ep = ep;
        posix_fd_publish(pp, fd, &nfd);
        ret = fd;
        break;
    }
    case LINUX_SYS_epoll_ctl: {
        int epfd = (int)a0, op = (int)a1, tfd = (int)a2;
        posix_fd_t esnap;
        if (!posix_fd_snapshot(pp, epfd, &esnap) || esnap.type != FD_EPOLL) { ret = -L_EBADF; break; }
        posix_epoll_t *ep = esnap.ep;
        struct { uint32_t events; uint64_t data; } __attribute__((packed)) ev_buf;
        bool has_ev = (a3 != 0ULL && u_copy_in(&ev_buf, a3, sizeof(ev_buf)) == 0);
        if (a3 != 0ULL && op != 2 /* DEL */ && !has_ev) { ret = -L_EFAULT; break; }
        if (op == 1 /* ADD */) {
            if (ep->count >= EPOLL_MAX_ITEMS) { ret = -L_ENOMEM; break; }
            ep->items[ep->count].fd = tfd;
            ep->items[ep->count].events = has_ev ? ev_buf.events : 0;
            ep->items[ep->count].data = has_ev ? ev_buf.data : 0;
            ep->count++;
            ret = 0;
        } else if (op == 3 /* MOD */) {
            for (int i = 0; i < ep->count; i++) {
                if (ep->items[i].fd == tfd && has_ev) {
                    ep->items[i].events = ev_buf.events;
                    ep->items[i].data = ev_buf.data;
                    break;
                }
            }
            ret = 0;
        } else if (op == 2 /* DEL */) {
            for (int i = 0; i < ep->count; i++) {
                if (ep->items[i].fd == tfd) {
                    ep->items[i] = ep->items[--ep->count];
                    break;
                }
            }
            ret = 0;
        } else ret = -L_EINVAL;
        break;
    }
    case LINUX_SYS_epoll_wait:
    case LINUX_SYS_epoll_pwait: {
        int epfd = (int)a0;
        int maxevs = (int)a2;
        int timeout_ms = (int)a3;
        posix_fd_t esnap;
        if (!posix_fd_snapshot(pp, epfd, &esnap) || esnap.type != FD_EPOLL) { ret = -L_EBADF; break; }
        if (maxevs <= 0) { ret = -L_EINVAL; break; }
        typedef struct __attribute__((packed)) { uint32_t events; uint64_t data; } posix_ep_ev_t;
        posix_ep_ev_t ev_local[32];
        posix_ep_ev_t *kevs = (maxevs <= 32) ? ev_local : (posix_ep_ev_t *)kmalloc((size_t)maxevs * sizeof(posix_ep_ev_t));
        if (!kevs) { ret = -L_ENOMEM; break; }
        posix_epoll_t *ep = esnap.ep;
        timer_update();
        uint32_t start = timer_millis();
        int ready = 0;
        while (1) {
            if (posix_is_exiting(pp)) { ready = -L_EINTR; break; }
            call_ipo_syscall(IPO_SYSCALL_NET_POLL, 0u, NULL);
            for (int i = 0; i < ep->count && ready < maxevs; i++) {
                int tfd = ep->items[i].fd;
                posix_fd_t tsnap;
                if (!posix_fd_snapshot(pp, tfd, &tsnap)) continue;
                uint32_t rev = posix_fd_poll_mask(&tsnap);
                if (rev & (ep->items[i].events | 8u | 16u)) {
                    kevs[ready].events = rev & (ep->items[i].events | 8u | 16u);
                    kevs[ready].data = ep->items[i].data;
                    ready++;
                }
            }
            if (ready > 0 || timeout_ms == 0) break;
            timer_update();
            if (timeout_ms > 0 && (int)(timer_millis() - start) >= timeout_ms) break;
            process_yield();
        }
        if (ready > 0 && u_copy_out(a1, kevs, (size_t)ready * sizeof(posix_ep_ev_t)) < 0) ready = -L_EFAULT;
        if (kevs != ev_local) kfree(kevs);
        ret = ready;
        break;
    }
    case LINUX_SYS_poll:
    case LINUX_SYS_ppoll: {
        uint32_t nfds = (uint32_t)a1;
        int timeout_ms = -1;
        if (nr == LINUX_SYS_poll) {
            timeout_ms = (int)a2;
        } else if (a2 != 0ULL) {
            linux_timespec64_t ts;
            if (u_copy_in(&ts, a2, sizeof(ts)) < 0) { ret = -L_EFAULT; break; }
            int64_t ms64 = ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
            if (ms64 == 0 && ts.tv_nsec > 0) ms64 = 1;
            timeout_ms = (ms64 > 0x7FFFFFFFLL) ? 0x7FFFFFFF : (int)ms64;
        }
        linux_pollfd_t pfd_local[64];
        linux_pollfd_t *kpfds = NULL;
        if (nfds > 0u) {
            kpfds = (nfds <= 64u) ? pfd_local : (linux_pollfd_t *)kmalloc((size_t)nfds * sizeof(linux_pollfd_t));
            if (!kpfds) { ret = -L_ENOMEM; break; }
            if (u_copy_in(kpfds, a0, (size_t)nfds * sizeof(linux_pollfd_t)) < 0) {
                if (kpfds != pfd_local) kfree(kpfds);
                ret = -L_EFAULT;
                break;
            }
        }
        timer_update();
        uint32_t start = timer_millis();
        int ready = 0;
        while (1) {
            if (posix_is_exiting(pp)) { ready = -L_EINTR; break; }
            call_ipo_syscall(IPO_SYSCALL_NET_POLL, 0u, NULL);
            ready = 0;
            for (uint32_t i = 0; i < nfds; i++) {
                kpfds[i].revents = 0;
                int fd = kpfds[i].fd;
                posix_fd_t tsnap;
                if (!posix_fd_snapshot(pp, fd, &tsnap)) continue;
                int16_t rev = (int16_t)posix_fd_poll_mask(&tsnap);
                kpfds[i].revents = rev & (kpfds[i].events | 8 | 16);
                if (kpfds[i].revents) ready++;
            }
            if (ready > 0 || timeout_ms == 0) break;
            timer_update();
            if (timeout_ms > 0 && (int)(timer_millis() - start) >= timeout_ms) break;
            process_yield();
        }
        if (nfds > 0u) {
            if (ready >= 0 && u_copy_out(a0, kpfds, (size_t)nfds * sizeof(linux_pollfd_t)) < 0) ready = -L_EFAULT;
            if (kpfds != pfd_local) kfree(kpfds);
        }
        ret = ready;
        break;
    }
    case LINUX_SYS_select:
    case LINUX_SYS_pselect6: {
        int nfds = (int)a0;
        int timeout_ms = -1;
        if (a4 != 0ULL) {
            if (nr == LINUX_SYS_select) {
                struct { int64_t tv_sec; int64_t tv_usec; } tv;
                if (u_copy_in(&tv, a4, sizeof(tv)) < 0) { ret = -L_EFAULT; break; }
                timeout_ms = (int)(tv.tv_sec * 1000 + tv.tv_usec / 1000);
            } else {
                linux_timespec64_t ts;
                if (u_copy_in(&ts, a4, sizeof(ts)) < 0) { ret = -L_EFAULT; break; }
                timeout_ms = (int)(ts.tv_sec * 1000 + ts.tv_nsec / 1000000);
            }
        }
        if (nfds < 0) nfds = 0;
        if (nfds > POSIX_MAX_FDS) nfds = POSIX_MAX_FDS;
        size_t nwords = (size_t)((nfds + 63) >> 6);
        if (nwords > 4u) nwords = 4u;
        size_t fds_bytes = nwords * sizeof(uint64_t);
        uint64_t in_r[4] = {0}, in_w[4] = {0};
        if (fds_bytes > 0u) {
            if (a1 && u_copy_in(in_r, a1, fds_bytes) < 0) { ret = -L_EFAULT; break; }
            if (a2 && u_copy_in(in_w, a2, fds_bytes) < 0) { ret = -L_EFAULT; break; }
        }
        timer_update();
        uint32_t start = timer_millis();
        int ready = 0;
        while (1) {
            if (posix_is_exiting(pp)) { ready = -L_EINTR; break; }
            call_ipo_syscall(IPO_SYSCALL_NET_POLL, 0u, NULL);
            ready = 0;
            uint64_t out_r[4] = {0}, out_w[4] = {0}, out_e[4] = {0};
            for (int fd = 0; fd < nfds; fd++) {
                int widx = fd >> 6, bit = fd & 63;
                bool want_r = a1 && ((in_r[widx] >> bit) & 1ULL);
                bool want_w = a2 && ((in_w[widx] >> bit) & 1ULL);
                if (!want_r && !want_w) continue;
                posix_fd_t tsnap;
                if (!posix_fd_snapshot(pp, fd, &tsnap)) continue;
                uint32_t mask = posix_fd_poll_mask(&tsnap);
                if (want_r && (mask & (1u | 16u))) { out_r[widx] |= (1ULL << bit); ready++; }
                if (want_w && (mask & 4u)) { out_w[widx] |= (1ULL << bit); ready++; }
            }
            if (ready > 0 || timeout_ms == 0) {
                if (fds_bytes > 0u) {
                    if (a1) (void)u_copy_out(a1, out_r, fds_bytes);
                    if (a2) (void)u_copy_out(a2, out_w, fds_bytes);
                    if (a3) (void)u_copy_out(a3, out_e, fds_bytes);
                }
                break;
            }
            timer_update();
            if (timeout_ms > 0 && (int)(timer_millis() - start) >= timeout_ms) {
                uint64_t z[4] = {0};
                if (fds_bytes > 0u) {
                    if (a1) (void)u_copy_out(a1, z, fds_bytes);
                    if (a2) (void)u_copy_out(a2, z, fds_bytes);
                    if (a3) (void)u_copy_out(a3, z, fds_bytes);
                }
                break;
            }
            process_yield();
        }
        ret = ready;
        break;
    }
    case LINUX_SYS_socket: {
        int domain = (int)a0, type = (int)a1 & 0xFF, proto = (int)a2;
        if (domain != 2 /* AF_INET */ && domain != 1 /* AF_UNIX */) { ret = -L_EAFNOSUPPORT; break; }
        int fd = alloc_fd(pp, 0);
        if (fd < 0) { ret = fd; break; }
        if (domain == 1) {
            pp->fds[fd].type = FD_UNIX_SOCK;
            pp->fds[fd].ipo_fd = -1;
            pp->fds[fd].flags = ((int)a1 & 04000);
            ret = fd;
            break;
        }
        if (type == 2 /* SOCK_DGRAM */) {
            posix_dns_queue_t *dq = (posix_dns_queue_t *)kmalloc(sizeof(posix_dns_queue_t));
            if (!dq) { release_fd(pp, fd); ret = -L_ENOMEM; break; }
            memset(dq, 0, sizeof(*dq));
            pp->fds[fd].type = FD_UDP_DNS;
            pp->fds[fd].ipo_fd = -1;
            pp->fds[fd].flags = ((int)a1 & 04000);
            pp->fds[fd].dns_q = dq;
            ret = fd;
            break;
        }
        int ktype = type | (((int)a1 & 04000) ? 0x800 : 0);
        uint32_t sargs[3] = { (uint32_t)domain, (uint32_t)ktype, (uint32_t)proto };
        int32_t sfd = (int32_t)call_ipo_syscall(IPO_SYSCALL_NET_SOCKET, 3u, sargs);
        if (sfd < 0) { release_fd(pp, fd); ret = -L_ENOMEM; break; }
        pp->fds[fd].type = FD_SOCKET;
        pp->fds[fd].ipo_fd = sfd;
        pp->fds[fd].flags = ((int)a1 & 04000);
        pp->fds[fd].sock_err = 0;
        pp->fds[fd].sock_connecting = false;
        ret = fd;
        break;
    }
    case LINUX_SYS_bind: {
        int fd = (int)a0;
        if (fd < 0 || fd >= POSIX_MAX_FDS || pp->fds[fd].type == FD_NONE) { ret = -L_EBADF; break; }
        if (pp->fds[fd].type == FD_UDP_DNS) { ret = 0; break; }
        struct { uint16_t fam; char path[108]; } __attribute__((packed)) un;
        if (pp->fds[fd].type != FD_UNIX_SOCK) { ret = -L_ENOTSOCK; break; }
        if (a1 == 0ULL || u_copy_in(&un, a1, sizeof(un)) < 0) { ret = -L_EFAULT; break; }
        if (un.fam != 1) { ret = -L_EINVAL; break; }
        un.path[sizeof(un.path) - 1] = '\0';
        spin_lock(&s_unix_listeners_lock);
        posix_unix_listener_t *lst = NULL;
        for (int i = 0; i < UNIX_MAX_LISTENERS; i++) {
            if (!s_unix_listeners[i].used) { lst = &s_unix_listeners[i]; break; }
        }
        if (!lst) { spin_unlock(&s_unix_listeners_lock); ret = -L_ENOMEM; break; }
        memset(lst, 0, sizeof(*lst));
        lst->used = true;
        strncpy(lst->path, un.path, sizeof(lst->path) - 1);
        spinlock_init(&lst->lock);
        spin_unlock(&s_unix_listeners_lock);
        pp->fds[fd].type = FD_UNIX_LISTENER;
        pp->fds[fd].ulist = lst;
        ret = 0;
        break;
    }
    case LINUX_SYS_listen: {
        int fd = (int)a0;
        if (fd < 0 || fd >= POSIX_MAX_FDS || pp->fds[fd].type != FD_UNIX_LISTENER) { ret = -L_ENOTSOCK; break; }
        ret = 0;
        break;
    }
    case LINUX_SYS_accept:
    case LINUX_SYS_accept4: {
        int fd = (int)a0;
        int flags = (nr == LINUX_SYS_accept4) ? (int)a3 : 0;
        posix_fd_t lsnap;
        if (!posix_fd_snapshot(pp, fd, &lsnap) || lsnap.type != FD_UNIX_LISTENER || !lsnap.ulist) { ret = -L_ENOTSOCK; break; }
        posix_unix_listener_t *lst = lsnap.ulist;
        posix_unix_sock_t *srv = NULL;
        while (1) {
            if (posix_is_exiting(pp)) { ret = -L_EINTR; goto accept_done; }
            spin_lock(&lst->lock);
            if (lst->q_count > 0) {
                srv = lst->queue[0];
                for (int i = 1; i < lst->q_count; i++) lst->queue[i - 1] = lst->queue[i];
                lst->q_count--;
                spin_unlock(&lst->lock);
                break;
            }
            spin_unlock(&lst->lock);
            if (lsnap.flags & 04000) { ret = -L_EAGAIN; goto accept_done; }
            process_yield();
        }
        int nfd = alloc_fd(pp, 0);
        if (nfd < 0) { ret = nfd; break; }
        posix_fd_t cnfd;
        memset(&cnfd, 0, sizeof(cnfd));
        cnfd.type = FD_UNIX_SOCK;
        cnfd.usock = srv;
        cnfd.flags = (flags & 04000);
        posix_fd_publish(pp, nfd, &cnfd);
        ret = nfd;
    accept_done:;
        break;
    }
    case LINUX_SYS_connect: {
        int fd = (int)a0;
        if (fd < 0 || fd >= POSIX_MAX_FDS) { ret = -L_EBADF; break; }
        if (pp->fds[fd].type == FD_UNIX_SOCK) {
            struct { uint16_t fam; char path[108]; } __attribute__((packed)) un;
            if (a1 == 0ULL || u_copy_in(&un, a1, sizeof(un)) < 0) { ret = -L_EFAULT; break; }
            if (un.fam != 1) { ret = -L_EINVAL; break; }
            un.path[sizeof(un.path) - 1] = '\0';
            posix_unix_listener_t *lst = NULL;
            spin_lock(&s_unix_listeners_lock);
            for (int i = 0; i < UNIX_MAX_LISTENERS; i++) {
                if (s_unix_listeners[i].used && strcmp(s_unix_listeners[i].path, un.path) == 0) {
                    lst = &s_unix_listeners[i]; break;
                }
            }
            spin_unlock(&s_unix_listeners_lock);
            if (!lst) { ret = -L_ENOENT; break; }
            posix_pipe_t *p1 = alloc_ring_pipe(UNIX_SOCK_BUF_CAP);
            posix_pipe_t *p2 = alloc_ring_pipe(UNIX_SOCK_BUF_CAP);
            posix_unix_sock_t *cli = alloc_unix_sock(p1, p2);
            posix_unix_sock_t *srv = alloc_unix_sock(p2, p1);
            if (!p1 || !p2 || !cli || !srv) { ret = -L_ENOMEM; break; }
            cli->peer = srv; srv->peer = cli;
            spin_lock(&lst->lock);
            if (lst->q_count >= UNIX_ACCEPT_MAX) { spin_unlock(&lst->lock); ret = -L_EAGAIN; break; }
            lst->queue[lst->q_count++] = srv;
            spin_unlock(&lst->lock);
            pp->fds[fd].usock = cli;
            ret = 0;
            break;
        }
        if (pp->fds[fd].type == FD_UDP_DNS) {
            struct { uint16_t fam; uint16_t port_be; uint32_t addr_be; } __attribute__((packed)) sa;
            if (a1 != 0ULL && u_copy_in(&sa, a1, sizeof(sa)) == 0) {
                pp->fds[fd].net_peer_port = sa.port_be;
                pp->fds[fd].net_peer_ip = sa.addr_be;
            }
            ret = 0;
            break;
        }
        if (pp->fds[fd].type != FD_SOCKET) { ret = -L_ENOTSOCK; break; }
        if (pp->fds[fd].ipo_fd < 0) { ret = -L_ENOENT; break; }
        struct { uint16_t fam; uint16_t port_be; uint32_t addr_be; } __attribute__((packed)) sa;
        if (a1 == 0ULL || u_copy_in(&sa, a1, sizeof(sa)) < 0) { ret = -L_EFAULT; break; }
        if (sa.fam != 2) { ret = -L_EAFNOSUPPORT; break; }
        pp->fds[fd].net_peer_port = sa.port_be;
        pp->fds[fd].net_peer_ip = sa.addr_be;
        int32_t rc = posix_net_connect_u32(pp, pp->fds[fd].ipo_fd, sa.port_be, sa.addr_be);
        if (rc == 0) {
            pp->fds[fd].sock_connecting = false;
            pp->fds[fd].sock_err = 0;
            ret = 0;
        } else if (rc == -L_EINPROGRESS || rc == -L_EALREADY) {
            pp->fds[fd].sock_connecting = true;
            pp->fds[fd].sock_err = 0;
            ret = rc;
        } else {
            pp->fds[fd].sock_connecting = false;
            pp->fds[fd].sock_err = L_ECONNREFUSED;
            ret = -L_ECONNREFUSED;
        }
        break;
    }
    case LINUX_SYS_sendto: {
        int fd = (int)a0;
        int mflags = (int)a3;
        int saved_fl = (fd >= 0 && fd < POSIX_MAX_FDS) ? pp->fds[fd].flags : 0;
        if (fd >= 0 && fd < POSIX_MAX_FDS && pp->fds[fd].type == FD_UDP_DNS && a4) {
            struct { uint16_t fam; uint16_t port_be; uint32_t addr_be; } __attribute__((packed)) sa;
            if (u_copy_in(&sa, a4, sizeof(sa)) == 0) {
                pp->fds[fd].net_peer_port = sa.port_be;
                pp->fds[fd].net_peer_ip = sa.addr_be;
            }
        }
        if ((mflags & 0x40) && fd >= 0 && fd < POSIX_MAX_FDS) pp->fds[fd].flags |= 04000;
        ret = sys_write_u64(pp, fd, a1, a2);
        if ((mflags & 0x40) && fd >= 0 && fd < POSIX_MAX_FDS) pp->fds[fd].flags = saved_fl;
        break;
    }
    case LINUX_SYS_recvfrom: {
        int fd = (int)a0;
        int mflags = (int)a3;
        int saved = (fd >= 0 && fd < POSIX_MAX_FDS) ? pp->fds[fd].flags : 0;
        if ((mflags & 0x40) && fd >= 0 && fd < POSIX_MAX_FDS) pp->fds[fd].flags |= 04000;
        ret = sys_read_u64(pp, fd, a1, a2);
        if ((mflags & 0x40) && fd >= 0 && fd < POSIX_MAX_FDS) pp->fds[fd].flags = saved;
        if (ret > 0 && a4 && a5 && fd >= 0 && fd < POSIX_MAX_FDS && (pp->fds[fd].type == FD_UDP_DNS || pp->fds[fd].type == FD_SOCKET)) {
            uint32_t sl = 0u;
            if (u_copy_in(&sl, a5, sizeof(sl)) == 0 && sl >= 16u) {
                struct { uint16_t fam; uint16_t port_be; uint32_t addr_be; uint8_t zero[8]; } __attribute__((packed)) sa;
                memset(&sa, 0, sizeof(sa));
                sa.fam = 2u; sa.port_be = pp->fds[fd].net_peer_port; sa.addr_be = pp->fds[fd].net_peer_ip;
                uint32_t out_sl = 16u;
                (void)u_copy_out(a4, &sa, 16u);
                (void)u_copy_out(a5, &out_sl, sizeof(out_sl));
            }
        }
        break;
    }
    case LINUX_SYS_sendmsg: {
        int fd = (int)a0;
        struct {
            uint64_t msg_name; uint32_t msg_namelen; uint32_t _pad0;
            uint64_t msg_iov;  uint64_t msg_iovlen;
            uint64_t msg_control; uint64_t msg_controllen;
            int32_t  msg_flags; int32_t _pad1;
        } __attribute__((packed)) mh;
        if (!a1 || u_copy_in(&mh, a1, sizeof(mh)) < 0) { ret = -L_EINVAL; break; }
        if (fd >= 0 && fd < POSIX_MAX_FDS && pp->fds[fd].type == FD_UNIX_SOCK && pp->fds[fd].usock && mh.msg_control && mh.msg_controllen >= 16) {
            posix_unix_sock_t *peer = pp->fds[fd].usock->peer;
            size_t clen_tot = (mh.msg_controllen > 4096ULL) ? 4096u : (size_t)mh.msg_controllen;
            uint8_t c_local[256];
            uint8_t *cbuf = (clen_tot <= sizeof(c_local)) ? c_local : (uint8_t *)kmalloc(clen_tot);
            if (cbuf && u_copy_in(cbuf, mh.msg_control, clen_tot) == 0) {
                uint64_t cpos = 0;
                while (cpos + 16 <= clen_tot) {
                    uint64_t clen = *(const uint64_t *)(cbuf + cpos);
                    int32_t clevel = *(const int32_t *)(cbuf + cpos + 8);
                    int32_t ctype  = *(const int32_t *)(cbuf + cpos + 12);
                    if (clen < 16 || cpos + clen > clen_tot) break;
                    if (clevel == 1 /* SOL_SOCKET */ && ctype == 1 /* SCM_RIGHTS */ && peer) {
                        int nfds = (int)((clen - 16) / 4);
                        const int *fds = (const int *)(cbuf + cpos + 16);
                        for (int i = 0; i < nfds; i++) {
                            int sfd = fds[i];
                            posix_fd_t sf_snap;
                            if (!posix_fd_get_memfd(pp, sfd, &sf_snap)) continue;
                            int dupfd = alloc_fd(pp, 3);
                            if (dupfd < 0) {
                                memfd_release_ref(sf_snap.mfd);
                                break;
                            }
                            posix_fd_publish(pp, dupfd, &sf_snap);
                            spin_lock(&peer->lock);
                            if (peer->scm_count < UNIX_SCM_MAX_FDS) {
                                peer->scm_fds[peer->scm_count++] = dupfd;
                                spin_unlock(&peer->lock);
                            } else {
                                spin_unlock(&peer->lock);
                                (void)sys_close_impl(pp, dupfd);
                                break;
                            }
                        }
                    }
                    cpos += (clen + 7u) & ~7u;
                }
            }
            if (cbuf && cbuf != c_local) kfree(cbuf);
        }
        if (fd >= 0 && fd < POSIX_MAX_FDS && pp->fds[fd].type == FD_UDP_DNS && mh.msg_name && mh.msg_namelen >= 8) {
            struct { uint16_t fam; uint16_t port_be; uint32_t addr_be; } __attribute__((packed)) sa;
            if (u_copy_in(&sa, mh.msg_name, sizeof(sa)) == 0) {
                pp->fds[fd].net_peer_port = sa.port_be;
                pp->fds[fd].net_peer_ip = sa.addr_be;
            }
        }
        int sm_flags = (int)a2;
        int sm_saved = (fd >= 0 && fd < POSIX_MAX_FDS) ? pp->fds[fd].flags : 0;
        if ((sm_flags & 0x40) && fd >= 0 && fd < POSIX_MAX_FDS) pp->fds[fd].flags |= 04000;
        int64_t total = 0;
        for (uint64_t i = 0; i < mh.msg_iovlen; i++) {
            linux_iovec64_t iov_i;
            if (u_copy_in(&iov_i, mh.msg_iov + i * sizeof(linux_iovec64_t), sizeof(iov_i)) < 0) {
                if (total == 0) total = -L_EFAULT;
                break;
            }
            if (iov_i.iov_len == 0) continue;
            int64_t n = sys_write_u64(pp, fd, iov_i.iov_base, iov_i.iov_len);
            if (n < 0) { if (total == 0) total = n; break; }
            total += n;
        }
        if ((sm_flags & 0x40) && fd >= 0 && fd < POSIX_MAX_FDS) pp->fds[fd].flags = sm_saved;
        ret = total;
        break;
    }
    case LINUX_SYS_recvmsg: {
        int fd = (int)a0;
        int mflags = (int)a2;
        struct {
            uint64_t msg_name; uint32_t msg_namelen; uint32_t _pad0;
            uint64_t msg_iov;  uint64_t msg_iovlen;
            uint64_t msg_control; uint64_t msg_controllen;
            int32_t  msg_flags; int32_t _pad1;
        } __attribute__((packed)) mh;
        if (!a1 || u_copy_in(&mh, a1, sizeof(mh)) < 0) { ret = -L_EINVAL; break; }
        int saved_flags = (fd >= 0 && fd < POSIX_MAX_FDS) ? pp->fds[fd].flags : 0;
        if ((mflags & 0x40) && fd >= 0 && fd < POSIX_MAX_FDS) pp->fds[fd].flags |= 04000;
        int64_t total = 0;
        for (uint64_t i = 0; i < mh.msg_iovlen; i++) {
            linux_iovec64_t iov_i;
            if (u_copy_in(&iov_i, mh.msg_iov + i * sizeof(linux_iovec64_t), sizeof(iov_i)) < 0) {
                if (total == 0) total = -L_EFAULT;
                break;
            }
            if (iov_i.iov_len == 0) continue;
            int64_t n = sys_read_u64(pp, fd, iov_i.iov_base, iov_i.iov_len);
            if (n < 0) { if (total == 0) total = n; break; }
            total += n;
            if ((uint64_t)n < iov_i.iov_len) break;
        }
        if ((mflags & 0x40) && fd >= 0 && fd < POSIX_MAX_FDS) pp->fds[fd].flags = saved_flags;
        if (total > 0 && fd >= 0 && fd < POSIX_MAX_FDS && (pp->fds[fd].type == FD_UDP_DNS || pp->fds[fd].type == FD_SOCKET) && mh.msg_name && mh.msg_namelen >= 16) {
            struct { uint16_t fam; uint16_t port_be; uint32_t addr_be; uint8_t zero[8]; } __attribute__((packed)) sa;
            memset(&sa, 0, sizeof(sa));
            sa.fam = 2u;
            sa.port_be = pp->fds[fd].net_peer_port;
            sa.addr_be = pp->fds[fd].net_peer_ip;
            (void)u_copy_out(mh.msg_name, &sa, 16u);
            mh.msg_namelen = 16;
        }
        if (total > 0 && fd >= 0 && fd < POSIX_MAX_FDS && pp->fds[fd].type == FD_UNIX_SOCK && pp->fds[fd].usock && mh.msg_control && mh.msg_controllen >= 20) {
            posix_unix_sock_t *us = pp->fds[fd].usock;
            spin_lock(&us->lock);
            if (us->scm_count > 0) {
                int max_fds = (int)((mh.msg_controllen - 16) / 4);
                int take = (us->scm_count < max_fds) ? us->scm_count : max_fds;
                if (take > UNIX_SCM_MAX_FDS) take = UNIX_SCM_MAX_FDS;
                uint8_t cbuf[16 + UNIX_SCM_MAX_FDS * 4];
                memset(cbuf, 0, sizeof(cbuf));
                *(uint64_t *)(cbuf + 0) = (uint64_t)(16 + take * 4);
                *(int32_t *)(cbuf + 8) = 1; /* SOL_SOCKET */
                *(int32_t *)(cbuf + 12) = 1; /* SCM_RIGHTS */
                int *dfds = (int *)(cbuf + 16);
                for (int i = 0; i < take; i++) dfds[i] = us->scm_fds[i];
                for (int i = take; i < us->scm_count; i++) us->scm_fds[i - take] = us->scm_fds[i];
                us->scm_count -= take;
                size_t csz = (size_t)((16 + take * 4 + 7) & ~7);
                (void)u_copy_out(mh.msg_control, cbuf, csz);
                mh.msg_controllen = (uint64_t)csz;
            } else {
                mh.msg_controllen = 0;
            }
            spin_unlock(&us->lock);
        } else {
            mh.msg_controllen = 0;
        }
        mh.msg_flags = 0;
        (void)u_copy_out(a1, &mh, sizeof(mh));
        ret = total;
        break;
    }
    case LINUX_SYS_flock: {
        int fd = (int)a0;
        if (fd < 0 || fd >= POSIX_MAX_FDS || pp->fds[fd].type == FD_NONE) { ret = -L_EBADF; break; }
        ret = 0;
        break;
    }
    case LINUX_SYS_getsockname:
    case LINUX_SYS_getpeername: {
        int fd = (int)a0;
        if (fd < 0 || fd >= POSIX_MAX_FDS || pp->fds[fd].type == FD_NONE) { ret = -L_EBADF; break; }
        uint32_t salen = 0u;
        if (a1 && a2 && u_copy_in(&salen, a2, sizeof(salen)) < 0) { ret = -L_EFAULT; break; }
        if (pp->fds[fd].type == FD_UNIX_SOCK || pp->fds[fd].type == FD_UNIX_LISTENER) {
            if (a1 && a2 && salen >= 2u) {
                uint8_t sbuf[110];
                size_t csz = (salen < sizeof(sbuf)) ? (size_t)salen : sizeof(sbuf);
                memset(sbuf, 0, csz);
                *(uint16_t *)sbuf = 1; /* AF_UNIX */
                uint32_t out_len = 2u;
                (void)u_copy_out(a1, sbuf, csz);
                (void)u_copy_out(a2, &out_len, sizeof(out_len));
            }
            ret = 0;
        } else if (pp->fds[fd].type == FD_SOCKET || pp->fds[fd].type == FD_UDP_DNS) {
            if (a1 && a2 && salen >= 16u) {
                uint8_t sbuf[16];
                memset(sbuf, 0, sizeof(sbuf));
                *(uint16_t *)sbuf = 2; /* AF_INET */
                if (nr == LINUX_SYS_getpeername) {
                    *(uint16_t *)(sbuf + 2) = pp->fds[fd].net_peer_port;
                    *(uint32_t *)(sbuf + 4) = pp->fds[fd].net_peer_ip;
                }
                uint32_t out_len = 16u;
                (void)u_copy_out(a1, sbuf, 16u);
                (void)u_copy_out(a2, &out_len, sizeof(out_len));
            }
            ret = 0;
        } else {
            ret = -L_ENOTSOCK;
        }
        break;
    }
    case LINUX_SYS_setsockopt:
    case LINUX_SYS_shutdown:
        ret = 0;
        break;
    case LINUX_SYS_getsockopt: {
        int fd = (int)a0, level = (int)a1, optname = (int)a2;
        if (fd < 0 || fd >= POSIX_MAX_FDS || pp->fds[fd].type == FD_NONE) { ret = -L_EBADF; break; }
        if (a3 && a4) {
            uint32_t olen = 0u;
            if (u_copy_in(&olen, a4, sizeof(olen)) < 0) { ret = -L_EFAULT; break; }
            if (level == 1 /* SOL_SOCKET */ && optname == 4 /* SO_ERROR */ && olen >= 4u) {
                posix_sock_refresh_connect(&pp->fds[fd]);
                int32_t v = (int32_t)pp->fds[fd].sock_err;
                pp->fds[fd].sock_err = 0;
                uint32_t out_len = 4u;
                (void)u_copy_out(a3, &v, sizeof(v));
                (void)u_copy_out(a4, &out_len, sizeof(out_len));
            } else if (level == 1 /* SOL_SOCKET */ && (optname == 7 /* SO_SNDBUF */ || optname == 8 /* SO_RCVBUF */) && olen >= 4u) {
                int32_t v = 65536;
                uint32_t out_len = 4u;
                (void)u_copy_out(a3, &v, sizeof(v));
                (void)u_copy_out(a4, &out_len, sizeof(out_len));
            } else if (level == 1 /* SOL_SOCKET */ && optname == 3 /* SO_TYPE */ && olen >= 4u) {
                int32_t v = (pp->fds[fd].type == FD_UDP_DNS) ? 2 : 1;
                uint32_t out_len = 4u;
                (void)u_copy_out(a3, &v, sizeof(v));
                (void)u_copy_out(a4, &out_len, sizeof(out_len));
            } else if (level == 1 /* SOL_SOCKET */ && optname == 30 /* SO_ACCEPTCONN */ && olen >= 4u) {
                int32_t v = (pp->fds[fd].type == FD_UNIX_LISTENER) ? 1 : 0;
                uint32_t out_len = 4u;
                (void)u_copy_out(a3, &v, sizeof(v));
                (void)u_copy_out(a4, &out_len, sizeof(out_len));
            } else if (level == 1 /* SOL_SOCKET */ && optname == 17 /* SO_PEERCRED */ && olen >= 12u) {
                int32_t cred[3] = { (int32_t)(pp->pid ? pp->pid : 1u), 0, 0 };
                uint32_t out_len = 12u;
                (void)u_copy_out(a3, cred, sizeof(cred));
                (void)u_copy_out(a4, &out_len, sizeof(out_len));
            } else if (olen >= 4u) {
                int32_t v = 0;
                uint32_t out_len = 4u;
                (void)u_copy_out(a3, &v, sizeof(v));
                (void)u_copy_out(a4, &out_len, sizeof(out_len));
            }
        }
        ret = 0;
        break;
    }
    case LINUX_SYS_socketpair: {
        int fd0 = alloc_fd(pp, 0);
        if (fd0 < 0) { ret = fd0; break; }
        pp->fds[fd0].type = FD_UNIX_SOCK;
        int fd1 = alloc_fd(pp, fd0 + 1);
        if (fd1 < 0) { pp->fds[fd0].type = FD_NONE; ret = fd1; break; }
        posix_pipe_t *p1 = alloc_ring_pipe(UNIX_SOCK_BUF_CAP);
        posix_pipe_t *p2 = alloc_ring_pipe(UNIX_SOCK_BUF_CAP);
        posix_unix_sock_t *s0 = alloc_unix_sock(p1, p2);
        posix_unix_sock_t *s1 = alloc_unix_sock(p2, p1);
        if (!p1 || !p2 || !s0 || !s1) { pp->fds[fd0].type = FD_NONE; ret = -L_ENOMEM; break; }
        s0->peer = s1; s1->peer = s0;
        pp->fds[fd0].usock = s0; pp->fds[fd0].flags = ((int)a1 & 04000);
        pp->fds[fd1].type = FD_UNIX_SOCK; pp->fds[fd1].usock = s1; pp->fds[fd1].flags = ((int)a1 & 04000);
        int fds_out[2] = { fd0, fd1 };
        if (u_copy_out(a3, fds_out, sizeof(fds_out)) < 0) { ret = -L_EFAULT; break; }
        ret = 0;
        break;
    }
    case LINUX_SYS_futex: {
        uint64_t uaddr_va = a0;
        int op = (int)(a1 & 0x7Fu);
        bool is_realtime = (a1 & 0x100u) != 0u;
        uint32_t val = (uint32_t)a2;
        if (op == 0 /* WAIT */ || op == 9 /* WAIT_BITSET */) {
            uint32_t gen = __atomic_load_n(&s_futex_gen, __ATOMIC_ACQUIRE);
            uint32_t cur_v = 0u;
            if (u_atomic_load32(uaddr_va, &cur_v) < 0) { ret = -L_EFAULT; break; }
            if (cur_v != val) {
                ret = -L_EAGAIN;
            } else {
                linux_timespec64_t ts_buf;
                bool has_ts = (a3 != 0ULL && u_copy_in(&ts_buf, a3, sizeof(ts_buf)) == 0);
                if (a3 != 0ULL && !has_ts) { ret = -L_EFAULT; break; }
                uint32_t max_ms = 0xFFFFFFFFu;
                timer_update();
                uint64_t start = timer_millis();
                if (has_ts) {
                    if (op == 9 /* WAIT_BITSET: absolute timeout */) {
                        int64_t diff_ms = 0;
                        if (is_realtime) {
                            int64_t rsec = 0; uint32_t rnsec = 0;
                            posix_realtime_now(&rsec, &rnsec);
                            diff_ms = (ts_buf.tv_sec - rsec) * 1000LL + ((ts_buf.tv_nsec - (int64_t)rnsec) / 1000000LL);
                        } else {
                            int64_t now_ms = (int64_t)start;
                            int64_t dst_ms = ts_buf.tv_sec * 1000LL + ts_buf.tv_nsec / 1000000LL;
                            diff_ms = dst_ms - now_ms;
                        }
                        if (diff_ms <= 0) { ret = -110 /* ETIMEDOUT */; goto futex_done; }
                        max_ms = (diff_ms > 0x7FFFFFFFLL) ? 0x7FFFFFFFu : (uint32_t)diff_ms;
                    } else {
                        int64_t ms64 = ts_buf.tv_sec * 1000LL + ts_buf.tv_nsec / 1000000LL;
                        if (ms64 <= 0 && ts_buf.tv_nsec > 0) ms64 = 1;
                        if (ms64 <= 0) { ret = -110 /* ETIMEDOUT */; goto futex_done; }
                        max_ms = (ms64 > 0x7FFFFFFFLL) ? 0x7FFFFFFFu : (uint32_t)ms64;
                    }
                }
                while (u_atomic_load32(uaddr_va, &cur_v) == 0 && cur_v == val &&
                       __atomic_load_n(&s_futex_gen, __ATOMIC_ACQUIRE) == gen) {
                    if (posix_is_exiting(pp)) { ret = -L_EINTR; goto futex_done; }
                    process_yield();
                    if (has_ts) {
                        timer_update();
                        if ((uint64_t)(timer_millis() - start) >= max_ms) { ret = -110 /* ETIMEDOUT */; goto futex_done; }
                    }
                }
                ret = 0;
            }
        futex_done:;
        } else if (op == 1 /* WAKE */ || op == 10 /* WAKE_BITSET */) {
            __atomic_add_fetch(&s_futex_gen, 1u, __ATOMIC_RELEASE);
            ret = (int64_t)val;
        } else {
            static uint32_t s_warned_futex_mask = 0u;
            if ((uint32_t)op < 32u) {
                uint32_t bit = 1u << (uint32_t)op;
                if ((__atomic_fetch_or(&s_warned_futex_mask, bit, __ATOMIC_RELAXED) & bit) == 0u) {
                    serial_printf("[posix.kmd] unsupported futex op=%d raw=0x%x\n", op, (uint32_t)a1);
                }
            }
            ret = -L_ENOSYS;
        }
        break;
    }
    case LINUX_SYS_clone: {
        uint64_t flags = a0;
        uint64_t child_sp = a1;
        uint64_t newtls = a4;
        if (!(flags & 0x00010000ULL /* CLONE_THREAD */)) {
            ret = -L_ENOSYS;
            break;
        }
        posix_thread_boot_t *boot = (posix_thread_boot_t *)kmalloc(sizeof(posix_thread_boot_t));
        if (!boot) { ret = -L_ENOMEM; break; }
        boot->rip = r->rip;
        boot->rsp = child_sp ? child_sp : r->rsp;
        boot->fs_base = (flags & 0x00080000ULL /* CLONE_SETTLS */) ? newtls : r->fs_base;
        boot->rbx = r->rbx;
        boot->rbp = r->rbp;
        boot->r12 = r->r12;
        boot->r13 = r->r13;
        boot->r14 = r->r14;
        boot->r15 = r->r15;
        boot->rflags = r->rflags;
        boot->r8 = r->r8;
        boot->r9 = r->r9;
        boot->r10 = r->r10;
        boot->rdx = r->rdx;
        boot->rsi = r->rsi;
        boot->rdi = r->rdi;

        if (boot->rsp >= 0x100000000ULL) {
            if (!posix_hi_kstack_ensure(pp->pid, boot->fs_base, arch_mmu_get_root())) {
                kfree(boot);
                ret = -L_ENOMEM;
                break;
            }
        }
        uint32_t tid = 0u;
        if (process_kernel_thread_create(process_get_current(),
                                         (void *(*)(void *))(uintptr_t)posix_thread_trampoline,
                                         boot, &tid) != 0) {
            posix_hi_kstack_mark_exit(pp->pid, boot->fs_base, arch_mmu_get_root());
            kfree(boot);
            ret = -L_EAGAIN;
            break;
        }
        if ((flags & 0x00100000ULL /* CLONE_PARENT_SETTID */) && a2) (void)u_atomic_store32(a2, tid);
        if ((flags & 0x01000000ULL /* CLONE_CHILD_SETTID */) && a3) (void)u_atomic_store32(a3, tid);
        if ((flags & 0x00200000ULL /* CLONE_CHILD_CLEARTID */) && a3) set_clear_tid(pp->pid, tid, a3);
        ret = (int64_t)tid;
        break;
    }
    case LINUX_SYS_statx: {
        int dfd = (int)a0;
        if (!a4) { ret = -L_EFAULT; break; }
        char path[256];
        if (resolve_path_u64(pp, dfd, a1, path, sizeof(path)) < 0) { ret = -L_EFAULT; break; }
        linux_stat64_t st;
        memset(&st, 0, sizeof(st));
        if (is_tmp_dir_path(path)) {
            st.st_ino = hash_path64(path); st.st_nlink = 2; st.st_mode = 0041777; st.st_blksize = 4096;
        } else if (is_tmp_file_path(path)) {
            spin_lock(&s_tmp_lock);
            posix_tmp_entry_t *te = tmp_find_locked(path);
            if (!te) { spin_unlock(&s_tmp_lock); ret = -L_ENOENT; break; }
            tmp_fill_stat(&st, te, path);
            spin_unlock(&s_tmp_lock);
        } else {
            struct ipo_inode ino;
            if (!ipo_fs_stat(path, &ino)) { ret = -L_ENOENT; break; }
            fill_stat_from_inode(&st, &ino, path);
        }
        uint8_t sx[256];
        memset(sx, 0, sizeof(sx));
        *(uint32_t *)(sx + 0) = 0x7FFu; /* STATX_BASIC_STATS */
        *(uint32_t *)(sx + 4) = 4096u;
        *(uint32_t *)(sx + 16) = (uint32_t)st.st_nlink;
        *(uint16_t *)(sx + 28) = (uint16_t)st.st_mode;
        *(uint64_t *)(sx + 32) = st.st_ino;
        *(uint64_t *)(sx + 40) = (uint64_t)st.st_size;
        *(uint64_t *)(sx + 48) = (uint64_t)st.st_blocks;
        *(uint32_t *)(sx + 136) = 1u;
        ret = (u_copy_out(a4, sx, sizeof(sx)) < 0) ? -L_EFAULT : 0;
        break;
    }
    case LINUX_SYS_statfs:
    case LINUX_SYS_fstatfs: {
        if (!a1) { ret = -L_EFAULT; break; }
        struct {
            int64_t f_type, f_bsize;
            uint64_t f_blocks, f_bfree, f_bavail, f_files, f_ffree;
            int32_t f_fsid[2];
            int64_t f_namelen, f_frsize, f_flags, f_spare[4];
        } __attribute__((packed)) sf;
        memset(&sf, 0, sizeof(sf));
        sf.f_type = 0xEF53;
        sf.f_bsize = 4096;
        sf.f_blocks = 524288;
        sf.f_bfree = 262144;
        sf.f_bavail = 262144;
        sf.f_files = 65536;
        sf.f_ffree = 32768;
        sf.f_namelen = 255;
        sf.f_frsize = 4096;
        ret = (u_copy_out(a1, &sf, sizeof(sf)) < 0) ? -L_EFAULT : 0;
        break;
    }
    case LINUX_SYS_sysinfo: {
        if (!a0) { ret = -L_EFAULT; break; }
        struct {
            int64_t uptime;
            uint64_t loads[3];
            uint64_t totalram, freeram, sharedram, bufferram, totalswap, freeswap;
            uint16_t procs, pad;
            uint32_t pad2;
            uint64_t totalhigh, freehigh;
            uint32_t mem_unit;
        } __attribute__((packed)) si;
        memset(&si, 0, sizeof(si));
        timer_update();
        si.uptime = (int64_t)(timer_millis() / 1000ULL);
        si.totalram = 1024ULL * 1024ULL * 1024ULL;
        si.freeram = 512ULL * 1024ULL * 1024ULL;
        si.procs = 4u;
        si.mem_unit = 1u;
        ret = (u_copy_out(a0, &si, sizeof(si)) < 0) ? -L_EFAULT : 0;
        break;
    }
    case LINUX_SYS_getrusage: {
        if (a1) {
            uint8_t ru[144];
            memset(ru, 0, sizeof(ru));
            (void)u_copy_out(a1, ru, sizeof(ru));
        }
        ret = 0;
        break;
    }
    case LINUX_SYS_dup:
    case LINUX_SYS_dup2:
    case LINUX_SYS_dup3: {
        int oldfd = (int)a0;
        posix_fd_t oldsnap;
        if (!posix_fd_snapshot(pp, oldfd, &oldsnap)) { ret = -L_EBADF; break; }
        int newfd = (nr == LINUX_SYS_dup) ? alloc_fd(pp, 0) : (int)a1;
        if (newfd < 0 || newfd >= POSIX_MAX_FDS) { ret = -L_EBADF; break; }
        if (newfd != oldfd) {
            posix_fd_t cur_new;
            if (posix_fd_snapshot(pp, newfd, &cur_new)) sys_close_impl(pp, newfd);
            posix_fd_retain(&oldsnap);
            posix_fd_publish(pp, newfd, &oldsnap);
        }
        ret = newfd;
        break;
    }
    case LINUX_SYS_pipe:
    case LINUX_SYS_pipe2: {
        int rfd = alloc_fd(pp, 0);
        if (rfd < 0) { ret = rfd; break; }
        int wfd = alloc_fd(pp, rfd + 1);
        if (wfd < 0) { release_fd(pp, rfd); ret = wfd; break; }
        posix_pipe_t *p = (posix_pipe_t *)kmalloc(sizeof(posix_pipe_t));
        uint8_t *pbuf = (uint8_t *)kmalloc(4096);
        if (!p || !pbuf) {
            if (p) kfree(p);
            if (pbuf) kfree(pbuf);
            release_fd(pp, rfd);
            release_fd(pp, wfd);
            ret = -L_ENOMEM;
            break;
        }
        memset(p, 0, sizeof(*p));
        p->buf = pbuf;
        p->cap = 4096;
        p->readers = 1;
        p->writers = 1;
        spinlock_init(&p->lock);
        posix_fd_t rf; memset(&rf, 0, sizeof(rf));
        rf.type = FD_PIPE_RD;
        rf.pipe = p;
        rf.flags = (nr == LINUX_SYS_pipe2) ? (int)a1 : 0;
        posix_fd_t wf; memset(&wf, 0, sizeof(wf));
        wf.type = FD_PIPE_WR;
        wf.pipe = p;
        wf.flags = (nr == LINUX_SYS_pipe2) ? (int)a1 : 0;
        posix_fd_publish(pp, rfd, &rf);
        posix_fd_publish(pp, wfd, &wf);
        int fds_out[2] = { rfd, wfd };
        if (u_copy_out(a0, fds_out, sizeof(fds_out)) < 0) {
            sys_close_impl(pp, rfd);
            sys_close_impl(pp, wfd);
            ret = -L_EFAULT;
            break;
        }
        ret = 0;
        break;
    }
    case LINUX_SYS_clock_gettime:
    case LINUX_SYS_clock_getres: {
        linux_timespec64_t ts;
        if (nr == LINUX_SYS_clock_getres) {
            if (!a1) { ret = 0; break; }
            ts.tv_sec = 0; ts.tv_nsec = 1000000;
        } else {
            if (!a1) { ret = -L_EFAULT; break; }
            if (a0 == 0 /* CLOCK_REALTIME */) {
                int64_t sec = 0; uint32_t nsec = 0;
                posix_realtime_now(&sec, &nsec);
                ts.tv_sec = sec; ts.tv_nsec = (int64_t)(nsec % 1000000000u);
            } else {
                timer_update();
                uint64_t ms = timer_millis();
                ts.tv_sec = (int64_t)(ms / 1000ULL);
                ts.tv_nsec = (int64_t)((ms % 1000ULL) * 1000000ULL);
            }
        }
        ret = (u_copy_out(a1, &ts, sizeof(ts)) < 0) ? -L_EFAULT : 0;
        break;
    }
    case LINUX_SYS_gettimeofday: {
        struct { int64_t tv_sec; int64_t tv_usec; } tv;
        int64_t sec = 0; uint32_t nsec = 0;
        posix_realtime_now(&sec, &nsec);
        if (a0) {
            tv.tv_sec = sec; tv.tv_usec = (int64_t)((nsec % 1000000000u) / 1000u);
            if (u_copy_out(a0, &tv, sizeof(tv)) < 0) { ret = -L_EFAULT; break; }
        }
        ret = 0;
        break;
    }
    case LINUX_SYS_nanosleep:
    case LINUX_SYS_clock_nanosleep: {
        uint64_t req_va = (nr == LINUX_SYS_nanosleep) ? a0 : a2;
        if (!req_va) { ret = -L_EINVAL; break; }
        linux_timespec64_t req;
        if (u_copy_in(&req, req_va, sizeof(req)) < 0) { ret = -L_EFAULT; break; }
        timer_update();
        uint64_t start = timer_millis();
        uint32_t ms = 0u;
        if (nr == LINUX_SYS_clock_nanosleep && (a1 & 1u /* TIMER_ABSTIME */)) {
            int64_t diff_ms = 0;
            if (a0 == 0 /* CLOCK_REALTIME */) {
                int64_t rsec = 0; uint32_t rnsec = 0;
                posix_realtime_now(&rsec, &rnsec);
                diff_ms = (req.tv_sec - rsec) * 1000LL + ((req.tv_nsec - (int64_t)rnsec) / 1000000LL);
            } else {
                diff_ms = (req.tv_sec * 1000LL + req.tv_nsec / 1000000LL) - (int64_t)start;
            }
            if (diff_ms <= 0) { ret = 0; break; }
            ms = (diff_ms > 0x7FFFFFFFLL) ? 0x7FFFFFFFu : (uint32_t)diff_ms;
        } else {
            int64_t ms64 = req.tv_sec * 1000LL + req.tv_nsec / 1000000LL;
            if (ms64 == 0 && req.tv_nsec > 0) ms64 = 1;
            ms = (ms64 <= 0) ? 0u : (uint32_t)ms64;
        }
        while ((uint64_t)(timer_millis() - start) < ms) {
            if (posix_is_exiting(pp)) { ret = -L_EINTR; break; }
            process_yield();
            timer_update();
        }
        if (ret != -L_EINTR) ret = 0;
        break;
    }
    case LINUX_SYS_sched_yield:
        process_yield();
        ret = 0;
        break;
    case LINUX_SYS_sched_setaffinity:
    case LINUX_SYS_tkill:
    case LINUX_SYS_tgkill:
        ret = 0;
        break;
    case LINUX_SYS_sched_getaffinity: {
        uint64_t mask = (1ULL << smp_get_active_cpu_count()) - 1ULL;
        if (a1 >= 8) ret = (u_copy_out(a2, &mask, sizeof(mask)) < 0) ? -L_EFAULT : 8;
        else ret = -L_EINVAL;
        break;
    }
    case LINUX_SYS_getrandom: {
        if (a1 == 0ULL) { ret = 0; break; }
        uint64_t done = 0ULL;
        while (done < a1) {
            uint8_t tmp[256];
            size_t step = ((a1 - done) > sizeof(tmp)) ? sizeof(tmp) : (size_t)(a1 - done);
            for (size_t i = 0u; i < step; i++) tmp[i] = (uint8_t)(rdrand64() >> ((i & 7u) * 8u));
            if (u_copy_out(a0 + done, tmp, step) < 0) { ret = (done > 0ULL) ? (int64_t)done : -L_EFAULT; break; }
            done += step;
        }
        if (done == a1) ret = (int64_t)a1;
        break;
    }
    case LINUX_SYS_rt_sigaction:
    case LINUX_SYS_rt_sigprocmask:
    case 131 /* sigaltstack */:
    case LINUX_SYS_umask:
    case LINUX_SYS_fsync:
    case LINUX_SYS_fdatasync:
        ret = 0;
        break;
    case LINUX_SYS_getrlimit:
    case LINUX_SYS_prlimit64: {
        int res_id = (nr == LINUX_SYS_getrlimit) ? (int)a0 : (int)a1;
        uint64_t rl_va = (nr == LINUX_SYS_getrlimit) ? a1 : a3;
        if (rl_va) {
            struct { uint64_t cur, max; } rl;
            if (res_id == 7 /* RLIMIT_NOFILE */) { rl.cur = POSIX_MAX_FDS; rl.max = POSIX_MAX_FDS; }
            else if (res_id == 3 /* RLIMIT_STACK */) { rl.cur = 8ULL * 1024 * 1024; rl.max = 8ULL * 1024 * 1024; }
            else { rl.cur = ~0ULL; rl.max = ~0ULL; }
            if (u_copy_out(rl_va, &rl, sizeof(rl)) < 0) { ret = -L_EFAULT; break; }
        }
        ret = 0;
        break;
    }
    case LINUX_SYS_memfd_create: {
        int fd = alloc_fd(pp, 0);
        if (fd < 0) { ret = fd; break; }
        posix_memfd_t *m = memfd_alloc();
        if (!m) { release_fd(pp, fd); ret = -L_ENOMEM; break; }
        posix_fd_t nfd;
        memset(&nfd, 0, sizeof(nfd));
        nfd.type = FD_MEMFD;
        nfd.mfd = m;
        nfd.flags = ((int)a1 & 1) ? 02000000 : 0;
        posix_fd_publish(pp, fd, &nfd);
        ret = fd;
        break;
    }
    case LINUX_SYS_ipo_syscall: {
        uint32_t kargs[16];
        uint32_t n = (uint32_t)a1;
        if (a2 != 0ULL && n > 0u) {
            if (n > 16u || u_copy_in(kargs, a2, (size_t)n * sizeof(uint32_t)) < 0) {
                ret = -L_EFAULT;
                break;
            }
            uint32_t *argv_ptr = kargs;
            uint32_t bu = 0u;
            int bslot = posix_net_bounce_get(pp, &bu);
            if (bslot >= 0) {
                memcpy((void *)(uintptr_t)bu, kargs, (size_t)n * sizeof(uint32_t));
                argv_ptr = (uint32_t *)(uintptr_t)bu;
            }
            ret = (int64_t)(uint64_t)call_ipo_syscall((uint32_t)a0, n, argv_ptr);
            if (bslot >= 0) posix_net_bounce_put(pp, bslot);
        } else {
            ret = (int64_t)(uint64_t)call_ipo_syscall((uint32_t)a0, n, NULL);
        }
        break;
    }
    case 140 /* LINUX_SYS_getpriority */:
        ret = 20;
        break;
    case 141 /* LINUX_SYS_setpriority */:
        ret = 0;
        break;
    case 147 /* LINUX_SYS_getsid */:
        ret = (int64_t)(pp->pid ? pp->pid : 1u);
        break;
    case LINUX_SYS_readahead:
        ret = 0;
        break;
    case 324 /* membarrier */:
        ret = 0;
        break;
    case LINUX_SYS_exit: {
        uint32_t tid = process_kernel_thread_self();
        if (tid > 1u && tid != 0xFFFFFFFFu) {
            /* Auto-detach POSIX clone threads so the scheduler reaps their kernel stack slots after exit. */
            process_kernel_thread_detach(process_get_current(), tid);
            /* Disable IRQs across clear_tid -> exit so joiners cannot munmap our stack mid-exit. */
            __asm__ volatile("cli" ::: "memory");
            posix_hi_kstack_mark_exit(pp->pid, r->fs_base, arch_mmu_get_root());
            fire_clear_tid(pp->pid, tid);
            process_kernel_thread_exit((void *)(uintptr_t)(uint32_t)a0);
        }
        fire_clear_tid(pp->pid, tid);
        __attribute__((fallthrough));
    } /* fall through for main thread */
    case LINUX_SYS_exit_group: {
        int code = (int)a0;
        process_t *p = process_get_current();
        if (p && !process_has_explicit_return(p)) {
            code = posix_apply_udt_or_exit64(a0, true);
        }
        uint32_t self_tid = process_kernel_thread_self();
        if (self_tid > 1u && self_tid != 0xFFFFFFFFu) {
            __atomic_store_n(&pp->exit_code, code, __ATOMIC_RELEASE);
            __atomic_store_n(&pp->exiting, true, __ATOMIC_RELEASE);
            __atomic_add_fetch(&s_futex_gen, 1u, __ATOMIC_RELEASE);
            process_kernel_thread_detach(p, self_tid);
            __asm__ volatile("cli" ::: "memory");
            posix_hi_kstack_mark_exit(pp->pid, r->fs_base, arch_mmu_get_root());
            fire_clear_tid(pp->pid, self_tid);
            process_kernel_thread_exit((void *)(uintptr_t)(uint32_t)code);
        }
        posix_exit_group_leader(pp, p, code);
    }
    case 90 /* chmod */:
    case 91 /* fchmod */:
    case 92 /* chown */:
    case 93 /* fchown */:
    case 268 /* fchmodat */:
        ret = 0;
        break;
    case 253 /* inotify_init */:
    case 294 /* inotify_init1 */:
    case 327 /* preadv2 */:
    case 328 /* pwritev2 */:
        ret = -L_ENOSYS;
        break;
    default:
        serial_printf("[posix.kmd] unimplemented syscall %llu (a0=0x%llx)\n",
                      (unsigned long long)nr, (unsigned long long)a0);
        ret = -L_ENOSYS;
        break;
    }

    if (pp && __atomic_load_n(&pp->exiting, __ATOMIC_ACQUIRE)) {
        uint32_t self_tid = process_kernel_thread_self();
        if (self_tid > 1u && self_tid != 0xFFFFFFFFu) {
            process_t *curp = process_get_current();
            process_kernel_thread_detach(curp, self_tid);
            __asm__ volatile("cli" ::: "memory");
            posix_hi_kstack_mark_exit(pp->pid, r->fs_base, arch_mmu_get_root());
            fire_clear_tid(pp->pid, self_tid);
            process_kernel_thread_exit((void *)(uintptr_t)(uint32_t)__atomic_load_n(&pp->exit_code, __ATOMIC_ACQUIRE));
        } else {
            process_t *curp = process_get_current();
            int code = __atomic_load_n(&pp->exit_code, __ATOMIC_ACQUIRE);
            posix_exit_group_leader(pp, curp, code);
        }
    }

    r->rax = (uint64_t)ret;
}

/* IPO_SYSCALL_POSIX_ENTER64: (entry_rip, user_rsp, fs_base, exec_path) */
static uint32_t syscall_posix_enter64(uint32_t num, uint32_t argc, uint32_t *argv) {
    (void)num;
    if (argc < 2u || !argv) return 0xFFFFFFFFu;
    posix_ensure_cpu_init();
    uint32_t entry_rip = argv[0];
    uint32_t user_rsp  = argv[1];
    uint32_t fs_base   = (argc >= 3u) ? argv[2] : 0u;
    const char *epath  = (argc >= 4u) ? (const char *)(uintptr_t)argv[3] : NULL;

    process_t *curp = process_get_current();
    uint32_t cur_pid = curp ? curp->pid : 0u;
    if (cur_pid != 0u) {
        posix_proc_t stale_same;
        bool had_same = false;
        spin_lock(&s_procs_lock);
        for (int i = 0; i < POSIX_MAX_PROCS; i++) {
            if (s_procs[i].used && s_procs[i].pid == cur_pid) {
                stale_same = s_procs[i];
                s_procs[i].fds = NULL;
                s_procs[i].pid = 0u;
                s_procs[i].used = false;
                had_same = true;
                break;
            }
        }
        spin_unlock(&s_procs_lock);
        if (had_same) {
            posix_free_proc_resources_detached(&stale_same);
        }
    }
    posix_proc_t *pp = get_posix_proc();
    if (pp && epath) k_strcpy_s(pp->exec_path, sizeof(pp->exec_path), epath);
    int id_ok = k_enable_identity_window(0x10000000u, 0x30000000u);
    serial_printf("[posix.kmd] enter64 rip=0x%x rsp=0x%x idmap_10_40=%d path=%s\n",
                  entry_rip, user_rsp, id_ok, epath ? epath : "?");

    int code = posix_enter_longmode64(entry_rip, user_rsp, fs_base, pp ? &pp->exit_esp32 : NULL);
    return (uint32_t)code;
}

static volatile uint32_t s_cpu_inited_mask = 0u;
static volatile uint32_t s_ist3_cpu_mask = 0u;
static uint8_t s_ist3_stacks[8][4096] __attribute__((aligned(16)));
static volatile bool s_ist3_ready = false;

typedef struct __attribute__((packed)) {
    uint32_t reserved0;
    uint64_t rsp0, rsp1, rsp2;
    uint64_t reserved1;
    uint64_t ist1, ist2, ist3, ist4, ist5, ist6, ist7;
    uint64_t reserved2;
    uint16_t reserved3;
    uint16_t iomap_base;
} posix_tss64_t;

static void posix_setup_ist3_for_cpu(uint32_t hw) {
    uint32_t tr = posix_read_tr();
    uint32_t gdtr = posix_read_gdtr_base();
    if (tr >= 8u && gdtr != 0u) {
        uint64_t *gdt = (uint64_t *)(uintptr_t)gdtr;
        uint32_t idx = (tr >> 3) & 0x1FFu;
        uint64_t d0 = gdt[idx];
        uint8_t typ = (uint8_t)((d0 >> 40) & 0x1Fu);
        if (typ == 0x09u || typ == 0x0Bu) {
            uint32_t base = (uint32_t)(((d0 >> 16) & 0xFFFFULL) |
                                       (((d0 >> 32) & 0xFFULL) << 16) |
                                       (((d0 >> 56) & 0xFFULL) << 24));
            posix_tss64_t *tss = (posix_tss64_t *)(uintptr_t)base;
            tss->ist3 = (uint64_t)(uint32_t)(uintptr_t)(s_ist3_stacks[hw & 7u] + 4096u);
            uint32_t cur_mask = __atomic_or_fetch(&s_ist3_cpu_mask, (1u << (hw & 31u)), __ATOMIC_RELEASE);
            uint32_t cnt = smp_get_cpu_count();
            uint32_t target_mask = (cnt >= 32u) ? 0xFFFFFFFFu : ((1u << cnt) - 1u);
            if ((cur_mask & target_mask) == target_mask) {
                s_ist3_ready = true;
            }
        }
    }
}

static void posix_patch_idt64_table(idt64_entry_t *idt64, bool use_ist3) {
    if (!idt64) return;
    for (int irq = 0; irq < 17; irq++) {
        uint8_t vec = (irq < 16) ? (uint8_t)(0x20 + irq) : 0xE0u;
        idt64_entry_t *e = &idt64[vec];
        uint64_t cur = ((uint64_t)e->offset_lo) | ((uint64_t)e->offset_mid << 16) | ((uint64_t)e->offset_hi << 32);
        uint64_t stub = (uint64_t)(uint32_t)posix_irq64_stub_table[irq];
        if (cur != stub) {
            if (posix_orig_irq_handlers[irq] == 0ULL) {
                posix_orig_irq_handlers[irq] = cur;
            }
            e->offset_lo  = (uint16_t)(stub & 0xFFFFu);
            e->offset_mid = (uint16_t)((stub >> 16) & 0xFFFFu);
            e->offset_hi  = (uint32_t)((stub >> 32) & 0xFFFFFFFFu);
        }
        if (use_ist3) e->ist = 3u;
    }
    /* Hook #UD (vec 6) to auto-restore EFER.SCE/LSTAR if BIOS realmode cleared it */
    {
        idt64_entry_t *e6 = &idt64[6];
        uint64_t cur6 = ((uint64_t)e6->offset_lo) | ((uint64_t)e6->offset_mid << 16) | ((uint64_t)e6->offset_hi << 32);
        uint64_t stub6 = (uint64_t)(uint32_t)(uintptr_t)&posix_ud64_stub;
        if (cur6 != stub6) {
            if (posix_orig_ud_handler == 0ULL) posix_orig_ud_handler = cur6;
            e6->offset_lo  = (uint16_t)(stub6 & 0xFFFFu);
            e6->offset_mid = (uint16_t)((stub6 >> 16) & 0xFFFFu);
            e6->offset_hi  = (uint32_t)((stub6 >> 32) & 0xFFFFFFFFu);
        }
    }
    /* Hook #PF (vec 14) for full 64-bit diagnostics */
    {
        idt64_entry_t *e14 = &idt64[14];
        uint64_t cur14 = ((uint64_t)e14->offset_lo) | ((uint64_t)e14->offset_mid << 16) | ((uint64_t)e14->offset_hi << 32);
        uint64_t stub14 = (uint64_t)(uint32_t)(uintptr_t)&posix_pf64_stub;
        if (cur14 != stub14) {
            if (posix_orig_pf_handler == 0ULL) posix_orig_pf_handler = cur14;
            e14->offset_lo  = (uint16_t)(stub14 & 0xFFFFu);
            e14->offset_mid = (uint16_t)((stub14 >> 16) & 0xFFFFu);
            e14->offset_hi  = (uint32_t)((stub14 >> 32) & 0xFFFFFFFFu);
        }
    }
    /* Hook #GP (vec 13) for full 64-bit register diagnostics */
    {
        idt64_entry_t *e13 = &idt64[13];
        uint64_t cur13 = ((uint64_t)e13->offset_lo) | ((uint64_t)e13->offset_mid << 16) | ((uint64_t)e13->offset_hi << 32);
        uint64_t stub13 = (uint64_t)(uint32_t)(uintptr_t)&posix_gp64_stub;
        if (cur13 != stub13) {
            if (posix_orig_gp_handler == 0ULL) posix_orig_gp_handler = cur13;
            e13->offset_lo  = (uint16_t)(stub13 & 0xFFFFu);
            e13->offset_mid = (uint16_t)((stub13 >> 16) & 0xFFFFu);
            e13->offset_hi  = (uint32_t)((stub13 >> 32) & 0xFFFFFFFFu);
        }
    }
}

static void posix_cpu_init_msrs(uint32_t cpu_id, void *arg) {
    (void)arg;
    uint32_t hw = smp_get_current_cpu_id();
    if (s_cpu_inited_mask & (1u << (hw & 31u))) return;

    uint64_t efer = posix_read_msr(MSR_EFER);
    efer |= 1ULL; /* EFER.SCE = 1 */
    posix_write_msr(MSR_EFER, efer);

    /* STAR[47:32] = 0x0038 (syscall CS=0x38, SS=0x40), STAR[63:48] = 0x0023 */
    uint64_t star = (0x0023ULL << 48) | (0x0038ULL << 32);
    posix_write_msr(MSR_STAR, star);
    posix_write_msr(MSR_LSTAR, (uint64_t)(uint32_t)(uintptr_t)&posix_syscall64_entry);
    posix_write_msr(MSR_FMASK, 0x600ULL); /* Clear IF + DF on syscall */

    /* Setup TSS64.IST3 for red-zone-safe 64-bit IRQ delivery, then patch IDT64 vectors */
    posix_setup_ist3_for_cpu(hw);
    bool hw_ist3_ok = ((s_ist3_cpu_mask & (1u << (hw & 31u))) != 0u);
    idt64_entry_t *idt64 = (idt64_entry_t *)(uintptr_t)posix_read_idtr_base();
    serial_printf("[posix] cpu_init hw_cpu=%u arg_cpu=%u idt64=0x%x ist3=%d (all=%d)\n",
                  hw, cpu_id, (uint32_t)(uintptr_t)idt64, hw_ist3_ok ? 1 : 0, s_ist3_ready ? 1 : 0);
    posix_patch_idt64_table(idt64, hw_ist3_ok);
    if (s_ist3_ready && ipo_idt_table64 && ipo_idt_table64 != idt64) {
        posix_patch_idt64_table(ipo_idt_table64, true);
    }
    __atomic_or_fetch(&s_cpu_inited_mask, (1u << (hw & 31u)), __ATOMIC_RELEASE);
}

void posix_ensure_cpu_init(void) {
    uint32_t hw = smp_get_current_cpu_id();
    if (!(s_cpu_inited_mask & (1u << (hw & 31u)))) {
        posix_cpu_init_msrs(hw, NULL);
    }
}

static void posix_on_tick(void) {
    uint32_t hw = smp_get_current_cpu_id();
    if (!(s_cpu_inited_mask & (1u << (hw & 31u)))) {
        posix_cpu_init_msrs(hw, NULL);
    }
    if (posix_gp_diag_buf[12] != 0ULL) {
        posix_gp_diag_buf[12] = 0ULL;
        serial_printf("[posix-gp64] rip=0x%llx rsp=0x%llx err=0x%llx cr3=0x%llx rax=0x%llx rcx=0x%llx rdx=0x%llx rbx=0x%llx rbp=0x%llx rsi=0x%llx rdi=0x%llx r8=0x%llx\n",
                      (unsigned long long)posix_gp_diag_buf[9],
                      (unsigned long long)posix_gp_diag_buf[10],
                      (unsigned long long)posix_gp_diag_buf[8],
                      (unsigned long long)posix_gp_diag_buf[11],
                      (unsigned long long)posix_gp_diag_buf[0],
                      (unsigned long long)posix_gp_diag_buf[1],
                      (unsigned long long)posix_gp_diag_buf[2],
                      (unsigned long long)posix_gp_diag_buf[3],
                      (unsigned long long)posix_gp_diag_buf[4],
                      (unsigned long long)posix_gp_diag_buf[5],
                      (unsigned long long)posix_gp_diag_buf[6],
                      (unsigned long long)posix_gp_diag_buf[7]);
    }
    if (posix_pf_diag_buf[7] != 0ULL) {
        posix_pf_diag_buf[7] = 0ULL;
        serial_printf("[posix-pf64] cr2=0x%llx cr3=0x%llx err=0x%llx rip=0x%llx cs=0x%llx rsp=0x%llx ss=0x%llx\n",
                      (unsigned long long)posix_pf_diag_buf[0],
                      (unsigned long long)posix_pf_diag_buf[1],
                      (unsigned long long)posix_pf_diag_buf[2],
                      (unsigned long long)posix_pf_diag_buf[3],
                      (unsigned long long)posix_pf_diag_buf[4],
                      (unsigned long long)posix_pf_diag_buf[5],
                      (unsigned long long)posix_pf_diag_buf[6]);
    }
}

static kmod_hooks_t s_posix_hooks = {
    .name    = "posix",
    .flags   = KMOD_HOOK_CONTINUOUS_TICK,
    .on_tick = posix_on_tick,
};

static uint32_t posix_cpu_init_work(uint32_t cpu_id, uintptr_t arg) {
    (void)arg;
    posix_cpu_init_msrs(cpu_id, NULL);
    return 0u;
}

static uint32_t posix_repatch_idt64_work(uint32_t cpu_id, uintptr_t arg) {
    (void)cpu_id;
    (void)arg;
    uint32_t hw = smp_get_current_cpu_id();
    idt64_entry_t *idt64 = (idt64_entry_t *)(uintptr_t)posix_read_idtr_base();
    bool hw_ist3_ok = ((s_ist3_cpu_mask & (1u << (hw & 31u))) != 0u);
    posix_patch_idt64_table(idt64, hw_ist3_ok);
    return 0u;
}

int kmd_main_init(void) {
    spinlock_init(&s_procs_lock);
    spinlock_init(&s_unix_listeners_lock);
    spinlock_init(&s_memfds_lock);
    spinlock_init(&s_hi_kstacks_lock);
    spinlock_init(&s_fmap_lock);
    spinlock_init(&s_ctids_lock);
    memset(s_procs, 0, sizeof(s_procs));
    memset(s_unix_listeners, 0, sizeof(s_unix_listeners));
    memset(s_memfds, 0, sizeof(s_memfds));
    memset(posix_hi_kstacks, 0, sizeof(posix_hi_kstacks));

    uint32_t cur = smp_get_current_cpu_id();
    uint32_t cnt = smp_get_cpu_count();
    posix_cpu_init_msrs(cur, NULL);
    for (uint32_t c = 0u; c < cnt; c++) {
        if (c == cur) continue;
        uint32_t tid = 0u;
        if (smp_submit_task(c, posix_cpu_init_work, 0u, 0u, &tid) == SMP_ERR_OK) {
            smp_task_result_t res;
            smp_wait_task(tid, 1000u, &res);
        }
    }
    posix_repatch_idt64_work(cur, 0u);
    for (uint32_t c = 0u; c < cnt; c++) {
        if (c == cur) continue;
        uint32_t tid = 0u;
        if (smp_submit_task(c, posix_repatch_idt64_work, 0u, 0u, &tid) == SMP_ERR_OK) {
            smp_task_result_t res;
            smp_wait_task(tid, 1000u, &res);
        }
    }
    if (cpu_exception_tables && cpu_exception_table_count > 0u) {
        cpu_exc_tbl_head_t *bsp = (cpu_exc_tbl_head_t *)cpu_exception_tables;
        posix_patch_idt64_table(bsp->idt64, s_ist3_ready);
        serial_printf("[posix] patched BSP cpu_exception_tables[0].idt64=0x%x (ist3=%d)\n",
                      (uint32_t)(uintptr_t)bsp->idt64, s_ist3_ready ? 1 : 0);
    }
    if (ipo_idt_table64) {
        posix_patch_idt64_table(ipo_idt_table64, s_ist3_ready);
    }
    s_idt_patched = true;
    kmod_register_hooks(&s_posix_hooks);

    ipo_register_syscall(IPO_SYSCALL_POSIX_ENTER64, (void *)&syscall_posix_enter64);

    static const uint8_t elf64_magic[5] = { 0x7Fu, 'E', 'L', 'F', 2u };
    binfmt_register("ELF64", elf64_magic, 5u, 0u, "/applications/elf64_loader");

    serial_printf("[posix.kmd] 64-bit POSIX subsystem active (LSTAR=0x%x, SMP CPUs=%u)\n",
                  (uint32_t)(uintptr_t)&posix_syscall64_entry, smp_get_active_cpu_count());
    printf("[posix.kmd] 64-bit POSIX layer initialized.\n");
    return 0;
}

int kmd_main_cleanup(void) {
    kmod_unregister_hooks("posix");
    ipo_unregister_syscall(IPO_SYSCALL_POSIX_ENTER64);
    serial_printf("[posix.kmd] Unloaded.\n");
    return 0;
}

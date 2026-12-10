#include "kmd_api.h"
#include "../include/kernel/ext.h"
#include "../include/ashen_sys.h"

extern int printf(const char *fmt, ...);
extern int snprintf(char *str, size_t size, const char *fmt, ...);

extern void ipo_register_syscall(uint32_t num, void *handler);
extern void ipo_unregister_syscall(uint32_t num);
extern bool ipo_syscall_user_buf_ok(const void *ptr, size_t length);

extern uint64_t timer_nanos(void);
extern void rtc_get_seconds_parts(uint64_t *out_sec, uint32_t *out_ms);
extern uint32_t smp_get_cpu_count(void);
extern uint32_t irq_get_count(uint8_t irq);
extern uint64_t memory_map_get_total_ram(void);

typedef struct {
    size_t heap_total;
    size_t heap_used;
    size_t alloc_bytes;
    size_t free_bytes;
    size_t alloc_blocks;
    size_t free_blocks;
    size_t block_header;
} k_kmalloc_stats_t;

extern void kmalloc_get_stats(k_kmalloc_stats_t *out);

#define IPO_SYSCALL_NANOS             0x1209u
#define IPO_SYSCALL_ELAPSED_NS        0x120Au
#define IPO_SYSCALL_ASHEN_SYSINFO     0x2210u
#define IPO_SYSCALL_ASHEN_NET_NUDGE   0x2211u

static uint32_t s_ext_id = 0u;
static volatile uint32_t s_tick_count = 0u;

static void fill_sysinfo(ashen_sysinfo_t *info) {
    memset(info, 0, sizeof(*info));
    info->magic = ASHEN_SYS_ABI_MAGIC;
    info->abi_version = ASHEN_SYS_ABI_VERSION;
    info->struct_size = (uint32_t)sizeof(ashen_sysinfo_t);

    uint32_t cpus = smp_get_cpu_count();
    info->cpu_count = cpus ? cpus : 1u;
    info->uptime_ns = timer_nanos();
    info->uptime_ms = timer_millis();

    uint64_t raw_sec = 0ULL;
    uint32_t ms = 0u;
    rtc_get_seconds_parts(&raw_sec, &ms);
    const uint64_t UNIX_EPOCH_OFFSET = 62167219200ULL;
    info->unix_epoch_sec = (raw_sec >= UNIX_EPOCH_OFFSET)
                         ? (uint32_t)(raw_sec - UNIX_EPOCH_OFFSET)
                         : 0u;

    info->total_ram_bytes = memory_map_get_total_ram();

    k_kmalloc_stats_t ks;
    memset(&ks, 0, sizeof(ks));
    kmalloc_get_stats(&ks);
    info->kheap_total_bytes = (uint32_t)ks.heap_total;
    info->kheap_used_bytes  = (uint32_t)ks.heap_used;
    info->kheap_alloc_bytes = (uint32_t)ks.alloc_bytes;
    info->kheap_free_bytes  = (uint32_t)ks.free_bytes;

    info->irq0_count  = irq_get_count(0u);
    info->irq1_count  = irq_get_count(1u);
    info->irq12_count = irq_get_count(12u);

    info->net_ipv4_up = (ipo_ext_call("net.ipv4_stack", 0u, 0u, 0u, 0u, 0u) >= 0) ? 1u : 0u;
    info->net_ipv6_up = (ipo_ext_call("net.ipv6_stack", 0u, 0u, 0u, 0u, 0u) >= 0) ? 1u : 0u;
    info->tick_count  = s_tick_count;
}

static uint32_t kmd_sys_nanos(uint32_t num, uint32_t argc, uint32_t *argv) {
    (void)num;
    if (argc < 1u || !argv || !argv[0]) return 0xFFFFFFFFu;
    uint64_t *out = (uint64_t *)(uintptr_t)argv[0];
    if (!ipo_syscall_user_buf_ok(out, sizeof(uint64_t))) return 0xFFFFFFFFu;
    *out = timer_nanos();
    return 0u;
}

static uint32_t kmd_sys_elapsed_ns(uint32_t num, uint32_t argc, uint32_t *argv) {
    (void)num;
    if (argc < 2u || !argv || !argv[0] || !argv[1]) return 0xFFFFFFFFu;
    const uint64_t *in_start = (const uint64_t *)(uintptr_t)argv[0];
    uint64_t *out_elapsed = (uint64_t *)(uintptr_t)argv[1];
    if (!ipo_syscall_user_buf_ok(in_start, sizeof(uint64_t))) return 0xFFFFFFFFu;
    if (!ipo_syscall_user_buf_ok(out_elapsed, sizeof(uint64_t))) return 0xFFFFFFFFu;
    uint64_t now = timer_nanos();
    uint64_t st = *in_start;
    *out_elapsed = (now >= st) ? (now - st) : 0ULL;
    return 0u;
}

static uint32_t kmd_sys_ashen_sysinfo(uint32_t num, uint32_t argc, uint32_t *argv) {
    (void)num;
    if (argc < 2u || !argv || !argv[0]) return 0xFFFFFFFFu;
    uint32_t sz = argv[1];
    if (sz < sizeof(ashen_sysinfo_t)) return 0xFFFFFFFFu;
    ashen_sysinfo_t *user_info = (ashen_sysinfo_t *)(uintptr_t)argv[0];
    if (!ipo_syscall_user_buf_ok(user_info, sizeof(ashen_sysinfo_t))) return 0xFFFFFFFFu;
    ashen_sysinfo_t tmp;
    fill_sysinfo(&tmp);
    memcpy(user_info, &tmp, sizeof(tmp));
    return 0u;
}

static uint32_t kmd_sys_net_nudge(uint32_t num, uint32_t argc, uint32_t *argv) {
    (void)num; (void)argc; (void)argv;
    int rc = ipo_ext_call("net.ipv4_stack", 4u /* poll */, 0u, 0u, 0u, 0u);
    return (uint32_t)rc;
}

static int ashen_ext_invoke(uint32_t op, uintptr_t a0, uintptr_t a1,
                            uintptr_t a2, uintptr_t a3, void *priv) {
    (void)a2; (void)a3; (void)priv;
    switch (op) {
        case 0u: /* ABI version check */
            return (int)ASHEN_SYS_ABI_VERSION;
        case 1u: /* Fill sysinfo */
            if (!a0 || a1 < sizeof(ashen_sysinfo_t)) return -1;
            if (!ipo_syscall_user_buf_ok((const void *)a0, sizeof(ashen_sysinfo_t))) return -2;
            fill_sysinfo((ashen_sysinfo_t *)a0);
            return 0;
        case 2u: /* Nudge network poll */
            return ipo_ext_call("net.ipv4_stack", 4u, 0u, 0u, 0u, 0u);
        default:
            return -1;
    }
}

static void ashen_sys_tick(void) {
    s_tick_count++;
}

static int ashen_sys_command(const char *cmd, int argc, char **argv) {
    if (!cmd || strcmp(cmd, "ashen_sys") != 0) return -1;
    (void)argc; (void)argv;

    ashen_sysinfo_t info;
    fill_sysinfo(&info);
    printf("=== Ashen Realms System Extension (ashen_sys.kmd ABI v%u.%u) ===\n",
           (unsigned int)(info.abi_version >> 16),
           (unsigned int)(info.abi_version & 0xFFFFu));
    printf("  CPUs: %u  Uptime: %u ms (%llu ns)  Ticks: %u\n",
           (unsigned int)info.cpu_count,
           (unsigned int)info.uptime_ms,
           (unsigned long long)info.uptime_ns,
           (unsigned int)info.tick_count);
    printf("  RAM: %u MiB  Kernel Heap: %u / %u KiB used\n",
           (unsigned int)(info.total_ram_bytes / (1024ULL * 1024ULL)),
           (unsigned int)(info.kheap_alloc_bytes / 1024u),
           (unsigned int)(info.kheap_total_bytes / 1024u));
    printf("  Net Extensions: IPv4=%s  IPv6=%s\n",
           info.net_ipv4_up ? "active" : "offline",
           info.net_ipv6_up ? "active" : "offline");
    return 0;
}

static driver_t s_ashen_sys_drv = {
    .name        = "ashen_sys",
    .description = "Ashen Realms High-Res Timer, Telemetry & Network Extension Driver",
    .flags       = DRIVER_FLAG_KERNEL | DRIVER_FLAG_ACTIVE | DRIVER_FLAG_CONTINUOUS_TICK,
    .on_tick     = ashen_sys_tick,
    .on_command  = ashen_sys_command,
};

int kmd_main_init(void) {
    ipo_register_syscall(IPO_SYSCALL_NANOS, kmd_sys_nanos);
    ipo_register_syscall(IPO_SYSCALL_ELAPSED_NS, kmd_sys_elapsed_ns);
    ipo_register_syscall(IPO_SYSCALL_ASHEN_SYSINFO, kmd_sys_ashen_sysinfo);
    ipo_register_syscall(IPO_SYSCALL_ASHEN_NET_NUDGE, kmd_sys_net_nudge);

    ipo_ext_desc_t edesc;
    memset(&edesc, 0, sizeof(edesc));
    edesc.name        = "ashen.sys";
    edesc.category    = "system";
    edesc.description = "Ashen Realms Runtime Telemetry, High-Res Timer & Net Nudge Extension";
    edesc.flags       = IPO_EXT_FLAG_KERNEL | IPO_EXT_FLAG_ACTIVE | IPO_EXT_FLAG_UPDATABLE;
    edesc.invoke      = ashen_ext_invoke;
    s_ext_id = ipo_ext_register(&edesc, 0u);

    driver_register(&s_ashen_sys_drv);
    printf("[ashen_sys.kmd] Loaded ABI v%u.%u (ext_id=%u, syscalls 0x1209/0x120A/0x2210/0x2211)\n",
           (unsigned int)(ASHEN_SYS_ABI_VERSION >> 16),
           (unsigned int)(ASHEN_SYS_ABI_VERSION & 0xFFFFu),
           (unsigned int)s_ext_id);
    return 0;
}

int kmd_main_cleanup(void) {
    ipo_unregister_syscall(IPO_SYSCALL_ASHEN_NET_NUDGE);
    ipo_unregister_syscall(IPO_SYSCALL_ASHEN_SYSINFO);
    ipo_unregister_syscall(IPO_SYSCALL_ELAPSED_NS);
    ipo_unregister_syscall(IPO_SYSCALL_NANOS);

    if (s_ext_id != 0u) {
        ipo_ext_unregister(s_ext_id, 0u);
        s_ext_id = 0u;
    }

    driver_unregister_force("ashen_sys");
    printf("[ashen_sys.kmd] Unloaded cleanly.\n");
    return 0;
}

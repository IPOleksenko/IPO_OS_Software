#ifndef IPO_ASHEN_SYS_H
#define IPO_ASHEN_SYS_H

#include <stdint.h>

#define ASHEN_SYS_ABI_MAGIC   0x4153484Eu /* "ASHN" */
#define ASHEN_SYS_ABI_VERSION 0x00010000u /* 1.0 */

typedef struct {
    uint32_t magic;
    uint32_t abi_version;
    uint32_t struct_size;
    uint32_t cpu_count;
    uint64_t uptime_ns;
    uint32_t uptime_ms;
    uint32_t unix_epoch_sec;
    uint64_t total_ram_bytes;
    uint32_t kheap_total_bytes;
    uint32_t kheap_used_bytes;
    uint32_t kheap_alloc_bytes;
    uint32_t kheap_free_bytes;
    uint32_t irq0_count;
    uint32_t irq1_count;
    uint32_t irq12_count;
    uint32_t net_ipv4_up;
    uint32_t net_ipv6_up;
    uint32_t tick_count;
} ashen_sysinfo_t;

#ifdef _IPO_SYSCALL_H
static inline int ipo_ashen_sysinfo(ashen_sysinfo_t *out_info) {
    if (!out_info) return -1;
    uint32_t args[2] = { (uint32_t)(uintptr_t)out_info, (uint32_t)sizeof(*out_info) };
    return ipo_syscall(IPO_SYSCALL_ASHEN_SYSINFO, 2u, args);
}

static inline int ipo_ashen_net_nudge(void) {
    return ipo_syscall(IPO_SYSCALL_ASHEN_NET_NUDGE, 0u, (void *)0);
}
#endif

#endif /* IPO_ASHEN_SYS_H */

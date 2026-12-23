#include <stdbool.h>
#include <stdint.h>
#include <syscall.h>

/*
 * Userland 8/16/32-bit atomic helper implementations for -march=i386.
 * Uses hardware CMPXCHG/XADD on i486+ (detected via EFLAGS.AC) and falls
 * back to a Ring-3 XCHG spinlock on real i386 (where CLI/STI fault with #GP).
 */
static int8_t s_is_486 = -1;
static volatile uint32_t s_user_atomic32_lock = 0u;

static inline bool cpu_is_486_plus(void) {
    int8_t cached = s_is_486;
    if (cached >= 0) return cached != 0;
    uint32_t f1 = 0u, f2 = 0u;
    __asm__ volatile(
        "pushfl\n\t"
        "popl %0\n\t"
        "movl %0, %1\n\t"
        "xorl $0x00040000, %1\n\t"
        "pushl %1\n\t"
        "popfl\n\t"
        "pushfl\n\t"
        "popl %1\n\t"
        "pushl %0\n\t"
        "popfl"
        : "=&r"(f1), "=&r"(f2)
        :
        : "memory", "cc"
    );
    bool is486 = (((f1 ^ f2) & 0x00040000u) != 0u);
    s_is_486 = is486 ? 1 : 0;
    return is486;
}

static inline void user_atomic32_lock(void) {
    for (uint32_t spin = 0u; ; spin++) {
        uint32_t prev = 1u;
        __asm__ volatile("xchgl %0, %1"
                         : "+r"(prev), "+m"(s_user_atomic32_lock)
                         :
                         : "memory");
        if (prev == 0u) {
            break;
        }
        if ((spin & 63u) == 63u) {
            (void)ipo_syscall(IPO_SYSCALL_PROCESS_YIELD, 0u, (uint32_t *)0);
        } else {
            __asm__ volatile("nop" ::: "memory");
        }
    }
}

static inline void user_atomic32_unlock(void) {
    __asm__ volatile("movl $0, %0" : "=m"(s_user_atomic32_lock) :: "memory");
}

/* ---- Compare-and-exchange ---- */

bool __atomic_compare_exchange_4(volatile void *ptr, void *expected, uint32_t desired,
                                 bool weak, int success_mo, int failure_mo) {
    (void)weak; (void)success_mo; (void)failure_mo;
    volatile uint32_t *p = (volatile uint32_t *)ptr;
    uint32_t *exp = (uint32_t *)expected;
    if (cpu_is_486_plus()) {
        uint32_t old = *exp;
        uint8_t ok = 0u;
        __asm__ volatile(
            "lock cmpxchgl %3, %1\n\t"
            "sete %0"
            : "=q"(ok), "+m"(*p), "+a"(old)
            : "r"(desired)
            : "memory", "cc"
        );
        if (!ok) *exp = old;
        return ok != 0u;
    }
    user_atomic32_lock();
    uint32_t cur = *p;
    bool ok = (cur == *exp);
    if (ok) *p = desired;
    else *exp = cur;
    user_atomic32_unlock();
    return ok;
}

bool __atomic_compare_exchange_2(volatile void *ptr, void *expected, uint16_t desired,
                                 bool weak, int success_mo, int failure_mo) {
    (void)weak; (void)success_mo; (void)failure_mo;
    volatile uint16_t *p = (volatile uint16_t *)ptr;
    uint16_t *exp = (uint16_t *)expected;
    if (cpu_is_486_plus()) {
        uint16_t old = *exp;
        uint8_t ok = 0u;
        __asm__ volatile(
            "lock cmpxchgw %3, %1\n\t"
            "sete %0"
            : "=q"(ok), "+m"(*p), "+a"(old)
            : "r"(desired)
            : "memory", "cc"
        );
        if (!ok) *exp = old;
        return ok != 0u;
    }
    user_atomic32_lock();
    uint16_t cur = *p;
    bool ok = (cur == *exp);
    if (ok) *p = desired;
    else *exp = cur;
    user_atomic32_unlock();
    return ok;
}

bool __atomic_compare_exchange_1(volatile void *ptr, void *expected, uint8_t desired,
                                 bool weak, int success_mo, int failure_mo) {
    (void)weak; (void)success_mo; (void)failure_mo;
    volatile uint8_t *p = (volatile uint8_t *)ptr;
    uint8_t *exp = (uint8_t *)expected;
    if (cpu_is_486_plus()) {
        uint8_t old = *exp;
        uint8_t ok = 0u;
        __asm__ volatile(
            "lock cmpxchgb %3, %1\n\t"
            "sete %0"
            : "=q"(ok), "+m"(*p), "+a"(old)
            : "q"(desired)
            : "memory", "cc"
        );
        if (!ok) *exp = old;
        return ok != 0u;
    }
    user_atomic32_lock();
    uint8_t cur = *p;
    bool ok = (cur == *exp);
    if (ok) *p = desired;
    else *exp = cur;
    user_atomic32_unlock();
    return ok;
}

/* ---- Fetch-add / fetch-sub ---- */

uint32_t __atomic_fetch_add_4(volatile void *ptr, uint32_t val, int mo) {
    (void)mo;
    volatile uint32_t *p = (volatile uint32_t *)ptr;
    if (cpu_is_486_plus()) {
        uint32_t ret = val;
        __asm__ volatile("lock xaddl %0, %1" : "+r"(ret), "+m"(*p) : : "memory", "cc");
        return ret;
    }
    user_atomic32_lock();
    uint32_t old = *p;
    *p = old + val;
    user_atomic32_unlock();
    return old;
}

uint32_t __atomic_fetch_sub_4(volatile void *ptr, uint32_t val, int mo) {
    return __atomic_fetch_add_4(ptr, (uint32_t)(0u - val), mo);
}

uint16_t __atomic_fetch_add_2(volatile void *ptr, uint16_t val, int mo) {
    (void)mo;
    volatile uint16_t *p = (volatile uint16_t *)ptr;
    if (cpu_is_486_plus()) {
        uint16_t ret = val;
        __asm__ volatile("lock xaddw %0, %1" : "+r"(ret), "+m"(*p) : : "memory", "cc");
        return ret;
    }
    user_atomic32_lock();
    uint16_t old = *p;
    *p = (uint16_t)(old + val);
    user_atomic32_unlock();
    return old;
}

uint16_t __atomic_fetch_sub_2(volatile void *ptr, uint16_t val, int mo) {
    return __atomic_fetch_add_2(ptr, (uint16_t)(0u - val), mo);
}

uint8_t __atomic_fetch_add_1(volatile void *ptr, uint8_t val, int mo) {
    (void)mo;
    volatile uint8_t *p = (volatile uint8_t *)ptr;
    if (cpu_is_486_plus()) {
        uint8_t ret = val;
        __asm__ volatile("lock xaddb %0, %1" : "+q"(ret), "+m"(*p) : : "memory", "cc");
        return ret;
    }
    user_atomic32_lock();
    uint8_t old = *p;
    *p = (uint8_t)(old + val);
    user_atomic32_unlock();
    return old;
}

uint8_t __atomic_fetch_sub_1(volatile void *ptr, uint8_t val, int mo) {
    return __atomic_fetch_add_1(ptr, (uint8_t)(0u - val), mo);
}

/* ---- Fetch-and / or / xor ---- */

#define DEF_USER_ATOMIC_BITOP(name, sz, type, op) \
type __atomic_fetch_##name##_##sz(volatile void *ptr, type val, int mo) { \
    (void)mo; \
    volatile type *p = (volatile type *)ptr; \
    if (cpu_is_486_plus()) { \
        type cur = *p; \
        for (;;) { \
            type desired = (type)(cur op val); \
            if (__atomic_compare_exchange_##sz(p, &cur, desired, false, 0, 0)) { \
                return cur; \
            } \
        } \
    } \
    user_atomic32_lock(); \
    type old = *p; \
    *p = (type)(old op val); \
    user_atomic32_unlock(); \
    return old; \
}

DEF_USER_ATOMIC_BITOP(and, 4, uint32_t, &)
DEF_USER_ATOMIC_BITOP(or,  4, uint32_t, |)
DEF_USER_ATOMIC_BITOP(xor, 4, uint32_t, ^)
DEF_USER_ATOMIC_BITOP(and, 2, uint16_t, &)
DEF_USER_ATOMIC_BITOP(or,  2, uint16_t, |)
DEF_USER_ATOMIC_BITOP(xor, 2, uint16_t, ^)
DEF_USER_ATOMIC_BITOP(and, 1, uint8_t,  &)
DEF_USER_ATOMIC_BITOP(or,  1, uint8_t,  |)
DEF_USER_ATOMIC_BITOP(xor, 1, uint8_t,  ^)

/* ---- Exchange ---- */

uint32_t __atomic_exchange_4(volatile void *ptr, uint32_t val, int mo) {
    (void)mo;
    volatile uint32_t *p = (volatile uint32_t *)ptr;
    __asm__ volatile("xchgl %0, %1" : "+r"(val), "+m"(*p) : : "memory");
    return val;
}

uint16_t __atomic_exchange_2(volatile void *ptr, uint16_t val, int mo) {
    (void)mo;
    volatile uint16_t *p = (volatile uint16_t *)ptr;
    __asm__ volatile("xchgw %0, %1" : "+r"(val), "+m"(*p) : : "memory");
    return val;
}

uint8_t __atomic_exchange_1(volatile void *ptr, uint8_t val, int mo) {
    (void)mo;
    volatile uint8_t *p = (volatile uint8_t *)ptr;
    __asm__ volatile("xchgb %0, %1" : "+q"(val), "+m"(*p) : : "memory");
    return val;
}

/* ---- Legacy atomic built-in helpers ---- */

uint32_t __sync_fetch_and_add_4(volatile void *p, uint32_t v) { return __atomic_fetch_add_4(p, v, 0); }
uint32_t __sync_fetch_and_sub_4(volatile void *p, uint32_t v) { return __atomic_fetch_sub_4(p, v, 0); }
uint32_t __sync_add_and_fetch_4(volatile void *p, uint32_t v) { return __atomic_fetch_add_4(p, v, 0) + v; }
uint32_t __sync_sub_and_fetch_4(volatile void *p, uint32_t v) { return __atomic_fetch_sub_4(p, v, 0) - v; }
uint32_t __sync_fetch_and_or_4(volatile void *p, uint32_t v)  { return __atomic_fetch_or_4(p, v, 0); }
uint32_t __sync_fetch_and_and_4(volatile void *p, uint32_t v) { return __atomic_fetch_and_4(p, v, 0); }
uint32_t __sync_fetch_and_xor_4(volatile void *p, uint32_t v) { return __atomic_fetch_xor_4(p, v, 0); }
uint32_t __sync_val_compare_and_swap_4(volatile void *p, uint32_t o, uint32_t n) {
    (void)__atomic_compare_exchange_4(p, &o, n, false, 0, 0);
    return o;
}
bool __sync_bool_compare_and_swap_4(volatile void *p, uint32_t o, uint32_t n) {
    return __atomic_compare_exchange_4(p, &o, n, false, 0, 0);
}
uint32_t __sync_lock_test_and_set_4(volatile void *p, uint32_t v) { return __atomic_exchange_4(p, v, 0); }
uint8_t  __sync_lock_test_and_set_1(volatile void *p, uint8_t v)  { return __atomic_exchange_1(p, v, 0); }

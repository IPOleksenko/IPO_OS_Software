#include <stdbool.h>
#include <stdint.h>

/*
 * Userland 64-bit atomic libcall fallbacks for 32-bit targets built with
 * -march=i486 (without CMPXCHG8B). Uses a user-space test-and-set spinlock.
 */
static volatile uint32_t s_user_atomic64_lock = 0u;

static inline void user_atomic64_lock(void) {
    for (;;) {
        uint32_t prev = 1u;
        __asm__ volatile("xchgl %0, %1"
                         : "+r"(prev), "+m"(s_user_atomic64_lock)
                         :
                         : "memory");
        if (prev == 0u) {
            break;
        }
        __asm__ volatile("nop" ::: "memory");
    }
}

static inline void user_atomic64_unlock(void) {
    __asm__ volatile("movl $0, %0" : "=m"(s_user_atomic64_lock) :: "memory");
}

typedef enum {
    UA64_ADD,
    UA64_SUB,
    UA64_OR,
    UA64_AND,
    UA64_XOR,
    UA64_XCHG
} ua64_op_t;

static uint64_t ua64_rmw(volatile void *ptr, uint64_t val, ua64_op_t op) {
    user_atomic64_lock();
    volatile uint64_t *p = (volatile uint64_t *)ptr;
    uint64_t old = *p;
    uint64_t next = old;
    switch (op) {
        case UA64_ADD:  next = old + val; break;
        case UA64_SUB:  next = old - val; break;
        case UA64_OR:   next = old | val; break;
        case UA64_AND:  next = old & val; break;
        case UA64_XOR:  next = old ^ val; break;
        case UA64_XCHG: next = val; break;
    }
    *p = next;
    user_atomic64_unlock();
    return old;
}

uint64_t __atomic_load_8(const volatile void *ptr, int memorder) {
    (void)memorder;
    user_atomic64_lock();
    uint64_t v = *(const volatile uint64_t *)ptr;
    user_atomic64_unlock();
    return v;
}

void __atomic_store_8(volatile void *ptr, uint64_t val, int memorder) {
    (void)memorder;
    user_atomic64_lock();
    *(volatile uint64_t *)ptr = val;
    user_atomic64_unlock();
}

uint64_t __atomic_exchange_8(volatile void *ptr, uint64_t val, int memorder) {
    (void)memorder;
    return ua64_rmw(ptr, val, UA64_XCHG);
}

bool __atomic_compare_exchange_8(volatile void *ptr, void *expected, uint64_t desired,
                                 bool weak, int success_memorder, int failure_memorder) {
    (void)weak;
    (void)success_memorder;
    (void)failure_memorder;
    user_atomic64_lock();
    volatile uint64_t *p = (volatile uint64_t *)ptr;
    uint64_t *exp = (uint64_t *)expected;
    uint64_t cur = *p;
    bool ok = (cur == *exp);
    if (ok) {
        *p = desired;
    } else {
        *exp = cur;
    }
    user_atomic64_unlock();
    return ok;
}

uint64_t __atomic_fetch_add_8(volatile void *ptr, uint64_t val, int memorder) {
    (void)memorder;
    return ua64_rmw(ptr, val, UA64_ADD);
}

uint64_t __atomic_fetch_sub_8(volatile void *ptr, uint64_t val, int memorder) {
    (void)memorder;
    return ua64_rmw(ptr, val, UA64_SUB);
}

uint64_t __atomic_fetch_or_8(volatile void *ptr, uint64_t val, int memorder) {
    (void)memorder;
    return ua64_rmw(ptr, val, UA64_OR);
}

uint64_t __atomic_fetch_and_8(volatile void *ptr, uint64_t val, int memorder) {
    (void)memorder;
    return ua64_rmw(ptr, val, UA64_AND);
}

uint64_t __atomic_fetch_xor_8(volatile void *ptr, uint64_t val, int memorder) {
    (void)memorder;
    return ua64_rmw(ptr, val, UA64_XOR);
}

uint64_t __sync_fetch_and_add_8(volatile void *ptr, uint64_t val) {
    return ua64_rmw(ptr, val, UA64_ADD);
}

uint64_t __sync_fetch_and_sub_8(volatile void *ptr, uint64_t val) {
    return ua64_rmw(ptr, val, UA64_SUB);
}

uint64_t __sync_fetch_and_or_8(volatile void *ptr, uint64_t val) {
    return ua64_rmw(ptr, val, UA64_OR);
}

uint64_t __sync_fetch_and_and_8(volatile void *ptr, uint64_t val) {
    return ua64_rmw(ptr, val, UA64_AND);
}

uint64_t __sync_val_compare_and_swap_8(volatile void *ptr, uint64_t oldval, uint64_t newval) {
    uint64_t exp = oldval;
    __atomic_compare_exchange_8(ptr, &exp, newval, false, 0, 0);
    return exp;
}

bool __sync_bool_compare_and_swap_8(volatile void *ptr, uint64_t oldval, uint64_t newval) {
    uint64_t exp = oldval;
    return __atomic_compare_exchange_8(ptr, &exp, newval, false, 0, 0);
}

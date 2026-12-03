#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>

extern int raw_syscall(uint32_t num, uint32_t argc, uint32_t *argv);

#define SYS_PRINT               0x1001u
#define SYS_FS_OPEN             0x1011u
#define SYS_FS_READ             0x1012u
#define SYS_FS_CLOSE            0x1018u
#define SYS_SBRK                0x1045u
#define SYS_MMAP                0x1206u
#define SYS_POSIX_ENTER64       0x2100u

#define LOADER_PROT_RWX         7u
#define LOADER_MAP_ANON_PRIV    0x22u
#define LOADER_MAP_FIXED_PRIV   0x32u

#define ET_EXEC 2
#define ET_DYN  3
#define EM_X86_64 62
#define PT_LOAD 1
#define PT_INTERP 3
#define PT_PHDR 6

#define AT_NULL   0
#define AT_PHDR   3
#define AT_PHENT  4
#define AT_PHNUM  5
#define AT_PAGESZ 6
#define AT_BASE   7
#define AT_ENTRY  9
#define AT_UID    11
#define AT_EUID   12
#define AT_GID    13
#define AT_EGID   14
#define AT_SECURE 23
#define AT_RANDOM 25
#define AT_EXECFN 31

typedef struct __attribute__((packed)) {
    uint8_t  e_ident[16];
    uint16_t e_type;
    uint16_t e_machine;
    uint32_t e_version;
    uint64_t e_entry;
    uint64_t e_phoff;
    uint64_t e_shoff;
    uint32_t e_flags;
    uint16_t e_ehsize;
    uint16_t e_phentsize;
    uint16_t e_phnum;
    uint16_t e_shentsize;
    uint16_t e_shnum;
    uint16_t e_shstrndx;
} Elf64_Ehdr;

typedef struct __attribute__((packed)) {
    uint32_t p_type;
    uint32_t p_flags;
    uint64_t p_offset;
    uint64_t p_vaddr;
    uint64_t p_paddr;
    uint64_t p_filesz;
    uint64_t p_memsz;
    uint64_t p_align;
} Elf64_Phdr;

static void print_str(const char *s) {
    uint32_t args[1] = { (uint32_t)(uintptr_t)s };
    raw_syscall(SYS_PRINT, 1u, args);
}

static size_t s_len(const char *s) {
    size_t n = 0;
    while (s && s[n]) n++;
    return n;
}

static void mem_zero(void *dst, size_t n) {
    uint8_t *p = (uint8_t *)dst;
    for (size_t i = 0; i < n; i++) p[i] = 0;
}

static void mem_copy(void *dst, const void *src, size_t n) {
    uint8_t *d = (uint8_t *)dst;
    const uint8_t *s = (const uint8_t *)src;
    for (size_t i = 0; i < n; i++) d[i] = s[i];
}

static int sys_open(const char *path) {
    uint32_t args[1] = { (uint32_t)(uintptr_t)path };
    return raw_syscall(SYS_FS_OPEN, 1u, args);
}

static int sys_close(int fd) {
    uint32_t args[1] = { (uint32_t)fd };
    return raw_syscall(SYS_FS_CLOSE, 1u, args);
}

static int sys_read(int fd, void *buf, uint32_t count, uint32_t offset) {
    uint32_t args[4] = { (uint32_t)fd, (uint32_t)(uintptr_t)buf, count, offset };
    return raw_syscall(SYS_FS_READ, 4u, args);
}

static uint32_t sys_mmap(uint32_t hint, uint32_t len, uint32_t flags) {
    uint32_t args[4] = { hint, len, LOADER_PROT_RWX, flags };
    return (uint32_t)raw_syscall(SYS_MMAP, 4u, args);
}

static void *sbrk_alloc(size_t sz) {
    uint32_t args[1] = { (uint32_t)((sz + 15u) & ~15u) };
    int r = raw_syscall(SYS_SBRK, 1u, args);
    return (r == -1 || r == 0) ? NULL : (void *)(uintptr_t)r;
}

typedef struct {
    uint32_t base;
    uint32_t entry;
    uint32_t phdr_vaddr;
    uint16_t phent;
    uint16_t phnum;
    char     interp[256];
    bool     has_interp;
} loaded_elf64_t;

static bool load_elf64_file(const char *path, uint32_t dyn_base_hint, loaded_elf64_t *out) {
    mem_zero(out, sizeof(*out));
    int fd = sys_open(path);
    if (fd < 0) {
        print_str("[elf64] Failed to open file\n");
        return false;
    }

    Elf64_Ehdr eh;
    if (sys_read(fd, &eh, sizeof(eh), 0u) != (int)sizeof(eh)) {
        sys_close(fd);
        return false;
    }
    if (eh.e_ident[0] != 0x7Fu || eh.e_ident[1] != 'E' || eh.e_ident[2] != 'L' ||
        eh.e_ident[3] != 'F' || eh.e_ident[4] != 2u || eh.e_machine != EM_X86_64) {
        print_str("[elf64] Not a valid x86_64 ELF64\n");
        sys_close(fd);
        return false;
    }

    uint32_t ph_bytes = (uint32_t)eh.e_phnum * (uint32_t)eh.e_phentsize;
    Elf64_Phdr *phdrs = (Elf64_Phdr *)sbrk_alloc(ph_bytes);
    if (!phdrs || sys_read(fd, phdrs, ph_bytes, (uint32_t)eh.e_phoff) != (int)ph_bytes) {
        sys_close(fd);
        return false;
    }

    uint64_t min_va = ~0ULL, max_va = 0ULL;
    for (uint16_t i = 0; i < eh.e_phnum; i++) {
        Elf64_Phdr *ph = (Elf64_Phdr *)((uint8_t *)phdrs + i * eh.e_phentsize);
        if (ph->p_type == PT_LOAD && ph->p_memsz > 0) {
            if (ph->p_vaddr < min_va) min_va = ph->p_vaddr;
            if (ph->p_vaddr + ph->p_memsz > max_va) max_va = ph->p_vaddr + ph->p_memsz;
        } else if (ph->p_type == PT_INTERP && ph->p_filesz > 0 && ph->p_filesz < 255) {
            sys_read(fd, out->interp, (uint32_t)ph->p_filesz, (uint32_t)ph->p_offset);
            out->interp[ph->p_filesz] = '\0';
            out->has_interp = true;
        }
    }

    uint32_t map_start = (uint32_t)(min_va & ~4095ULL);
    uint32_t map_end = (uint32_t)((max_va + 4095ULL) & ~4095ULL);
    uint32_t span = map_end - map_start;
    uint32_t bias = 0u;

    if (eh.e_type == ET_DYN) {
        uint32_t base = sys_mmap(dyn_base_hint, span, LOADER_MAP_ANON_PRIV);
        if (base == 0xFFFFFFFFu || base == 0u) {
            sys_close(fd);
            return false;
        }
        bias = base - map_start;
        out->base = base;
    } else {
        uint32_t base = sys_mmap(map_start, span, LOADER_MAP_FIXED_PRIV);
        if (base != map_start) {
            sys_close(fd);
            return false;
        }
        out->base = map_start;
    }

    for (uint16_t i = 0; i < eh.e_phnum; i++) {
        Elf64_Phdr *ph = (Elf64_Phdr *)((uint8_t *)phdrs + i * eh.e_phentsize);
        if (ph->p_type != PT_LOAD || ph->p_memsz == 0) continue;
        uint32_t dst = bias + (uint32_t)ph->p_vaddr;
        mem_zero((void *)(uintptr_t)dst, (size_t)ph->p_memsz);
        if (ph->p_filesz > 0) {
            uint32_t rem = (uint32_t)ph->p_filesz;
            uint32_t foff = (uint32_t)ph->p_offset;
            uint32_t d = dst;
            while (rem > 0) {
                uint32_t chunk = (rem > 65536u) ? 65536u : rem;
                int r = sys_read(fd, (void *)(uintptr_t)d, chunk, foff);
                if (r <= 0) break;
                d += (uint32_t)r;
                foff += (uint32_t)r;
                rem -= (uint32_t)r;
            }
        }
        if (ph->p_offset <= eh.e_phoff && eh.e_phoff < ph->p_offset + ph->p_filesz) {
            out->phdr_vaddr = dst + (uint32_t)(eh.e_phoff - ph->p_offset);
        }
    }

    if (out->phdr_vaddr == 0u) out->phdr_vaddr = out->base + (uint32_t)eh.e_phoff;
    out->entry = bias + (uint32_t)eh.e_entry;
    out->phent = eh.e_phentsize;
    out->phnum = eh.e_phnum;
    sys_close(fd);
    return true;
}

int loader64_main(int argc, char **argv) {
    if (argc < 2 || !argv || !argv[1]) {
        print_str("Usage: elf64_loader <elf64_path> [args...]\n");
        return 1;
    }

    const char *prog_path = argv[1];
    int prog_argc = argc - 1;
    char **prog_argv = &argv[1];

    loaded_elf64_t main_elf;
    if (!load_elf64_file(prog_path, 0x40000000u, &main_elf)) {
        print_str("[elf64] Failed to load ELF64 executable\n");
        return 1;
    }

    uint32_t entry_rip = main_elf.entry;
    uint32_t interp_base = 0u;
    if (main_elf.has_interp) {
        loaded_elf64_t interp_elf;
        if (!load_elf64_file(main_elf.interp, 0x60000000u, &interp_elf)) {
            print_str("[elf64] Failed to load dynamic interpreter\n");
            return 1;
        }
        entry_rip = interp_elf.entry;
        interp_base = interp_elf.base;
    }

    /* Allocate 2 MiB 64-bit user stack */
    const uint32_t stack_sz = 2u * 1024u * 1024u;
    uint32_t stack_base = sys_mmap(0u, stack_sz, LOADER_MAP_ANON_PRIV);
    if (stack_base == 0xFFFFFFFFu || stack_base == 0u) {
        print_str("[elf64] Failed to allocate 64-bit stack\n");
        return 1;
    }
    uint32_t sp = stack_base + stack_sz;

    /* Push strings + 16 random bytes onto top of stack */
    sp -= 16u;
    uint32_t rand_ptr = sp;
    uint8_t *rp = (uint8_t *)(uintptr_t)rand_ptr;
    for (int i = 0; i < 16; i++) rp[i] = (uint8_t)(0xA5 ^ (i * 17));

    char ld_lib_env[384];
    {
        const char *pfx = "LD_LIBRARY_PATH=";
        const char *sfx = "/applications/ff:/usr/lib:/lib";
        size_t pfx_len = s_len(pfx);
        size_t sfx_len = s_len(sfx);
        const char *slash = NULL;
        for (const char *q = prog_path; q && *q; q++) {
            if (*q == '/') slash = q;
        }
        size_t dir_len = (slash && slash > prog_path) ? (size_t)(slash - prog_path) : 0u;
        size_t pos = 0u;
        mem_copy(ld_lib_env + pos, pfx, pfx_len);
        pos += pfx_len;
        if (dir_len > 0u && pos + dir_len + 1u + sfx_len + 1u < sizeof(ld_lib_env)) {
            mem_copy(ld_lib_env + pos, prog_path, dir_len);
            pos += dir_len;
            ld_lib_env[pos++] = ':';
        }
        mem_copy(ld_lib_env + pos, sfx, sfx_len + 1u);
    }

    const char *envs[5] = {
        "PATH=/bin:/applications:/usr/bin",
        "HOME=/",
        "TMPDIR=/tmp",
        "DISPLAY=:0",
        ld_lib_env
    };
    uint64_t env_ptrs[5];
    for (int i = 4; i >= 0; i--) {
        size_t l = s_len(envs[i]) + 1u;
        sp -= (uint32_t)l;
        mem_copy((void *)(uintptr_t)sp, envs[i], l);
        env_ptrs[i] = (uint64_t)sp;
    }

    uint64_t *arg_ptrs = (uint64_t *)sbrk_alloc((size_t)prog_argc * sizeof(uint64_t));
    for (int i = prog_argc - 1; i >= 0; i--) {
        size_t l = s_len(prog_argv[i]) + 1u;
        sp -= (uint32_t)l;
        mem_copy((void *)(uintptr_t)sp, prog_argv[i], l);
        arg_ptrs[i] = (uint64_t)sp;
    }

    sp &= ~15u;

    /* Build auxv + envp + argv + argc (16-byte aligned at RSP) */
    uint64_t auxv[] = {
        AT_PHDR,   (uint64_t)main_elf.phdr_vaddr,
        AT_PHENT,  (uint64_t)main_elf.phent,
        AT_PHNUM,  (uint64_t)main_elf.phnum,
        AT_PAGESZ, 4096ULL,
        AT_BASE,   (uint64_t)interp_base,
        AT_ENTRY,  (uint64_t)main_elf.entry,
        AT_UID,    0ULL,
        AT_EUID,   0ULL,
        AT_GID,    0ULL,
        AT_EGID,   0ULL,
        AT_SECURE, 0ULL,
        AT_RANDOM, (uint64_t)rand_ptr,
        AT_EXECFN, arg_ptrs[0],
        AT_NULL,   0ULL
    };
    size_t aux_qwords = sizeof(auxv) / sizeof(uint64_t);
    size_t total_qwords = 1u + (size_t)prog_argc + 1u + 5u + 1u + aux_qwords;
    if (total_qwords & 1u) sp -= 8u; /* ensure 16-byte alignment at RSP */

    sp -= (uint32_t)(total_qwords * 8u);
    uint64_t *stk = (uint64_t *)(uintptr_t)sp;
    size_t k = 0;
    stk[k++] = (uint64_t)prog_argc;
    for (int i = 0; i < prog_argc; i++) stk[k++] = arg_ptrs[i];
    stk[k++] = 0ULL;
    for (int i = 0; i < 5; i++) stk[k++] = env_ptrs[i];
    stk[k++] = 0ULL;
    for (size_t i = 0; i < aux_qwords; i++) stk[k++] = auxv[i];

    uint32_t enter_args[4] = {
        entry_rip,
        sp,
        0u,
        (uint32_t)(uintptr_t)prog_path
    };
    return raw_syscall(SYS_POSIX_ENTER64, 4u, enter_args);
}

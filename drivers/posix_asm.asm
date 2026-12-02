; =============================================================================
; posix_asm.asm - 64-bit Long Mode syscall, IRQ wrapper & entry stubs for posix.kmd
; =============================================================================

section .text

extern posix_syscall_dispatch
extern posix_ensure_cpu_init
extern posix_hi_kstacks

global posix_syscall64_entry
global posix_enter_longmode64
global posix_exit_longmode64
global posix_thread_trampoline
global posix_irq64_stub_table
global posix_read_cr3
global posix_read_msr
global posix_write_msr
global posix_read_idtr_base
global posix_read_gdtr_base
global posix_read_tr
global posix_call_with_stack32

; -----------------------------------------------------------------------------
; uint64_t posix_read_cr3(void)
; -----------------------------------------------------------------------------
[BITS 32]
posix_read_cr3:
    mov eax, cr3
    xor edx, edx
    ret

; -----------------------------------------------------------------------------
; uint64_t posix_read_msr(uint32_t msr)
; -----------------------------------------------------------------------------
[BITS 32]
posix_read_msr:
    mov ecx, [esp + 4]
    rdmsr
    ret

; -----------------------------------------------------------------------------
; void posix_write_msr(uint32_t msr, uint64_t val)
; -----------------------------------------------------------------------------
[BITS 32]
posix_write_msr:
    mov ecx, [esp + 4]
    mov eax, [esp + 8]
    mov edx, [esp + 12]
    wrmsr
    ret

; -----------------------------------------------------------------------------
; uint32_t posix_read_idtr_base(void)
; -----------------------------------------------------------------------------
[BITS 32]
posix_read_idtr_base:
    sub esp, 12
    sidt [esp]
    mov eax, [esp + 2]
    add esp, 12
    ret

[BITS 32]
posix_read_gdtr_base:
    sub esp, 12
    sgdt [esp]
    mov eax, [esp + 2]
    add esp, 12
    ret

[BITS 32]
posix_read_tr:
    xor eax, eax
    str ax
    ret

global posix_call_with_stack32
[BITS 32]
posix_call_with_stack32:
    push ebp
    mov ebp, esp
    mov ecx, [ebp + 8]
    mov eax, [ebp + 12]
    mov edx, [ebp + 16]
    and ecx, -16
    mov esp, ecx
    push edx
    call eax
    mov esp, ebp
    pop ebp
    ret

; -----------------------------------------------------------------------------
; int posix_enter_longmode64(uint32_t entry_rip, uint32_t user_rsp, uint32_t fs_base, uint32_t *out_esp32)
; Transitions current thread from CS=0x08 (32-bit compat) to CS=0x38 (64-bit).
; Returns exit_code when posix_exit_longmode64(esp32, code) is called.
; -----------------------------------------------------------------------------
[BITS 32]
posix_enter_longmode64:
    push ebp
    mov ebp, esp
    push ebx
    push esi
    push edi

    mov eax, [ebp + 20]     ; out_esp32
    test eax, eax
    jz .no_save_esp
    mov [eax], esp
.no_save_esp:
    mov edi, [ebp + 8]      ; entry_rip
    mov esi, [ebp + 12]     ; user_rsp
    mov ebx, [ebp + 16]     ; fs_base
    jmp 0x38:.lm64
[BITS 64]
.lm64:
    mov ax, 0x10
    mov ds, ax
    mov es, ax
    mov ss, ax
    xor eax, eax
    mov fs, ax

    ; Set MSR_FS_BASE (0xC0000100)
    mov ecx, 0xC0000100
    mov eax, ebx
    xor edx, edx
    wrmsr

    ; Switch to user 64-bit stack (16-byte aligned, [rsp] = argc for Linux ABI)
    mov rsp, rsi
    xor rax, rax
    xor rbx, rbx
    xor rcx, rcx
    xor rdx, rdx
    xor rsi, rsi
    xor rbp, rbp
    xor r8, r8
    xor r9, r9
    xor r10, r10
    xor r11, r11
    xor r12, r12
    xor r13, r13
    xor r14, r14
    xor r15, r15
    sti
    jmp rdi

[BITS 32]
posix_exit_longmode64:
    mov ecx, [esp + 4]      ; saved esp32
    mov eax, [esp + 8]      ; exit_code
    mov esp, ecx
    pop edi
    pop esi
    pop ebx
    pop ebp
    ret

; -----------------------------------------------------------------------------
; void *posix_thread_trampoline(void *boot_info)
; Boot struct: [0]=rip, [8]=rsp, [16]=fs_base, [24]=rbx, [32]=rbp, [40]=r12,
;              [48]=r13, [56]=r14, [64]=r15, [72]=rflags, [80]=r8, [88]=r9,
;              [96]=r10, [104]=rdx, [112]=rsi, [120]=rdi
; -----------------------------------------------------------------------------
[BITS 32]
posix_thread_trampoline:
    call posix_ensure_cpu_init
    mov eax, [esp + 4]
    jmp 0x38:.th64
[BITS 64]
.th64:
    mov rbx, rax
    mov ax, 0x10
    mov ds, ax
    mov es, ax
    mov ss, ax
    xor eax, eax
    mov fs, ax

    mov ecx, 0xC0000100
    mov eax, [rbx + 16]
    mov edx, [rbx + 20]
    wrmsr

    mov rsp, [rbx + 8]
    push qword [rbx + 72]   ; rflags
    popfq
    mov rcx, [rbx + 0]      ; child rip -> rcx
    mov r8,  [rbx + 80]
    mov r9,  [rbx + 88]
    mov r10, [rbx + 96]
    mov rdx, [rbx + 104]
    mov rsi, [rbx + 112]
    mov rdi, [rbx + 120]
    mov rbp, [rbx + 32]
    mov r12, [rbx + 40]
    mov r13, [rbx + 48]
    mov r14, [rbx + 56]
    mov r15, [rbx + 64]
    mov rbx, [rbx + 24]
    xor rax, rax            ; clone returns 0 in child
    sti
    jmp rcx

; -----------------------------------------------------------------------------
; posix_syscall64_entry (IA32_LSTAR target, CS=0x38)
; On entry: RCX = user RIP, R11 = user RFLAGS, RSP = user RSP
;           RAX = syscall number, RDI, RSI, RDX, R10, R8, R9 = args
; -----------------------------------------------------------------------------
[BITS 64]
posix_syscall64_entry:
    cli
    push qword 0x10         ; ss
    push qword 0            ; rsp placeholder
    push r11                ; rflags
    push qword 0x38         ; cs
    push rcx                ; rip
    push rax
    lea rax, [rsp + 48]
    mov [rsp + 32], rax
    mov rax, [rsp]
    add rsp, 8

    push rax
    push rbx
    push rcx
    push rdx
    push rsi
    push rdi
    push rbp
    push r8
    push r9
    push r10
    push r11
    push r12
    push r13
    push r14
    push r15

    ; Save MSR_FS_BASE (0xC0000100) at [rsp - 8] (part of posix_regs64_t)
    mov ecx, 0xC0000100
    rdmsr
    shl rdx, 32
    or rax, rdx
    push rax

    mov rax, rsp
    shr rax, 32
    test eax, eax
    jz .sys_rsp_ok

    ; User RSP >= 4 GiB: relocate 168-byte posix_regs64_t onto per-thread < 4 GiB kstack.
    mov rax, [rsp]
    call posix_lookup_hi_kstack
    test rax, rax
    jz .sys_rsp_ok
    mov rsi, rsp
    lea rdi, [rax - 168]
    mov ecx, 21
    cld
    rep movsq
    lea rsp, [rax - 168]

.sys_rsp_ok:
    mov rbp, rsp            ; rbp = posix_regs64_t * (RSP < 4GB)
    and rsp, -16
    sub rsp, 16
    sti
    jmp far dword [rel .sys_ptr32]
align 4
.sys_ptr32:
    dd .sys_in32
    dw 0x08

[BITS 32]
.sys_in32:
    mov ax, 0x10
    mov ds, ax
    mov es, ax
    push ebp
    call posix_syscall_dispatch
    add esp, 4
    jmp 0x38:.sys_out64

[BITS 64]
.sys_out64:
    cli
    mov rsp, rbp
    pop rax                 ; restore MSR_FS_BASE (possibly updated by arch_prctl)
    mov rdx, rax
    shr rdx, 32
    mov ecx, 0xC0000100
    wrmsr
    pop r15
    pop r14
    pop r13
    pop r12
    pop r11
    pop r10
    pop r9
    pop r8
    pop rbp
    pop rdi
    pop rsi
    pop rdx
    pop rcx
    pop rbx
    pop rax
    iretq

; -----------------------------------------------------------------------------
; Input: RAX = fs_base, IF = 0
; Output: RAX = 32-bit zero-extended kstack_top (or 0 if not registered)
; Clobbers: RBX, RCX, RDX, R8
; -----------------------------------------------------------------------------
[BITS 64]
posix_lookup_hi_kstack:
    mov r8, cr3
    and r8, -4096
    lea rbx, [rel posix_hi_kstacks]
    mov ecx, 256
.lhk_loop:
    cmp [rbx + 0], rax
    jne .lhk_next
    cmp [rbx + 24], r8
    jne .lhk_next
    mov eax, [rbx + 8]
    ret
.lhk_next:
    add rbx, 32
    dec ecx
    jnz .lhk_loop
    xor eax, eax
    ret

[BITS 64]
posix_irq64_hi_common:
    ; On IST3: [rsp+0]=irq_idx, [rsp+8]=rbx, [rsp+16]=rax, [rsp+24]=RIP,
    ;          [rsp+32]=CS(0x38), [rsp+40]=RFLAGS, [rsp+48]=OLD_RSP, [rsp+56]=OLD_SS
    push rcx
    push rdx
    push r8
    ; Shifted by +24: +0=r8, +8=rdx, +16=rcx, +24=irq_idx, +32=rbx, +40=rax,
    ;                 +48=RIP, +56=CS, +64=RFLAGS, +72=OLD_RSP, +80=OLD_SS
    mov ecx, 0xC0000100
    rdmsr
    shl rdx, 32
    or rax, rdx
    call posix_lookup_hi_kstack
    test rax, rax
    jnz .hi_have_kstack
    mov rax, [rsp + 72]
    sub rax, 128
.hi_have_kstack:
    mov rdx, rsp
    sub rax, 80
    mov rbx, [rdx + 80]
    mov [rax + 72], rbx
    mov rbx, [rdx + 72]
    mov [rax + 64], rbx
    mov rbx, [rdx + 64]
    mov [rax + 56], rbx
    mov rbx, [rdx + 56]
    mov [rax + 48], rbx
    mov rbx, [rdx + 48]
    mov [rax + 40], rbx
    mov rbx, [rdx + 24]
    mov [rax + 32], rbx
    mov rbx, [rdx + 40]
    mov [rax + 24], rbx
    mov rbx, [rdx + 32]
    mov [rax + 16], rbx
    mov rbx, [rdx + 16]
    mov [rax + 8], rbx
    mov rbx, [rdx + 8]
    mov [rax + 0], rbx
    mov r8, [rdx + 0]
    mov rsp, rax
    pop rdx
    pop rcx
    pop rbx
    pop rax
    jmp near posix_irq64_common

; -----------------------------------------------------------------------------
; 64-bit IRQ wrapper stubs (vectors 0x20..0x2F, index 0..15)
; Preserves all 16 64-bit GPRs + MSR_FS_BASE when interrupting CS=0x38.
; -----------------------------------------------------------------------------
%macro POSIX_IRQ64_STUB 1
[BITS 64]
posix_irq64_stub_%1:
    push rax
    push rbx
    ; CPU entered via TSS64.IST3: [rsp+0]=rbx, [rsp+8]=rax, [rsp+16]=RIP, [rsp+24]=CS, [rsp+32]=RFLAGS, [rsp+40]=OLD_RSP, [rsp+48]=OLD_SS
    mov rax, [rsp + 40]             ; OLD_RSP
    cmp qword [rsp + 24], 0x38      ; interrupted 64-bit code?
    jne .copy32_%1
    cmp dword [rsp + 44], 0         ; OLD_RSP >= 4 GiB?
    je .redzone_%1
    push qword %1
    jmp near posix_irq64_hi_common
.redzone_%1:
    sub rax, 128                    ; preserve 128-byte x86_64 Red Zone!
.copy32_%1:
    sub rax, 40
    mov rbx, [rsp + 48]             ; OLD_SS
    mov [rax + 32], rbx
    mov rbx, [rsp + 40]             ; original OLD_RSP
    mov [rax + 24], rbx
    mov rbx, [rsp + 32]             ; RFLAGS
    mov [rax + 16], rbx
    mov rbx, [rsp + 24]             ; CS
    mov [rax + 8], rbx
    mov rbx, [rsp + 16]             ; RIP
    mov [rax + 0], rbx
    mov rbx, [rsp + 8]              ; saved RAX
    mov [rax - 8], rbx
    mov rbx, [rsp + 0]              ; saved RBX
    mov [rax - 16], rbx
    lea rsp, [rax - 16]
    pop rbx
    pop rax
    cmp qword [rsp + 8], 0x38
    je .from64_%1
    jmp qword [rel posix_orig_irq_handlers + %1 * 8]
.from64_%1:
    push qword %1
    jmp near posix_irq64_common
%endmacro

%assign i 0
%rep 17
    POSIX_IRQ64_STUB i
%assign i i+1
%endrep

[BITS 64]
posix_irq64_common:
    ; Stack at entry: [rsp]=irq_idx, [rsp+8]=rip, [rsp+16]=cs(0x38), [rsp+24]=rflags, [rsp+32]=rsp, [rsp+40]=ss
    push rax
    push rbx
    push rcx
    push rdx
    push rsi
    push rdi
    push rbp
    push r8
    push r9
    push r10
    push r11
    push r12
    push r13
    push r14
    push r15

    ; Save MSR_FS_BASE (0xC0000100)
    mov ecx, 0xC0000100
    rdmsr
    shl rdx, 32
    or rax, rdx
    push rax

    ; irq_idx is at [rsp + 8 + 15*8] = [rsp + 128]
    mov rbx, [rsp + 128]
    mov rbp, rsp            ; save current rsp across call
    lea rax, [rel posix_orig_irq_handlers]
    mov rax, [rax + rbx * 8]

    ; Build synthetic iretq frame for orig handler -> returns to .irq_resume64 with IF=0
    push qword 0x10                 ; ss
    push rbp                        ; rsp after orig iretq
    push qword 0x02                 ; rflags (IF=0)
    push qword 0x38                 ; cs
    lea rcx, [rel .irq_resume64]
    push rcx                        ; rip
    jmp rax

.irq_resume64:
    ; Restored with IF=0 and rsp == rbp
    pop rax                         ; saved FS_BASE
    mov rdx, rax
    shr rdx, 32
    mov ecx, 0xC0000100
    wrmsr

    pop r15
    pop r14
    pop r13
    pop r12
    pop r11
    pop r10
    pop r9
    pop r8
    pop rbp
    pop rdi
    pop rsi
    pop rdx
    pop rcx
    pop rbx
    pop rax
    add rsp, 8                      ; pop irq_idx
    iretq

global posix_ud64_stub
posix_ud64_stub:
    cmp qword [rsp + 8], 0x38
    jne .orig_ud
    push rax
    mov rax, [rsp + 8]
    cmp word [rax], 0x050F          ; `syscall`
    jne .pop_orig_ud
    push rcx
    push rdx
    mov ecx, 0xC0000080             ; IA32_EFER
    rdmsr
    or eax, 1                       ; EFER.SCE = 1
    wrmsr
    mov ecx, 0xC0000081             ; IA32_STAR
    xor eax, eax
    mov edx, 0x00230038
    wrmsr
    mov ecx, 0xC0000082             ; IA32_LSTAR
    lea rax, [rel posix_syscall64_entry]
    mov rdx, rax
    shr rdx, 32
    wrmsr
    mov ecx, 0xC0000084             ; IA32_FMASK
    mov eax, 0x600                  ; Clear IF + DF on syscall
    xor edx, edx
    wrmsr
    pop rdx
    pop rcx
    pop rax
    iretq
.pop_orig_ud:
    pop rax
.orig_ud:
    jmp qword [rel posix_orig_ud_handler]

global posix_gp64_stub
[BITS 64]
posix_gp64_stub:
    cmp qword [rsp + 16], 0x38
    jne .orig_gp
    mov [rel posix_gp_diag_buf + 0], rax
    mov [rel posix_gp_diag_buf + 8], rcx
    mov [rel posix_gp_diag_buf + 16], rdx
    mov [rel posix_gp_diag_buf + 24], rbx
    mov [rel posix_gp_diag_buf + 32], rbp
    mov [rel posix_gp_diag_buf + 40], rsi
    mov [rel posix_gp_diag_buf + 48], rdi
    mov [rel posix_gp_diag_buf + 56], r8
    mov rax, [rsp + 0]
    mov [rel posix_gp_diag_buf + 64], rax     ; err
    mov rax, [rsp + 8]
    mov [rel posix_gp_diag_buf + 72], rax     ; rip
    mov rax, [rsp + 32]
    mov [rel posix_gp_diag_buf + 80], rax     ; rsp
    mov rax, cr3
    mov [rel posix_gp_diag_buf + 88], rax     ; cr3
    mov qword [rel posix_gp_diag_buf + 96], 1
    mov rax, [rel posix_gp_diag_buf + 0]
.orig_gp:
    jmp qword [rel posix_orig_gp_handler]

global posix_pf64_stub
[BITS 64]
posix_pf64_stub:
    push rax
    push rcx
    push rdx
    push rsi
    mov rax, cr2
    mov ecx, 0xBF000000
    cmp rax, rcx
    jae .pf_done
    mov [rel posix_pf_diag_buf + 0], rax      ; cr2
    mov rax, cr3
    mov [rel posix_pf_diag_buf + 8], rax      ; cr3
    mov rax, [rsp + 32]
    mov [rel posix_pf_diag_buf + 16], rax     ; err
    mov rax, [rsp + 40]
    mov [rel posix_pf_diag_buf + 24], rax     ; rip
    mov rax, [rsp + 48]
    mov [rel posix_pf_diag_buf + 32], rax     ; cs
    mov rax, [rsp + 64]
    mov [rel posix_pf_diag_buf + 40], rax     ; rsp
    mov rax, [rsp + 72]
    mov [rel posix_pf_diag_buf + 48], rax     ; ss
    mov qword [rel posix_pf_diag_buf + 56], 1
.pf_done:
    pop rsi
    pop rdx
    pop rcx
    pop rax
    jmp qword [rel posix_orig_pf_handler]

section .data
align 8
global posix_orig_ud_handler
posix_orig_ud_handler:
    dq 0
global posix_orig_pf_handler
posix_orig_pf_handler:
    dq 0
global posix_pf_diag_buf
posix_pf_diag_buf:
    times 8 dq 0
global posix_orig_gp_handler
posix_orig_gp_handler:
    dq 0
global posix_gp_diag_buf
posix_gp_diag_buf:
    times 14 dq 0
global posix_orig_irq_handlers
posix_orig_irq_handlers:
    times 17 dq 0

align 4
posix_irq64_stub_table:
%assign j 0
%rep 17
    dd posix_irq64_stub_%+j
%assign j j+1
%endrep

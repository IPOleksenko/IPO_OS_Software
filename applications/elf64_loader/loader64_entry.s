.code32
.global _start
.global raw_syscall
.extern loader64_main

.section .entry, "ax"
_start:
    jmp loader64_main

.section .text, "ax"
raw_syscall:
    pushl %ebp
    movl %esp, %ebp
    pushl %ebx
    movl 8(%ebp), %eax
    movl 12(%ebp), %ebx
    movl 16(%ebp), %ecx
    int $0x80
    popl %ebx
    popl %ebp
    ret

/* UEFI (MS ABI) -> 64-bit çekirdek (SysV ABI) geçiş çağrısı.
 * uefi_call64(entry, arg, stack_top): rcx=entry, rdx=arg, r8=stack_top */
.code64
.section .text, "ax"
.globl uefi_call64
uefi_call64:
    movq %r8, %rsp
    andq $-16, %rsp
    movq %rdx, %rdi
    call *%rcx
1:
    hlt
    jmp 1b

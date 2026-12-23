/* Faz 3.2: ldso64 -> dinamik ET_DYN giris atlamasi.
 * void dyn64_jump(u64 entry, u64 sp, u64 argc, u64 argv, u64 envp)
 * SysV: rdi=entry, rsi=sp, rdx=argc, rcx=argv, r8=envp */
.text
.globl dyn64_jump
.type dyn64_jump,@function
dyn64_jump:
    movq %rdi, %rax
    movq %rsi, %rsp
    movq %rdx, %rdi
    movq %rcx, %rsi
    movq %r8, %rdx
    xorq %rbp, %rbp
    jmp *%rax
.size dyn64_jump, .-dyn64_jump
.section .note.GNU-stack,"",@progbits

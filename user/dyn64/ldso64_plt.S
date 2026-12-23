/* Faz 3.3: x86_64 lazy PLT resolver girisi.
 * .plt: push reloc_index; push GOT[1](slot); jmp GOT[2]=ld64_plt_resolve
 * Stack giris: [rsp+0]=slot, [rsp+8]=index, [rsp+16]=cagiranin donus adresi.
 * C resolver: u64 ld64_plt_resolve_c(u64 slot, u64 index) -> hedef adres. */
.text
.globl ld64_plt_resolve
.type ld64_plt_resolve,@function
ld64_plt_resolve:
    pushq %rdi
    pushq %rsi
    pushq %rdx
    pushq %rcx
    pushq %r8
    pushq %r9
    subq $8, %rsp
    movq 56(%rsp), %rdi   /* slot */
    movq 64(%rsp), %rsi   /* reloc index */
    call ld64_plt_resolve_c
    movq %rax, %r11
    addq $8, %rsp
    popq %r9
    popq %r8
    popq %rcx
    popq %rdx
    popq %rsi
    popq %rdi
    addq $16, %rsp        /* slot + index'i at */
    jmp *%r11
.size ld64_plt_resolve,.-ld64_plt_resolve
.section .note.GNU-stack,"",@progbits

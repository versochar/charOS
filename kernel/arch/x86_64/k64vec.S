/* 64-bit çekirdek istisna/kural vektörleri (0..31) + varsayılan kapı.
 * Ortak yol: [rsp]=vektör, [rsp+8]=hata kodu, [rsp+16]=rip.
 * k64_trap_handler(vec, err) 1 dönerse iretq ile devam edilir (ör. #BP). */
.code64
.section .text64, "ax"
.equ PCPU_RAX, 0
.equ PCPU_RBX, 8
.equ PCPU_RCX, 16
.equ PCPU_RDX, 24
.equ PCPU_RSI, 32
.equ PCPU_RDI, 40
.equ PCPU_RBP, 48
.equ PCPU_R8, 56
.equ PCPU_R9, 64
.equ PCPU_R10, 72
.equ PCPU_R11, 80
.equ PCPU_R12, 88
.equ PCPU_R13, 96
.equ PCPU_R14, 104
.equ PCPU_R15, 112
.equ PCPU_USER_RSP, 120
.equ PCPU_KERNEL_RSP, 128
.equ PCPU_KERNEL_RIP, 136
.equ PCPU_SYSCALL_RSP, 144
.equ PCPU_EXIT_FLAG, 152
.equ PCPU_EXIT_STATUS, 160
.equ PCPU_USER_WROTE, 168
.equ PCPU_RESCHED_FLAG, 176

.macro K64_ISR_NOERR n
.global k64_vec\n
k64_vec\n:
    pushq $0
    pushq $\n
    jmp k64_common
.endm

.macro K64_ISR_ERR n
.global k64_vec\n
k64_vec\n:
    pushq $\n
    jmp k64_common
.endm

K64_ISR_NOERR 0
K64_ISR_NOERR 1
K64_ISR_NOERR 2
K64_ISR_NOERR 3
K64_ISR_NOERR 4
K64_ISR_NOERR 5
K64_ISR_NOERR 6
K64_ISR_NOERR 7
K64_ISR_ERR 8
K64_ISR_NOERR 9
K64_ISR_ERR 10
K64_ISR_ERR 11
K64_ISR_ERR 12
K64_ISR_ERR 13
K64_ISR_ERR 14
K64_ISR_NOERR 15
K64_ISR_NOERR 16
K64_ISR_ERR 17
K64_ISR_NOERR 18
K64_ISR_NOERR 19
K64_ISR_NOERR 20
K64_ISR_ERR 21
K64_ISR_NOERR 22
K64_ISR_NOERR 23
K64_ISR_NOERR 24
K64_ISR_NOERR 25
K64_ISR_NOERR 26
K64_ISR_NOERR 27
K64_ISR_NOERR 28
K64_ISR_ERR 29
K64_ISR_ERR 30
K64_ISR_NOERR 31

.global k64_vec_default
k64_vec_default:
    pushq $0
    pushq $255
    jmp k64_common

k64_common:
    /* M1A: #BP sonrasi devam edebilmek icin tum GPR'leri koru. C handler
     * caller-saved registerlari clobber edebilir; iretq oncesi geri yukle.
     * Yigin: 15 GPR + vec + err + HW frame. */
    pushq %rax
    pushq %rbx
    pushq %rcx
    pushq %rdx
    pushq %rsi
    pushq %rdi
    pushq %rbp
    pushq %r8
    pushq %r9
    pushq %r10
    pushq %r11
    pushq %r12
    pushq %r13
    pushq %r14
    pushq %r15
    movq %rsp, %rbp         /* [rbp+120]=vec, [rbp+128]=err, [rbp+136..]=HW frame */
    andq $-16, %rsp         /* SysV ABI hizalamasi */
    movq 128(%rbp), %rsi    /* hata kodu */
    movq 120(%rbp), %rdi    /* vektör / int no */
    leaq 120(%rbp), %rdx    /* frame ptr: [0]=vec,[1]=err,[2]=rip... */
    call k64_trap_handler
    testl %eax, %eax
    jz 1f
    movq %rbp, %rsp
    popq %r15
    popq %r14
    popq %r13
    popq %r12
    popq %r11
    popq %r10
    popq %r9
    popq %r8
    popq %rbp
    popq %rdi
    popq %rsi
    popq %rdx
    popq %rcx
    popq %rbx
    popq %rax
    addq $16, %rsp          /* vec + err */
    iretq
1:
    cli
    hlt
    jmp 1b

.global k64_syscall_stub
k64_syscall_stub:
    /* 31AH: per-CPU SYSCALL girisi; user stack'e 3 gecici push (silmek icin
     * user_rsp orijinal haliyle geri yuklenir), LAPIC ID -> pcpu slot. */
    pushq %rax
    pushq %rcx
    pushq %r10
    movl $0xFEE00020, %eax
    movl (%rax), %eax
    shrl $24, %eax
    andl $3, %eax
    shll $8, %eax
    leaq k64_pcpu_sys(%rip), %rcx
    addq %rcx, %rax
    movq 16(%rsp), %r10
    movq %r10, PCPU_RAX(%rax)
    movq 8(%rsp), %r10
    movq %r10, PCPU_RCX(%rax)
    movq 0(%rsp), %r10
    movq %r10, PCPU_R10(%rax)
    leaq 24(%rsp), %r10
    movq %r10, PCPU_USER_RSP(%rax)
    movq %rbx, PCPU_RBX(%rax)
    movq %rdx, PCPU_RDX(%rax)
    movq %rsi, PCPU_RSI(%rax)
    movq %rdi, PCPU_RDI(%rax)
    movq %rbp, PCPU_RBP(%rax)
    movq %r8,  PCPU_R8(%rax)
    movq %r9,  PCPU_R9(%rax)
    movq %r11, PCPU_R11(%rax)
    movq %r12, PCPU_R12(%rax)
    movq %r13, PCPU_R13(%rax)
    movq %r14, PCPU_R14(%rax)
    movq %r15, PCPU_R15(%rax)
    movq %rax, %r15
    movq PCPU_SYSCALL_RSP(%r15), %rsp
    movq PCPU_RAX(%r15), %rdi
    movq PCPU_RDI(%r15), %rsi
    movq PCPU_RSI(%r15), %rdx
    movq PCPU_RDX(%r15), %rcx
    movq PCPU_R10(%r15), %r8
    call k64_syscall_handler
    movq %rax, PCPU_RAX(%r15)
    cmpq $0, PCPU_EXIT_FLAG(%r15)
    jne k64_sys_exit_to_kernel_pcpu
    cmpq $0, PCPU_RESCHED_FLAG(%r15)
    jne k64_sys_resched
    movq PCPU_RBX(%r15), %rbx
    movq PCPU_RCX(%r15), %rcx
    movq PCPU_RDX(%r15), %rdx
    movq PCPU_RSI(%r15), %rsi
    movq PCPU_RDI(%r15), %rdi
    movq PCPU_RBP(%r15), %rbp
    movq PCPU_R8(%r15),  %r8
    movq PCPU_R9(%r15),  %r9
    movq PCPU_R10(%r15), %r10
    movq PCPU_R11(%r15), %r11
    movq PCPU_R12(%r15), %r12
    movq PCPU_R13(%r15), %r13
    movq PCPU_R14(%r15), %r14
    movq PCPU_RAX(%r15), %rax
    movq PCPU_USER_RSP(%r15), %rsp
    movq PCPU_R15(%r15), %r15
    sysretq
k64_sys_exit_to_kernel_pcpu:
    movw $0x10, %ax
    movw %ax, %ds
    movw %ax, %es
    movw %ax, %fs
    movw %ax, %gs
    movq PCPU_KERNEL_RSP(%r15), %rsp
    movq PCPU_KERNEL_RIP(%r15), %rax
    jmp *%rax

/* 31AL: blok/exit syscall sonrasi gorev degistir ve iretq ile yeni goreve don */
k64_sys_resched:
    movq %r15, %rdi
    call k64_sched_syscall_switch
    testq %rax, %rax
    jz k64_sys_resched_idle
    movq %rax, %rbx              /* k64_irq_frame * */
    pushq 152(%rbx)              /* ss */
    pushq 144(%rbx)              /* rsp */
    pushq 136(%rbx)              /* rflags */
    pushq 128(%rbx)              /* cs */
    pushq 120(%rbx)              /* rip */
    movq 0(%rbx), %r15
    movq 8(%rbx), %r14
    movq 16(%rbx), %r13
    movq 24(%rbx), %r12
    movq 32(%rbx), %r11
    movq 40(%rbx), %r10
    movq 48(%rbx), %r9
    movq 56(%rbx), %r8
    movq 64(%rbx), %rbp
    movq 72(%rbx), %rdi
    movq 80(%rbx), %rsi
    movq 88(%rbx), %rdx
    movq 96(%rbx), %rcx
    movq 112(%rbx), %rax
    movq 104(%rbx), %rbx
    iretq
k64_sys_resched_idle:
    cli
1:  hlt
    jmp 1b

/* 31L: PIT IRQ0 (vektor 0x20) — tum GPR'leri koruyup C handler cagirir */
.global k64_irq0_stub
k64_irq0_stub:
    pushq %rax
    pushq %rbx
    pushq %rcx
    pushq %rdx
    pushq %rsi
    pushq %rdi
    pushq %rbp
    pushq %r8
    pushq %r9
    pushq %r10
    pushq %r11
    pushq %r12
    pushq %r13
    pushq %r14
    pushq %r15
    movq %rsp, %rbx
    andq $-16, %rsp
    call k64_irq0_handler
    movq %rbx, %rsp
    popq %r15
    popq %r14
    popq %r13
    popq %r12
    popq %r11
    popq %r10
    popq %r9
    popq %r8
    popq %rbp
    popq %rdi
    popq %rsi
    popq %rdx
    popq %rcx
    popq %rbx
    popq %rax
    iretq

/* M1D: PS/2 klavye IRQ1 (vektor 0x21) */
.global k64_irq1_stub
k64_irq1_stub:
    pushq %rax
    pushq %rbx
    pushq %rcx
    pushq %rdx
    pushq %rsi
    pushq %rdi
    pushq %rbp
    pushq %r8
    pushq %r9
    pushq %r10
    pushq %r11
    pushq %r12
    pushq %r13
    pushq %r14
    pushq %r15
    movq %rsp, %rbx
    andq $-16, %rsp
    call k64_irq1_handler
    movq %rbx, %rsp
    popq %r15
    popq %r14
    popq %r13
    popq %r12
    popq %r11
    popq %r10
    popq %r9
    popq %r8
    popq %rbp
    popq %rdi
    popq %rsi
    popq %rdx
    popq %rcx
    popq %rbx
    popq %rax
    iretq

/* M1D: PS/2 fare IRQ12 (vektor 0x2C, slave IRQ4) */
.global k64_irq12_stub
k64_irq12_stub:
    pushq %rax
    pushq %rbx
    pushq %rcx
    pushq %rdx
    pushq %rsi
    pushq %rdi
    pushq %rbp
    pushq %r8
    pushq %r9
    pushq %r10
    pushq %r11
    pushq %r12
    pushq %r13
    pushq %r14
    pushq %r15
    movq %rsp, %rbx
    andq $-16, %rsp
    call k64_irq12_handler
    movq %rbx, %rsp
    popq %r15
    popq %r14
    popq %r13
    popq %r12
    popq %r11
    popq %r10
    popq %r9
    popq %r8
    popq %rbp
    popq %rdi
    popq %rsi
    popq %rdx
    popq %rcx
    popq %rbx
    popq %rax
    iretq

/* 31Y: per-CPU kooperatif/kesinti tetikli context switch + AP worker girisi */
.global k64_ctx_switch
k64_ctx_switch:
    pushq %rbx
    pushq %rbp
    pushq %r12
    pushq %r13
    pushq %r14
    pushq %r15
    movq %rsp, (%rdi)
    movq %rsi, %rsp
    popq %r15
    popq %r14
    popq %r13
    popq %r12
    popq %rbp
    popq %rbx
    ret

.global k64_ap_worker_entry
k64_ap_worker_entry:
    andq $-16, %rsp
    movq $0xFEE00020, %rax
    movl (%rax), %edi
    shrl $24, %edi
    andl $3, %edi
    call k64_ap_worker
1:  cli
    hlt
    jmp 1b

/* 31X: AP LAPIC timer IRQ (vektor 0x40) — GPR koruma + EOI */
.global k64_ap_timer_stub
k64_ap_timer_stub:
    pushq %rax
    pushq %rbx
    pushq %rcx
    pushq %rdx
    pushq %rsi
    pushq %rdi
    pushq %rbp
    pushq %r8
    pushq %r9
    pushq %r10
    pushq %r11
    pushq %r12
    pushq %r13
    pushq %r14
    pushq %r15
    movq %rsp, %rbx       /* IRQ frame ptr (stub GPR + HW frame) */
    movq %rbx, %rdi
    andq $-16, %rsp
    call k64_ap_timer_irq
    movq %rbx, %rsp
    popq %r15
    popq %r14
    popq %r13
    popq %r12
    popq %r11
    popq %r10
    popq %r9
    popq %r8
    popq %rbp
    popq %rdi
    popq %rsi
    popq %rdx
    popq %rcx
    popq %rbx
    popq %rax
    iretq

/* Faz 3.9: TLB shootdown IPI (vektor 0x50) */
.global k64_tlb_stub
k64_tlb_stub:
    pushq %rax
    pushq %rbx
    pushq %rcx
    pushq %rdx
    pushq %rsi
    pushq %rdi
    pushq %rbp
    pushq %r8
    pushq %r9
    pushq %r10
    pushq %r11
    pushq %r12
    pushq %r13
    pushq %r14
    pushq %r15
    movq %rsp, %rbx
    movq %rbx, %rdi
    andq $-16, %rsp
    call k64_tlb_ipi_handler
    movq %rbx, %rsp
    popq %r15
    popq %r14
    popq %r13
    popq %r12
    popq %r11
    popq %r10
    popq %r9
    popq %r8
    popq %rbp
    popq %rdi
    popq %rsi
    popq %rdx
    popq %rcx
    popq %rbx
    popq %rax
    iretq

/* 31V: AP (Application Processor) long-mode girisi — LAPIC ID'ye gore stack */
.global k64_ap_entry
k64_ap_entry:
    leaq k64_ap_stacks(%rip), %rbx
    movq $0xFEE00020, %rax
    movl (%rax), %eax
    shrl $24, %eax
    andl $3, %eax
    shlq $14, %rax
    leaq 16384(%rbx,%rax), %rsp
    call k64_ap_main
1:  cli
    hlt
    jmp 1b

/* 31J: ring3'e iretq ile gir; SYS_exit gelince k64_user_resume'a don. */
.global k64_enter_user
.type k64_enter_user, @function
k64_enter_user:
    pushq %rbx
    pushq %rbp
    pushq %r12
    pushq %r13
    pushq %r14
    pushq %r15
    movl $0xFEE00020, %eax
    movl (%rax), %eax
    shrl $24, %eax
    andl $3, %eax
    shll $8, %eax
    leaq k64_pcpu_sys(%rip), %rcx
    addq %rcx, %rax
    movq %rsp, PCPU_KERNEL_RSP(%rax)
    leaq k64_user_resume(%rip), %rcx
    movq %rcx, PCPU_KERNEL_RIP(%rax)
    movq $0, PCPU_EXIT_FLAG(%rax)
    movw $0x2B, %ax
    movw %ax, %ds
    movw %ax, %es
    movw %ax, %fs
    movw %ax, %gs
    pushq $0x2B
    pushq %rsi
    pushq $0x202
    pushq $0x33
    pushq %rdi
    iretq
k64_user_resume:
    movw $0x10, %ax
    movw %ax, %ds
    movw %ax, %es
    movw %ax, %fs
    movw %ax, %gs
    xorl %eax, %eax
    popq %r15
    popq %r14
    popq %r13
    popq %r12
    popq %rbp
    popq %rbx
    ret

/* 31J: syscall kayit alani + ayri cekirdek syscall stack'i */
.section .bss
.align 8
k64_ureg_rax: .skip 8
k64_ureg_rbx: .skip 8
k64_ureg_rcx: .skip 8
k64_ureg_rdx: .skip 8
k64_ureg_rsi: .skip 8
k64_ureg_rdi: .skip 8
k64_ureg_rbp: .skip 8
k64_ureg_r8:  .skip 8
k64_ureg_r9:  .skip 8
k64_ureg_r10: .skip 8
k64_ureg_r11: .skip 8
k64_ureg_r12: .skip 8
k64_ureg_r13: .skip 8
k64_ureg_r14: .skip 8
k64_ureg_r15: .skip 8
k64_user_rsp_save: .skip 8
k64_kernel_resume_rsp: .skip 8
k64_kernel_resume_rip: .skip 8
.align 16
k64_syscall_stack: .skip 16384
k64_syscall_stack_top:
.align 16
.global k64_ap_stacks
k64_ap_stacks: .skip 65536

.section .rodata64, "a"
.align 8
.global k64_vec_table
k64_vec_table:
    .quad k64_vec0,  k64_vec1,  k64_vec2,  k64_vec3
    .quad k64_vec4,  k64_vec5,  k64_vec6,  k64_vec7
    .quad k64_vec8,  k64_vec9,  k64_vec10, k64_vec11
    .quad k64_vec12, k64_vec13, k64_vec14, k64_vec15
    .quad k64_vec16, k64_vec17, k64_vec18, k64_vec19
    .quad k64_vec20, k64_vec21, k64_vec22, k64_vec23
    .quad k64_vec24, k64_vec25, k64_vec26, k64_vec27
    .quad k64_vec28, k64_vec29, k64_vec30, k64_vec31


/* 31J: ring3 64-bit kullanici test programi (0x40000000'e kopyalanir).
 * syscall 2=getpid(0x64), 1=write(user_ptr,len), 0=exit(status).
 * Konumdan bagimsiz: string RIP-relative. */
.global k64_user_code_start
.global k64_user_code_end
k64_user_code_start:
    /* 31K: getticks -> r12; sleep_ms(5); getticks > onceki mi? */
    movl $3, %eax
    syscall
    movq %rax, %r12
    movl $4, %eax
    movl $5, %edi
    syscall
    movl $3, %eax
    syscall
    cmpq %r12, %rax
    jbe 1f
    /* getuid == 0, getgid == 0, getpid == 0x64 */
    movl $6, %eax
    syscall
    testq %rax, %rax
    jnz 1f
    movl $7, %eax
    syscall
    testq %rax, %rax
    jnz 1f
    movl $2, %eax
    syscall
    cmpl $0x64, %eax
    jne 1f
    /* 31P: brk buyut + yaz/oku; mmap 2 sayfa + yaz/oku + munmap; getrandom */
    movl $14, %eax
    movl $0x40018000, %edi
    syscall
    cmpq $0x40018000, %rax
    jne 1f
    movl $0x41424344, 0x40015000
    movl $0x45464748, 0x40017000
    cmpl $0x41424344, 0x40015000
    jne 1f
    cmpl $0x45464748, 0x40017000
    jne 1f
    movl $15, %eax
    movl $8192, %edi
    syscall
    cmpq $0, %rax
    jle 1f
    movq %rax, %r13
    movl $0x12345678, (%r13)
    movl $0x9ABCDEF0, 4096(%r13)
    cmpl $0x12345678, (%r13)
    jne 1f
    cmpl $0x9ABCDEF0, 4096(%r13)
    jne 1f
    movl $16, %eax
    movq %r13, %rdi
    movl $8192, %esi
    syscall
    testq %rax, %rax
    jnz 1f
    movl $17, %eax
    movl $0x40001000, %edi
    movl $16, %esi
    syscall
    cmpq $16, %rax
    jne 1f
    movl 0x40001000, %ecx
    testl %ecx, %ecx
    jz 1f
    /* 31Q: kalici FS syscall testi: fs_write("k64f","TEST",4) + fs_read */
    movl $18, %eax
    leaq k64_fname(%rip), %rdi
    leaq k64_fdata(%rip), %rsi
    movl $4, %edx
    syscall
    testq %rax, %rax
    jnz 1f
    movl $19, %eax
    leaq k64_fname(%rip), %rdi
    movl $0x40001000, %esi
    movl $16, %edx
    syscall
    cmpq $4, %rax
    jne 1f
    movl 0x40001000, %ecx
    cmpl $0x54534554, %ecx
    jne 1f
    /* 31U: mkdir("/d"), write("/d/f"), stat, list, unlink, stat -1 */
    movl $22, %eax
    leaq k64_dname(%rip), %rdi
    syscall
    testq %rax, %rax
    jnz 1f
    movl $18, %eax
    leaq k64_dfname(%rip), %rdi
    leaq k64_ddata(%rip), %rsi
    movl $4, %edx
    syscall
    testq %rax, %rax
    jnz 1f
    movl $21, %eax
    leaq k64_dfname(%rip), %rdi
    movl $0x40001000, %esi
    syscall
    testq %rax, %rax
    jnz 1f
    cmpl $4, 0x40001000
    jne 1f
    cmpl $1, 0x40001008
    jne 1f
    movl $23, %eax
    leaq k64_dprefix(%rip), %rdi
    movl $0x40001000, %esi
    movl $64, %edx
    syscall
    cmpq $2, %rax
    jne 1f
    movl 0x40001000, %ecx
    andl $0xFF, %ecx
    cmpl $0x66, %ecx   /* 'f' */
    jne 1f
    movl $20, %eax
    leaq k64_dfname(%rip), %rdi
    syscall
    testq %rax, %rax
    jnz 1f
    movl $21, %eax
    leaq k64_dfname(%rip), %rdi
    movl $0x40001000, %esi
    syscall
    cmpq $-1, %rax
    jne 1f
    /* 31N: ag surucu MAC testi (e1000 varsa MAC sifir olmamali) */
    movl $12, %eax
    movl $0x40001000, %edi
    syscall
    testq %rax, %rax
    js 3f
    movl 0x40001000, %ecx
    testl %ecx, %ecx
    jz 1f
    movzwl 0x40001004, %edx
    testl %edx, %edx
    jz 1f
3:
    /* 31M: blok surucu testi (disk varsa sector0 "BLK\n" oku) */
    movl $9, %eax
    syscall
    testq %rax, %rax
    jz 2f
    movl $10, %eax
    xorl %edi, %edi
    movl $0x40001000, %esi
    movl $1, %edx
    syscall
    testq %rax, %rax
    jnz 1f
    movl 0x40001000, %ecx
    cmpl $0x0A4B4C42, %ecx
    jne 1f
2:
    /* 31AB: agac VFS + rename + ayri owner/group */
    movl $22, %eax
    leaq k64_rtdir(%rip), %rdi
    syscall
    testq %rax, %rax
    jnz 1f
    movl $22, %eax
    leaq k64_rtsub(%rip), %rdi
    syscall
    testq %rax, %rax
    jnz 1f
    /* onceki boot kalintilarini temizle (root) */
    movl $20, %eax
    leaq k64_rtbfile(%rip), %rdi
    syscall
    movl $20, %eax
    leaq k64_rtcfile(%rip), %rdi
    syscall
    movl $18, %eax
    leaq k64_rtafile(%rip), %rdi
    leaq k64_rtdata(%rip), %rsi
    movl $4, %edx
    syscall
    testq %rax, %rax
    jnz 1f
    movl $27, %eax
    leaq k64_rtafile(%rip), %rdi
    leaq k64_rtbfile(%rip), %rsi
    syscall
    testq %rax, %rax
    jnz 1f
    movl $21, %eax
    leaq k64_rtafile(%rip), %rdi
    movl $0x40001000, %esi
    syscall
    cmpq $-1, %rax
    jne 1f
    movl $19, %eax
    leaq k64_rtbfile(%rip), %rdi
    movl $0x40001000, %esi
    movl $16, %edx
    syscall
    cmpq $4, %rax
    jne 1f
    movl 0x40001000, %ecx
    cmpl $0x45455254, %ecx   /* "TREE" */
    jne 1f
    movl $23, %eax
    leaq k64_rtsubprefix(%rip), %rdi
    movl $0x40001000, %esi
    movl $64, %edx
    syscall
    cmpq $2, %rax
    jne 1f
    movzbl 0x40001000, %ecx
    cmpl $0x62, %ecx         /* 'b' */
    jne 1f
    movzbl 0x40001001, %ecx
    cmpl $0x0a, %ecx
    jne 1f
    /* owner=1000, group=2000 ayri alanlar */
    movl $28, %eax
    leaq k64_rtbfile(%rip), %rdi
    movl $1000, %esi
    movl $2000, %edx
    syscall
    testq %rax, %rax
    jnz 1f
    movl $21, %eax
    leaq k64_rtbfile(%rip), %rdi
    movl $0x40001000, %esi
    syscall
    testq %rax, %rax
    jnz 1f
    cmpl $1000, 0x4000100C
    jne 1f
    cmpl $2000, 0x40001010
    jne 1f
    movl $26, %eax
    leaq k64_rtbfile(%rip), %rdi
    movl $0640, %esi
    syscall
    testq %rax, %rax
    jnz 1f
    /* 31AA: root /kperm 0644; setgid(2000)+setuid(3000) */
    movl $18, %eax
    leaq k64_pname(%rip), %rdi
    leaq k64_pdata(%rip), %rsi
    movl $4, %edx
    syscall
    testq %rax, %rax
    jnz 1f
    movl $26, %eax
    leaq k64_pname(%rip), %rdi
    movl $0644, %esi
    syscall
    testq %rax, %rax
    jnz 1f
    movl $25, %eax
    movl $2000, %edi
    syscall
    testq %rax, %rax
    jnz 1f
    movl $24, %eax
    movl $3000, %edi
    syscall
    testq %rax, %rax
    jnz 1f
    movl $6, %eax
    syscall
    cmpq $3000, %rax
    jne 1f
    movl $7, %eax
    syscall
    cmpq $2000, %rax
    jne 1f
    movl $19, %eax
    leaq k64_pname(%rip), %rdi
    movl $0x40001000, %esi
    movl $16, %edx
    syscall
    cmpq $4, %rax
    jne 1f
    /* group=2000 uzerinden /rt/sub/b okuma basarili */
    movl $19, %eax
    leaq k64_rtbfile(%rip), %rdi
    movl $0x40001000, %esi
    movl $16, %edx
    syscall
    cmpq $4, %rax
    jne 1f
    /* group yazma yok (0640) */
    movl $18, %eax
    leaq k64_rtbfile(%rip), %rdi
    leaq k64_rtdata(%rip), %rsi
    movl $1, %edx
    syscall
    cmpq $-1, %rax
    jne 1f
    /* non-root chmod/rename/unlink reddi */
    movl $26, %eax
    leaq k64_rtbfile(%rip), %rdi
    movl $0777, %esi
    syscall
    cmpq $-1, %rax
    jne 1f
    movl $27, %eax
    leaq k64_rtbfile(%rip), %rdi
    leaq k64_rtcfile(%rip), %rsi
    syscall
    cmpq $-1, %rax
    jne 1f
    movl $20, %eax
    leaq k64_rtbfile(%rip), %rdi
    syscall
    cmpq $-1, %rax
    jne 1f
    /* /kperm non-root redleri */
    movl $18, %eax
    leaq k64_pname(%rip), %rdi
    leaq k64_pdata(%rip), %rsi
    movl $1, %edx
    syscall
    cmpq $-1, %rax
    jne 1f
    movl $20, %eax
    leaq k64_pname(%rip), %rdi
    syscall
    cmpq $-1, %rax
    jne 1f
    movl $22, %eax
    leaq k64_pdir(%rip), %rdi
    syscall
    cmpq $-1, %rax
    jne 1f
    movl $26, %eax
    leaq k64_pname(%rip), %rdi
    movl $0777, %esi
    syscall
    cmpq $-1, %rax
    jne 1f
    /* write(user_msg, 21) */
    movl $1, %eax
    leaq k64_user_msg(%rip), %rdi
    movl $21, %esi
    syscall
    cmpl $21, %eax
    jne 1f
    xorl %edi, %edi
    xorl %eax, %eax
    syscall
1:
    movl $7, %edi
    xorl %eax, %eax
    syscall
k64_user_msg:
    .ascii "K64-RING3-SYSCALL-OK\n"
k64_fname:
    .asciz "k64f"
k64_fdata:
    .ascii "TEST"
k64_dname:
    .asciz "/d"
k64_dfname:
    .asciz "/d/f"
k64_dprefix:
    .asciz "/d/"
k64_ddata:
    .ascii "DATA"
k64_pname:
    .asciz "/kperm"
k64_pdata:
    .ascii "ABCD"
k64_pdir:
    .asciz "/kpdir"
k64_rtdir:
    .asciz "/rt"
k64_rtsub:
    .asciz "/rt/sub"
k64_rtafile:
    .asciz "/rt/sub/a"
k64_rtbfile:
    .asciz "/rt/sub/b"
k64_rtcfile:
    .asciz "/rt/sub/c"
k64_rtsubprefix:
    .asciz "/rt/sub/"
k64_rtdata:
    .ascii "TREE"
k64_user_code_end:

/* 31Z: AP ring3 kullanici gorevi — 0x40002000 sayacini sonsuz artirir */
.global k64_ap_user_code_start
.global k64_ap_user_code_end
k64_ap_user_code_start:
    movl $0x40002000, %eax
1:  addl $1, (%rax)
    jmp 1b
k64_ap_user_code_end:

/* 31AH: genel task scheduler kullanici kodu. Kod sayfasi tabaninda calisir;
 * 0xFF9(%rip) = taban+0x1000 (ozel veri sayfasi).
 * data[0]=loop sayaci, [4]=getpid sonucu, [8]=getrandom(ozel) sonucu,
 * [12]=getrandom(0x40041000) sonucu (izolasyon: sadece task0 basarili),
 * [16]=yield sayaci. */
.global k64_sched_user_code_start
.global k64_sched_user_code_end
k64_sched_user_code_start:
    leaq 0xff9(%rip), %r12
    movl 20(%r12), %eax
    cmpl $3, %eax
    je 6f                     /* 31AN rol3: uzun sleep + sinyal/EINTR + exit(44) */
    testl %eax, %eax
    jnz 2f
    /* 31AM/31AN ebeveyn: wait akisi + rol3'e SIGUSR1 + dongude bloklayan sleep */
    movl $30, %eax
    movl 24(%r12), %edi
    xorl %esi, %esi
    movl $1, %edx
    syscall
    movl %eax, 32(%r12)       /* d8 WNOHANG ilk = 0 */
    movl $30, %eax
    movl 24(%r12), %edi
    leal 40(%r12), %esi       /* d10 status1 */
    xorl %edx, %edx
    syscall
    movl %eax, 36(%r12)       /* d9 waitpid(c1) = child1 pid */
    movl $30, %eax
    movl 28(%r12), %edi       /* d7 child2 pid */
    leal 48(%r12), %esi       /* d12 status2 */
    movl $1, %edx             /* WNOHANG */
    syscall
    movl %eax, 44(%r12)       /* d11 WNOHANG(c2) = child2 pid */
    movl $30, %eax
    movl 24(%r12), %edi
    xorl %esi, %esi
    xorl %edx, %edx
    syscall
    movl %eax, 52(%r12)       /* d13 reap sonrasi wait(c1) = -1 */
    movl $30, %eax
    movl $-1, %edi
    xorl %esi, %esi
    movl $1, %edx
    syscall
    movl %eax, 56(%r12)       /* d14 wait(-1,WNOHANG) = -1 ECHILD */
    /* 31AN: rol3'e SIGUSR1 (10) gonder -> uyuyan gorev -EINTR ile uyanir */
    movl $31, %eax
    movl 64(%r12), %edi       /* d16 = rol3 pid */
    movl $10, %esi
    xorl %edx, %edx
    syscall
    movl %eax, 68(%r12)       /* d17 kill sonucu = 0 */
    /* 32AR: SIGUSR1 handler + sigreturn */
    movl $80, %eax
    movl $10, %edi
    leaq sig_usr1_handler(%rip), %rsi
    xorl %edx, %edx
    syscall
    movl %eax, 72(%r12)       /* d18 sigaction = 0 */
    movl $0, 76(%r12)         /* d19 handler calisti=false */
    movl $2, %eax
    syscall
    movl %eax, %edi
    movl $31, %eax
    movl $10, %esi
    xorl %edx, %edx
    syscall
    movl 76(%r12), %eax
    movl %eax, 80(%r12)       /* d20 = 1 ise handler calisti */
    /* 32AR: fork + execve */
    movl $0, 96(%r12)         /* d24 kind=0 exec */
    movl $82, %eax
    syscall
    testl %eax, %eax
    jz fork_exec_child
    movl %eax, 84(%r12)       /* d21 child pid */
    movl %eax, %edi
    leaq 88(%r12), %rsi
    xorl %edx, %edx
    movl $30, %eax
    syscall
    movl %eax, 92(%r12)       /* d23 waitpid donusu */
    jmp fork1_done
fork_exec_child:
    movl $83, %eax
    leaq exec_path(%rip), %rdi
    xorl %esi, %esi
    xorl %edx, %edx
    syscall
    movl $0, %eax
    movl $99, %edi
    syscall
    jmp .
fork1_done:
    /* 32AR: fork + SIGKILL */
    movl $1, 96(%r12)         /* d24 kind=1 kill */
    movl $82, %eax
    syscall
    testl %eax, %eax
    jz fork_kill_child
    movl %eax, 100(%r12)      /* d25 child pid */
    movl $4, %eax
    movl $10, %edi
    xorl %esi, %esi
    xorl %edx, %edx
    syscall                   /* cocugun calismasina izin ver */
    movl $31, %eax
    movl 100(%r12), %edi
    movl $9, %esi
    xorl %edx, %edx
    syscall
    movl 100(%r12), %edi
    leaq 104(%r12), %rsi
    xorl %edx, %edx
    movl $30, %eax
    syscall
    movl %eax, 108(%r12)      /* d27 waitpid donusu */
    jmp 1f
fork_kill_child:
    jmp fork_kill_child
sig_usr1_handler:
    movl $1, 76(%r12)
    ret
exec_path:
    .asciz "/mem/exec64"
    jmp 1f
2:
1:
    movl $2, %eax
    syscall
    movl %eax, 4(%r12)
    incl 0(%r12)
    movl $17, %eax
    leaq 0x80(%r12), %rdi     /* getrandom tamponu data+128 */
    movl $8, %esi
    syscall
    movl %eax, 8(%r12)
    movl $17, %eax
    movl $0x40042000, %edi
    movl $8, %esi
    syscall
    movl %eax, 12(%r12)
    movl $5, %eax
    syscall
    incl 16(%r12)
    /* 31AN: bloklayan sleep 10ms (AP tick) - gorev SLEEPING'e girer */
    movl $4, %eax
    movl $10, %edi
    xorl %esi, %esi
    xorl %edx, %edx
    syscall
    movl %eax, 60(%r12)       /* d15 sleep sonucu (normal 0) */
    movl 20(%r12), %eax
    testl %eax, %eax
    jz 1b                     /* ebeveyn sonsuz dongu */
    cmpl $2, %eax
    je 4f
    cmpl $20, 0(%r12)         /* cocuk1 20 turda exit(42) */
    jb 1b
    jmp 5f
4:
    cmpl $10, 0(%r12)         /* cocuk2 10 turda exit(43) */
    jb 1b
5:
    movl 24(%r12), %edi
    xorl %eax, %eax
    syscall
3:  jmp 3b
6:
    /* 31AN rol3: 1000ms uyu; SIGUSR1 gelince -EINTR (-4) ile uyan ve exit(44) */
    movl $4, %eax
    movl $1000, %edi
    xorl %esi, %esi
    xorl %edx, %edx
    syscall
    movl %eax, 60(%r12)
    movl 24(%r12), %edi
    xorl %eax, %eax
    syscall
7:  jmp 7b
k64_sched_user_code_end:

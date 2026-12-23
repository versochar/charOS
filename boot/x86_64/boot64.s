/* 31A: 64-bit entry stub + GDT64
 * UEFI loader64 (veya GRUB multiboot2) tarafından 64-bit long mode'da
 * çağrılır. 32-bit kernel bozulmaz; bu stub ayrı linklenir.
 * Girdi: rdi = k64_bootinfo ptr (UEFI loader64'ten), rsp = geçerli stack
 */
.code64
.section .text64, "ax"
.global _start64
.type _start64, @function
_start64:
    cli
    /* rdi (bootinfo ptr) korunur, kernel64_main'e taşınır */
    movq %rdi, %r12
    /* UEFI'dan gelen CS (ör. OVMF 0x38) bizim GDT'de geçersiz. Önce kendi
     * GDT64'ümüzü yükle, segmentleri 0x10 yap ve CS'yi 0x08'e çek (lretq). */
    leaq gdt64_ptr(%rip), %rax
    lgdt (%rax)
    movw $0x10, %ax
    movw %ax, %ds
    movw %ax, %es
    movw %ax, %ss
    movw %ax, %fs
    movw %ax, %gs
    pushq $0x08
    leaq 1f(%rip), %rax
    pushq %rax
    lretq
1:
    /* SysV ABI: call öncesi rsp 16-hizalı olmalı */
    andq $-16, %rsp
    movq %r12, %rdi
    call kernel64_main
    /* donerse dur */
halt64:
    hlt
    jmp halt64

/* 31G: GDT64 - null + code64 + data64 + TSS64 (16 bayt, 2 yuva)
 * gdt64.c TSS descriptor'ını 3. ve 4. yuvalara yazar (seçici 0x18). */
.section .rodata64, "a"
.align 16
.global gdt64_ptr
.global gdt64_table
gdt64_table:
    .quad 0x0000000000000000          /* 0x00 null */
    .quad 0x00209A0000000000          /* 0x08 code64: L=1, P=1, RX */
    .quad 0x0000920000000000          /* 0x10 data64: P=1, RW */
    .quad 0x0000000000000000          /* 0x18 TSS64 (low)  - gdt64.c doldurur */
    .quad 0x0000000000000000          /* 0x20 TSS64 (high) */
    .quad 0x00CFF2000000FFFF          /* 0x28 user data64 (selector 0x2B, DPL3) */
    .quad 0x00AFFA000000FFFF          /* 0x30 user code64 (selector 0x33, DPL3, L=1) */
gdt64_ptr:
    .word 55                          /* 7 * 8 - 1 */
    .quad gdt64_table

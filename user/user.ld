/* 3E: Kullanıcı programı W^X uyumlu iki PT_LOAD segmenti:
 *   .text/.rodata -> R+X (PF_X, PF_W yok)
 *   .data/.bss    -> R+W (PF_W, PF_X yok; NX)
 * Böylece ELF yükleyici kod sayfalarını RO+X, veri sayfalarını RW+NX
 * eşleyebilir; tek RWX LOAD kalmaz. */
OUTPUT_FORMAT(elf32-i386)
OUTPUT_ARCH(i386)
ENTRY(_start)

PHDRS
{
    text PT_LOAD FLAGS(5);   /* PF_R | PF_X */
    data PT_LOAD FLAGS(6);   /* PF_R | PF_W */
}

SECTIONS
{
    . = 0x1000000;   /* 16MB - user code virtual address */

    .entry : {
        *(.entry)
    } :text

    .text ALIGN(4096) : {
        *(.text*)
        *(.rodata*)
        *(.eh_frame*)
    } :text

    .data ALIGN(4096) : {
        *(.data*)
        *(.sdata*)
        *(.init_array*)
        *(.fini_array*)
        *(.ctors*)
        *(.dtors*)
    } :data

    .bss ALIGN(4096) : {
        *(.bss*)
        *(.sbss*)
        *(COMMON)
    } :data

    /DISCARD/ : {
        *(.comment*)
        *(.note*)
    }
}

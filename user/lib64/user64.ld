/* charOS-64 kullanici kutuphanesi test programi linker script'i.
 * Metin/rodata 0x40004000'ten RO+X; .data/.bss 0x4000A000'de RW+NX.
 * Kernel bu iki bolgeyi ayri bayraklarla esler (W^X). */
ENTRY(_start)

SECTIONS
{
    . = 0x40004000;
    .text : {
        *(.text.start)
        *(.text*)
    }
    .rodata : {
        *(.rodata*)
    }
    . = 0x4000A000;
    .data : {
        *(.data*)
    }
    .bss : {
        *(.bss*)
        *(COMMON)
    }
    /DISCARD/ : {
        *(.comment*)
        *(.note*)
        *(.eh_frame*)
    }
}

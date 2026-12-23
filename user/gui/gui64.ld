/* M2: charOS 64-bit GUI uygulamalari icin linker script.
 * Kod/rodata 0x40004000 RO+X; veri/BSS 0x40030000 RW+NX.
 * Kernel k64_spawn_gui_task bu yerlesimi blob basligindan yukler. */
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
    . = 0x40030000;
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

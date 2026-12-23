/* Linker script for charOS kernel (3I: 32-bit self-relocating KASLR) */
ENTRY(_start)

SECTIONS
{
    /* Kernel 1MB'dan başlasın (GRUB multiboot standardı); boot.s erken
     * aşamada imajı rastgele bir tabana kopyalayıp R_386_32 relokasyonlarını
     * uygular. */
    . = 1M;

    kernel_image_start = .;
    .text ALIGN(4K) :
    {
        KEEP(*(.multiboot))
        *(.text)
        *(.text.*)
        *(.rodata*)
        *(.eh_frame)
    }

    kernel_text_end = .;
    .data ALIGN(4K) :
    {
        *(.data)
        *(.data.*)
    }

    /* 3I: R_386_32 relokasyon ofsetleri (1MB'a gore), 0xFFFFFFFF sonlandirici */
    .kaslr_relocs ALIGN(4K) :
    {
        __kaslr_relocs_start = .;
        KEEP(*(.kaslr_relocs))
        __kaslr_relocs_end = .;
    }
    __kaslr_image_end = .;

    .bss ALIGN(4K) :
    {
        __bss_start = .;
        *(.bss)
        *(.bss.*)
        *(COMMON)
    }

    /* Kernel'in sonunu işaret et */
    kernel_end = .;
}

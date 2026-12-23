/* charOS 64-bit çekirdek (erken boot) linker script'i — PIE / KASLR.
 * Görüntü 0 tabanına göre linklenir; loader64 onu rastgele 2MB hizalı
 * bir fiziksel tabana yükler ve .rela.dyn (R_X86_64_RELATIVE) kayıtlarını
 * uygular. Böylece çekirdek giriş adresi ve sembolleri her boot'ta değişir. */
ENTRY(_start64)

PHDRS
{
    text    PT_LOAD FLAGS(5);   /* R X */
    data    PT_LOAD FLAGS(6);   /* R W */
    dynamic PT_DYNAMIC FLAGS(6);
}

SECTIONS
{
    . = 0x0;
    kernel64_start = .;

    .text ALIGN(4096) : {
        *(.text64)
        *(.text*)
        *(.rodata64)
        *(.rodata*)
    } :text

    .data ALIGN(4096) : {
        *(.data*)
    } :data

    .dynamic : {
        *(.dynamic)
    } :data :dynamic

    .rela.dyn : {
        *(.rela.dyn)
        *(.rela*)
    } :data

    .bss ALIGN(4096) : {
        *(.bss*)
        *(COMMON)
    } :data

    kernel64_end = .;

    /DISCARD/ : {
        *(.comment*)
        *(.note*)
        *(.eh_frame*)
    }
}

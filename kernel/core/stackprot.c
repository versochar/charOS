/* 3A: Çekirdek stack protector runtime'ı.
 * i386 GCC -mstack-protector-guard=global ile __stack_chk_guard okur ve
 * korunan fonksiyonların epilogunda __stack_chk_fail_local çağırır.
 * libgcc olmadığı için iki simgeyi de burada tanımlıyoruz. */
#include <core/stackprot.h>
#include <core/krand.h>
#include <drivers/serial.h>
#include <drivers/vga.h>

uint32_t __stack_chk_guard = 0x5A5A1234u;

void stack_chk_init(void) {
    uint32_t g = krand_next();
    if (!g) g = 0xA5A5C3C3u;
    __stack_chk_guard = g;
}

void __stack_chk_fail(void) {
    __asm__ volatile("cli");
    serial_puts("[SEC] KERNEL STACK SMASHING DETECTED -> halt\n");
    vga_puts("[SEC] kernel stack smashing detected\n");
    for (;;) __asm__ volatile("hlt");
}

/* i386 GCC'nin doğrudan çağırdığı yerel sarmalayıcı */
void __stack_chk_fail_local(void) {
    __stack_chk_fail();
}

/* Canary'nin rastgelelendiğini ve okunabilir olduğunu doğrula. */
void stack_chk_selftest_word(uint32_t* inout) {
    if (inout) *inout = __stack_chk_guard;
}

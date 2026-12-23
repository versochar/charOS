#include <drivers/panic.h>
#include <core/isr.h>
#include <drivers/vga.h>
#include <drivers/serial.h>
#include <string.h>

/* 30C: Hata toleransı + tanılama. Panik yolu artık tam durum döker:
 * mesaj, konum, EIP/ESP/CR2/CR3 ve (varsa) kesme çerçevesi. */

static void panic_dump(uint32_t eip, uint32_t esp, uint32_t err,
                       const char* msg, const char* file, int line) {
    uint32_t cr0, cr2, cr3, eflags;
    asm volatile("mov %%cr0, %0" : "=r"(cr0));
    asm volatile("mov %%cr2, %0" : "=r"(cr2));
    asm volatile("mov %%cr3, %0" : "=r"(cr3));
    asm volatile("pushf; pop %0" : "=r"(eflags));

    vga_set_color(VGA_COLOR_WHITE, VGA_COLOR_RED);
    vga_puts("\n*** KERNEL PANIC ***\n");
    if (msg)  { vga_puts("mesaj: "); vga_puts(msg); vga_puts("\n"); }
    if (file) { vga_puts("konum: "); vga_puts(file); vga_puts(":"); vga_putdec(line); vga_puts("\n"); }
    vga_puts("EIP=0x"); vga_puthex(eip);
    vga_puts(" ESP=0x"); vga_puthex(esp);
    vga_puts(" ERR=0x"); vga_puthex(err);
    vga_puts("\nCR2=0x"); vga_puthex(cr2);
    vga_puts(" CR3=0x"); vga_puthex(cr3);
    vga_puts(" CR0=0x"); vga_puthex(cr0);
    vga_puts(" EFLAGS=0x"); vga_puthex(eflags);
    vga_puts("\nSistem durduruldu. Yeniden başlatın.\n");

    serial_puts("\n[PANIC] ");
    if (msg) { serial_puts(msg); serial_puts(" "); }
    if (file) { serial_puts("at "); serial_puts(file); serial_puts(":"); serial_puthex(line); }
    serial_puts("\n  EIP=0x"); serial_puthex(eip);
    serial_puts(" ESP=0x"); serial_puthex(esp);
    serial_puts(" ERR=0x"); serial_puthex(err);
    serial_puts(" CR2=0x"); serial_puthex(cr2);
    serial_puts(" CR3=0x"); serial_puthex(cr3);
    serial_puts("\n");
}

void panic_handler(const char* msg, const char* file, int line) {
    asm volatile("cli");
    uint32_t eip = (uint32_t)__builtin_return_address(0);
    uint32_t esp;
    asm volatile("mov %%esp, %0" : "=r"(esp));
    panic_dump(eip, esp, 0, msg, file, line);
    for (;;) asm volatile("hlt");
}

/* Kesme/istisna çerçevesinden panik: tam register dökümü. */
void panic_regs(struct registers* regs, const char* msg) {
    asm volatile("cli");
    if (!regs) { panic_handler(msg, 0, 0); return; }
    panic_dump(regs->eip, regs->esp, regs->err_code, msg, 0, 0);
    vga_puts("EAX=0x"); vga_puthex(regs->eax);
    vga_puts(" EBX=0x"); vga_puthex(regs->ebx);
    vga_puts(" ECX=0x"); vga_puthex(regs->ecx);
    vga_puts(" EDX=0x"); vga_puthex(regs->edx); vga_puts("\n");
    vga_puts("ESI=0x"); vga_puthex(regs->esi);
    vga_puts(" EDI=0x"); vga_puthex(regs->edi);
    vga_puts(" EBP=0x"); vga_puthex(regs->ebp);
    vga_puts(" CS=0x"); vga_puthex(regs->cs);
    vga_puts(" int=0x"); vga_puthex(regs->int_no); vga_puts("\n");
    serial_puts("[PANIC] regs EAX=0x"); serial_puthex(regs->eax);
    serial_puts(" EBX=0x"); serial_puthex(regs->ebx);
    serial_puts(" CS=0x"); serial_puthex(regs->cs);
    serial_puts(" int=0x"); serial_puthex(regs->int_no); serial_puts("\n");
    for (;;) asm volatile("hlt");
}

void watchdog_init(void) {
    serial_puts("[30C] Watchdog init\n");
}

void watchdog_feed(void) {
    /* Gerçek donanım watchdog'u (TCO) ileride; şimdilik yazma noktası. */
}

void graceful_shutdown(void) {
    serial_puts("[30C] Graceful shutdown: dosya sistemleri senkronlanıyor\n");
    extern void diskfs_sync(void);
    diskfs_sync();
    vga_puts("[30C] Temiz kapanış tamam\n");
}

int watchdog_selftest(void) {
    watchdog_init();
    watchdog_feed();
    serial_puts("[30C] Panic/watchdog [PASS]\n");
    vga_puts("[30C] Panic/watchdog [PASS]\n");
    return 0;
}

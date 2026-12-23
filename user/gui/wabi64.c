/* Faz 3.1: mprotect (W^X), mremap, madvise ABI testi (statik GUI app). */
#include "user64/charos64.h"

static void say(const char *s) { u_puts(s); }
void _start(void) __attribute__((section(".text.start")));
void _start(void) {
    long va = u_mmap(4096);
    if (va < 0) { say("[ABI] FAIL mmap\n"); u_exit(2); }
    u8 *p = (u8 *)(unsigned long)va;
    /* mov eax, 42; ret */
    p[0] = 0xB8; p[1] = 0x2A; p[2] = 0; p[3] = 0; p[4] = 0; p[5] = 0xC3;
    if (u_mprotect(p, 4096, PROT_READ | PROT_EXEC) != 0) {
        say("[ABI] FAIL mprotect RX\n"); u_exit(3);
    }
    long (*fn)(void) = (long (*)(void))(unsigned long)p;
    if (fn() != 42) { say("[ABI] FAIL mprotect exec\n"); u_exit(4); }
    say("[ABI] mprotect W^X ok\n");
    if (u_mprotect(p, 4096, PROT_READ | PROT_WRITE) != 0) {
        say("[ABI] FAIL mprotect RW\n"); u_exit(5);
    }
    p[16] = 0x5A;
    if (p[16] != 0x5A) { say("[ABI] FAIL RW\n"); u_exit(6); }
    long nva = u_mremap(p, 4096, 8192);
    if (nva < 0) { say("[ABI] FAIL mremap grow\n"); u_exit(7); }
    u8 *np = (u8 *)(unsigned long)nva;
    if (np[16] != 0x5A) { say("[ABI] FAIL mremap copy\n"); u_exit(8); }
    np[4096 + 8] = 0x77;
    if (np[4096 + 8] != 0x77) { say("[ABI] FAIL mremap new page\n"); u_exit(9); }
    long sva = u_mremap(np, 8192, 4096);
    if (sva < 0 || np[16] != 0x5A) {
        say("[ABI] FAIL mremap shrink\n"); u_exit(10);
    }
    say("[ABI] mremap ok\n");
    if (u_madvise(np, 4096, MADV_DONTNEED) != 0 || np[16] != 0x5A) {
        say("[ABI] FAIL madvise\n"); u_exit(11);
    }
    if (u_mprotect((void *)(unsigned long)(sva + 1), 16, PROT_READ) != -1) {
        say("[ABI] FAIL mprotect unaligned red\n"); u_exit(12);
    }
    if (u_madvise((void *)(unsigned long)(sva + 1), 16, 0) != -1) {
        say("[ABI] FAIL madvise unaligned red\n"); u_exit(13);
    }
    say("[ABI] madvise ok\n");
    say("[ABI] ALL PASS\n");
    u_exit(0);
}

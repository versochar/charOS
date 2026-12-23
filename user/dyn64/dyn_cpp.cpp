/* Faz 3.12: minimal C++ calisma zamani destegi (libc.so icine baglanir).
 * new/delete + sanal cagri/guard kancalari; stdlib/exceptions/RTTI yok. */
#include "user64/charos64.h"

extern "C" {
void *__dso_handle = 0;
int __cxa_atexit(void (*)(void *), void *, void *) { return 0; }
void __cxa_finalize(void *) {}
void __cxa_pure_virtual(void) { abort(); }
int __cxa_guard_acquire(unsigned long long *g) { return *g == 0; }
void __cxa_guard_release(unsigned long long *g) { *g = 1; }
void __cxa_guard_abort(unsigned long long *) {}
}

void *operator new(usize n) {
    void *p = malloc(n ? n : 1);
    if (!p) abort();
    return p;
}
void *operator new[](usize n) { return operator new(n); }
void operator delete(void *p) noexcept { free(p); }
void operator delete[](void *p) noexcept { free(p); }
void operator delete(void *p, usize) noexcept { free(p); }
void operator delete[](void *p, usize) noexcept { free(p); }

/* 3G: Kullanıcı ASLR seçim yardımcıları (saf, host testli). */
#include <core/aslr.h>

uint32_t aslr_pick(uint32_t entropy, uint32_t min, uint32_t max, uint32_t align) {
    if (max < min) return min;
    if (align == 0) align = 1;
    uint32_t span = max - min;
    uint32_t count = span / align + 1;
    if (count == 0) count = 1;
    return min + (entropy % count) * align;
}

uint32_t aslr_stack_base(uint32_t entropy) {
    /* taban + ASLR_STACK_SIZE <= ASLR_STACK_MAX olsun */
    uint32_t max_base = ASLR_STACK_MAX - ASLR_STACK_SIZE;
    return aslr_pick(entropy, ASLR_STACK_MIN, max_base, ASLR_PAGE);
}

uint32_t aslr_brk_base(uint32_t entropy) {
    return aslr_pick(entropy, ASLR_BRK_MIN, ASLR_BRK_MAX, ASLR_PAGE);
}

uint32_t aslr_mmap_addr(uint32_t entropy, uint32_t len) {
    if (len == 0 || len > (ASLR_MMAP_MAX - ASLR_MMAP_MIN)) return 0;
    uint32_t pages = (len + ASLR_PAGE - 1) / ASLR_PAGE;
    uint32_t total_pages = (ASLR_MMAP_MAX - ASLR_MMAP_MIN) / ASLR_PAGE;
    if (pages > total_pages) return 0;
    uint32_t slots = total_pages - pages + 1;
    uint32_t idx = entropy % slots;
    return ASLR_MMAP_MIN + idx * ASLR_PAGE;
}

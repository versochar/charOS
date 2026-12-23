/* M1B: 64-bit ekran arka tamponu (RAM) + VRAM flush.
 * GOP framebuffer'i dogrudan kullaniciya acmak yerine PMM sayfalarindan
 * olusan bir arka tampon tutar; compositor bu tampona cizer, flush
 * dikdortgeni gercek VRAM'e kopyalar. */
#include "arch/x86_64/longmode.h"

#define GFX64_MAX_PAGES 4096ULL /* 16MB ust sinir */

static u64 gfx64_pages[GFX64_MAX_PAGES];
static u64 gfx64_npages = 0;
static u32 gfx64_w = 0, gfx64_h = 0, gfx64_fb_pitch = 0, gfx64_stride = 0;
static int gfx64_on = 0;
static u64 gfx64_flushes = 0;

int gfx64_init(u32 w, u32 h, u32 pitch) {
    if (gfx64_on) return 0;
    if (!w || !h || w > 4096 || h > 4096) return -1;
    u64 stride = (u64)w * 4ULL;
    u64 size = stride * (u64)h;
    u64 need = (size + 4095ULL) / 4096ULL;
    if (need == 0 || need > GFX64_MAX_PAGES) return -1;
    for (u64 i = 0; i < need; i++) {
        u64 p = pmm64_alloc_frame();
        if (!p) {
            for (u64 j = 0; j < i; j++) pmm64_free_frame(gfx64_pages[j]);
            gfx64_npages = 0;
            return -1;
        }
        volatile u8 *fp = (volatile u8 *)p;
        for (u64 j = 0; j < 4096; j++) fp[j] = 0;
        gfx64_pages[i] = p;
    }
    gfx64_npages = need;
    gfx64_w = w;
    gfx64_h = h;
    gfx64_fb_pitch = pitch;
    gfx64_stride = (u32)stride;
    gfx64_flushes = 0;
    gfx64_on = 1;
    return 0;
}

int gfx64_active(void) { return gfx64_on; }

void gfx64_info(u32 *w, u32 *h, u32 *pitch, u32 *bpp) {
    if (w) *w = gfx64_w;
    if (h) *h = gfx64_h;
    if (pitch) *pitch = gfx64_stride;
    if (bpp) *bpp = 32;
}

u64 gfx64_page_count(void) { return gfx64_npages; }

u64 gfx64_page_phys(u64 idx) {
    if (!gfx64_on || idx >= gfx64_npages) return 0;
    return gfx64_pages[idx];
}

u64 gfx64_flush_count(void) { return gfx64_flushes; }

static u32 gfx64_read_pixel_raw(u32 x, u32 y) {
    u64 off = (u64)y * (u64)gfx64_stride + (u64)x * 4ULL;
    u64 pg = off >> 12;
    u64 po = off & 0xFFFULL;
    if (pg >= gfx64_npages) return 0;
    volatile u8 *p = (volatile u8 *)(gfx64_pages[pg] + po);
    return (u32)p[0] | ((u32)p[1] << 8) | ((u32)p[2] << 16) | ((u32)p[3] << 24);
}

u32 gfx64_read_pixel(u32 x, u32 y) {
    if (!gfx64_on || x >= gfx64_w || y >= gfx64_h) return 0;
    return gfx64_read_pixel_raw(x, y);
}

int gfx64_flush_to(void *fb, u32 fb_pitch, u32 x, u32 y, u32 w, u32 h) {
    if (!gfx64_on || !fb) return -1;
    if (x >= gfx64_w || y >= gfx64_h) return 0;
    if (w > gfx64_w - x) w = gfx64_w - x;
    if (h > gfx64_h - y) h = gfx64_h - y;
    if (w == 0 || h == 0) return 0;
    u8 *dst_base = (u8 *)fb;
    for (u32 yy = 0; yy < h; yy++) {
        u32 sy = y + yy;
        u8 *dst = dst_base + (u64)sy * (u64)fb_pitch + (u64)x * 4ULL;
        u64 off = (u64)sy * (u64)gfx64_stride + (u64)x * 4ULL;
        u32 rem = w * 4u;
        while (rem > 0) {
            u64 pg = off >> 12;
            u64 po = off & 0xFFFULL;
            u32 chunk = 4096u - (u32)po;
            if (chunk > rem) chunk = rem;
            if (pg >= gfx64_npages) return -1;
            const u8 *src = (const u8 *)(gfx64_pages[pg] + po);
            u32 left = chunk;
            /* Fiziksel VRAM (UC) icin byte yerine 64-bit rep movsq: ~8x daha az
             * MMIO yazma islemi; 1080p tam kare flush'i makul sureye indirir. */
            u64 n8 = (u64)(left >> 3);
            if (n8) {
                __asm__ volatile("cld; rep movsq" : "+S"(src), "+D"(dst), "+c"(n8) :: "memory");
                left -= (u32)((left >> 3) << 3);
            }
            while (left > 0) { *dst++ = *src++; left--; }
            off += chunk;
            rem -= chunk;
        }
    }
    __asm__ volatile("sfence" ::: "memory");
    gfx64_flushes++;
    (void)gfx64_fb_pitch;
    return 0;
}

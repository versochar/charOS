/* charOS 64-bit GPU 2D/3D kompozit motoru (yazilim rasterizer backend).
 *
 * Tasarim: llvmpipe benzeri tek çekirdekli yazilim GPU'su. Kompozitor
 * pencere yuzeylerini 2D dolgu ve 3D dokulu dortgen/ucgen komutlariyla
 * hedef framebuffer'a cizer. API ayri bir donanim surucusune bagimli
 * degildir; gercek i915/KMS/virgl yolu geldiginde ayni komut yuzeyi
 * donanima yonlendirilebilir. */
#ifndef CHAROS_USER_GPUCOMP64_H
#define CHAROS_USER_GPUCOMP64_H

#ifndef CHAROS64_USER_H
#include <stdint.h>
typedef uint64_t u64;
typedef int64_t i64;
typedef uint32_t u32;
typedef int32_t i32;
typedef uint16_t u16;
typedef uint8_t u8;
#endif

#define GPU64_FILTER_NEAREST 0
#define GPU64_FILTER_LINEAR  1

/* Hedef/source yuzeyi; stride u32 cinsindendir (piksel). */
struct gpu64_surf {
    u32 *pix;
    i32 w;
    i32 h;
    i32 stride;
};

/* 3D vertex: ekran x/y tam sayi piksel; u/v Q16.16 texel koordinati;
 * w Q16.16 perspektif bolumu (65536 = 1.0); color solid ucgen icin 0xRRGGBB
 * (ust bayt 0 = opak, 1..254 = alfa). */
struct gpu64_vertex {
    i32 x, y;
    i32 u, v;
    i32 w;
    u32 color;
};

/* Dortgen sirasi: sol-ust, sag-ust, sag-alt, sol-alt. */
struct gpu64_quad {
    struct gpu64_vertex v[4];
};

/* [PERF] GPU telemetrisi (kumulatif; gpu64_clear_perf ile sifirlanir). */
struct gpu64_stats {
    u32 frames;
    u32 fills;
    u32 blits;
    u32 quads;
    u32 tris;
    u32 fast_blits;
    u32 linear_blits;
    u32 blend_pixels;
    u64 texels;
    u64 pixels;
};

void gpu64_init(u32 *target, i32 w, i32 h, i32 stride);
void gpu64_begin_frame(void);
void gpu64_set_clip(i32 x0, i32 y0, i32 x1, i32 y1);
void gpu64_fill_rect(i32 x, i32 y, i32 w, i32 h, u32 color);
void gpu64_blit(const struct gpu64_surf *src,
                i32 dx, i32 dy, i32 dw, i32 dh,
                i32 sx, i32 sy, i32 sw, i32 sh,
                u32 alpha, int filter);
void gpu64_draw_quad(const struct gpu64_surf *tex,
                     const struct gpu64_quad *q,
                     u32 color, u32 alpha, int filter);
void gpu64_draw_triangle(const struct gpu64_surf *tex,
                         const struct gpu64_vertex *a,
                         const struct gpu64_vertex *b,
                         const struct gpu64_vertex *c,
                         u32 color, u32 alpha, int filter);
const struct gpu64_stats *gpu64_stats(void);
void gpu64_clear_perf(void);

#endif /* CHAROS_USER_GPUCOMP64_H */

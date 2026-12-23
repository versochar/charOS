/* charOS GPU 2D/3D kompozit motoru — yazilim rasterizer backend.
 * 2D: klip + 64-bit hizli dolgu/kopya, alfa harman, nearest/linear olcekleme.
 * 3D: kenar fonksiyonlu ucgen rasterizer, perspektif bolumlu UV, alfa harman.
 * Tum renkler 0x00RRGGBB (ust bayt 0 = opak; 1..254 = alfa). */
#include "user64/charos64.h"
#include "user64/gpucomp64.h"

static struct gpu64_surf g_dst;
static i32 g_cx0, g_cy0, g_cx1, g_cy1;
static struct gpu64_stats g_st;

static inline u32 rgb_of(u32 c) { return c & 0x00FFFFFFu; }
static inline u32 alpha_of(u32 c) {
    u32 a = c >> 24;
    return a ? a : 255u;
}
static inline u32 blend_rgb(u32 dst, u32 src, u32 a) {
    if (a >= 255u) return rgb_of(src);
    if (a == 0u) return rgb_of(dst);
    u32 ia = 255u - a;
    u32 dr = (dst >> 16) & 255u, dg = (dst >> 8) & 255u, db = dst & 255u;
    u32 sr = (src >> 16) & 255u, sg = (src >> 8) & 255u, sb = src & 255u;
    u32 r = (sr * a + dr * ia + 127u) / 255u;
    u32 g = (sg * a + dg * ia + 127u) / 255u;
    u32 b = (sb * a + db * ia + 127u) / 255u;
    return (r << 16) | (g << 8) | b;
}

void gpu64_init(u32 *target, i32 w, i32 h, i32 stride) {
    g_dst.pix = target;
    g_dst.w = w;
    g_dst.h = h;
    g_dst.stride = stride;
    g_cx0 = 0; g_cy0 = 0; g_cx1 = w; g_cy1 = h;
    g_st.frames = 0; g_st.fills = 0; g_st.blits = 0; g_st.quads = 0;
    g_st.tris = 0; g_st.fast_blits = 0; g_st.linear_blits = 0;
    g_st.blend_pixels = 0; g_st.texels = 0; g_st.pixels = 0;
}

void gpu64_begin_frame(void) { g_st.frames++; }

void gpu64_set_clip(i32 x0, i32 y0, i32 x1, i32 y1) {
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > g_dst.w) x1 = g_dst.w;
    if (y1 > g_dst.h) y1 = g_dst.h;
    if (x1 < x0) x1 = x0;
    if (y1 < y0) y1 = y0;
    g_cx0 = x0; g_cy0 = y0; g_cx1 = x1; g_cy1 = y1;
}

const struct gpu64_stats *gpu64_stats(void) { return &g_st; }

void gpu64_clear_perf(void) {
    u32 frames = g_st.frames;
    g_st.fills = 0; g_st.blits = 0; g_st.quads = 0; g_st.tris = 0;
    g_st.fast_blits = 0; g_st.linear_blits = 0; g_st.blend_pixels = 0;
    g_st.texels = 0; g_st.pixels = 0; g_st.frames = frames;
}

void gpu64_fill_rect(i32 x, i32 y, i32 w, i32 h, u32 color) {
    if (!g_dst.pix || w <= 0 || h <= 0) return;
    i32 x0 = x, y0 = y, x1 = x + w, y1 = y + h;
    if (x0 < g_cx0) x0 = g_cx0;
    if (y0 < g_cy0) y0 = g_cy0;
    if (x1 > g_cx1) x1 = g_cx1;
    if (y1 > g_cy1) y1 = g_cy1;
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > g_dst.w) x1 = g_dst.w;
    if (y1 > g_dst.h) y1 = g_dst.h;
    if (x0 >= x1 || y0 >= y1) return;
    g_st.fills++;
    u32 a = alpha_of(color);
    u32 rgb = rgb_of(color);
    u64 c2 = ((u64)rgb << 32) | (u64)rgb;
    for (i32 yy = y0; yy < y1; yy++) {
        u32 *row = g_dst.pix + (u64)yy * (u64)g_dst.stride;
        if (a >= 255u) {
            i32 xx = x0;
            if ((xx & 1) && xx < x1) row[xx++] = rgb;
            while (xx + 1 < x1) {
                *(u64 *)(void *)&row[xx] = c2;
                xx += 2;
            }
            if (xx < x1) row[xx] = rgb;
            g_st.texels += (u64)(x1 - x0);
        } else {
            for (i32 xx = x0; xx < x1; xx++) {
                row[xx] = blend_rgb(row[xx], rgb, a);
                g_st.blend_pixels++;
            }
            g_st.texels += (u64)(x1 - x0);
        }
        g_st.pixels += (u64)(x1 - x0);
    }
}

/* 2D blit: kaynak dikdortgeni (sx,sy,sw,sh) hedef (dx,dy,dw,dh)'e cizer. */
static void blit_impl(const struct gpu64_surf *src,
                      i32 dx, i32 dy, i32 dw, i32 dh,
                      i32 sx, i32 sy, i32 sw, i32 sh,
                      u32 alpha, int filter) {
    if (!src || !src->pix || !g_dst.pix) return;
    if (dw <= 0 || dh <= 0 || sw <= 0 || sh <= 0) return;
    if (sx < 0) { sw += sx; sx = 0; }
    if (sy < 0) { sh += sy; sy = 0; }
    if (sx + sw > src->w) sw = src->w - sx;
    if (sy + sh > src->h) sh = src->h - sy;
    if (sw <= 0 || sh <= 0) return;
    i32 x0 = dx, y0 = dy, x1 = dx + dw, y1 = dy + dh;
    if (x0 < g_cx0) x0 = g_cx0;
    if (y0 < g_cy0) y0 = g_cy0;
    if (x1 > g_cx1) x1 = g_cx1;
    if (y1 > g_cy1) y1 = g_cy1;
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > g_dst.w) x1 = g_dst.w;
    if (y1 > g_dst.h) y1 = g_dst.h;
    if (x0 >= x1 || y0 >= y1) return;
    if (filter == GPU64_FILTER_LINEAR) g_st.linear_blits++;
    u32 base_alpha = alpha > 255u ? 255u : alpha;

    /* 1:1 opak kopya hizli yolu (64-bit cift piksel). */
    if (sw == dw && sh == dh && base_alpha >= 255u) {
        i32 copy_x = x0 - dx;
        g_st.fast_blits++;
        for (i32 y = y0; y < y1; y++) {
            i32 syy = sy + (y - dy);
            if (syy < 0 || syy >= src->h) continue;
            const u32 *srow = src->pix + (u64)syy * (u64)src->stride +
                              (u64)(sx + copy_x);
            u32 *drow = g_dst.pix + (u64)y * (u64)g_dst.stride + (u64)x0;
            i32 n = x1 - x0;
            i32 i = 0;
            /* 1:1 eslemede linear/nearest ayni texel'e duser; ust bayt 0 ise
             * ham 64-bit kopya, gizli alfa varsa piksel harmani. */
            if ((n & 1) && n > 0) {
                u32 sp0 = srow[0];
                if ((sp0 >> 24) == 0) drow[0] = rgb_of(sp0);
                else { drow[0] = blend_rgb(drow[0], sp0, alpha_of(sp0)); g_st.blend_pixels++; }
                i = 1;
            }
            while (i + 1 < n) {
                u32 s0 = srow[i], s1 = srow[i + 1];
                if ((s0 >> 24) == 0 && (s1 >> 24) == 0) {
                    *(u64 *)(void *)&drow[i] =
                        (u64)rgb_of(s0) | ((u64)rgb_of(s1) << 32);
                } else {
                    drow[i] = blend_rgb(drow[i], s0, alpha_of(s0));
                    drow[i + 1] = blend_rgb(drow[i + 1], s1, alpha_of(s1));
                    g_st.blend_pixels += 2;
                }
                i += 2;
            }
            if (i < n) {
                u32 sp = srow[i];
                drow[i] = blend_rgb(drow[i], sp, alpha_of(sp));
                if ((sp >> 24) != 0) g_st.blend_pixels++;
            }
            g_st.texels += (u64)n;
            g_st.pixels += (u64)n;
            (void)copy_x;
        }
        return;
    }

    /* Genel olcekli/alfa yol: 16.16 kaynak adimlari. */
    i64 fx0 = ((i64)(x0 - dx) * (i64)sw << 16) / (i64)dw;
    i64 fy0 = ((i64)(y0 - dy) * (i64)sh << 16) / (i64)dh;
    i64 stepx = ((i64)sw << 16) / (i64)dw;
    i64 stepy = ((i64)sh << 16) / (i64)dh;
    if (stepx < 1) stepx = 1;
    if (stepy < 1) stepy = 1;
    i64 fy = fy0;
    int fast_near = (filter == GPU64_FILTER_NEAREST && base_alpha >= 255u);
    if (fast_near) g_st.fast_blits++;
    for (i32 y = y0; y < y1; y++, fy += stepy) {
        i64 syq = fy >> 16;
        if (syq < 0) syq = 0;
        if (syq >= sh) syq = sh - 1;
        i32 syi = sy + (i32)syq;
        if (syi < 0 || syi >= src->h) continue;
        const u32 *srow = src->pix + (u64)syi * (u64)src->stride + (u64)sx;
        u32 *drow = g_dst.pix + (u64)y * (u64)g_dst.stride;
        i64 fx = fx0;
        for (i32 x = x0; x < x1; x++, fx += stepx) {
            u32 sp;
            if (fast_near) {
                i64 sxq = fx >> 16;
                if (sxq < 0) sxq = 0;
                if (sxq >= sw) sxq = sw - 1;
                sp = srow[sxq];
                u32 sa = sp >> 24;
                if (sa == 0) drow[x] = rgb_of(sp);
                else { drow[x] = blend_rgb(drow[x], sp, sa); g_st.blend_pixels++; }
                g_st.texels++;
                continue;
            }
            if (filter == GPU64_FILTER_LINEAR) {
                i64 qx = fx;
                i64 qy = fy;
                i32 tx = (i32)(qx >> 16), ty = (i32)(qy >> 16);
                if (tx < 0) tx = 0;
                if (ty < 0) ty = 0;
                if (tx >= sw) tx = sw - 1;
                if (ty >= sh) ty = sh - 1;
                i32 tx1 = tx + 1 < sw ? tx + 1 : sw - 1;
                i32 ty1 = ty + 1 < sh ? ty + 1 : sh - 1;
                u32 fxq = (u32)(qx & 0xFFFF), fyq = (u32)(qy & 0xFFFF);
                i32 sy1 = sy + ty1;
                const u32 *row1 = (sy1 >= 0 && sy1 < src->h)
                    ? src->pix + (u64)sy1 * (u64)src->stride + (u64)sx : srow;
                u32 p00 = srow[tx], p01 = srow[tx1];
                u32 p10 = row1[tx], p11 = row1[tx1];
                u32 w00 = (u32)(((u64)(65536u - fxq) * (65536u - fyq)) >> 16);
                u32 w01 = (u32)(((u64)fxq * (65536u - fyq)) >> 16);
                u32 w10 = (u32)(((u64)(65536u - fxq) * fyq) >> 16);
                u32 w11 = (u32)(((u64)fxq * fyq) >> 16);
                u32 r = (((p00 >> 16) & 255u) * w00 +
                         ((p01 >> 16) & 255u) * w01 +
                         ((p10 >> 16) & 255u) * w10 +
                         ((p11 >> 16) & 255u) * w11) >> 16;
                u32 g = (((p00 >> 8) & 255u) * w00 +
                         ((p01 >> 8) & 255u) * w01 +
                         ((p10 >> 8) & 255u) * w10 +
                         ((p11 >> 8) & 255u) * w11) >> 16;
                u32 b = ((p00 & 255u) * w00 + (p01 & 255u) * w01 +
                         (p10 & 255u) * w10 + (p11 & 255u) * w11) >> 16;
                sp = (r << 16) | (g << 8) | b;
            } else {
                i64 sxq = fx >> 16;
                if (sxq < 0) sxq = 0;
                if (sxq >= sw) sxq = sw - 1;
                sp = srow[sxq];
            }
            u32 sa = alpha_of(sp);
            u32 ea = (base_alpha * sa) / 255u;
            if (ea >= 255u) drow[x] = rgb_of(sp);
            else { drow[x] = blend_rgb(drow[x], sp, ea); g_st.blend_pixels++; }
            g_st.texels++;
        }
        g_st.pixels += (u64)(x1 - x0);
    }
}

void gpu64_blit(const struct gpu64_surf *src,
                i32 dx, i32 dy, i32 dw, i32 dh,
                i32 sx, i32 sy, i32 sw, i32 sh,
                u32 alpha, int filter) {
    g_st.blits++;
    blit_impl(src, dx, dy, dw, dh, sx, sy, sw, sh, alpha, filter);
}

static inline i64 edge2(i32 ax, i32 ay, i32 bx, i32 by, i32 px, i32 py) {
    return ((i64)(bx - ax) * (i64)(py - ay) -
            (i64)(by - ay) * (i64)(px - ax));
}

static u32 sample_tex(const struct gpu64_surf *tex, i64 u, i64 v, int filter) {
    i32 w = tex->w, h = tex->h;
    if (w <= 0 || h <= 0) return 0;
    i32 tx = (i32)(u >> 16), ty = (i32)(v >> 16);
    if (tx < 0) tx = 0;
    if (ty < 0) ty = 0;
    if (tx >= w) tx = w - 1;
    if (ty >= h) ty = h - 1;
    const u32 *row = tex->pix + (u64)ty * (u64)tex->stride;
    if (filter != GPU64_FILTER_LINEAR) return row[tx];
    i32 tx1 = tx + 1 < w ? tx + 1 : w - 1;
    i32 ty1 = ty + 1 < h ? ty + 1 : h - 1;
    const u32 *row1 = tex->pix + (u64)ty1 * (u64)tex->stride;
    u32 fx = (u32)(u & 0xFFFF), fy = (u32)(v & 0xFFFF);
    u32 p00 = row[tx], p01 = row[tx1], p10 = row1[tx], p11 = row1[tx1];
    u32 w00 = (u32)(((u64)(65536u - fx) * (65536u - fy)) >> 16);
    u32 w01 = (u32)(((u64)fx * (65536u - fy)) >> 16);
    u32 w10 = (u32)(((u64)(65536u - fx) * fy) >> 16);
    u32 w11 = (u32)(((u64)fx * fy) >> 16);
    u32 r = (((p00 >> 16) & 255u) * w00 + ((p01 >> 16) & 255u) * w01 +
             ((p10 >> 16) & 255u) * w10 + ((p11 >> 16) & 255u) * w11) >> 16;
    u32 g = (((p00 >> 8) & 255u) * w00 + ((p01 >> 8) & 255u) * w01 +
             ((p10 >> 8) & 255u) * w10 + ((p11 >> 8) & 255u) * w11) >> 16;
    u32 b = ((p00 & 255u) * w00 + (p01 & 255u) * w01 +
             (p10 & 255u) * w10 + (p11 & 255u) * w11) >> 16;
    return (r << 16) | (g << 8) | b;
}

static void tri_impl(const struct gpu64_surf *tex,
                     const struct gpu64_vertex *a,
                     const struct gpu64_vertex *b,
                     const struct gpu64_vertex *c,
                     u32 color, u32 alpha, int filter) {
    if (!a || !b || !c || !g_dst.pix) return;
    if (tex && !tex->pix) return;
    i32 minx = a->x < b->x ? a->x : b->x;
    if (c->x < minx) minx = c->x;
    i32 maxx = a->x > b->x ? a->x : b->x;
    if (c->x > maxx) maxx = c->x;
    i32 miny = a->y < b->y ? a->y : b->y;
    if (c->y < miny) miny = c->y;
    i32 maxy = a->y > b->y ? a->y : b->y;
    if (c->y > maxy) maxy = c->y;
    if (minx < g_cx0) minx = g_cx0;
    if (miny < g_cy0) miny = g_cy0;
    if (maxx >= g_cx1) maxx = g_cx1 - 1;
    if (maxy >= g_cy1) maxy = g_cy1 - 1;
    if (minx > maxx || miny > maxy) return;
    /* Iki kat koordinat: piksel merkezleri kenar uzerine dusmez. */
    i32 ax = a->x * 2, ay = a->y * 2;
    i32 bx = b->x * 2, by = b->y * 2;
    i32 cx = c->x * 2, cy = c->y * 2;
    i64 area = edge2(ax, ay, bx, by, cx, cy);
    if (area == 0) return;
    int neg = area < 0;
    i64 area_abs = neg ? -area : area;
    i64 w0 = a->w, w1 = b->w, w2 = c->w;
    if (w0 < 32768) w0 = 32768;
    if (w1 < 32768) w1 = 32768;
    if (w2 < 32768) w2 = 32768;
    if (w0 > 524288) w0 = 524288;
    if (w1 > 524288) w1 = 524288;
    if (w2 > 524288) w2 = 524288;
    i64 iw0 = (1LL << 32) / w0;
    i64 iw1 = (1LL << 32) / w1;
    i64 iw2 = (1LL << 32) / w2;
    u32 base_a = alpha > 255u ? 255u : alpha;
    u32 solid = tex ? 0u : rgb_of(color);
    u32 solid_a = tex ? 0u : alpha_of(color);
    if (tex && base_a < 255u) g_st.blend_pixels++; /* yaklasik sayac */
    for (i32 y = miny; y <= maxy; y++) {
        i32 py = y * 2 + 1;
        u32 *drow = g_dst.pix + (u64)y * (u64)g_dst.stride;
        for (i32 x = minx; x <= maxx; x++) {
            i32 px = x * 2 + 1;
            i64 l0 = edge2(ax, ay, bx, by, px, py);
            i64 l1 = edge2(bx, by, cx, cy, px, py);
            i64 l2 = edge2(cx, cy, ax, ay, px, py);
            if (neg) { l0 = -l0; l1 = -l1; l2 = -l2; }
            if (l0 < 0 || l1 < 0 || l2 < 0) continue;
            if (tex) {
                i64 f0 = (l0 << 16) / area_abs;
                i64 f1 = (l1 << 16) / area_abs;
                i64 f2 = 65536 - f0 - f1;
                if (f2 < 0) f2 = 0;
                i64 pw0 = (f0 * iw0) >> 16;
                i64 pw1 = (f1 * iw1) >> 16;
                i64 pw2 = (f2 * iw2) >> 16;
                i64 den = pw0 + pw1 + pw2;
                if (den <= 0) continue;
                i64 u = ((i64)a->u * pw0 + (i64)b->u * pw1 +
                         (i64)c->u * pw2) / den;
                i64 v = ((i64)a->v * pw0 + (i64)b->v * pw1 +
                         (i64)c->v * pw2) / den;
                u32 sp = sample_tex(tex, u, v, filter);
                u32 sa = alpha_of(sp);
                u32 ea = (base_a * sa) / 255u;
                if (ea >= 255u) drow[x] = rgb_of(sp);
                else { drow[x] = blend_rgb(drow[x], sp, ea); g_st.blend_pixels++; }
                g_st.texels++;
            } else {
                u32 ea = (base_a * solid_a) / 255u;
                if (ea >= 255u) drow[x] = solid;
                else { drow[x] = blend_rgb(drow[x], solid, ea); g_st.blend_pixels++; }
            }
            g_st.pixels++;
        }
    }
}

void gpu64_draw_triangle(const struct gpu64_surf *tex,
                         const struct gpu64_vertex *a,
                         const struct gpu64_vertex *b,
                         const struct gpu64_vertex *c,
                         u32 color, u32 alpha, int filter) {
    g_st.tris++;
    tri_impl(tex, a, b, c, color, alpha, filter);
}

void gpu64_draw_quad(const struct gpu64_surf *tex,
                     const struct gpu64_quad *q,
                     u32 color, u32 alpha, int filter) {
    if (!q) return;
    g_st.quads++;
    const struct gpu64_vertex *v0 = &q->v[0], *v1 = &q->v[1];
    const struct gpu64_vertex *v2 = &q->v[2], *v3 = &q->v[3];
    /* Eksen hizali, tam doku kaplayan dortgen -> 2D hizli yol. */
    if (tex && tex->pix && v0->y == v1->y && v1->x == v2->x &&
        v2->y == v3->y && v3->x == v0->x &&
        v0->x < v1->x && v0->y < v2->y &&
        v0->u == 0 && v0->v == 0 &&
        v1->u == (tex->w << 16) && v1->v == 0 &&
        v2->u == (tex->w << 16) && v2->v == (tex->h << 16) &&
        v3->u == 0 && v3->v == (tex->h << 16)) {
        blit_impl(tex, v0->x, v0->y, v1->x - v0->x, v2->y - v0->y,
                  0, 0, tex->w, tex->h, alpha, filter);
        return;
    }
    g_st.tris += 2;
    tri_impl(tex, v0, v1, v2, color, alpha, filter);
    tri_impl(tex, v0, v2, v3, color, alpha, filter);
}

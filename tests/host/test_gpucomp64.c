/* GPU 2D/3D kompozit motoru host testi: klip, 64-bit dolgu/kopya, alfa,
 * nearest/linear olcekleme, 2D dortgen hizli yolu, 3D ucgen/perspektif
 * dokulu dortgen ve 1920x1080 hedef boyutu. Calistirma: make test-gpucomp64 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "user64/gpucomp64.h"

static int fails = 0;
#define CHECK(c, msg) do { \
    if (!(c)) { printf("FAIL %s\n", msg); fails++; } \
    else { printf("PASS %s\n", msg); } \
} while (0)

static u32 pk(u32 rgb) { return rgb & 0x00FFFFFFu; }
static int near(u32 a, int v, int tol) {
    int x = (int)(((a >> 16) & 255u) + ((a >> 8) & 255u) + (a & 255u));
    return x >= (v - tol) * 3 && x <= (v + tol) * 3;
}

int main(void) {
    u32 fb[64 * 64];
    memset(fb, 0, sizeof(fb));
    gpu64_init(fb, 64, 64, 64);
    gpu64_set_clip(4, 4, 20, 20);
    gpu64_fill_rect(0, 0, 30, 30, 0x00FF0000u);
    CHECK(pk(fb[4 * 64 + 4]) == 0x00FF0000u, "2D klip icinde dolgu");
    CHECK(pk(fb[3 * 64 + 3]) == 0, "2D klip disinda dolgu yok");
    CHECK(pk(fb[20 * 64 + 20]) == 0, "2D klip sag-alt siniri");
    const struct gpu64_stats *st = gpu64_stats();
    CHECK(st->fills == 1 && st->pixels == 256, "2D dolgu telemetrisi");

    gpu64_set_clip(0, 0, 64, 64);
    memset(fb, 0, sizeof(fb));
    gpu64_fill_rect(10, 10, 4, 4, 0x80FFFFFFu);
    u32 blend = fb[11 * 64 + 11];
    CHECK(near(blend, 127, 2), "2D alfa harman");
    CHECK(gpu64_stats()->blend_pixels >= 16, "2D alfa sayaci");

    u32 tex[8 * 8];
    for (int y = 0; y < 8; y++)
        for (int x = 0; x < 8; x++)
            tex[y * 8 + x] = ((u32)(x * 32) << 16) | ((u32)(y * 32) << 8);
    struct gpu64_surf tsurf = { tex, 8, 8, 8 };
    memset(fb, 0, sizeof(fb));
    gpu64_clear_perf();
    gpu64_blit(&tsurf, 5, 6, 8, 8, 0, 0, 8, 8, 255u, GPU64_FILTER_NEAREST);
    CHECK(pk(fb[6 * 64 + 5]) == pk(tex[0]) &&
          pk(fb[13 * 64 + 12]) == pk(tex[7 * 8 + 7]), "2D 1:1 blit kopya");
    CHECK(gpu64_stats()->fast_blits == 1, "2D 64-bit hizli kopya yolu");

    u32 tiny[4] = { 0x00FF0000u, 0x0000FF00u,
                    0x000000FFu, 0x00FFFFFFu };
    struct gpu64_surf ts = { tiny, 2, 2, 2 };
    memset(fb, 0, sizeof(fb));
    gpu64_blit(&ts, 0, 0, 4, 4, 0, 0, 2, 2, 255u, GPU64_FILTER_NEAREST);
    CHECK(pk(fb[0]) == 0x00FF0000u && pk(fb[3]) == 0x0000FF00u &&
          pk(fb[3 * 64]) == 0x000000FFu &&
          pk(fb[3 * 64 + 3]) == 0x00FFFFFFu, "2D nearest olcekleme");

    memset(fb, 0, sizeof(fb));
    gpu64_blit(&ts, 0, 0, 16, 16, 0, 0, 2, 2, 255u, GPU64_FILTER_LINEAR);
    u32 mid = fb[4 * 64 + 4];
    CHECK(((mid >> 16) & 255u) > 100 && ((mid >> 8) & 255u) > 100 &&
          (mid & 255u) > 100, "2D bilinear ornekleme");
    CHECK(gpu64_stats()->linear_blits >= 1, "2D linear telemetrisi");

    memset(fb, 0, sizeof(fb));
    gpu64_clear_perf();
    struct gpu64_quad q;
    for (int i = 0; i < 4; i++) { q.v[i].u = 0; q.v[i].v = 0; q.v[i].w = 65536; q.v[i].color = 0; }
    q.v[0].x = 2;  q.v[0].y = 2;  q.v[0].u = 0;
    q.v[1].x = 18; q.v[1].y = 2;  q.v[1].u = 8 << 16;
    q.v[2].x = 18; q.v[2].y = 18; q.v[2].u = 8 << 16; q.v[2].v = 8 << 16;
    q.v[3].x = 2;  q.v[3].y = 18; q.v[3].v = 8 << 16;
    gpu64_draw_quad(&tsurf, &q, 0, 255u, GPU64_FILTER_NEAREST);
    CHECK(gpu64_stats()->quads == 1 && gpu64_stats()->tris == 0,
          "2D eksen-hizali dortgen 3D ucgen yoluna dusmez");
    CHECK(pk(fb[2 * 64 + 4]) == 0x00200000u,
          "2D dortgen doku ornekleme");

    /* 3D solid ucgen + alfa */
    gpu64_set_clip(0, 0, 64, 64);
    memset(fb, 0, sizeof(fb));
    gpu64_clear_perf();
    struct gpu64_vertex a = { 4, 4, 0, 0, 65536, 0x00FF8800u };
    struct gpu64_vertex b = { 52, 4, 0, 0, 65536, 0x00FF8800u };
    struct gpu64_vertex c = { 4, 52, 0, 0, 65536, 0x00FF8800u };
    gpu64_draw_triangle(0, &a, &b, &c, 0x00FF8800u, 255u, GPU64_FILTER_NEAREST);
    CHECK(pk(fb[8 * 64 + 8]) == 0x00FF8800u, "3D solid ucgen raster");
    CHECK(pk(fb[48 * 64 + 48]) == 0, "3D ucgen disi bos");
    CHECK(gpu64_stats()->tris == 1, "3D ucgen telemetrisi");

    /* 3D perspektif dokulu, dondurulmus dortgen */
    gpu64_clear_perf();
    memset(fb, 0x00202020, sizeof(fb));
    q.v[0].x = 30; q.v[0].y = 4;  q.v[0].u = 0;            q.v[0].v = 0;
    q.v[1].x = 58; q.v[1].y = 26; q.v[1].u = 8 << 16;      q.v[1].v = 0;
    q.v[2].x = 30; q.v[2].y = 58; q.v[2].u = 8 << 16;      q.v[2].v = 8 << 16;
    q.v[3].x = 6;  q.v[3].y = 26; q.v[3].u = 0;            q.v[3].v = 8 << 16;
    q.v[0].w = 65536; q.v[1].w = 49152; q.v[2].w = 65536; q.v[3].w = 81920;
    gpu64_draw_quad(&tsurf, &q, 0, 255u, GPU64_FILTER_NEAREST);
    CHECK(gpu64_stats()->quads == 1 && gpu64_stats()->tris == 2,
          "3D dondurulmus dortgen iki ucgen");
    u32 center = fb[30 * 64 + 30];
    CHECK(center != 0x00202020u, "3D dokulu dortgen merkezde ornekledi");
    int changed = 0;
    for (int i = 0; i < 64 * 64; i++)
        if (pk(fb[i]) != 0x00202020u) changed++;
    CHECK(changed > 200, "3D dortgen kaplama alani");

    /* alfa harmanli 3D ucgen */
    memset(fb, 0, sizeof(fb));
    a.x = 4; a.y = 4; b.x = 52; b.y = 4; c.x = 4; c.y = 52;
    gpu64_draw_triangle(0, &a, &b, &c, 0x80FFFFFFu, 128u, GPU64_FILTER_NEAREST);
    CHECK(near(fb[8 * 64 + 8], 63, 3), "3D alfa harman");

    /* 1920x1080 hedef + tam ekran olcekleme */
    u32 *big = (u32 *)malloc(1920u * 1080u * 4u);
    CHECK(big != 0, "1080p hedef bellek");
    if (big) {
        gpu64_init(big, 1920, 1080, 1920);
        gpu64_set_clip(0, 0, 1920, 1080);
        gpu64_fill_rect(0, 0, 1920, 1080, 0x00112233u);
        CHECK(pk(big[0]) == 0x00112233u &&
              pk(big[1079 * 1920 + 1919]) == 0x00112233u,
              "1080p tam ekran dolgu");
        u32 *small = (u32 *)malloc(320u * 200u * 4u);
        if (small) {
            for (int i = 0; i < 320 * 200; i++) small[i] = 0x0055AAFFu;
            struct gpu64_surf ss = { small, 320, 200, 320 };
            gpu64_clear_perf();
            q.v[0].x = 0; q.v[0].y = 0; q.v[0].u = 0; q.v[0].v = 0; q.v[0].w = 65536;
            q.v[1].x = 1920; q.v[1].y = 0; q.v[1].u = 320 << 16; q.v[1].v = 0;
            q.v[2].x = 1920; q.v[2].y = 1080; q.v[2].u = 320 << 16; q.v[2].v = 200 << 16;
            q.v[3].x = 0; q.v[3].y = 1080; q.v[3].u = 0; q.v[3].v = 200 << 16;
            gpu64_draw_quad(&ss, &q, 0, 255u, GPU64_FILTER_NEAREST);
            CHECK(pk(big[1079 * 1920 + 1919]) == 0x0055AAFFu,
                  "1080p tam ekran 2D dortgen olcekleme");
            CHECK(gpu64_stats()->quads >= 1 &&
                  gpu64_stats()->texels >= 1920u * 1080u,
                  "1080p GPU telemetrisi");
            free(small);
        }
        free(big);
    }

    if (fails) { printf("SONUC: %d FAIL\n", fails); return 1; }
    printf("SONUC: TUMU PASS\n");
    return 0;
}

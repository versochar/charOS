/* Faz 3.4: wgzip — gzip uyumlu sikistirma (stored DEFLATE bloklari).
 * -d ac, -o CIKIS; varsayilan CIKIS: <girdi>.gz / .gz kaldirilmis ad.
 * Sinir: yalnizca BTYPE=00 (sikistirmasiz) blok uretir/okur; giris dosyasi
 * silinmez. Yine de gecerli gzip basligi + CRC32 + ISIZE + 10 bayt iz vardir. */
#include "user64/charos64.h"

static u32 gz_crc_update(u32 c, const u8 *p, u64 n)
{
    for (u64 i = 0; i < n; i++) {
        c ^= p[i];
        for (int k = 0; k < 8; k++)
            c = (c >> 1) ^ (0xEDB88320u & (0u - (c & 1u)));
    }
    return c;
}

static int gz_read_file(const char *path, u8 **out, u64 *out_len)
{
    FILE *f = fopen(path, "rb");
    if (!f) return -1;
    if (fseek(f, 0, SEEK_END) != 0) { fclose(f); return -1; }
    long sz = ftell(f);
    if (sz < 0 || sz > 4 * 1024 * 1024) { fclose(f); return -2; }
    rewind(f);
    u8 *buf = (u8 *)malloc((usize)sz + 1);
    if (!buf) { fclose(f); return -3; }
    usize got = sz > 0 ? fread(buf, 1, (usize)sz, f) : 0;
    fclose(f);
    if (got != (usize)sz) { free(buf); return -4; }
    *out = buf;
    *out_len = (u64)sz;
    return 0;
}

static int gz_write_file(const char *path, const u8 *buf, u64 len)
{
    FILE *f = fopen(path, "wb");
    if (!f) return -1;
    usize w = len ? fwrite(buf, 1, (usize)len, f) : 0;
    int err = ferror(f);
    fclose(f);
    return (w == (usize)len && !err) ? 0 : -1;
}

static void put_le32(u8 *p, u32 v)
{
    p[0] = (u8)v; p[1] = (u8)(v >> 8);
    p[2] = (u8)(v >> 16); p[3] = (u8)(v >> 24);
}

static u32 get_le32(const u8 *p)
{
    return (u32)p[0] | ((u32)p[1] << 8) | ((u32)p[2] << 16) | ((u32)p[3] << 24);
}

static int gz_compress(const char *inpath, const char *outpath, u64 *out_size)
{
    u8 *data = 0;
    u64 len = 0;
    int rc = gz_read_file(inpath, &data, &len);
    if (rc != 0) { fprintf(stderr, "wgzip: %s okunamadi (%d)\n", inpath, rc); return 1; }
    FILE *out = fopen(outpath, "wb");
    if (!out) { fprintf(stderr, "wgzip: %s yazilamadi\n", outpath); free(data); return 1; }
    static const u8 hdr[10] = { 0x1f, 0x8b, 8, 0, 0, 0, 0, 0, 0, 3 };
    if (fwrite(hdr, 1, 10, out) != 10) { fclose(out); free(data); return 1; }
    u32 crc = 0xFFFFFFFFu;
    u64 off = 0, produced = 10;
    int first = 1;
    for (;;) {
        u32 n = (u32)((len - off) > 65535ULL ? 65535ULL : (len - off));
        int final = (off + n >= len);
        u8 bh[5];
        bh[0] = (u8)(final ? 1 : 0); /* BFINAL | BTYPE=00 */
        bh[1] = (u8)n;
        bh[2] = (u8)(n >> 8);
        u16 nl = (u16)(~n);
        bh[3] = (u8)nl;
        bh[4] = (u8)(nl >> 8);
        if (fwrite(bh, 1, 5, out) != 5) { fclose(out); free(data); return 1; }
        produced += 5;
        if (n) {
            if (fwrite(data + off, 1, n, out) != n) { fclose(out); free(data); return 1; }
            crc = gz_crc_update(crc, data + off, n);
            off += n;
            produced += n;
        }
        if (final) break;
        first = 0;
    }
    (void)first;
    u8 trailer[8];
    put_le32(trailer, crc ^ 0xFFFFFFFFu);
    put_le32(trailer + 4, (u32)(len & 0xFFFFFFFFULL));
    if (fwrite(trailer, 1, 8, out) != 8) { fclose(out); free(data); return 1; }
    produced += 8;
    fclose(out);
    free(data);
    printf("[GZIP] compress in=%lu out=%lu file=%s\n",
           (unsigned long)len, (unsigned long)produced, outpath);
    if (out_size) *out_size = produced;
    return 0;
}

static int gz_decompress(const char *inpath, const char *outpath, u64 *out_size)
{
    u8 *in = 0;
    u64 inlen = 0;
    int rc = gz_read_file(inpath, &in, &inlen);
    if (rc != 0) { fprintf(stderr, "wgzip: %s okunamadi (%d)\n", inpath, rc); return 1; }
    if (inlen < 23 || in[0] != 0x1f || in[1] != 0x8b || in[2] != 8 || in[3] != 0) {
        fprintf(stderr, "wgzip: gecersiz gzip basligi\n");
        free(in);
        return 1;
    }
    u64 pos = 10;
    u8 *out = 0;
    u64 outlen = 0, cap = 0;
    u32 crc = 0xFFFFFFFFu;
    for (;;) {
        if (pos >= inlen) { fprintf(stderr, "wgzip: deflate kesik\n"); free(in); free(out); return 1; }
        u8 bh = in[pos++];
        int final = bh & 1;
        int btype = (bh >> 1) & 3;
        if (btype != 0 || (bh & 0xF8)) {
            fprintf(stderr, "wgzip: yalniz stored deflate desteklenir\n");
            free(in); free(out);
            return 1;
        }
        if (pos + 4 > inlen) { fprintf(stderr, "wgzip: blok basligi kesik\n"); free(in); free(out); return 1; }
        u32 n = (u32)in[pos] | ((u32)in[pos + 1] << 8);
        u32 nl = (u32)in[pos + 2] | ((u32)in[pos + 3] << 8);
        pos += 4;
        if ((u16)(n ^ nl) != 0xFFFFu) {
            fprintf(stderr, "wgzip: LEN/NLEN uyumsuz\n");
            free(in); free(out);
            return 1;
        }
        if (pos + n > inlen) { fprintf(stderr, "wgzip: blok verisi kesik\n"); free(in); free(out); return 1; }
        if (outlen + n > cap) {
            u64 ncap = cap ? cap : 4096ULL;
            while (ncap < outlen + n) ncap *= 2;
            u8 *np = (u8 *)realloc(out, (usize)ncap);
            if (!np) { free(in); free(out); return 1; }
            out = np;
            cap = ncap;
        }
        if (n) {
            memcpy(out + outlen, in + pos, n);
            crc = gz_crc_update(crc, in + pos, n);
            outlen += n;
            pos += n;
        }
        if (final) break;
    }
    if (pos + 8 > inlen) {
        fprintf(stderr, "wgzip: iz kesik\n");
        free(in); free(out);
        return 1;
    }
    u32 exp_crc = get_le32(in + pos);
    u32 exp_size = get_le32(in + pos + 4);
    u32 got_crc = crc ^ 0xFFFFFFFFu;
    if (exp_crc != got_crc || exp_size != (u32)(outlen & 0xFFFFFFFFULL)) {
        fprintf(stderr, "wgzip: CRC/ISIZE uyumsuz\n");
        free(in); free(out);
        return 1;
    }
    if (gz_write_file(outpath, out ? out : (const u8 *)"", outlen) != 0) {
        fprintf(stderr, "wgzip: %s yazilamadi\n", outpath);
        free(in); free(out);
        return 1;
    }
    printf("[GZIP] decompress in=%lu out=%lu file=%s\n",
           (unsigned long)inlen, (unsigned long)outlen, outpath);
    if (out_size) *out_size = outlen;
    free(in);
    free(out);
    return 0;
}

static int gzip_main(int argc, char **argv)
{
    int decomp = 0;
    const char *inpath = 0;
    const char *outpath = 0;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "-d")) decomp = 1;
        else if (!strcmp(argv[i], "-o")) {
            if (i + 1 >= argc) { fprintf(stderr, "wgzip: -o CIKIS yok\n"); return 2; }
            outpath = argv[++i];
        } else if (argv[i][0] == '-' && argv[i][1]) {
            fprintf(stderr, "wgzip: bilinmeyen secenek %s\n", argv[i]);
            return 2;
        } else if (!inpath) {
            inpath = argv[i];
        } else {
            fprintf(stderr, "wgzip: tek girdi dosyasi desteklenir\n");
            return 2;
        }
    }
    if (!inpath) {
        fprintf(stderr, "wgzip: kullanim: [-d] [-o CIKIS] GIRDI\n");
        return 2;
    }
    char derived[256];
    if (!outpath) {
        int n = (int)strlen(inpath);
        if (decomp) {
            if (n > 3 && !strcmp(inpath + n - 3, ".gz")) {
                int m = n - 3;
                if (m > (int)sizeof(derived) - 1) m = (int)sizeof(derived) - 1;
                memcpy(derived, inpath, (usize)m);
                derived[m] = 0;
            } else {
                snprintf(derived, sizeof(derived), "%s.out", inpath);
            }
        } else {
            snprintf(derived, sizeof(derived), "%s.gz", inpath);
        }
        outpath = derived;
    }
    return decomp ? gz_decompress(inpath, outpath, 0)
                  : gz_compress(inpath, outpath, 0);
}

void _start(long argc, char **argv, char **envp)
{
    (void)envp;
    u_exit(gzip_main((int)argc, argv));
}

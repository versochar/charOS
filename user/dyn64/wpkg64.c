/* Faz 3.12/3.14: hedef-ici .char paket dogrulama/kurulum/geri-okuma araci.
 * Imza: RSA-1024 PKCS#1 v1.5 + SHA-256 (test kok anahtari), manifest:
 * /pkg/manifest + /pkg/signature; bagimlilik DB: <root>/var/lib/wpkg/db/<ad>. */
#include "user64/charos64.h"

#define PKG_MAGIC 0x52414843u
#define PKG_HDR 64u
#define PKG_ENT 88u
#define MAX_DEPS 8

struct pkgf { char path[64]; u64 off, size, hash; };
struct pkgmeta {
    char name[32], ver[16], arch[8];
    char deps[MAX_DEPS][64];
    int ndeps;
};

static u32 rd32(const u8 *p) {
    return (u32)p[0] | ((u32)p[1] << 8) | ((u32)p[2] << 16) | ((u32)p[3] << 24);
}
static u64 rd64(const u8 *p) {
    return (u64)rd32(p) | ((u64)rd32(p + 4) << 32);
}
static u64 fnv1a(const u8 *p, u64 n) {
    u64 h = 0xcbf29ce484222325ULL;
    for (u64 i = 0; i < n; i++) { h ^= p[i]; h *= 0x100000001b3ULL; }
    return h;
}

/* ---- SHA-256 ---- */
static const u32 SHA_K[64] = {0x428a2f98,0x71374491,0xb5c0fbcf,0xe9b5dba5,0x3956c25b,0x59f111f1,0x923f82a4,0xab1c5ed5,0xd807aa98,0x12835b01,0x243185be,0x550c7dc3,0x72be5d74,0x80deb1fe,0x9bdc06a7,0xc19bf174,0xe49b69c1,0xefbe4786,0x0fc19dc6,0x240ca1cc,0x2de92c6f,0x4a7484aa,0x5cb0a9dc,0x76f988da,0x983e5152,0xa831c66d,0xb00327c8,0xbf597fc7,0xc6e00bf3,0xd5a79147,0x06ca6351,0x14292967,0x27b70a85,0x2e1b2138,0x4d2c6dfc,0x53380d13,0x650a7354,0x766a0abb,0x81c2c92e,0x92722c85,0xa2bfe8a1,0xa81a664b,0xc24b8b70,0xc76c51a3,0xd192e819,0xd6990624,0xf40e3585,0x106aa070,0x19a4c116,0x1e376c08,0x2748774c,0x34b0bcb5,0x391c0cb3,0x4ed8aa4a,0x5b9cca4f,0x682e6ff3,0x748f82ee,0x78a5636f,0x84c87814,0x8cc70208,0x90befffa,0xa4506ceb,0xbef9a3f7,0xc67178f2};
static u32 ror32(u32 x, int n) { return (x >> n) | (x << (32 - n)); }
static void sha256_block(u32 h[8], const u8 *p) {
    u32 w[64];
    for (int i = 0; i < 16; i++)
        w[i] = ((u32)p[i*4] << 24) | ((u32)p[i*4+1] << 16) |
               ((u32)p[i*4+2] << 8) | (u32)p[i*4+3];
    for (int i = 16; i < 64; i++) {
        u32 s0 = ror32(w[i-15],7) ^ ror32(w[i-15],18) ^ (w[i-15] >> 3);
        u32 s1 = ror32(w[i-2],17) ^ ror32(w[i-2],19) ^ (w[i-2] >> 10);
        w[i] = w[i-16] + s0 + w[i-7] + s1;
    }
    u32 a=h[0],b=h[1],c=h[2],d=h[3],e=h[4],f=h[5],g=h[6],hh=h[7];
    for (int i = 0; i < 64; i++) {
        u32 S1 = ror32(e,6) ^ ror32(e,11) ^ ror32(e,25);
        u32 ch = (e & f) ^ (~e & g);
        u32 t1 = hh + S1 + ch + SHA_K[i] + w[i];
        u32 S0 = ror32(a,2) ^ ror32(a,13) ^ ror32(a,22);
        u32 maj = (a & b) ^ (a & c) ^ (b & c);
        u32 t2 = S0 + maj;
        hh=g; g=f; f=e; e=d+t1; d=c; c=b; b=a; a=t1+t2;
    }
    h[0]+=a; h[1]+=b; h[2]+=c; h[3]+=d; h[4]+=e; h[5]+=f; h[6]+=g; h[7]+=hh;
}
static void sha256(const u8 *data, u64 len, u8 out[32]) {
    u32 h[8] = {0x6a09e667,0xbb67ae85,0x3c6ef372,0xa54ff53a,
                0x510e527f,0x9b05688c,0x1f83d9ab,0x5be0cd19};
    u64 i = 0;
    while (i + 64 <= len) { sha256_block(h, data + i); i += 64; }
    u8 buf[128];
    u64 rem = len - i;
    for (u64 j = 0; j < rem; j++) buf[j] = data[i + j];
    buf[rem++] = 0x80;
    u64 total = (rem <= 56) ? 64 : 128;
    for (u64 j = rem; j < total; j++) buf[j] = 0;
    u64 bits = len * 8ULL;
    for (int j = 0; j < 8; j++) buf[total - 1 - j] = (u8)(bits >> (j * 8));
    sha256_block(h, buf);
    if (total == 128) sha256_block(h, buf + 64);
    for (int j = 0; j < 8; j++) {
        out[j*4] = (u8)(h[j] >> 24); out[j*4+1] = (u8)(h[j] >> 16);
        out[j*4+2] = (u8)(h[j] >> 8); out[j*4+3] = (u8)h[j];
    }
}

/* ---- RSA-1024 dogrulama (e=65537) ---- */
static const u32 RSA_N[32] = {0xad41c247,0xbc1e5c71,0x87783f93,0x8cd09b4c,0x418388a9,0x22271a4b,0x096a7fb9,0x678c9153,0x27a613c6,0x1e70dd4f,0x3b2ba7aa,0x1db69f12,0xfe7e8136,0x1f6afb9b,0x455a5e4d,0xc381209e,0xc592d35e,0x2a3488db,0x775bb622,0xcc4dbf77,0x5b44f790,0xa7b235a6,0x75a2ac11,0xf1415731,0x972aab95,0x5e516acf,0x2d00314d,0xf51bcfc4,0x87041ede,0xce3e41d6,0x4ce12af3,0xc15915c0};
typedef struct { u32 a[32]; } bn1024;
static void bn_from_be(const u8 in[128], bn1024 *x) {
    for (int i = 0; i < 32; i++) {
        const u8 *p = in + 128 - (i + 1) * 4;
        x->a[i] = ((u32)p[0] << 24) | ((u32)p[1] << 16) | ((u32)p[2] << 8) | (u32)p[3];
    }
}
static void bn_to_be(const bn1024 *x, u8 out[128]) {
    for (int i = 0; i < 32; i++) {
        u8 *p = out + 128 - (i + 1) * 4;
        u32 v = x->a[i];
        p[0] = (u8)(v >> 24); p[1] = (u8)(v >> 16); p[2] = (u8)(v >> 8); p[3] = (u8)v;
    }
}
static int bn_is_ge_n(const bn1024 *x) {
    for (int i = 31; i >= 0; i--) {
        if (x->a[i] > RSA_N[i]) return 1;
        if (x->a[i] < RSA_N[i]) return 0;
    }
    return 1;
}
static void bn_mulmod(const bn1024 *x, const bn1024 *y, bn1024 *out) {
    u32 prod[64];
    for (int i = 0; i < 64; i++) prod[i] = 0;
    for (int i = 0; i < 32; i++) {
        u64 carry = 0;
        for (int j = 0; j < 32; j++) {
            u64 cur = (u64)x->a[i] * y->a[j] + prod[i + j] + carry;
            prod[i + j] = (u32)cur;
            carry = cur >> 32;
        }
        prod[i + 32] = (u32)carry;
    }
    bn1024 rem;
    for (int i = 0; i < 32; i++) rem.a[i] = 0;
    for (int bit = 2047; bit >= 0; bit--) {
        u32 inbit = (prod[bit >> 5] >> (bit & 31)) & 1u;
        u32 carry = inbit;
        for (int i = 0; i < 32; i++) {
            u32 nc = rem.a[i] >> 31;
            rem.a[i] = (rem.a[i] << 1) | carry;
            carry = nc;
        }
        int ge = carry ? 1 : 0;
        if (!ge) {
            ge = 1;
            for (int i = 31; i >= 0; i--) {
                if (rem.a[i] > RSA_N[i]) { ge = 1; break; }
                if (rem.a[i] < RSA_N[i]) { ge = 0; break; }
            }
        }
        if (ge) {
            u64 borrow = 0;
            for (int i = 0; i < 32; i++) {
                u64 d = (u64)rem.a[i] - RSA_N[i] - borrow;
                rem.a[i] = (u32)d;
                borrow = (d >> 32) & 1;
            }
        }
    }
    *out = rem;
}
static int rsa_verify_sha256(const u8 *msg, u64 len, const u8 sig[128]) {
    bn1024 base, res, tmp;
    bn_from_be(sig, &base);
    if (bn_is_ge_n(&base)) return -1;
    for (int i = 0; i < 32; i++) res.a[i] = 0;
    res.a[0] = 1;
    u32 e = 65537u;
    for (int bit = 16; bit >= 0; bit--) {
        bn_mulmod(&res, &res, &tmp); res = tmp;
        if ((e >> bit) & 1u) { bn_mulmod(&res, &base, &tmp); res = tmp; }
    }
    u8 out[128], exp[128], digest[32];
    bn_to_be(&res, out);
    sha256(msg, len, digest);
    static const u8 prefix[19] = {0x30,0x31,0x30,0x0d,0x06,0x09,0x60,0x86,
        0x48,0x01,0x65,0x03,0x04,0x02,0x01,0x05,0x00,0x04,0x20};
    for (int i = 0; i < 128; i++) exp[i] = 0;
    exp[0] = 0; exp[1] = 1;
    for (int i = 2; i < 76; i++) exp[i] = 0xff;
    exp[76] = 0;
    for (int i = 0; i < 19; i++) exp[77 + i] = prefix[i];
    for (int i = 0; i < 32; i++) exp[96 + i] = digest[i];
    u8 diff = 0;
    for (int i = 0; i < 128; i++) diff |= (u8)(out[i] ^ exp[i]);
    return diff == 0 ? 0 : -1;
}

/* ---- paket / manifest ---- */
static int load_file(const char *path, u8 **out, u64 *outlen) {
    int fd = open(path, O_RDONLY);
    if (fd < 0) return -1;
    struct stat st;
    memset(&st, 0, sizeof(st));
    if (fstat(fd, &st) != 0 || st.st_size == 0 || st.st_size > 512ULL * 1024) {
        close(fd); return -1;
    }
    u8 *buf = (u8 *)malloc((usize)st.st_size);
    if (!buf) { close(fd); return -1; }
    u64 got = 0;
    while (got < st.st_size) {
        long n = read(fd, buf + got, (usize)(st.st_size - got));
        if (n <= 0) break;
        got += (u64)n;
    }
    close(fd);
    if (got != st.st_size) { free(buf); return -1; }
    *out = buf; *outlen = st.st_size;
    return 0;
}
static int write_all(const char *path, const u8 *data, u64 len) {
    int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC);
    if (fd < 0) return -1;
    u64 done = 0;
    while (done < len) {
        long w = write(fd, data + done, (usize)(len - done));
        if (w <= 0) break;
        done += (u64)w;
    }
    close(fd);
    return done == len ? 0 : -1;
}
static int safe_rel(const char *p, char *rel, u32 cap) {
    while (*p == '/') p++;
    if (!*p) return -1;
    u32 o = 0;
    while (*p) {
        if (o + 1 >= cap) return -1;
        rel[o++] = *p;
        if (*p == '.' && p[1] == '.' && (p[2] == '/' || p[2] == 0)) return -1;
        p++;
    }
    rel[o] = 0;
    return 0;
}
static int parse_pkg(const u8 *buf, u64 len, char name[32], u32 *nfiles,
                     struct pkgf **files) {
    if (len < PKG_HDR || rd32(buf) != PKG_MAGIC) return -1;
    for (int i = 0; i < 31; i++) name[i] = (char)buf[4 + i];
    name[31] = 0;
    u32 n = rd32(buf + 60);
    if (n > 1024) return -1;
    u64 tend = PKG_HDR + (u64)n * PKG_ENT;
    if (tend > len) return -1;
    struct pkgf *fs = (struct pkgf *)malloc((usize)n * sizeof(*fs));
    if (n && !fs) return -1;
    for (u32 i = 0; i < n; i++) {
        const u8 *e = buf + PKG_HDR + (u64)i * PKG_ENT;
        for (int j = 0; j < 64; j++) fs[i].path[j] = (char)e[j];
        fs[i].path[63] = 0;
        fs[i].off = rd64(e + 64); fs[i].size = rd64(e + 72); fs[i].hash = rd64(e + 80);
        if (fs[i].off < tend || fs[i].size > len - fs[i].off) { free(fs); return -1; }
        if (fnv1a(buf + fs[i].off, fs[i].size) != fs[i].hash) { free(fs); return -1; }
        char rel[128];
        if (safe_rel(fs[i].path, rel, sizeof(rel)) != 0) { free(fs); return -1; }
    }
    *nfiles = n; *files = fs;
    return 0;
}
static int find_fs(const struct pkgf *fs, u32 n, const char *path) {
    for (u32 i = 0; i < n; i++) {
        int j = 0;
        while (fs[i].path[j] && path[j] && fs[i].path[j] == path[j]) j++;
        if (!fs[i].path[j] && !path[j]) return (int)i;
    }
    return -1;
}
static int is_meta(const char *p) {
    return p[0] == '/' && p[1] == 'p' && p[2] == 'k' && p[3] == 'g' && p[4] == '/';
}
static int hexval(int c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}
static int parse_dec(const u8 **pp, const u8 *end, u64 *out) {
    const u8 *p = *pp; u64 v = 0; int any = 0;
    while (p < end && *p >= '0' && *p <= '9') { v = v * 10 + (u64)(*p - '0'); p++; any = 1; }
    if (!any) return -1;
    *pp = p; *out = v; return 0;
}
static int copy_field(char *dst, u32 cap, const u8 *s, u64 n) {
    if (n == 0 || n >= cap) return -1;
    for (u64 i = 0; i < n; i++) dst[i] = (char)s[i];
    dst[n] = 0;
    return 0;
}
static int parse_manifest(const u8 *mb, u64 mlen, struct pkgmeta *m,
                          const u8 *buf, const struct pkgf *fs, u32 nf) {
    memset(m, 0, sizeof(*m));
    u64 pos = 0;
    int line_no = 0, matched = 0, seen_sig = 0;
    while (pos < mlen) {
        u64 s = pos;
        while (pos < mlen && mb[pos] != '\n') pos++;
        u64 e = pos;
        if (pos < mlen && mb[pos] == '\n') pos++;
        if (e > s && mb[e - 1] == '\r') e--;
        const u8 *l = mb + s; u64 ln = e - s;
        line_no++;
        if (line_no == 1) {
            if (ln != 11 || memcmp(l, "charpkgsig1", 11) != 0) return -1;
            seen_sig = 1;
            continue;
        }
        if (ln > 5 && memcmp(l, "name=", 5) == 0) {
            if (copy_field(m->name, sizeof(m->name), l + 5, ln - 5) != 0) return -1;
        } else if (ln > 8 && memcmp(l, "version=", 8) == 0) {
            if (copy_field(m->ver, sizeof(m->ver), l + 8, ln - 8) != 0) return -1;
        } else if (ln > 5 && memcmp(l, "arch=", 5) == 0) {
            if (copy_field(m->arch, sizeof(m->arch), l + 5, ln - 5) != 0) return -1;
        } else if (ln > 4 && memcmp(l, "dep=", 4) == 0) {
            if (m->ndeps >= MAX_DEPS) return -1;
            if (copy_field(m->deps[m->ndeps], 64, l + 4, ln - 4) != 0) return -1;
            m->ndeps++;
        } else if (ln > 5 && memcmp(l, "file=", 5) == 0) {
            const u8 *p = l + 5, *end = l + ln;
            const u8 *ps = p;
            while (p < end && *p != ' ') p++;
            if (p >= end) return -1;
            char path[64];
            if (copy_field(path, sizeof(path), ps, (u64)(p - ps)) != 0) return -1;
            p++;
            u64 size = 0;
            if (parse_dec(&p, end, &size) != 0 || p >= end || *p != ' ') return -1;
            p++;
            u64 fh = 0;
            for (int k = 0; k < 16; k++) {
                if (p >= end) return -1;
                int v = hexval(*p++); if (v < 0) return -1;
                fh = (fh << 4) | (u64)v;
            }
            if (p >= end || *p != ' ') return -1;
            p++;
            u8 sh[32];
            for (int k = 0; k < 32; k++) {
                if (p + 1 >= end) return -1;
                int hi = hexval(p[0]), lo = hexval(p[1]);
                if (hi < 0 || lo < 0) return -1;
                sh[k] = (u8)((hi << 4) | lo);
                p += 2;
            }
            if (p != end) return -1;
            int fi = find_fs(fs, nf, path);
            if (fi < 0) return -1;
            if (fs[fi].size != size || fs[fi].hash != fh) return -1;
            u8 calc[32];
            sha256(buf + fs[fi].off, size, calc);
            for (int k = 0; k < 32; k++) if (calc[k] != sh[k]) return -1;
            matched++;
        } else {
            return -1;
        }
    }
    if (!seen_sig || !m->name[0] || !m->ver[0] || !m->arch[0]) return -1;
    int payload = 0;
    for (u32 i = 0; i < nf; i++) if (!is_meta(fs[i].path)) payload++;
    if (matched != payload) return -1;
    return 0;
}
static int verify_pkg(const u8 *buf, u64 len, char name[32], struct pkgf **fs_out,
                      u32 *nf_out, struct pkgmeta *meta) {
    char hname[32]; u32 nf = 0; struct pkgf *fs = 0;
    if (parse_pkg(buf, len, hname, &nf, &fs) != 0) return -1;
    int mi = find_fs(fs, nf, "/pkg/manifest");
    int si = find_fs(fs, nf, "/pkg/signature");
    if (mi < 0 || si < 0 || fs[si].size != 128) { free(fs); return -1; }
    const u8 *mb = buf + fs[mi].off;
    u64 mlen = fs[mi].size;
    if (rsa_verify_sha256(mb, mlen, buf + fs[si].off) != 0) { free(fs); return -2; }
    if (parse_manifest(mb, mlen, meta, buf, fs, nf) != 0) { free(fs); return -3; }
    if (strcmp(hname, meta->name) != 0) { free(fs); return -3; }
    for (int i = 0; i < 31; i++) name[i] = hname[i];
    name[31] = 0;
    *fs_out = fs; *nf_out = nf;
    return 0;
}
static int ver_ge(const char *a, const char *b) {
    int av[8], bv[8];
    for (int i = 0; i < 8; i++) { av[i] = 0; bv[i] = 0; }
    for (int i = 0; i < 8; i++) {
        while (*a >= '0' && *a <= '9') { av[i] = av[i] * 10 + (*a - '0'); a++; }
        if (*a == '.') a++; else if (*a) return 0;
        while (*b >= '0' && *b <= '9') { bv[i] = bv[i] * 10 + (*b - '0'); b++; }
        if (*b == '.') b++; else if (*b) return 0;
    }
    for (int i = 0; i < 8; i++) { if (av[i] != bv[i]) return av[i] > bv[i]; }
    return 1;
}
static int check_deps(const struct pkgmeta *m, const char *root) {
    for (int i = 0; i < m->ndeps; i++) {
        char dep[64];
        int n = 0;
        while (m->deps[i][n] && n < 63) { dep[n] = m->deps[i][n]; n++; }
        dep[n] = 0;
        char *p = dep;
        char *minv = "0";
        for (int k = 0; dep[k]; k++) {
            if (dep[k] == '>' && dep[k+1] == '=') { dep[k] = 0; minv = dep + k + 2; break; }
            if (dep[k] == '=') { dep[k] = 0; minv = dep + k + 1; break; }
        }
        (void)p;
        char dbp[256];
        snprintf(dbp, sizeof(dbp), "%s/var/lib/wpkg/db/%s", root, dep);
        u8 *vb = 0; u64 vl = 0;
        if (load_file(dbp, &vb, &vl) != 0) {
            printf("[PKG] FAIL missing dependency %s\n", dep);
            return -1;
        }
        char have[32]; int hn = 0;
        while ((u64)hn < vl && vb[hn] && vb[hn] != '\n' && hn < 31) {
            have[hn] = (char)vb[hn]; hn++;
        }
        have[hn] = 0;
        free(vb);
        if (!ver_ge(have, minv)) {
            printf("[PKG] FAIL dependency version %s (need %s)\n", dep, minv);
            return -1;
        }
    }
    return 0;
}
static void mkdir_parent(const char *path) {
    char tmp[256];
    u32 n = 0;
    while (path[n] && n < sizeof(tmp) - 1) { tmp[n] = path[n]; n++; }
    tmp[n] = 0;
    int last = -1;
    for (int i = (int)n - 1; i > 0; i--) if (tmp[i] == '/') { last = i; break; }
    if (last <= 0) return;
    tmp[last] = 0;
    for (int i = 1; tmp[i]; i++) {
        if (tmp[i] != '/') continue;
        tmp[i] = 0; (void)mkdir(tmp, 0755); tmp[i] = '/';
    }
    (void)mkdir(tmp, 0755);
}
static int join_dest(const char *root, const char *pkgpath, char *out, u32 cap) {
    char rel[128];
    if (safe_rel(pkgpath, rel, sizeof(rel)) != 0) return -1;
    int n = snprintf(out, cap, "%s/%s", root, rel);
    return (n > 0 && (u32)n < cap) ? 0 : -1;
}
static int do_install(const u8 *buf, u64 len, const char *root) {
    char name[32]; struct pkgf *fs = 0; u32 nf = 0; struct pkgmeta meta;
    int vr = verify_pkg(buf, len, name, &fs, &nf, &meta);
    if (vr != 0) {
        printf("[PKG] FAIL %s\n", vr == -2 ? "signature" : "manifest");
        free(fs); return -1;
    }
    if (check_deps(&meta, root) != 0) { free(fs); return -1; }
    (void)mkdir(root, 0755);
    u32 payload = 0;
    for (u32 i = 0; i < nf; i++) {
        if (is_meta(fs[i].path)) continue;
        payload++;
        char dest[256];
        if (join_dest(root, fs[i].path, dest, sizeof(dest)) != 0) { free(fs); return -1; }
        mkdir_parent(dest);
        if (write_all(dest, buf + fs[i].off, fs[i].size) != 0) { free(fs); return -1; }
    }
    char dbp[256];
    snprintf(dbp, sizeof(dbp), "%s/var/lib/wpkg/db/%s", root, meta.name);
    mkdir_parent(dbp);
    char verline[24]; int vl = snprintf(verline, sizeof(verline), "%s\n", meta.ver);
    if (vl <= 0 || write_all(dbp, (const u8 *)verline, (u64)vl) != 0) { free(fs); return -1; }
    printf("[PKG] install ok name=%s files=%u root=%s deps=%d sig=rsa-sha256\n",
           meta.name, payload, root, meta.ndeps);
    free(fs);
    return 0;
}
static int do_check(const u8 *buf, u64 len, const char *root) {
    char name[32]; struct pkgf *fs = 0; u32 nf = 0; struct pkgmeta meta;
    int vr = verify_pkg(buf, len, name, &fs, &nf, &meta);
    if (vr != 0) { printf("[PKG] FAIL %s\n", vr == -2 ? "signature" : "manifest"); free(fs); return -1; }
    u32 payload = 0;
    for (u32 i = 0; i < nf; i++) {
        if (is_meta(fs[i].path)) continue;
        payload++;
        char dest[256];
        if (join_dest(root, fs[i].path, dest, sizeof(dest)) != 0) { free(fs); return -1; }
        u8 *data = 0; u64 flen = 0;
        if (load_file(dest, &data, &flen) != 0) { free(fs); return -1; }
        int ok = (flen == fs[i].size) && (fnv1a(data, flen) == fs[i].hash);
        free(data);
        if (!ok) { free(fs); return -1; }
    }
    printf("[PKG] check ok name=%s files=%u root=%s\n", meta.name, payload, root);
    free(fs);
    return 0;
}
void _start(long argc, char **argv, char **envp)
{
    (void)envp;
    if (argc < 3) {
        printf("[PKG] FAIL kullanim: verify|install|check <paket> [root]\n");
        u_exit(1);
    }
    u8 *buf = 0; u64 len = 0;
    if (load_file(argv[2], &buf, &len) != 0) {
        printf("[PKG] FAIL paket okunamadi: %s\n", argv[2]); u_exit(1);
    }
    int rc = -1;
    if (strcmp(argv[1], "verify") == 0) {
        char name[32]; struct pkgf *fs = 0; u32 nf = 0; struct pkgmeta meta;
        int vr = verify_pkg(buf, len, name, &fs, &nf, &meta);
        if (vr == 0) {
            u32 payload = 0;
            for (u32 i = 0; i < nf; i++) if (!is_meta(fs[i].path)) payload++;
            printf("[PKG] verify ok name=%s files=%u sig=rsa-sha256 deps=%d\n",
                   name, payload, meta.ndeps);
            rc = 0;
        } else {
            printf("[PKG] FAIL %s\n", vr == -2 ? "signature" : "manifest");
        }
        free(fs);
    } else if (strcmp(argv[1], "install") == 0 && argc >= 4) {
        rc = do_install(buf, len, argv[3]);
    } else if (strcmp(argv[1], "check") == 0 && argc >= 4) {
        rc = do_check(buf, len, argv[3]);
    }
    free(buf);
    if (rc != 0) {
        if (strcmp(argv[1], "verify") != 0) printf("[PKG] FAIL islem=%s\n", argv[1]);
        u_exit(1);
    }
    u_exit(0);
}

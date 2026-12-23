/* Faz 3.4: wgit — hafif git istemcisi (dinamik PIE).
 * Komutlar: init, add, commit -m, log, status, hash-object, -C DIR.
 * Gercek SHA-1 + "tur uzunluk\0veri" nesne ozeti; nesneler zlib'siz ham
 * saklanir (standart git deposuyla ikili uyumluluk yoktur).
 * Sinir: dal/tag/merge/checkout ve alt dizin agaci yoktur. */
#include "user64/charos64.h"

#define GIT_MAX_INDEX 32
#define GIT_PATH 256

struct idx_ent {
    char hash[41];
    char path[128];
};

static struct idx_ent g_idx[GIT_MAX_INDEX];
static int g_nidx;

static u32 g_rol(u32 v, int n) { return (v << n) | (v >> (32 - n)); }

static void g_sha1_block(const u8 *blk, u32 h[5])
{
    u32 w[80];
    u32 a, b, c, d, e, f, k, t;
    for (int i = 0; i < 16; i++)
        w[i] = ((u32)blk[i * 4] << 24) | ((u32)blk[i * 4 + 1] << 16) |
               ((u32)blk[i * 4 + 2] << 8) | blk[i * 4 + 3];
    for (int i = 16; i < 80; i++)
        w[i] = g_rol(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
    a = h[0]; b = h[1]; c = h[2]; d = h[3]; e = h[4];
    for (int i = 0; i < 80; i++) {
        if (i < 20) { f = (b & c) | ((~b) & d); k = 0x5A827999UL; }
        else if (i < 40) { f = b ^ c ^ d; k = 0x6ED9EBA1UL; }
        else if (i < 60) { f = (b & c) | (b & d) | (c & d); k = 0x8F1BBCDCUL; }
        else { f = b ^ c ^ d; k = 0xCA62C1D6UL; }
        t = g_rol(a, 5) + f + e + k + w[i];
        e = d; d = c; c = g_rol(b, 30); b = a; a = t;
    }
    h[0] += a; h[1] += b; h[2] += c; h[3] += d; h[4] += e;
}

static int g_sha1(const void *data, u64 len, u8 out[20])
{
    const u8 *p = (const u8 *)data;
    u64 bitlen = len * 8;
    u32 h[5] = { 0x67452301UL, 0xEFCDAB89UL, 0x98BADCFEUL,
                 0x10325476UL, 0xC3D2E1F0UL };
    u64 off = 0, rem, i;
    u8 tail[128];
    if (!p && len) return -1;
    while (off + 64 <= len) { g_sha1_block(p + off, h); off += 64; }
    rem = len - off;
    memset(tail, 0, sizeof(tail));
    for (i = 0; i < rem; i++) tail[i] = p[off + i];
    tail[rem] = 0x80;
    if (rem + 1 + 8 <= 64) {
        for (i = 0; i < 8; i++)
            tail[56 + i] = (u8)((bitlen >> (56 - i * 8)) & 0xFF);
        g_sha1_block(tail, h);
    } else {
        for (i = 0; i < 8; i++)
            tail[120 + i] = (u8)((bitlen >> (56 - i * 8)) & 0xFF);
        g_sha1_block(tail, h);
        g_sha1_block(tail + 64, h);
    }
    for (int t = 0; t < 5; t++) {
        out[t * 4] = (u8)((h[t] >> 24) & 0xFF);
        out[t * 4 + 1] = (u8)((h[t] >> 16) & 0xFF);
        out[t * 4 + 2] = (u8)((h[t] >> 8) & 0xFF);
        out[t * 4 + 3] = (u8)(h[t] & 0xFF);
    }
    return 0;
}

static void hex_from_20(const u8 h[20], char out[41])
{
    static const char dig[] = "0123456789abcdef";
    for (int i = 0; i < 20; i++) {
        out[i * 2] = dig[h[i] >> 4];
        out[i * 2 + 1] = dig[h[i] & 15];
    }
    out[40] = 0;
}

static int hex_nibble(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static int hex_to_20(const char *s, u8 out[20])
{
    if (strlen(s) < 40) return -1;
    for (int i = 0; i < 20; i++) {
        int a = hex_nibble(s[i * 2]), b = hex_nibble(s[i * 2 + 1]);
        if (a < 0 || b < 0) return -1;
        out[i] = (u8)((a << 4) | b);
    }
    return 0;
}

static int mkdir_p(const char *path)
{
    char tmp[GIT_PATH];
    int n = 0;
    while (path[n] && n < (int)sizeof(tmp) - 1) { tmp[n] = path[n]; n++; }
    tmp[n] = 0;
    for (int i = 1; i < n; i++) {
        if (tmp[i] == '/') {
            tmp[i] = 0;
            struct stat st;
            if (stat(tmp, &st) != 0) (void)mkdir(tmp, 0755);
            tmp[i] = '/';
        }
    }
    struct stat st;
    if (stat(tmp, &st) != 0) (void)mkdir(tmp, 0755);
    return 0;
}

static int read_all(const char *path, u8 **out, u64 *out_len)
{
    FILE *f = fopen(path, "rb");
    if (!f) return -1;
    if (fseek(f, 0, SEEK_END) != 0) { fclose(f); return -1; }
    long sz = ftell(f);
    if (sz < 0 || sz > 1024 * 1024) { fclose(f); return -2; }
    rewind(f);
    u8 *buf = (u8 *)malloc((usize)sz + 1);
    if (!buf) { fclose(f); return -3; }
    usize got = sz > 0 ? fread(buf, 1, (usize)sz, f) : 0;
    fclose(f);
    if (got != (usize)sz) { free(buf); return -4; }
    buf[sz] = 0;
    *out = buf;
    *out_len = (u64)sz;
    return 0;
}

static int write_all(const char *path, const u8 *buf, u64 len)
{
    FILE *f = fopen(path, "wb");
    if (!f) return -1;
    usize w = fwrite(buf, 1, (usize)len, f);
    int err = ferror(f);
    fclose(f);
    return (w == (usize)len && !err) ? 0 : -1;
}

static int obj_append(char *dst, int o, int cap, char c)
{
    if (o < cap - 1) dst[o++] = c;
    return o;
}

/* tmpfs bilesen adi siniri (31) icin 38 haneli nesne adi 19+19 bolunur. */
static int object_dir_impl(const char *hex, char *out, int cap, int full)
{
    static const char pre[] = ".git/objects/";
    int o = 0;
    for (int i = 0; pre[i]; i++) o = obj_append(out, o, cap, pre[i]);
    o = obj_append(out, o, cap, hex[0]);
    o = obj_append(out, o, cap, hex[1]);
    o = obj_append(out, o, cap, '/');
    for (int i = 0; i < 19; i++) o = obj_append(out, o, cap, hex[2 + i]);
    if (full) {
        o = obj_append(out, o, cap, '/');
        for (int i = 0; i < 19; i++) o = obj_append(out, o, cap, hex[21 + i]);
    }
    if (o < cap) out[o] = 0;
    else out[cap - 1] = 0;
    return o;
}

static void object_path(const char *hex, char *path, int cap)
{
    (void)object_dir_impl(hex, path, cap, 1);
}

static int write_object(const char *type, const u8 *data, u64 len, char hex[41])
{
    char hdr[64];
    int tn = snprintf(hdr, sizeof(hdr), "%s %lu", type, (unsigned long)len);
    if (tn <= 0 || tn + 1 >= (int)sizeof(hdr)) return -1;
    hdr[tn] = 0;
    int hn = tn + 1;
    u64 total = (u64)hn + len;
    u8 *buf = (u8 *)malloc((usize)total);
    if (!buf) return -2;
    memcpy(buf, hdr, (usize)hn);
    if (len) memcpy(buf + hn, data, (usize)len);
    u8 dig[20];
    if (g_sha1(buf, total, dig) != 0) { free(buf); return -3; }
    hex_from_20(dig, hex);
    char path[GIT_PATH], dir[GIT_PATH];
    object_path(hex, path, sizeof(path));
    (void)object_dir_impl(hex, dir, sizeof(dir), 0);
    mkdir_p(dir);
    struct stat st;
    int rc = 0;
    if (stat(path, &st) != 0) rc = write_all(path, buf, total);
    free(buf);
    return rc;
}

static int read_object(const char *hex, char *type, int typecap,
                       u8 **data, u64 *len)
{
    if (strlen(hex) < 40) return -1;
    char path[GIT_PATH];
    object_path(hex, path, sizeof(path));
    u8 *buf = 0;
    u64 total = 0;
    if (read_all(path, &buf, &total) != 0) return -2;
    /* istege bagli butunluk: sha1(buf) == hex */
    u8 dig[20];
    char gothex[41];
    if (g_sha1(buf, total, dig) != 0) { free(buf); return -3; }
    hex_from_20(dig, gothex);
    if (strncmp(gothex, hex, 40) != 0) { free(buf); return -4; }
    u64 sp = 0;
    while (sp < total && buf[sp] != ' ') sp++;
    if (sp == 0 || sp >= total) { free(buf); return -5; }
    int tn = (int)sp;
    if (tn >= typecap) tn = typecap - 1;
    memcpy(type, buf, (usize)tn);
    type[tn] = 0;
    u64 nul = sp + 1;
    u64 decl = 0;
    int any = 0;
    while (nul < total && buf[nul] >= '0' && buf[nul] <= '9') {
        decl = decl * 10 + (u64)(buf[nul] - '0');
        nul++;
        any = 1;
    }
    if (!any || nul >= total || buf[nul] != 0) { free(buf); return -6; }
    nul++;
    if (total - nul != decl) { free(buf); return -7; }
    u8 *d = (u8 *)malloc((usize)decl + 1);
    if (!d) { free(buf); return -8; }
    if (decl) memcpy(d, buf + nul, (usize)decl);
    d[decl] = 0;
    free(buf);
    *data = d;
    *len = decl;
    return 0;
}

static int read_ref(const char *name, char *out, int cap)
{
    char path[GIT_PATH];
    snprintf(path, sizeof(path), ".git/refs/heads/%s", name);
    FILE *f = fopen(path, "r");
    if (!f) { out[0] = 0; return -1; }
    char line[128];
    if (!fgets(line, sizeof(line), f)) { fclose(f); out[0] = 0; return -1; }
    fclose(f);
    int n = 0;
    while (line[n] && line[n] != '\n' && line[n] != '\r' && n < cap - 1) {
        out[n] = line[n];
        n++;
    }
    out[n] = 0;
    return n >= 40 ? 0 : -1;
}

static int write_ref(const char *name, const char *hash)
{
    char path[GIT_PATH];
    snprintf(path, sizeof(path), ".git/refs/heads/%s", name);
    char line[64];
    snprintf(line, sizeof(line), "%s\n", hash);
    return write_all(path, (const u8 *)line, strlen(line));
}

static void index_load(void)
{
    g_nidx = 0;
    FILE *f = fopen(".git/index", "r");
    if (!f) return;
    char line[256];
    while (fgets(line, sizeof(line), f) && g_nidx < GIT_MAX_INDEX) {
        int n = (int)strlen(line);
        while (n > 0 && (line[n - 1] == '\n' || line[n - 1] == '\r')) line[--n] = 0;
        if (n < 42 || line[40] != ' ') continue;
        struct idx_ent *e = &g_idx[g_nidx];
        memcpy(e->hash, line, 40);
        e->hash[40] = 0;
        int pi = 0;
        for (int i = 41; line[i] && pi < (int)sizeof(e->path) - 1; i++)
            e->path[pi++] = line[i];
        e->path[pi] = 0;
        if (pi > 0) g_nidx++;
    }
    fclose(f);
}

static int index_save(void)
{
    FILE *f = fopen(".git/index", "w");
    if (!f) return -1;
    for (int i = 0; i < g_nidx; i++)
        fprintf(f, "%s %s\n", g_idx[i].hash, g_idx[i].path);
    fclose(f);
    return 0;
}

static int cmd_init(int argc, char **argv)
{
    if (argc > 0) {
        mkdir_p(argv[0]);
        if (chdir(argv[0]) != 0) {
            fprintf(stderr, "wgit: %s dizinine girilemedi\n", argv[0]);
            return 1;
        }
    }
    mkdir_p(".git");
    mkdir_p(".git/objects");
    mkdir_p(".git/refs");
    mkdir_p(".git/refs/heads");
    const char *head = "ref: refs/heads/main\n";
    char cwd[128];
    if (!getcwd(cwd, sizeof(cwd))) cwd[0] = 0;
    if (write_all(".git/HEAD", (const u8 *)head, strlen(head)) != 0) return 1;
    printf("[GIT] init ok %s\n", cwd);
    return 0;
}

static int cmd_hash_object(int argc, char **argv)
{
    if (argc < 1) { fprintf(stderr, "wgit: hash-object DOSYA\n"); return 2; }
    u8 *data = 0;
    u64 len = 0;
    if (read_all(argv[0], &data, &len) != 0) {
        fprintf(stderr, "wgit: %s okunamadi\n", argv[0]);
        return 1;
    }
    char hex[41];
    int rc = write_object("blob", data, len, hex);
    free(data);
    if (rc != 0) { fprintf(stderr, "wgit: nesne yazilamadi\n"); return 1; }
    printf("%s\n", hex);
    return 0;
}

static int cmd_add(int argc, char **argv)
{
    if (argc < 1) { fprintf(stderr, "wgit: add DOSYA...\n"); return 2; }
    index_load();
    for (int i = 0; i < argc; i++) {
        u8 *data = 0;
        u64 len = 0;
        if (read_all(argv[i], &data, &len) != 0) {
            fprintf(stderr, "wgit: %s okunamadi\n", argv[i]);
            return 1;
        }
        char hex[41];
        int rc = write_object("blob", data, len, hex);
        free(data);
        if (rc != 0) { fprintf(stderr, "wgit: blob yazilamadi\n"); return 1; }
        int found = 0;
        for (int k = 0; k < g_nidx; k++) {
            if (!strcmp(g_idx[k].path, argv[i])) {
                strcpy(g_idx[k].hash, hex);
                found = 1;
                break;
            }
        }
        if (!found) {
            if (g_nidx >= GIT_MAX_INDEX) {
                fprintf(stderr, "wgit: index dolu\n");
                return 1;
            }
            strcpy(g_idx[g_nidx].hash, hex);
            snprintf(g_idx[g_nidx].path, sizeof(g_idx[g_nidx].path), "%s", argv[i]);
            g_nidx++;
        }
        printf("[GIT] added %s %s\n", argv[i], hex);
    }
    if (index_save() != 0) { fprintf(stderr, "wgit: index yazilamadi\n"); return 1; }
    return 0;
}

static int cmd_commit(int argc, char **argv)
{
    const char *msg = 0;
    for (int i = 0; i < argc; i++) {
        if (!strcmp(argv[i], "-m")) {
            if (i + 1 >= argc) { fprintf(stderr, "wgit: -m mesaj yok\n"); return 2; }
            msg = argv[++i];
        } else {
            fprintf(stderr, "wgit: bilinmeyen commit argumani %s\n", argv[i]);
            return 2;
        }
    }
    if (!msg) { fprintf(stderr, "wgit: commit -m MESAJ gerekli\n"); return 2; }
    index_load();
    if (g_nidx == 0) {
        fprintf(stderr, "wgit: index bos\n");
        return 1;
    }
    /* path siralamasi (basit bubble) */
    for (int i = 0; i < g_nidx; i++)
        for (int j = i + 1; j < g_nidx; j++)
            if (strcmp(g_idx[j].path, g_idx[i].path) < 0) {
                struct idx_ent tmp = g_idx[i];
                g_idx[i] = g_idx[j];
                g_idx[j] = tmp;
            }
    static u8 tree[8192];
    u64 tl = 0;
    for (int i = 0; i < g_nidx; i++) {
        u8 raw[20];
        if (hex_to_20(g_idx[i].hash, raw) != 0) return 1;
        int pl = (int)strlen(g_idx[i].path);
        if (tl + 7 + (u64)pl + 1 + 20 > sizeof(tree)) {
            fprintf(stderr, "wgit: agac cok buyuk\n");
            return 1;
        }
        memcpy(tree + tl, "100644 ", 7); tl += 7;
        memcpy(tree + tl, g_idx[i].path, (usize)pl); tl += (u64)pl;
        tree[tl++] = 0;
        memcpy(tree + tl, raw, 20); tl += 20;
    }
    char treehex[41];
    if (write_object("tree", tree, tl, treehex) != 0) {
        fprintf(stderr, "wgit: tree yazilamadi\n");
        return 1;
    }
    char parent[41];
    int has_parent = read_ref("main", parent, sizeof(parent)) == 0;
    char body[1024];
    int n = snprintf(body, sizeof(body), "tree %s\n", treehex);
    if (has_parent && n > 0 && n < (int)sizeof(body))
        n += snprintf(body + n, sizeof(body) - (usize)n, "parent %s\n", parent);
    if (n > 0 && n < (int)sizeof(body))
        n += snprintf(body + n, sizeof(body) - (usize)n,
                      "author root <root@charos> 1700000000 +0000\n"
                      "committer root <root@charos> 1700000000 +0000\n\n%s\n",
                      msg);
    if (n <= 0 || n >= (int)sizeof(body)) return 1;
    char chex[41];
    if (write_object("commit", (const u8 *)body, (u64)n, chex) != 0) {
        fprintf(stderr, "wgit: commit yazilamadi\n");
        return 1;
    }
    if (write_ref("main", chex) != 0) {
        fprintf(stderr, "wgit: ref yazilamadi\n");
        return 1;
    }
    printf("[GIT] commit %s %s\n", chex, msg);
    return 0;
}

static int cmd_log(void)
{
    char hash[41];
    if (read_ref("main", hash, sizeof(hash)) != 0) {
        fprintf(stderr, "wgit: commit yok\n");
        return 1;
    }
    for (int depth = 0; depth < 16 && hash[0]; depth++) {
        char type[16];
        u8 *data = 0;
        u64 len = 0;
        if (read_object(hash, type, sizeof(type), &data, &len) != 0) {
            fprintf(stderr, "wgit: nesne okunamadi %s\n", hash);
            return 1;
        }
        if (strcmp(type, "commit") != 0) {
            free(data);
            fprintf(stderr, "wgit: commit nesnesi degil\n");
            return 1;
        }
        printf("commit %s\n", hash);
        char *msg = strstr((const char *)data, "\n\n");
        if (msg) {
            msg += 2;
            printf("    %s", msg);
            if (strlen(msg) == 0 || msg[strlen(msg) - 1] != '\n') putchar('\n');
        }
        char next[41];
        next[0] = 0;
        char *p = (char *)data;
        while (*p) {
            char *e = strchr(p, '\n');
            if (!e) e = p + strlen(p);
            if (e - p > 7 && !strncmp(p, "parent ", 7)) {
                int k = 0;
                while (k < 40 && p[7 + k] && p[7 + k] != '\n') { next[k] = p[7 + k]; k++; }
                next[k] = 0;
                break;
            }
            if (!*e) break;
            p = e + 1;
        }
        free(data);
        strcpy(hash, next);
    }
    return 0;
}

static int cmd_status(void)
{
    index_load();
    for (int i = 0; i < g_nidx; i++) {
        struct stat st;
        int exists = (stat(g_idx[i].path, &st) == 0);
        printf("%c  %s\n", exists ? 'A' : 'D', g_idx[i].path);
    }
    if (g_nidx == 0) printf("(temiz)\n");
    return 0;
}

static int git_main(int argc, char **argv)
{
    int ai = 1;
    while (ai < argc && !strcmp(argv[ai], "-C")) {
        if (ai + 1 >= argc) { fprintf(stderr, "wgit: -C dizin yok\n"); return 2; }
        if (chdir(argv[ai + 1]) != 0) {
            fprintf(stderr, "wgit: -C %s basarisiz\n", argv[ai + 1]);
            return 1;
        }
        ai += 2;
    }
    if (ai >= argc) {
        fprintf(stderr, "wgit: komut yok\n");
        return 2;
    }
    const char *cmd = argv[ai++];
    if (!strcmp(cmd, "init")) return cmd_init(argc - ai, argv + ai);
    if (!strcmp(cmd, "add")) return cmd_add(argc - ai, argv + ai);
    if (!strcmp(cmd, "commit")) return cmd_commit(argc - ai, argv + ai);
    if (!strcmp(cmd, "log")) return cmd_log();
    if (!strcmp(cmd, "status")) return cmd_status();
    if (!strcmp(cmd, "hash-object")) return cmd_hash_object(argc - ai, argv + ai);
    fprintf(stderr, "wgit: bilinmeyen komut %s\n", cmd);
    return 2;
}

void _start(long argc, char **argv, char **envp)
{
    (void)envp;
    u_exit(git_main((int)argc, argv));
}

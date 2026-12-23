/* Faz 3.4: wtar — sade ustar arsiv araci (dinamik PIE).
 * -c/-t/-x, -f arsiv, -C dizin, -v. Regular dosya + dizin destegi.
 * Sinir: gzip/bzip sikistirma, symlink/hardlink, PAX uzun ad yoktur. */
#include "user64/charos64.h"

#define TAR_BLOCK 512

static void set_octal(u8 *dst, int width, unsigned long v)
{
    for (int i = width - 2; i >= 0; i--) {
        dst[i] = (u8)('0' + (v & 7UL));
        v >>= 3;
    }
    dst[width - 1] = 0;
}

static unsigned long get_octal(const u8 *p, int width)
{
    unsigned long v = 0;
    int i = 0;
    while (i < width && (p[i] == ' ' || p[i] == 0)) i++;
    for (; i < width && p[i] >= '0' && p[i] <= '7'; i++)
        v = (v << 3) | (unsigned long)(p[i] - '0');
    return v;
}

static void make_header(u8 *h, const char *name, int type, u64 size, int mode)
{
    memset(h, 0, TAR_BLOCK);
    int n = (int)strlen(name);
    if (n > 100) n = 100;
    memcpy(h, name, (usize)n);
    set_octal(h + 100, 8, (unsigned long)(mode & 0777));
    set_octal(h + 108, 8, 0);
    set_octal(h + 116, 8, 0);
    set_octal(h + 124, 12, (unsigned long)size);
    set_octal(h + 136, 12, 0);
    memset(h + 148, ' ', 8);
    h[156] = (u8)type;
    memcpy(h + 257, "ustar", 5);
    h[257 + 5] = 0;
    h[263] = '0';
    h[264] = '0';
    unsigned long sum = 0;
    for (int i = 0; i < TAR_BLOCK; i++) sum += h[i];
    char tmp[8];
    snprintf(tmp, sizeof(tmp), "%06lo", sum);
    memcpy(h + 148, tmp, 6);
    h[154] = 0;
    h[155] = ' ';
}

static int mkdir_p(const char *path)
{
    char tmp[256];
    int n = 0;
    while (path[n] && n < (int)sizeof(tmp) - 1) { tmp[n] = path[n]; n++; }
    tmp[n] = 0;
    if (n == 0) return -1;
    for (int i = 1; i < n; i++) {
        if (tmp[i] == '/') {
            tmp[i] = 0;
            struct stat st;
            if (stat(tmp, &st) != 0) (void)mkdir(tmp, 0755);
            tmp[i] = '/';
        }
    }
    struct stat st;
    if (stat(tmp, &st) != 0) {
        if (mkdir(tmp, 0755) != 0) return -1;
    }
    return 0;
}

static int ensure_parent(const char *path)
{
    char tmp[256];
    int n = 0;
    while (path[n] && n < (int)sizeof(tmp) - 1) { tmp[n] = path[n]; n++; }
    tmp[n] = 0;
    for (int i = n - 1; i >= 0; i--) {
        if (tmp[i] == '/') {
            if (i == 0) return 0;
            tmp[i] = 0;
            return mkdir_p(tmp);
        }
    }
    return 0;
}

static int write_block(FILE *out, const u8 *buf)
{
    return fwrite(buf, 1, TAR_BLOCK, out) == TAR_BLOCK ? 0 : -1;
}

static int write_padding(FILE *out, u64 size)
{
    u64 pad = (TAR_BLOCK - (size % TAR_BLOCK)) % TAR_BLOCK;
    u8 zero[TAR_BLOCK];
    memset(zero, 0, sizeof(zero));
    return pad ? write_block(out, zero) : 0;
}

static int tar_add_path(FILE *out, const char *path, const char *arc,
                        const struct stat *st, int verbose)
{
    if (strlen(arc) >= 100) {
        fprintf(stderr, "wtar: ad cok uzun: %s\n", arc);
        return -1;
    }
    u8 h[TAR_BLOCK];
    if (st->st_type == 2) {
        char dname[128];
        int k = 0;
        while (arc[k] && k < 120) { dname[k] = arc[k]; k++; }
        if (k > 0 && dname[k - 1] != '/') dname[k++] = '/';
        dname[k] = 0;
        if (strlen(dname) >= 100) {
            fprintf(stderr, "wtar: dizin adi cok uzun\n");
            return -1;
        }
        make_header(h, dname, '5', 0, 0755);
        if (write_block(out, h) != 0) return -1;
        if (verbose) printf("a %s\n", dname);
        DIR *d = opendir(path);
        if (!d) {
            fprintf(stderr, "wtar: %s acilamadi\n", path);
            return -1;
        }
        struct dirent *de;
        while ((de = readdir(d)) != NULL) {
            if (!strcmp(de->d_name, ".") || !strcmp(de->d_name, "..")) continue;
            char cpath[256], carc[256];
            snprintf(cpath, sizeof(cpath), "%s/%s", path, de->d_name);
            int pn = (int)strlen(arc);
            if (pn > 0 && arc[pn - 1] == '/')
                snprintf(carc, sizeof(carc), "%s%s", arc, de->d_name);
            else
                snprintf(carc, sizeof(carc), "%s/%s", arc, de->d_name);
            struct stat cs;
            if (stat(cpath, &cs) != 0) { closedir(d); return -1; }
            if (tar_add_path(out, cpath, carc, &cs, verbose) != 0) {
                closedir(d);
                return -1;
            }
        }
        closedir(d);
        return 0;
    }
    if (st->st_type != 1) {
        fprintf(stderr, "wtar: desteklenmeyen dosya turu: %s\n", path);
        return -1;
    }
    FILE *in = fopen(path, "rb");
    if (!in) {
        fprintf(stderr, "wtar: %s acilamadi\n", path);
        return -1;
    }
    make_header(h, arc, '0', st->st_size, (int)(st->st_mode & 0777));
    if (write_block(out, h) != 0) { fclose(in); return -1; }
    if (verbose) printf("a %s\n", arc);
    u8 buf[4096];
    u64 left = st->st_size;
    while (left > 0) {
        usize want = left > sizeof(buf) ? sizeof(buf) : (usize)left;
        usize got = fread(buf, 1, want, in);
        if (got == 0) { fclose(in); fprintf(stderr, "wtar: okuma hatasi %s\n", path); return -1; }
        if (fwrite(buf, 1, got, out) != got) { fclose(in); return -1; }
        left -= (u64)got;
    }
    fclose(in);
    return write_padding(out, st->st_size);
}

static int tar_create(const char *archive, char **files, int nfiles, int verbose)
{
    if (nfiles == 0) {
        fprintf(stderr, "wtar: eklenecek dosya yok\n");
        return 2;
    }
    FILE *out = fopen(archive, "wb");
    if (!out) {
        fprintf(stderr, "wtar: %s yazilamadi\n", archive);
        return 1;
    }
    int rc = 0;
    for (int i = 0; i < nfiles && rc == 0; i++) {
        const char *p = files[i];
        while (p[0] == '.' && p[1] == '/') p += 2;
        while (*p == '/' && p[1]) p++;
        struct stat st;
        if (stat(p, &st) != 0) {
            fprintf(stderr, "wtar: %s bulunamadi\n", p);
            rc = 1;
            break;
        }
        rc = tar_add_path(out, p, p, &st, verbose);
    }
    if (rc == 0) {
        u8 zero[TAR_BLOCK];
        memset(zero, 0, sizeof(zero));
        if (write_block(out, zero) != 0 || write_block(out, zero) != 0) rc = 1;
    }
    fclose(out);
    return rc;
}

static int header_checksum_ok(const u8 *h)
{
    unsigned long stored = get_octal(h + 148, 8);
    unsigned long sum = 0;
    for (int i = 0; i < TAR_BLOCK; i++) {
        if (i >= 148 && i < 156) sum += ' ';
        else sum += h[i];
    }
    return stored == sum;
}

static int name_is_safe(const char *name)
{
    if (!name[0] || name[0] == '/') return 0;
    const char *p = name;
    while (*p) {
        const char *s = p;
        while (*p && *p != '/') p++;
        int n = (int)(p - s);
        if (n == 2 && s[0] == '.' && s[1] == '.') return 0;
        if (*p == '/') p++;
    }
    return 1;
}

static int tar_read(const char *archive, int extract, int verbose)
{
    FILE *f = fopen(archive, "rb");
    if (!f) {
        fprintf(stderr, "wtar: %s acilamadi\n", archive);
        return 1;
    }
    u8 h[TAR_BLOCK];
    int rc = 0, zero_blocks = 0;
    for (;;) {
        usize got = fread(h, 1, TAR_BLOCK, f);
        if (got == 0) break;
        if (got != TAR_BLOCK) {
            fprintf(stderr, "wtar: yarim baslik\n");
            rc = 1;
            break;
        }
        int allzero = 1;
        for (int i = 0; i < TAR_BLOCK; i++) if (h[i]) { allzero = 0; break; }
        if (allzero) {
            if (++zero_blocks >= 2) break;
            continue;
        }
        zero_blocks = 0;
        if (!header_checksum_ok(h)) {
            fprintf(stderr, "wtar: bozuk baslik checksum\n");
            rc = 1;
            break;
        }
        char name[101];
        int nl = 0;
        while (nl < 100 && h[nl]) { name[nl] = (char)h[nl]; nl++; }
        name[nl] = 0;
        if (h[345]) {
            char pre[156], full[300];
            int pl = 0;
            while (pl < 155 && h[345 + pl]) { pre[pl] = (char)h[345 + pl]; pl++; }
            pre[pl] = 0;
            snprintf(full, sizeof(full), "%s/%s", pre, name);
            snprintf(name, sizeof(name), "%s", full);
        }
        u64 size = (u64)get_octal(h + 124, 12);
        int mode = (int)(get_octal(h + 100, 8) & 0777);
        char type = (char)h[156];
        if (!extract) {
            printf("%s\n", name);
            if (verbose) printf("%c %lo %lu %s\n", type ? type : '0',
                                (unsigned long)mode, (unsigned long)size, name);
        } else {
            if (!name_is_safe(name)) {
                fprintf(stderr, "wtar: guvensiz yol reddedildi: %s\n", name);
                rc = 1;
                break;
            }
            if (type == '5') {
                if (mkdir_p(name) != 0) { rc = 1; break; }
                if (verbose) printf("d %s\n", name);
            } else if (type == '0' || type == 0) {
                if (ensure_parent(name) != 0) { rc = 1; break; }
                FILE *out = fopen(name, "wb");
                if (!out) {
                    fprintf(stderr, "wtar: %s yazilamadi\n", name);
                    rc = 1;
                    break;
                }
                u8 buf[4096];
                u64 left = size;
                int bad = 0;
                while (left > 0) {
                    usize want = left > sizeof(buf) ? sizeof(buf) : (usize)left;
                    usize n = fread(buf, 1, want, f);
                    if (n != want) { bad = 1; break; }
                    if (fwrite(buf, 1, n, out) != n) { bad = 1; break; }
                    left -= (u64)n;
                }
                fclose(out);
                if (bad) { fprintf(stderr, "wtar: veri kesik\n"); rc = 1; break; }
                (void)chmod(name, mode);
                if (verbose) printf("x %s\n", name);
            } else {
                rc = 1;
                break;
            }
        }
        u64 skip = ((size + TAR_BLOCK - 1) / TAR_BLOCK) * TAR_BLOCK;
        if (!extract && skip) {
            if (fseek(f, (long)skip, SEEK_CUR) != 0) {
                /* fseek desteklenmezse okuyup at */
                u8 buf[4096];
                u64 left = skip;
                while (left > 0) {
                    usize want = left > sizeof(buf) ? sizeof(buf) : (usize)left;
                    if (fread(buf, 1, want, f) != want) { rc = 1; break; }
                    left -= (u64)want;
                }
                if (rc) break;
            }
        } else if (extract && skip > size) {
            u64 pad = skip - size;
            if (pad) {
                u8 buf[TAR_BLOCK];
                if (fread(buf, 1, (usize)pad, f) != pad) { rc = 1; break; }
            }
        }
    }
    fclose(f);
    return rc;
}

static int tar_main(int argc, char **argv)
{
    int mode = 0, verbose = 0;
    const char *archive = 0;
    const char *cdir = 0;
    char *files[32];
    int nfiles = 0;
    for (int i = 1; i < argc; i++) {
        char *a = argv[i];
        if (a[0] == '-' && a[1]) {
            for (int j = 1; a[j]; j++) {
                char c = a[j];
                if (c == 'c') mode = 'c';
                else if (c == 't') mode = 't';
                else if (c == 'x') mode = 'x';
                else if (c == 'v') verbose = 1;
                else if (c == 'f') {
                    if (a[j + 1]) { archive = a + j + 1; break; }
                    if (i + 1 >= argc) { fprintf(stderr, "wtar: -f arsiv yok\n"); return 2; }
                    archive = argv[++i];
                    break;
                } else if (c == 'C') {
                    if (a[j + 1]) { cdir = a + j + 1; break; }
                    if (i + 1 >= argc) { fprintf(stderr, "wtar: -C dizin yok\n"); return 2; }
                    cdir = argv[++i];
                    break;
                } else {
                    fprintf(stderr, "wtar: bilinmeyen secenek -%c\n", c);
                    return 2;
                }
            }
        } else if (nfiles < 32) {
            files[nfiles++] = a;
        } else {
            return 2;
        }
    }
    if (!mode || !archive) {
        fprintf(stderr, "wtar: kullanim: -c|-t|-x -f ARSIV [-C DIR] [-v] [DOSYA...]\n");
        return 2;
    }
    if (cdir && chdir(cdir) != 0) {
        fprintf(stderr, "wtar: -C %s basarisiz\n", cdir);
        return 1;
    }
    if (mode == 'c') return tar_create(archive, files, nfiles, verbose);
    return tar_read(archive, mode == 'x', verbose);
}

void _start(long argc, char **argv, char **envp)
{
    (void)envp;
    u_exit(tar_main((int)argc, argv));
}
